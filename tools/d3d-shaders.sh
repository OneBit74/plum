#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Compiles the engine's shaders for Direct3D 11 into plum/render/shaders/dxbc: those whose
# sources changed since. To run after a change to plum/render/shaders or to bgfx's version; the
# unit test `d3d_shaders` says when. Needs nix on a Mac or x86_64 Linux: bgfx's shaderc runs in
# Wine with Microsoft's d3dcompiler_47.dll (nix/shaderc-d3d.nix). The first run builds that.
#
#   tools/d3d-shaders.sh
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
work="$root/build/d3d-shaders"
mkdir -p "$work"
nix build "$root#shaderc-d3d" --out-link "$work/shaderc-d3d"
export WINEPREFIX="${WINEPREFIX:-$work/wine}"
nix shell --inputs-from "$root" nixpkgs#cmake --command cmake "-DROOT=$root" \
  "-DSHADERC=$work/shaderc-d3d/bin/shaderc-d3d" "-DBGFX=$work/shaderc-d3d/share/bgfx" "-DWORK_DIR=$work/files" \
  -P "$root/tools/d3d-shaders.cmake"
