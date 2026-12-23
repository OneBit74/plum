#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Tests a portable Linux build where it has to run: in Debian containers without nix.
# Run inside `nix develop .#linux-portable` (or -arm64) after building the preset:
#
#   tools/linux-portable-test.sh [linux-portable|linux-portable-arm64]
#
# Makes the packages (cpack), looks at what the programs ask of a system, builds projects
# against the installed SDK (with this toolchain; with Debian's own clang), and in Debian 12 and 13 installs the .deb with apt, runs the
# sandbox, the unit tests and the GPU tests (Vulkan in software, an X server without a
# screen). Needs podman; processors other than this machine's are emulated.
set -euo pipefail
cd "$(dirname "$0")/.."
preset="${1:-linux-portable}"
build="$PWD/build/$preset"
[[ -n "${PLUM_LINUX_TOOLCHAIN:-}" ]] || { echo "linux-portable-test: run inside nix develop .#$preset" >&2; exit 2; }
case "$(cat "$PLUM_LINUX_TOOLCHAIN/triple")" in
  x86_64-*) arch=amd64 loader=/lib64/ld-linux-x86-64.so.2 ;;
  aarch64-*) arch=arm64 loader=/lib/ld-linux-aarch64.so.1 ;;
esac
grep -q "$PLUM_LINUX_TOOLCHAIN/" "$build/CMakeCache.txt" || { echo "linux-portable-test: $preset was built with another toolchain: configure it again with cmake --fresh" >&2; exit 2; }
source tools/linux-vm.sh

emulated=()
if [[ "$arch" != "$(uname -m | sed 's/x86_64/amd64/;s/aarch64/arm64/')" ]]; then
  # A named processor: Debian 12's Mesa (LLVM 15) gives up on the one QEMU makes up.
  emulated=(-e QEMU_CPU="$([[ "$arch" == amd64 ]] && echo Nehalem || echo cortex-a72)")
fi

logs="$build/portable-test"
mkdir -p "$logs"

echo "--- packages"
rm -rf "$build/packages"
cpack --preset "$preset" >"$logs/cpack.log" 2>&1 || { cat "$logs/cpack.log"; exit 1; }
(cd "$build/packages" && ls -l)

echo "--- what the programs need"
# Only libraries every desktop has, and nothing newer than Debian 12's C library.
readelf="$PLUM_LINUX_TOOLCHAIN/bin/llvm-readelf"
allowed="libc.so.6 libm.so.6 libdl.so.2 libpthread.so.0 librt.so.1 libX11.so.6 libGL.so.1 ld-linux-x86-64.so.2 ld-linux-aarch64.so.1"
for program in sandbox/sandbox examples/calculator/calculator; do
  needed="$("$readelf" -d "$build/$program" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p')"
  for library in $needed; do
    [[ " $allowed " == *" $library "* ]] || { echo "linux-portable-test: $program needs $library" >&2; exit 1; }
  done
  newest="$("$readelf" --version-info "$build/$program" | grep -o 'GLIBC_[0-9.]*' | sort -t_ -k2 -V -u | tail -n 1)"
  [[ "$(printf '%s\nGLIBC_2.36\n' "$newest" | sort -t_ -k2 -V | tail -n 1)" == GLIBC_2.36 ]] \
    || { echo "linux-portable-test: $program needs $newest" >&2; exit 1; }
  "$readelf" -l "$build/$program" | grep -qF "interpreter: $loader]" \
    || { echo "linux-portable-test: $program does not name the dynamic linker $loader" >&2; exit 1; }
  if "$readelf" -l -d "$build/$program" | grep -F /nix/store; then
    echo "linux-portable-test: $program refers to the nix store" >&2
    exit 1
  fi
  if "$readelf" -d "$build/$program" | grep -E 'RPATH|RUNPATH'; then
    echo "linux-portable-test: $program has a search path of the build machine" >&2
    exit 1
  fi
  echo "$program: $newest," $needed
done

# An image per Debian version with what the tests need; the packages themselves are installed
# in a fresh container each time.
image() { echo "localhost/plum-debian-test:$1-$arch"; }
for debian in 12 13; do
  linux_podman build -q --platform "linux/$arch" -t "$(image $debian)" - >/dev/null <<EOF
