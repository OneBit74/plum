#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# X11: input methods with real windows. Compiles a small one (tests/xim/xim_server.cpp) and
# runs tests/xim/xim_test.cpp, which types into windows with it.
#
#   tools/xim-test.sh <test program> <directory for the results>    (needs an X display
#                                                                    without a window manager)
#
# From the environment (tools/check-lane.sh, lane linux): XCB_IMDKIT, XCB_DEV and XCB, the
# directories of xcb-imdkit, libxcb's headers and libxcb.
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
program="$1"
work="$2"
mkdir -p "$work/tmp"

"${CXX:-c++}" -std=c++20 -Wall -Wextra -g -isystem "$XCB_IMDKIT/include" -isystem "$XCB_DEV/include" \
  -o "$work/xim_server" "$here/tests/xim/xim_server.cpp" \
  "-L$XCB_IMDKIT/lib" "-L$XCB/lib" -lxcb-imdkit -lxcb "-Wl,-rpath,$XCB_IMDKIT/lib" "-Wl,-rpath,$XCB/lib"

# Input methods and the dead keys of Xlib want a UTF-8 locale; glibc has this one built in.
export LC_ALL="${PLUM_TEST_LOCALE:-C.UTF-8}"
export PLUM_TEST_XIM_SERVER="$work/xim_server" TMPDIR="$work/tmp"
log="$work/xim-test.log"
timeout 180 "$program" --gtest_color=no >"$log" 2>&1 || { cat "$log"; echo "xim-test: failed" >&2; exit 1; }
tail -n 3 "$log"
# Skipped is not passed.
if grep -F "[  SKIPPED ]" "$log" || ! grep -q "\[  PASSED  \] [1-9]" "$log"; then
  echo "xim-test: the tests did not run" >&2
  exit 1
fi
