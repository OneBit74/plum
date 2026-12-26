#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Loads every page of the web site made of the last web build (tools/web-site.sh: the tutorial,
# the sandbox, the examples) in headless Chromium (software WebGL2 through SwiftShader;
# PLUM_WEB_GPU=1: this machine's GPU, and drawing in software fails). Fails unless bgfx starts in
# each and the console shows no uncaught errors. Saves a
# screenshot of each. Used by CI and tools/check.sh; works after a web build.
#
#   tools/web-smoke-test.sh [directory for the screenshots]
# shellcheck disable=SC2154 # tools/web-browser.sh sets chromium, browser_mode, gl_flags
set -euo pipefail

cd "$(dirname "$0")/.."
screenshots="$(realpath -m "${1:-build/web}")"
mkdir -p "$screenshots"
tools/web-site.sh
site=build/web-site

port=$((20000 + RANDOM % 20000))
python3 -m http.server "$port" --bind 127.0.0.1 --directory "$site" >/dev/null 2>&1 &
server=$!
work="$(mktemp -d)"
trap 'kill "$server" 2>/dev/null; wait 2>/dev/null; rm -rf "$work" 2>/dev/null || true' EXIT
sleep 1

# Headless on macOS too: these pages get no input, so their frames do not stop.
source tools/web-browser.sh
status=0
renderer="$(webgl_renderer)"
echo "--- WebGL: ${renderer:-the browser did not say}"
if [[ "${PLUM_WEB_GPU:-0}" == 1 ]] && ! is_gpu "$renderer"; then
  echo "FAIL: PLUM_WEB_GPU=1, but the browser does not draw on the GPU" >&2
  status=1
fi

# check <page> <name>: one page; prints what it finds wrong.
check() {
  local page="$1" name="$2" console problem=""
  local log="$work/$name.log" screenshot="$screenshots/web-$name.png"
  rm -f "$screenshot"
  # Not with Chrome's own --screenshot: it is taken when the page has loaded, often before the
  # program in it runs. The browser writes the port it chose into its profile.
  timeout 120 "$chromium" --headless=new --no-sandbox "${gl_flags[@]}" \
    --window-size=1280,720 --user-data-dir="$work/$name" --remote-debugging-port=0 \
    --enable-logging=stderr --v=0 about:blank >/dev/null 2>"$log" &
  local browser=$! i
  for ((i = 0; i < 300; ++i)); do
    [[ ! -s "$work/$name/DevToolsActivePort" ]] || break
    sleep 0.1
  done
  timeout 100 node tools/web-page-starts.mjs "$(head -n 1 "$work/$name/DevToolsActivePort")" \
    "http://127.0.0.1:$port/plum/$page" "$screenshot" >"$work/$name.steps" 2>&1 ||
    problem+=" $(grep -m 1 '^FAIL' "$work/$name.steps" || tail -n 1 "$work/$name.steps");"
  kill "$browser" 2>/dev/null || true
  wait "$browser" 2>/dev/null || true
  console="$(grep 'CONSOLE' "$log" | sed 's/.*CONSOLE:[0-9]*\] //' || true)"
  grep -q 'renderer: bgfx backend' <<<"$console" || problem+=" bgfx did not start;"
  ! grep -qiE 'uncaught|RuntimeError|Aborted|Failed to load resource' <<<"$console" || problem+=" an error in the page;"
  [[ -s "$screenshot" ]] || problem+=" no screenshot;"
  if [[ -n "$problem" ]]; then
    echo "FAIL $name:$problem its console:" >&2
    echo "$console" >&2
    return 1
  fi
  echo "PASS $name runs ($screenshot)"
}

# Three at a time: more would slow drawing in software down on a small machine.
pids=()
while IFS= read -r page; do
  name="$(basename "${page:-tutorial}")"
  check "$page" "$name" &
  pids+=($!)
  if [[ ${#pids[@]} == 3 ]]; then
    for pid in "${pids[@]}"; do wait "$pid" || status=1; done
    pids=()
  fi
done < <(tools/web-site.sh --pages)
for pid in ${pids[@]+"${pids[@]}"}; do wait "$pid" || status=1; done
exit $status
