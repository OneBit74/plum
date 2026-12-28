#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Linux: windows and the renderer on Wayland (PLUM_WINDOW_SYSTEM=wayland), in a compositor
# without a screen: sway, which can be asked what it knows of a window, and has fractional scales.
#
#   tools/wayland-test.sh <build directory> [vulkan|opengl ...]    (default: both; opengl only
#                                                                   where it starts)
#
# From the environment (tools/check-lane.sh, lane linux): SWAY and GRIM, the directories of
# sway (unwrapped) and grim; Mesa's drivers in software as for the GPU tests.
set -euo pipefail
tests="$1/tests"
work="$1/wayland-test"
shift
backends=("$@")
[[ ${#backends[@]} -gt 0 ]] || backends=(vulkan opengl)
rm -rf "$work"
mkdir -p "$work"

# Sockets have short paths.
XDG_RUNTIME_DIR="$(mktemp -d)"
export XDG_RUNTIME_DIR
chmod 700 "$XDG_RUNTIME_DIR"
compositor=""
stop() {
  [[ -z "$compositor" ]] || kill "$compositor" 2>/dev/null || true
  rm -rf "$XDG_RUNTIME_DIR"
}
trap stop EXIT

# Tiled windows do not have the size they ask for, floating ones do. The places are those that
# tests/gpu/window_content_test.cpp reads; no window covers another whole, which could then not
# be read. "wayland owned" and "wayland free" have no rule: sway decides.
cat >"$work/sway.conf" <<'EOF'
xwayland disable
output * mode 1600x1000 scale 1
default_border none
default_floating_border none
for_window [title="^(wayland main|partial redraw test|path render test|texture surface test|linear blending test|material test|external image test)$"] floating enable
for_window [title="^main$"] floating enable, move absolute position 40 60
for_window [title="^(tool|wayland tool|material test 2)$"] floating enable, move absolute position 640 60
for_window [title="^wayland elsewhere$"] floating enable, move container to workspace elsewhere
EOF
unset DISPLAY WAYLAND_DISPLAY SWAYSOCK
WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_LIBINPUT_NO_DEVICES=1 \
  "$SWAY/bin/sway" -c "$work/sway.conf" >"$work/sway.log" 2>&1 &
compositor=$!
ready() {
  WAYLAND_DISPLAY="$(cd "$XDG_RUNTIME_DIR" && find . -name 'wayland-*' ! -name '*.lock' | head -n 1)"
  WAYLAND_DISPLAY="${WAYLAND_DISPLAY#./}"
  SWAYSOCK="$(find "$XDG_RUNTIME_DIR" -name 'sway-ipc.*' | head -n 1)"
  export WAYLAND_DISPLAY SWAYSOCK
  [[ -n "$WAYLAND_DISPLAY" && -n "$SWAYSOCK" ]] && "$SWAY/bin/swaymsg" -t get_version >/dev/null 2>&1
}
for _ in {1..100}; do
  ready && break
  sleep 0.1
done
ready || { cat "$work/sway.log"; echo "wayland-test: sway did not start" >&2; exit 1; }

export PLUM_WINDOW_SYSTEM=wayland PLUM_TEST_SHOW_WINDOWS=1
export PLUM_TEST_SWAYMSG="$SWAY/bin/swaymsg" PLUM_TEST_GRIM="$GRIM/bin/grim"

run() {  # <log> <what has to be in it> <program> <arguments...>
  local log="$work/$1.log" wanted="$2"
  shift 2
  echo "--- wayland: ${log##*/}"
  timeout 300 "$@" --gtest_color=no >"$log" 2>&1 || {
    cat "$log"
    tail -n 40 "$work/sway.log"
    echo "wayland-test: failed" >&2
    exit 1
  }
  tail -n 2 "$log"
  if grep -F "[  SKIPPED ]" "$log" || ! grep -q "\[  PASSED  \] [1-9]" "$log" || ! grep -q "$wanted" "$log"; then
    echo "wayland-test: the tests did not run as they should (wanted: $wanted)" >&2
    exit 1
  fi
}

run windows PASSED "$tests/plum_window_tests" \
  --gtest_filter='WindowSystemTest.AProgramAsksAWindowToCloseLikeItsButton:WindowSystemTest.AnOwnedWindowOutlivesItsOwner'
for backend in "${backends[@]}"; do
  export PLUM_BGFX_RENDERER="$backend"
  name=Vulkan
  if [[ "$backend" == opengl ]]; then
    name=OpenGL
    # Failing where it starts is a failure, not starting a note.
    timeout 60 "$tests/plum_wayland_tests" --gtest_filter=WaylandTest.TheDesktopKnowsTheProgram \
      >"$work/opengl-start.log" 2>&1 || true
    if ! grep -q "backend OpenGL" "$work/opengl-start.log"; then
      cat "$work/opengl-start.log"
      echo "wayland-test: note: OpenGL did not start on Wayland: Vulkan only"
      continue
    fi
  fi
  run "wayland-$backend" "backend $name" "$tests/plum_wayland_tests"
  # The embedded renderer's tests make bgfx's window themselves, on X11.
  run "renderer-$backend" "backend $name" "$tests/plum_gpu_renderer_tests" --gtest_filter='-Embedded*'
done
