#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Builds the web sandbox (WebAssembly + WebGL2) and serves it locally.
#
#   tools/serve-web.sh [port] [--no-build]
#
# Then open http://localhost:<port>/sandbox.html (default port 8080). Ctrl+C stops it.
# localhost counts as a secure context, which the browser's clipboard API needs.
set -euo pipefail

port=8080
build=1
for arg in "$@"; do
  case "$arg" in
    --no-build) build=0 ;;
    ''|*[!0-9]*) echo "usage: $0 [port] [--no-build]" >&2; exit 2 ;;
    *) port="$arg" ;;
  esac
done

cd "$(dirname "$0")/.."
if [[ "$build" == 1 ]]; then
  # Configuring the first time takes a few minutes (Emscripten builds its system libraries).
  nix develop .#web --command bash -c \
    '[[ -f build/web/CMakeCache.txt ]] || cmake --preset web; cmake --build --preset web'
fi
if [[ ! -f build/web/sandbox/sandbox.html ]]; then
  echo "build/web/sandbox/sandbox.html is missing; run without --no-build" >&2
  exit 1
fi

echo "Serving http://localhost:${port}/sandbox.html  (Ctrl+C to stop)"
exec nix develop .#web --command python3 -m http.server "$port" --bind 127.0.0.1 \
  --directory build/web/sandbox
