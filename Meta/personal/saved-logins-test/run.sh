#!/bin/bash
# Loads login pages in an offscreen Roqu Browser whose keyring is a stand-in with two made-up accounts, and checks that
# the account used last is filled in, that the list of accounts shows at the field, and that choosing the other one
# with the arrow keys and Enter fills that in. Usage: Meta/personal/saved-logins-test/run.sh (after a build).
# NB: The real keyring is never touched: secret-tool is a stub first in the browser's PATH.
cd "$(dirname "$0")"
REPO=$(cd ../../.. && pwd)
PROFILE=$HOME/.cache/lblg # Short on purpose: the IPC socket path has a length limit.
WORK=$(mktemp -d)
trap 'kill $SERVER 2>/dev/null; rm -rf "$PROFILE" "$WORK"' EXIT

mkdir -p "$WORK/bin"
cat >"$WORK/bin/secret-tool" <<'EOF'
#!/bin/sh
[ "$1" = lookup ] || exit 1
echo '[{"origin":"http://127.0.0.1:8768","username":"old@example.com","password":"old-pw","last_used_ms":100},{"origin":"http://127.0.0.1:8768","username":"new@example.com","password":"new-pw","last_used_ms":200}]'
EOF
chmod +x "$WORK/bin/secret-tool"

python3 -m http.server 8768 --bind 127.0.0.1 >/dev/null 2>"$WORK/server" &
SERVER=$!
sleep 1

failed=0
load() { # load <path>: loads the page, leaving the server's log in $WORK/server
    rm -rf "$PROFILE"; mkdir -p "$PROFILE/config"
    : >"$WORK/server"
    PATH="$WORK/bin:$PATH" QT_QPA_PLATFORM=offscreen setsid "$REPO/Build/release/bin/ladybird" --profile-path "$PROFILE" "http://127.0.0.1:8768$1" >/dev/null 2>&1 &
    local browser=$!
    sleep 9
    kill $browser 2>/dev/null; sleep 1; kill -9 $browser 2>/dev/null
}
result() { grep -ao 'GET /result?[^ ]*' "$WORK/server" | head -1 | sed 's/^GET \/result?//' | python3 -c 'import sys, urllib.parse; print(urllib.parse.unquote(sys.stdin.read().strip()))'; }
check() { # check <description> <python expression over report>
    python3 -c "import json, sys; report = json.loads(sys.argv[1] or 'null'); ok = bool($2); print(('ok   ' if ok else 'FAIL ') + sys.argv[2] + ('' if ok else f' ({report})')); sys.exit(0 if ok else 1)" "$RESULT" "$1" || failed=1
}

load /login/
RESULT=$(result)
check "the account used last is filled in" 'report and report["filled"] == ["new@example.com", "new-pw"]'
check "the list of accounts shows at the field" 'report and report.get("listShown")'
check "the other account is chosen with the keys" 'report and report.get("chosen") == ["old@example.com", "old-pw"] and report.get("listClosed")'

load /two-step/
RESULT=$(result)
check "the username step gets the username" 'report and report["username"] == "new@example.com"'

exit $failed
