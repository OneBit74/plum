#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# One lane of the project's checks, for the source tree this script is in. The one place
# that says what a lane does: tools/check.sh runs them all on the Mac, hosted CI
# (.github/workflows) runs `linux`, `web`, `windows`, `asan`, `tsan` and `macos-sdk` through it.
# `macos-sdk` is hosted CI's alone: it needs Xcode 26.4 or its command line tools.
#
#   tools/check-lane.sh mac|tidy|linux|web|windows|portable|asan|tsan|template|macos-sdk
#
# PLUM_CHECK_PROFILES: where the dev shells' profiles go (GC roots; default .nix-profiles).
# PLUM_SCREENSHOTS: where the web lane puts its screenshots (default build/web).
set -euo pipefail
cd "$(dirname "$0")/.."

lane="${1:?usage: tools/check-lane.sh mac|tidy|linux|web|windows|portable|asan|tsan|template|macos-sdk}"
profiles="${PLUM_CHECK_PROFILES:-$PWD/.nix-profiles}"
mkdir -p "$profiles"

# Whether every file the lane built counts for it (tools/lane-files.sh).
count_files() { in_shell "$1" "$2" 'tools/lane-files.sh --used "$1"' "$lane"; }

# in_shell <flake shell> <profile name> <bash code> [argument...]
in_shell() {
  nix develop ".#$1" --profile "$profiles/$2" --command bash -euo pipefail -c "$3" in_shell "${@:4}"
}

