#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Packs PLUM's SDK for macOS and uses it as somebody without nix would. Run inside
# `nix develop .#macos-sdk` after building the preset "macos-sdk":
#
#   tools/macos-sdk-test.sh
#
# Unpacks the archive outside of the build, then builds tests/package (the calculator, the
# project template, two small programs) against it with Xcode's compiler and nothing of nix in
# the environment but CMake and Ninja, runs the small ones, and looks at what the programs need
# of a system. Opens no window. DEVELOPER_DIR names another Xcode than the selected one.
set -euo pipefail
cd "$(dirname "$0")/.."
root="$PWD"
build="$root/build/macos-sdk"
cmake="$(command -v cmake)"
ninja="$(command -v ninja)"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

echo "--- package"
rm -rf "$build/packages"
(cd "$build" && cpack >"$build/cpack.log" 2>&1) || { cat "$build/cpack.log"; exit 1; }
archive="$(echo "$build"/packages/plum-sdk-*-macos-arm64.tar.gz)"
ls -l "$archive"
mkdir "$work/plum"
tar xzf "$archive" -C "$work/plum" --strip-components=1
if grep -rlE '/nix/store|/build/macos-sdk' "$work/plum" --include='*.cmake' --include='*.pc'; then
  echo "macos-sdk-test: these files refer to the machine the SDK was built on" >&2
  exit 1
fi

echo "--- a project without nix"
clean() { env -i PATH=/usr/bin:/bin HOME="$work" TMPDIR="$work" ${DEVELOPER_DIR:+DEVELOPER_DIR="$DEVELOPER_DIR"} "$@"; }
# The SDK has no shaderc. No compiler is named: CMake takes the system's.
clean "$cmake" -S tests/package -B "$work/build" -G Ninja -DCMAKE_MAKE_PROGRAM="$ninja" -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$work/plum" -DPLUM_SOURCE_DIR="$root" -DPACKAGE_CHECK_SHADERS=OFF
clean "$cmake" --build "$work/build" >"$work/log" 2>&1 || { cat "$work/log"; exit 1; }
if grep 'warning:' "$work/log"; then
  echo "macos-sdk-test: warnings (above)" >&2
  exit 1
fi
clean "$work/build/package_check" "$root/assets/fonts/Inter-Regular.ttf"
clean "$work/build/core_check"

echo "--- what the programs need"
for program in "$work/build/calculator" "$work/build/template/my_app"; do
  if otool -L "$program" | tail -n +2 | grep -vE '^\s+(/usr/lib/|/System/Library/)'; then
    echo "macos-sdk-test: $program needs a library that is not part of macOS (above)" >&2
    exit 1
  fi
  oldest="$(otool -l "$program" | awk '$1 == "minos" { print $2 }')"
  echo "$(basename "$program"): macOS $oldest"
done
# What the libraries were built for, so that a program can support it too.
for library in "$work"/plum/lib/*.a; do
  newest="$(otool -l "$library" 2>/dev/null | awk '$1 == "minos" { print $2 }' | sort -V | tail -n 1)"
  [[ -z "$newest" || "$(printf '%s\n14.0\n' "$newest" | sort -V | tail -n 1)" == 14.0 ]] || {
    echo "macos-sdk-test: $(basename "$library") needs macOS $newest" >&2
    exit 1
  }
done

echo "--- the template as people get it"
clean "$cmake" -S template -B "$work/app" -G Ninja -DCMAKE_MAKE_PROGRAM="$ninja" -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$work/plum" -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0
clean "$cmake" --build "$work/app" >"$work/log" 2>&1 || { cat "$work/log"; exit 1; }
(cd "$work/app" && clean "$(dirname "$cmake")/cpack") >"$work/log" 2>&1 || { cat "$work/log"; exit 1; }
image="$(echo "$work"/app/packages/my-app-*-macos-arm64.dmg)"
ls -l "$image"
mkdir "$work/mounted"
hdiutil attach -readonly -nobrowse -noautoopen -mountpoint "$work/mounted" "$image" >/dev/null
cp -R "$work/mounted/My app.app" "$work/"
hdiutil detach -force "$work/mounted" >/dev/null
codesign --verify --strict --deep "$work/My app.app"
[[ -f "$work/My app.app/Contents/MacOS/assets/fonts/Inter-Regular.ttf" ]] || {
  echo "macos-sdk-test: the program does not find its font" >&2
  exit 1
}
echo "macos-sdk-test: passed"
