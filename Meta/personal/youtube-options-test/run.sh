#!/bin/bash
# Loads a stand-in for YouTube in an offscreen Roqu Browser with a throwaway profile and checks what the built-in
# YouTube options script hid, redirected and switched off. Usage: Meta/personal/youtube-options-test/run.sh (from
# anywhere, after a build).
cd "$(dirname "$0")"
REPO=$(cd ../../.. && pwd)
PROFILE=$HOME/.cache/lbyt # Short on purpose: the IPC socket path has a length limit.
LOG=$(mktemp -d)
trap 'kill $SERVER 2>/dev/null; rm -rf "$PROFILE" "$LOG"' EXIT

python3 -m http.server 8767 --bind 127.0.0.1 >/dev/null 2>"$LOG/server" &
SERVER=$!
sleep 1

# Every option the settings page offers.
ALL=$(grep -oE '\{ id: "[A-Za-z]+"' "$REPO/Base/res/ladybird/about-pages/settings/blocking.js" | sed -E 's/.*"(.*)"/"\1"/' | paste -sd,)

failed=0
load() { # load <options JSON array> <path>: loads the page, leaving the server's log in $LOG/server
    rm -rf "$PROFILE"; mkdir -p "$PROFILE/config"
    echo "{\"contentBlockers\":{\"youtubeOptions\":$1}}" >"$PROFILE/config/Settings.json"
    : >"$LOG/server"
    QT_QPA_PLATFORM=offscreen setsid "$REPO/Build/release/bin/ladybird" --profile-path "$PROFILE" "http://127.0.0.1:8767$2" >/dev/null 2>&1 &
    local browser=$!
    sleep 8
    kill $browser 2>/dev/null; sleep 1; kill -9 $browser 2>/dev/null
}
result() { grep -ao 'GET /result?[^ ]*' "$LOG/server" | tail -1 | sed 's/^GET \/result?//' | python3 -c 'import sys, urllib.parse; print(urllib.parse.unquote(sys.stdin.read().strip()))'; }
pass() { echo "ok   $1"; }
fail() { echo "FAIL $1"; failed=1; }

# With every option on, everything with an option is hidden, the rest stays, autoplay goes off, and the script knows
# the same options as the settings page.
load "[$ALL]" "/watch/"
python3 - "$(result)" "[$ALL]" <<'EOF' || failed=1
import json, sys
if not sys.argv[1]:
    print("FAIL all options: the page reported nothing"); sys.exit(1)
report, offered = json.loads(sys.argv[1]), set(json.loads(sys.argv[2]))
ok = True
def check(condition, message):
    global ok
    print(("ok   " if condition else "FAIL ") + message)
    ok = ok and condition
missed = [name for name in report["shown"] if not name.startswith("none:")]
check(not missed, f"all options: everything hidden{'' if not missed else ', still shown: ' + ', '.join(missed)}")
wrong = [name for name in report["hidden"] if name.startswith("none:")]
check(not wrong, f"all options: the rest stays{'' if not wrong else ', hidden: ' + ', '.join(wrong)}")
check(report["autoplay"] == "false", "all options: autoplay turned off")
columns = report["columns"]
check(columns == {"primary": 1000, "secondary": 0}, f"all options: the emptied column folds and the video's takes its room ({columns})")
known = set(report["names"])
check(known == offered, f"settings page and script know the same options (only page: {sorted(offered - known)}, only script: {sorted(known - offered)})")
sys.exit(0 if ok else 1)
EOF

# With none on, the script isn't loaded and nothing is hidden.
load "[]" "/watch/"
python3 - "$(result)" <<'EOF' || failed=1
import json, sys
report = json.loads(sys.argv[1]) if sys.argv[1] else None
ok = report is not None and not report["hidden"] and report["autoplay"] == "true" and not report["names"] and report["columns"] == {"primary": 600, "secondary": 400}
print(("ok   " if ok else "FAIL ") + "no options: nothing hidden or changed")
sys.exit(0 if ok else 1)
EOF

# A column that gets something to show again opens again.
load '["related"]' "/watch/?playlist"
python3 - "$(result)" <<'EOF' || failed=1
import json, sys
report = json.loads(sys.argv[1]) if sys.argv[1] else None
ok = report is not None and report["columns"] == {"primary": 600, "secondary": 400}
print(("ok   " if ok else "FAIL ") + f"a column with a playlist opens again ({report and report['columns']})")
sys.exit(0 if ok else 1)
EOF

# Shorts open in the normal player, and the home page leads to the subscriptions.
load '["shortsAsVideos"]' "/shorts/abc123"
grep -q 'GET /watch?v=abc123' "$LOG/server" && pass "Shorts open as normal videos" || fail "Shorts open as normal videos"
load '["homeToSubscriptions"]' "/"
grep -q 'GET /feed/subscriptions' "$LOG/server" && pass "home leads to subscriptions" || fail "home leads to subscriptions"
# A playing video's address loses the time it was opened at, and keeps it without the option.
for options in '["resumeSaved"]' '[]'; do
    load "$options" "/watch/?v=abc&t=60s"
    search=$(result | python3 -c 'import json, sys; print(json.loads(sys.stdin.read() or "{}").get("search"))')
    if [ "$options" = "[]" ]; then
        [ "$search" = "?v=abc&t=60s" ] && pass "the time stays without the option" || fail "the time stays without the option ($search)"
    else
        [ "$search" = "?v=abc" ] && pass "the time leaves a playing video's address" || fail "the time leaves a playing video's address ($search)"
    fi
done
load '[]' "/shorts/abc123"
grep -q 'GET /watch?v=abc123' "$LOG/server" && fail "Shorts stay Shorts without the option" || pass "Shorts stay Shorts without the option"

exit $failed
