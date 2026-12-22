#!/usr/bin/env bash
# Interaction test of the web sandbox: serves the last web build, starts headless
# Chromium (software WebGL2) with remote debugging, and runs
# tools/web-interaction-test.mjs (clicks, a sub-frame tap, typing, drag and drop, panel
# drag). Needs node (the web dev shell has it). Used by CI; works locally after a web build.
#
#   nix develop .#web --command tools/web-interaction-test.sh [screenshot.png]
set -euo pipefail

cd "$(dirname "$0")/.."
screenshot="$(realpath -m "${1:-build/web/interaction-test.png}")"
site=build/web/sandbox
[[ -f "$site/sandbox.html" ]] || { echo "no web build in $site" >&2; exit 1; }

port=$((20000 + RANDOM % 20000))
devtools=$((port + 1))
python3 -m http.server "$port" --bind 127.0.0.1 --directory "$site" >/dev/null 2>&1 &
server=$!
profile="$(mktemp -d)"
browser=""
# Cleanup must never decide the result: Chromium may still be writing its profile while
# it shuts down, so wait for it, and ignore what cannot be removed.
cleanup() {
  [[ -n "$browser" ]] && kill "$browser" 2>/dev/null
  kill "$server" 2>/dev/null
  wait 2>/dev/null || true
  rm -rf "$profile" 2>/dev/null || true
}
trap cleanup EXIT

# Started directly (not through `nix shell`), so $! is Chromium itself and the kill above
# reaches it.
# CHROMIUM overrides the browser. nixpkgs has no Chromium for macOS; Chrome works there:
#   CHROMIUM="$(NIXPKGS_ALLOW_UNFREE=1 nix build --impure --no-link --print-out-paths \
#     --inputs-from . nixpkgs#google-chrome)/bin/google-chrome" tools/web-interaction-test.sh
chromium="${CHROMIUM:-$(nix build --no-link --print-out-paths --inputs-from . nixpkgs#chromium)/bin/chromium}"
# Headless Chrome on macOS gets no display link (CVDisplayLinkCreateWithCGDisplay fails), so
# requestAnimationFrame stops soon after the first input; a window off screen gets one.
# Without vsync its frames go on too while the display sleeps or the screen is locked.
if [[ "$(uname)" == Darwin ]]; then
  mode=(--window-position=3000,3000 --no-first-run --no-default-browser-check
        --disable-gpu-vsync --disable-frame-rate-limit --disable-background-timer-throttling
        --disable-renderer-backgrounding --disable-backgrounding-occluded-windows)
else
  mode=(--headless=new)
fi
"$chromium" "${mode[@]}" --no-sandbox \
  --use-angle=swiftshader --enable-unsafe-swiftshader --ignore-gpu-blocklist \
  --window-size=1280,720 --user-data-dir="$profile" --remote-debugging-port="$devtools" \
  about:blank >/dev/null 2>&1 &
browser=$!

timeout 300 node tools/web-interaction-test.mjs "$devtools" "http://127.0.0.1:$port/sandbox.html" "$screenshot"
