#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Interaction test of the web sandbox, or of the tutorial: serves the web site made of the last
# web build (tools/web-site.sh), starts headless Chromium (software WebGL2) with remote
# debugging, and runs tools/web-interaction-test.mjs (clicks, a sub-frame tap, typing, drag and
# drop, panel drag) or tools/web-tutorial-test.mjs (reading, copying, Back, a phone's touch).
# Needs node (the web dev shell has it). Used by CI; works locally after a web build.
#
#   nix develop .#web --command tools/web-interaction-test.sh [screenshot.png] [sandbox|tutorial|versions]
#
# PLUM_WEB_GPU=1 draws on this machine's GPU instead, and fails when the browser draws in
# software all the same. PLUM_SLOW_FRAMES=<ms> delays every frame, to find steps that count on fast ones.
# shellcheck disable=SC2154 # tools/web-browser.sh sets chromium, browser_mode, gl_flags
set -euo pipefail

cd "$(dirname "$0")/.."
screenshot="$(realpath -m "${1:-build/web/interaction-test.png}")"
case "${2:-sandbox}" in
  sandbox) page=plum/sandbox/ test=tools/web-interaction-test.mjs ;;
  tutorial) page=plum/tutorial/main/ test=tools/web-tutorial-test.mjs ;;
  versions) page=plum/ test=tools/web-versions-test.mjs ;;  # after tools/web-tutorial-versions.sh
  *) echo "web-interaction-test: no test for $2" >&2; exit 2 ;;
esac
site=build/web-site
[[ -f "$site/${page}index.html" ]] || { echo "no web site in $site: run tools/web-site.sh after a web build" >&2; exit 1; }

port=$((20000 + RANDOM % 20000))
devtools=$((port + 1))
python3 -m http.server "$port" --bind 127.0.0.1 --directory "$site" >/dev/null 2>&1 &
server=$!
profile="$(mktemp -d)"
browser=""
# Cleanup must never decide the result: Chromium may still be writing its profile while
# it shuts down, so wait for it, and ignore what cannot be removed.
cleanup() {
  # Started by `open`, the browser is not our child: found by its profile, which only it has.
  pkill -f -- "--user-data-dir=$profile" 2>/dev/null
  [[ -n "$browser" ]] && kill "$browser" 2>/dev/null
  kill "$server" 2>/dev/null
  wait 2>/dev/null || true
  rm -rf "$profile" 2>/dev/null || true
}
trap cleanup EXIT

# Started directly (not through `nix shell`), so $! is Chromium itself and the kill above
# reaches it.
source tools/web-browser.sh
start=("$chromium")
# On a Mac in the background and without a window, so that it does not come to the front and
# take the screen and the keyboard from whoever works there; the test opens the window.
app="$(dirname "$(dirname "$chromium")")/Applications/Google Chrome.app"
if [[ "$(uname)" == Darwin && -d "$app" ]]; then
  start=(open -g -n -W -a "$app" --args --no-startup-window)
fi
"${start[@]}" "${browser_mode[@]}" --no-sandbox "${gl_flags[@]}" \
  --window-size=1280,720 --user-data-dir="$profile" --remote-debugging-port="$devtools" \
  about:blank >/dev/null 2>&1 &
browser=$!

timeout "${PLUM_WEB_TEST_TIMEOUT:-300}" node "$test" "$devtools" "http://127.0.0.1:$port/$page" "$screenshot"