FROM docker.io/library/debian:$debian
RUN apt-get update && apt-get install -y --no-install-recommends xvfb xauth libvulkan1 mesa-vulkan-drivers \
  && rm -rf /var/lib/apt/lists/*
EOF
done

linux_podman build -q --platform "linux/$arch" -t "$(image sdk)" - >/dev/null <<'EOF'
FROM docker.io/library/debian:13
RUN apt-get update && apt-get install -y --no-install-recommends clang-22 libc++-22-dev libc++abi-22-dev \
    cmake ninja-build libx11-dev libgl-dev && rm -rf /var/lib/apt/lists/*
EOF

# Xvfb runs with -noreset: by itself it starts over when its last client leaves, and the next
# test may find no display.
# in_debian <12|13|sdk> <bash code>: this directory is there under the same path, read only.
in_debian() {
  linux_podman run --rm --init --platform "linux/$arch" ${emulated[@]+"${emulated[@]}"} -v "$PWD:$PWD:ro" -e BUILD="$build" -e ROOT="$PWD" \
    "$(image "$1")" bash -euo pipefail -c "$2"
}

# The parts do not depend on each other: side by side, each with its log.
names=()
pids=()
part() {  # <name> <command...>
  local name="$1"
  shift
  ("$@") >"$logs/$name.log" 2>&1 &
  names+=("$name")
  pids+=($!)
}
finish() {
  local failed=0 i
  for i in "${!pids[@]}"; do
    if wait "${pids[$i]}"; then
      echo "passed  ${names[$i]}"
    else
      echo "FAILED  ${names[$i]}; the end of $logs/${names[$i]}.log:" >&2
      tail -n 30 "$logs/${names[$i]}.log" >&2
      failed=1
    fi
  done
  names=()
  pids=()
  return $failed
}

sdk() {
  # The program is built here and run in Debian.
  # shellcheck disable=SC2154  # machine: tools/linux-vm.sh
  cat >"$logs/run-in-debian" <<EOF
#!/usr/bin/env bash
$(declare -f linux_podman)
machine=$machine
linux_podman run --rm --platform linux/$arch -v "$PWD:$PWD:ro" "$(image 12)" "\$@"
EOF
  chmod +x "$logs/run-in-debian"
  cmake -DPLUM_BINARY_DIR="$build" -DPLUM_SOURCE_DIR="$PWD" -DWORK_DIR="$build/portable-test/package" \
    -DCONFIG=Release -DGENERATOR=Ninja -DTOOLCHAIN_FILE="$PWD/cmake/toolchains/linux-portable.cmake" \
    -DRELOCATABLE=ON -DRUNNER="$logs/run-in-debian" -P tests/package/check_package.cmake
}

# The project template as a project of its own: built against the SDK archive, packed by
# cpack, installed in Debian 12, where nothing of the build is.
template() {
  local work="$logs/template"
  rm -rf "$work"
  mkdir -p "$work/sdk"
  cp -R template "$work/project"
  tar xzf "$build"/packages/plum-sdk-*.tar.gz -C "$work/sdk" --strip-components=1
  cmake -S "$work/project" -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$PWD/cmake/toolchains/linux-portable.cmake" \
    -DCMAKE_PREFIX_PATH="$work/sdk" -DCMAKE_FIND_ROOT_PATH="$work/sdk"
  cmake --build "$work/build"
  (cd "$work/build" && cpack)
  tar tzf "$work"/build/packages/my-app-0.1.0-linux-*.tar.gz
  # shellcheck disable=SC2016  # expanded in the container
  in_debian 12 '
    apt-get update -q && apt-get install -y -q --no-install-recommends "$BUILD"/portable-test/template/build/packages/my-app_*.deb
    dpkg -s my-app
    test -f /usr/share/doc/my-app/plum/THIRD_PARTY.md
    test -f /usr/share/icons/hicolor/scalable/apps/my-app.svg
    grep -qx "Name=My app" /usr/share/applications/my-app.desktop
    test -f /usr/lib/my-app/assets/fonts/Inter-Regular.ttf
    cd /
    Xvfb :7 -screen 0 1280x1024x24 -noreset >/dev/null 2>&1 &
    until [[ -S /tmp/.X11-unix/X7 ]]; do sleep 0.2; done
    DISPLAY=:7 stdbuf -oL my-app >/tmp/out 2>&1 &
    app=$!
    for ((i = 0; i < 300; i++)); do
      ! grep -q "^renderer:" /tmp/out || break
      kill -0 $app || { cat /tmp/out; exit 1; }
      sleep 1
    done
    sleep 10
    cat /tmp/out
    grep -q "^renderer:" /tmp/out && kill -0 $app'
}

# Installed by apt, which checks that the packages it depends on exist. It must draw its first
# frame, after which it reports its anchors (emulated that can take minutes: waited for, not
# timed), and still run a little later.
sandbox_code='
  apt-get update -q && apt-get install -y -q --no-install-recommends "$BUILD"/packages/plum-sandbox_*.deb \
    desktop-file-utils x11-utils
  desktop-file-validate /usr/share/applications/plum-sandbox.desktop
  for icon in 16x16/apps/plum-sandbox.png 256x256/apps/plum-sandbox.png scalable/apps/plum-sandbox.svg; do
    test -f "/usr/share/icons/hicolor/$icon"
  done
  ldd /usr/lib/plum-sandbox/sandbox | tee /tmp/ldd; ! grep "not found" /tmp/ldd
  cd /
  Xvfb :7 -screen 0 1280x1024x24 -noreset >/dev/null 2>&1 &
  until [[ -S /tmp/.X11-unix/X7 ]]; do sleep 0.2; done
  begin=$SECONDS
  DISPLAY=:7 stdbuf -oL plum-sandbox >/tmp/out 2>&1 &
  sandbox=$!
  until grep -q "sandbox: anchor" /tmp/out; do
    if ! kill -0 $sandbox 2>/dev/null || ((SECONDS - begin > 300)); then
      cat /tmp/out
      echo "the sandbox drew no frame in $((SECONDS - begin)) s"
      exit 1
    fi
    sleep 0.5
  done
  echo "first frame after $((SECONDS - begin)) s"
  # The desktop finds the .desktop file (StartupWMClass) by the class of the window.
  xprop -display :7 -name "PLUM sandbox" WM_CLASS | tee /tmp/class
  grep -qF "\"plum-sandbox\", \"plum-sandbox\"" /tmp/class
  sleep 5
  kill -0 $sandbox || { cat /tmp/out; echo "the sandbox ended by itself"; exit 1; }'

echo "--- in Debian"
part sdk sdk
part template template
# The SDK as the guide says to use it on Debian 13: with Debian's own clang, without nix.
part sdk-without-nix in_debian sdk '
  mkdir /tmp/plum && tar xzf "$BUILD"/packages/plum-sdk-*.tar.gz -C /tmp/plum --strip-components=1
  cmake -S "$ROOT/tests/package" -B /tmp/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++-22 \
    -DCMAKE_PREFIX_PATH=/tmp/plum -DPLUM_SOURCE_DIR="$ROOT" -DPACKAGE_CHECK_SHADERS=OFF  # the SDK has no shaderc
  cmake --build /tmp/build --target package_check -j 2
  /tmp/build/package_check "$ROOT/assets/fonts/Inter-Regular.ttf"'
for debian in 12 13; do
  part "sandbox-debian-$debian" in_debian $debian "$sandbox_code"
done
part gpu in_debian 12 '
  for tests in "$BUILD"/tests/plum_gpu*_tests; do
    PLUM_BGFX_RENDERER=vulkan xvfb-run -a -s "-screen 0 1280x1024x24 -noreset" "$tests"
  done 2>&1 | tee /tmp/gpu
  grep -q "backend Vulkan" /tmp/gpu && ! grep -F "[  SKIPPED ]" /tmp/gpu'
finish

shards=4
for ((shard = 0; shard < shards; shard++)); do
  part "unit-tests-$shard" in_debian 12 "PLUM_VERIFY_LAYOUT=1 GTEST_TOTAL_SHARDS=$shards GTEST_SHARD_INDEX=$shard \
    GTEST_BRIEF=1 \"\$BUILD\"/tests/plum_tests"
done
finish
echo "linux-portable-test: $preset passed"
