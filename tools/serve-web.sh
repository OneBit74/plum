#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Builds the web sandbox, or the tutorial, (WebAssembly + WebGL2) and serves it locally.
#
#   tools/serve-web.sh [port] [--no-build] [--tutorial]
#
# Then open http://localhost:<port>/sandbox.html, or tutorial.html (default port 8080). Ctrl+C stops it.
# localhost counts as a secure context, which the browser's clipboard API needs.
set -euo pipefail

port=8080
build=1
page=sandbox
for arg in "$@"; do
  case "$arg" in
    --no-build) build=0 ;;
    --tutorial) page=tutorial ;;
    ''|*[!0-9]*) echo "usage: $0 [port] [--no-build] [--tutorial]" >&2; exit 2 ;;
    *) port="$arg" ;;
  esac
done

cd "$(dirname "$0")/.."
if [[ "$build" == 1 ]]; then
  # Configuring the first time takes a few minutes (Emscripten builds its system libraries).
  nix develop .#web --command bash -c \
    '[[ -f build/web/CMakeCache.txt ]] || cmake --preset web; cmake --build --preset web'
fi
if [[ ! -f "build/web/$page/$page.html" ]]; then
  echo "build/web/$page/$page.html is missing; run without --no-build" >&2
  exit 1
fi

echo "Serving http://localhost:${port}/$page.html  (Ctrl+C to stop)"
exec nix develop .#web --command python3 -m http.server "$port" --bind 127.0.0.1 \
  --directory "build/web/$page"