case "$lane" in
  mac)
    in_shell default dev '
      cmake --preset debug
      cmake --build --preset debug
      ctest --preset debug -j 8 -LE gpu
      # A GPU test without a GPU or display skips itself and still counts as passed.
      log=build/debug/gpu-tests.log
      tools/with-window-lock.sh ctest --preset debug -L gpu -V >"$log" 2>&1 || { cat "$log"; exit 1; }
      tail -n 4 "$log"
      if grep -F "[  SKIPPED ]" "$log"; then
        echo "check: GPU tests were skipped (see above)" >&2
        exit 1
      fi'
    count_files default dev
    ;;
  tidy)
    # clang-tidy (.clang-tidy) on the C++ files that differ from what is on origin/main. Older
    # findings in a file show when it is touched; a new licence line alone does not count.
    # template/, the gallery of widget-template/ and tests/package are projects of their own, without compile commands and
    # generated headers here (the template lane and the test package_consumer build them), and
    # the sources for Windows, browsers and X11 include headers that only their builds have.
    base="$(git merge-base HEAD origin/main)"
    changed=()
    while IFS= read -r -d '' file; do
      if [[ -n "$(git diff -I'^// SPDX-License-Identifier: ' "$base" HEAD -- "$file")" ]]; then
        changed+=("$file")
      fi
    done < <(git diff --name-only -z --diff-filter=d "$base" HEAD -- '*.cpp' '*.hpp' ':!template' ':!widget-template/gallery' ':!tests/package' ':!*win32*' \
      ':!*_web.cpp' ':!*/web_files.cpp' ':!*_x11.*' ':!tests/gpu/x11_drop.cpp' ':!tests/xim' ':!tests/wayland' ':!tests/gpu/window_pixels_wayland.*' ':!*/accessibility_unix.cpp')
    echo "${#changed[@]} files changed since $(git rev-parse --short "$base")"
    if [[ ${#changed[@]} == 0 ]]; then
      exit 0
    fi
    # Built first for the generated headers.
    in_shell default dev '
      cmake --preset debug
      cmake --build --preset debug
      tools/tidy.py build/debug "$@"' "${changed[@]}"
    count_files default dev
    ;;
  asan)
    # The preset leaves out one check, -fsanitize=function: flecs casts the typed callbacks of
    # its C++ API for opaque types (reflection) to ones that take void*. The package test
    # builds a program without the sanitizers, which cannot link this build's libraries.
    in_shell default dev '
      cmake --preset asan
      cmake --build --preset asan
      # Off by default on macOS; finds uses of local variables that are gone.
      export ASAN_OPTIONS=detect_stack_use_after_return=1
      ctest --preset asan -j 8 -LE "package|gpu"
      tools/with-window-lock.sh ctest --preset asan -L gpu'
    count_files default dev
    ;;
  tsan)
    # Data races. Without the GPU tests: they start no threads of their own, and the drivers are
    # not built with it. The package test cannot link this build's libraries, as with asan. One test
    # is left out: it draws 5000 frames of the sandbox, which takes 9 minutes here, on one thread.
    in_shell default dev '
      cmake --preset tsan
      cmake --build --preset tsan
      export GTEST_FILTER=-SandboxTest.NothingAsksForFramesWithoutDemoMotion
      ctest --preset tsan -j "$(getconf _NPROCESSORS_ONLN)" -LE "package|gpu"'
    count_files default dev
    ;;
  linux)
    # Runs on Linux itself or, from the Mac, through tools/check-linux-vm.sh.
    if [[ "$(uname)" != Linux ]]; then
      exec tools/check-linux-vm.sh
    fi
    # A message bus and its library for the tests of the desktop portal's file dialogs, which a
    # portal of the tests' own answers (tests/file_dialog_desktop_test.cpp).
    nix build --inputs-from . nixpkgs#dbus.out nixpkgs#dbus.lib --out-link "$profiles/dbus"
    PLUM_TEST_DBUS_DAEMON="$(echo "$profiles"/dbus*/bin/dbus-daemon)"
    PLUM_TEST_DBUS_LIBRARY="$(echo "$profiles"/dbus*/lib/libdbus-1.so.3)"
    export PLUM_TEST_DBUS_DAEMON PLUM_TEST_DBUS_LIBRARY
    in_shell default dev '
      cmake --preset debug -DPLUM_LINK_COMPILE_COMMANDS=OFF
      # GCC takes up to 2 GB for a test file: as many jobs as fit, not as there are cores.
      memory=$(($(sed -n "s/^MemTotal: *\([0-9]*\) kB/\1/p" /proc/meminfo) / 1900000))
      jobs=$((memory < $(nproc) ? memory : $(nproc)))
      cmake --build --preset debug -j "$((jobs > 0 ? jobs : 1))" -- -k 0  # all errors in one run
      ctest --preset debug -j "$(nproc)" -LE gpu'
    # The GPU tests with Mesa's drivers in software (Vulkan: lavapipe, OpenGL: llvmpipe through
    # EGL) and an X server without a screen.
    # -noreset: the server resets when its last client leaves, as after every test, and the
    # next test may find no display meanwhile.
    nix build --inputs-from . nixpkgs#xvfb-run --out-link "$profiles/xvfb-run"
    nix build --inputs-from . nixpkgs#mesa --out-link "$profiles/mesa"
    VK_DRIVER_FILES="$(echo "$profiles"/mesa/share/vulkan/icd.d/lvp_icd.*.json)"
    export VK_DRIVER_FILES
    export __EGL_VENDOR_LIBRARY_FILENAMES="$profiles/mesa/share/glvnd/egl_vendor.d/50_mesa.json" LIBGL_ALWAYS_SOFTWARE=1
    export XVFB_RUN="$profiles/xvfb-run/bin/xvfb-run"
    in_shell default dev '
      gpu_tests() {  # <backend> <its name in the tests output>
        local log="build/debug/gpu-tests-$1.log"
        "$XVFB_RUN" -a -s "-screen 0 1280x1024x24 -noreset" ctest --preset debug -L gpu -R "_$1\$" -V >"$log" 2>&1 \
          || { cat "$log"; exit 1; }
        tail -n 4 "$log"
        if grep -F "[  SKIPPED ]" "$log" || ! grep -q "backend $2" "$log"; then
          echo "check: the GPU tests did not run on $2" >&2
          exit 1
        fi
      }
      gpu_tests vulkan Vulkan
      # OpenGL where it starts: one test tells. Failing then is a failure, not starting a note.
      start=build/debug/gpu-start-opengl.log
      PLUM_BGFX_RENDERER=opengl "$XVFB_RUN" -a -s "-screen 0 1280x1024x24 -noreset" \
        build/debug/tests/plum_gpu_tests --gtest_filter=GpuFixture.ImagesRenderTheirPremultipliedPixels >"$start" 2>&1 || true
      if grep -q "backend OpenGL" "$start"; then
        gpu_tests opengl OpenGL
      else
        cat "$start"
        echo "check: note: OpenGL did not start: GPU tests on Vulkan only"
      fi'
    # Screen readers: a client of the accessibility bus reads and uses a window. The bus and
    # the client's Python are inputs of this test only.
    nix build --inputs-from . nixpkgs#at-spi2-core.out --out-link "$profiles/at-spi2-core"
    nix build --inputs-from . nixpkgs#python3 --out-link "$profiles/python3"
    nix build --inputs-from . nixpkgs#python3Packages.pygobject3.out --out-link "$profiles/pygobject3"
    nix build --inputs-from . nixpkgs#glib.out --out-link "$profiles/glib"
    nix build --inputs-from . nixpkgs#gobject-introspection-unwrapped.out --out-link "$profiles/gobject-introspection"
    ATSPI="$(readlink -f "$profiles/at-spi2-core")"
    ATSPI_PYTHON="$profiles/python3/bin/python3"
    ATSPI_PYTHONPATH="$(echo "$profiles"/pygobject3/lib/python3*/site-packages)"
    ATSPI_TYPELIBS="$ATSPI/lib/girepository-1.0:$profiles/glib/lib/girepository-1.0"
    ATSPI_TYPELIBS+=":$profiles/gobject-introspection/lib/girepository-1.0"
    export ATSPI ATSPI_PYTHON ATSPI_PYTHONPATH ATSPI_TYPELIBS
    ATSPI_DBUS="$(dirname "$PLUM_TEST_DBUS_DAEMON")"
    export ATSPI_DBUS
    in_shell default dev '
      "$XVFB_RUN" -a -s "-screen 0 1280x1024x24 -noreset" tools/atspi-test.sh "$PWD/build/debug"'
    # Input methods: a small one with the library that Fcitx uses (an input of this test only).
    nix build --inputs-from . nixpkgs#xcb-imdkit --out-link "$profiles/xcb-imdkit"
    nix build --inputs-from . nixpkgs#libxcb.dev --out-link "$profiles/libxcb"
    nix build --inputs-from . nixpkgs#libxcb.out --out-link "$profiles/libxcb-lib"
    export XCB_IMDKIT="$profiles/xcb-imdkit" XCB_DEV="$profiles/libxcb-dev" XCB="$profiles/libxcb-lib"
    in_shell default dev '
      "$XVFB_RUN" -a -s "-screen 0 1280x1024x24 -noreset" \
        tools/xim-test.sh "$PWD/build/debug/tests/plum_xim_tests" "$PWD/build/debug/xim-test"'
    # Wayland: windows and the renderer in a compositor without a screen.
    nix build .#sway --out-link "$profiles/sway"
    nix build --inputs-from . nixpkgs#grim --out-link "$profiles/grim"
    export SWAY="$profiles/sway" GRIM="$profiles/grim"
    in_shell default dev 'tools/wayland-test.sh "$PWD/build/debug"'
    # Real windows need a window manager for frames, maximizing and full screen. The tests start
    # when it is ready: openbox drops what windows ask of it while it starts. It goes with its
    # X server.
    nix build --inputs-from . nixpkgs#openbox --out-link "$profiles/openbox"
    export OPENBOX="$profiles/openbox/bin/openbox" PLUM_TEST_WINDOW_MANAGER=1
    in_shell default dev '
      export PLUM_OPENBOX_READY="$PWD/build/debug/openbox-ready"
      rm -f "$PLUM_OPENBOX_READY"
      "$XVFB_RUN" -a -s "-screen 0 1280x1024x24 -noreset" bash -c "
        \"\$OPENBOX\" --sm-disable --startup \"touch \$PLUM_OPENBOX_READY\" &
        for _ in {1..100}; do [[ -e \$PLUM_OPENBOX_READY ]] && break; sleep 0.1; done
        ctest --preset debug -R window_system"'
    count_files default dev
    ;;
  web)
    export PLUM_SCREENSHOTS="${PLUM_SCREENSHOTS:-$PWD/build/web}"
    in_shell web web '
      cmake --preset web
      cmake --build --preset web
      tools/web-package-test.sh
      node tests/web/accessibility_web_test.js'
    # Awake while the browser runs: a sleeping display stops its frames.
    awake=()
    [[ "$(uname)" == Darwin ]] && awake=(caffeinate -dimsu)
    ${awake[@]+"${awake[@]}"} nix develop .#web --profile "$profiles/web" --command bash -euo pipefail -c '
      tools/web-smoke-test.sh "$PLUM_SCREENSHOTS"
      tools/web-interaction-test.sh "$PLUM_SCREENSHOTS/web-tutorial-test.png" tutorial
      tools/web-interaction-test.sh "$PLUM_SCREENSHOTS/web-interaction-test.png"
      # Again with frames as late as on a busy machine without a GPU: most failures of this
      # test came from slow frames. Hosted runners are that slow by themselves. Not at the same
      # time, which would slow both down.
      if [[ "$(uname)" == Darwin ]]; then
        echo "--- the same with slow frames"
        PLUM_SLOW_FRAMES=100 PLUM_WEB_TEST_TIMEOUT=600 \
          tools/web-interaction-test.sh "$PLUM_SCREENSHOTS/web-interaction-slow.png"
      fi'
    count_files web web
    ;;
  windows)
    # A Wine directory of its own, kept between runs, that shows no windows and offers no
    # downloads (Mono, Gecko).
    export WINEPREFIX="${WINEPREFIX:-$PWD/build/wine}" WINEDEBUG="${WINEDEBUG:--all}"
    export WINEDLLOVERRIDES="${WINEDLLOVERRIDES:-mscoree,mshtml=;winemenubuilder.exe=d}"
    mkdir -p build
    in_shell windows windows '
      cmake --preset windows
      cmake --build --preset windows
      # The directory is made first, so the tests running side by side do not all make it.
      "$PLUM_WINE" wineboot -i
      # Windows that exist but show nowhere: the window tests must not pop up on this screen,
      # and hosted runners have none.
      "$PLUM_WINE" reg add "HKCU\\Software\\Wine\\Drivers" /v Graphics /d null /f
      # Wine reads that when its desktop starts, which wineboot has just done.
      "$(dirname "$PLUM_WINE")/wineserver" -k || true
      "$(dirname "$PLUM_WINE")/wineserver" -w
      # Wine starts programs of its own when they are first needed: its desktop with the first
      # window, rpcss with the first file dialog. Started by a test they would keep the output of
      # that one open while others use Wine, and ctest waits for that, up to the test limit. So
      # they start here, and a window (shown nowhere) keeps the desktop until the tests are done.
      "$PLUM_WINE" net start rpcss >/dev/null 2>&1 </dev/null || true
      "$PLUM_WINE" notepad >/dev/null 2>&1 </dev/null &
      trap "\"$(dirname "$PLUM_WINE")/wineserver\" -k || true" EXIT
      for _ in $(seq 20); do
        if "$PLUM_WINE" cmd /c tasklist 2>/dev/null </dev/null | grep "^explorer.exe" >/dev/null; then break; fi
        sleep 0.5
      done
      ctest --preset windows -j 4'
    count_files windows windows
    ;;
  portable)
    # x86_64, what most people run; the programs run in Debian containers, emulated on this Mac.
    in_shell linux-portable linux-portable '
      # CMake keeps the compiler of the first run: begin anew when the toolchain changed.
      cache=build/linux-portable/CMakeCache.txt
      fresh=""
      if [[ -f "$cache" ]] && ! grep -q "$PLUM_LINUX_TOOLCHAIN/" "$cache"; then fresh=--fresh; fi
      cmake --preset linux-portable $fresh
      cmake --build --preset linux-portable
      tools/linux-portable-test.sh linux-portable'
    count_files linux-portable linux-portable
    ;;
  template)
    tools/starter-test.sh
    ;;
  macos-sdk)
    # Without the GPU tests: the compiler is what differs from the lane `mac`.
    in_shell macos-sdk macos-sdk '
      cmake --preset macos-sdk
      cmake --build --preset macos-sdk
      ctest --preset macos-sdk -j "$(sysctl -n hw.ncpu)" -LE gpu
      tools/macos-sdk-test.sh'
    ;;
  *)
    echo "check-lane: no lane '$lane'" >&2
    exit 2
    ;;
esac
