#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Loads the built web sandbox, or the tutorial, in headless Chromium (software WebGL2 through SwiftShader;
# PLUM_WEB_GPU=1: this machine's GPU, and drawing in software fails) and fails unless bgfx
# starts and the console shows no uncaught errors. Saves a screenshot. Used by CI and
# tools/check.sh; works after a web build.
#
#   tools/web-smoke-test.sh [screenshot.png] [sandbox|tutorial]
# shellcheck disable=SC2154 # tools/web-browser.sh sets chromium, browser_mode, gl_flags
set -euo pipefail

cd "$(dirname "$0")/.."
screenshot="$(realpath -m "${1:-build/web/smoke-test.png}")"
page="${2:-sandbox}"
site="build/web/$page"
[[ -f "$site/$page.html" ]] || { echo "no web build in $site" >&2; exit 1; }

port=$((20000 + RANDOM % 20000))
python3 -m http.server "$port" --bind 127.0.0.1 --directory "$site" >/dev/null 2>&1 &
server=$!
profile="$(mktemp -d)"
trap 'kill "$server" 2>/dev/null; wait 2>/dev/null; rm -rf "$profile" 2>/dev/null || true' EXIT
sleep 1

log="$(mktemp)"
# --virtual-time-budget lets the page load, compile the wasm and render before the shot.
# Headless on macOS too: this page gets no input, so its frames do not stop.
source tools/web-browser.sh
status=0
renderer="$(webgl_renderer)"
echo "--- WebGL: ${renderer:-the browser did not say}"
if [[ "${PLUM_WEB_GPU:-0}" == 1 ]] && ! is_gpu "$renderer"; then
  echo "FAIL: PLUM_WEB_GPU=1, but the browser does not draw on the GPU" >&2
  status=1
fi
"$chromium" --headless=new --no-sandbox "${gl_flags[@]}" \
  --window-size=1280,720 --virtual-time-budget=15000 --user-data-dir="$profile" \
  --enable-logging=stderr --v=0 --screenshot="$screenshot" \
  "http://127.0.0.1:$port/$page.html" 2>"$log" || true

console="$(grep 'CONSOLE' "$log" | sed 's/.*CONSOLE:[0-9]*\] //' || true)"
echo "--- browser console ---"
echo "$console"
echo "--- screenshot: $screenshot"

if ! grep -q 'renderer: bgfx backend' <<<"$console"; then
  echo "FAIL: bgfx did not start" >&2
  status=1
fi
if grep -qiE 'uncaught|RuntimeError|Aborted' <<<"$console"; then
  echo "FAIL: uncaught error in the page" >&2
  status=1
fi
if [[ ! -s "$screenshot" ]]; then
  echo "FAIL: no screenshot" >&2
  status=1
fi
[[ $status == 0 ]] && echo "OK: web $page runs"
exit $status
