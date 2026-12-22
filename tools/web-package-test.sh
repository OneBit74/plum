#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# The installed web package as another project uses it: installs build/web into a prefix,
# builds tests/package with Emscripten against it (find_package(Plum)) and runs its check
# in node. Run inside `nix develop .#web` after `cmake --build --preset web`.
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ -z "${PLUM_EMSCRIPTEN_TOOLCHAIN:-}" ]]; then
  echo "web-package-test: run inside nix develop .#web" >&2
  exit 2
fi
exec cmake -DPLUM_BINARY_DIR="$PWD/build/web" -DPLUM_SOURCE_DIR="$PWD" \
  -DWORK_DIR="$PWD/build/web-package" -DCONFIG=Release -DGENERATOR=Ninja \
  -DTOOLCHAIN_FILE="$PLUM_EMSCRIPTEN_TOOLCHAIN" -DRUNNER=node \
  -P tests/package/check_package.cmake
