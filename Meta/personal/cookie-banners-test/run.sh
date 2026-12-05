#!/bin/bash
# Loads each test page in an offscreen Roqu Browser with a throwaway profile and checks which button the built-in
# cookie banner script clicked. Usage: Meta/personal/cookie-banners-test/run.sh (from the repo root, after a build).
cd "$(dirname "$0")"
REPO=$(cd ../../.. && pwd)
PROFILE=$HOME/.cache/lbck # Short on purpose: the IPC socket path has a length limit.
LOG=$(mktemp -d)
trap 'kill $S1 $S2 2>/dev/null; rm -rf "$PROFILE" "$LOG"' EXIT

python3 -m http.server 8765 --bind 127.0.0.1 >/dev/null 2>"$LOG/server" &
S1=$!
python3 -m http.server 8766 --bind 127.0.0.1 >/dev/null 2>>"$LOG/server" & # Cross-origin frame.
S2=$!
sleep 1

failed=0
check() { # check <settings JSON> <page> <expected result, empty for no click>
    rm -rf "$PROFILE"; mkdir -p "$PROFILE/config"
    echo "{\"contentBlockers\":$1}" >"$PROFILE/config/Settings.json"
    : >"$LOG/server"
    QT_QPA_PLATFORM=offscreen setsid "$REPO/Build/release/bin/ladybird" --profile-path "$PROFILE" "http://127.0.0.1:8765/$2.html" >/dev/null 2>&1 &
    local browser=$!
    sleep 9
    kill $browser 2>/dev/null; sleep 1; kill -9 $browser 2>/dev/null
    local got
    got=$(grep -ao 'result?[^ ]*' "$LOG/server" | sed 's/^result?[^=]*=//' | paste -sd,)
    if [ "$got" = "$3" ]; then echo "ok   $1 $2: ${got:-no click}"; else echo "FAIL $1 $2: got '${got}', expected '$3'"; failed=1; fi
}

REJECT='{}'
ACCEPT='{"cookieBannersAcceptAll":true}'
OFF='{"cookieBanners":false}'
check "$REJECT" reject reject
check "$REJECT" settings settings,save
check "$REJECT" wall accept
check "$REJECT" shadow uc-deny-all-button
check "$REJECT" frame reject
check "$REJECT" none ""
check "$ACCEPT" reject accept
check "$ACCEPT" settings accept
check "$ACCEPT" shadow uc-accept-all-button
check "$ACCEPT" frame accept
check "$OFF" reject ""
exit $failed
