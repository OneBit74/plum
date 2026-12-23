# SPDX-License-Identifier: MPL-2.0
# bgfx's shaderc for Direct3D 11 (profile s_5_0) on a machine without Windows: shaderc.exe,
# cross-compiled from the pinned sources, run in Wine with Microsoft's d3dcompiler_47.dll, which
# bgfx's sources bundle. bin/shaderc-d3d takes shaderc's arguments; share/bgfx has its includes.
#
# Only for making shaders (tools/d3d-shaders.sh, PLUM_SHADERC_D3D): no build of PLUM needs it.
# The DLL is Microsoft's: a link to bgfx's sources, never copied into anything of PLUM's.
{
  lib,
  runCommand,
  writeShellScript,
  llvm-mingw,
  wine,
  bxSrc,
  bimgSrc,
  bgfxSrc,
}:

let
  run = writeShellScript "shaderc-d3d" ''
    # A Wine directory of its own, unless WINEPREFIX names one, that offers no downloads.
    export WINEPREFIX="''${WINEPREFIX:-''${XDG_CACHE_HOME:-$HOME/.cache}/plum/shaderc-d3d}"
    export WINEDEBUG="''${WINEDEBUG:--all}"
    # Microsoft's compiler, not Wine's own of the same name.
    export WINEDLLOVERRIDES="mscoree,mshtml=;winemenubuilder.exe=d;d3dcompiler_47=n"
    mkdir -p "$WINEPREFIX"
    here="$(cd "$(dirname "$0")/.." && pwd)"
    exec ${wine}/bin/wine "$here/libexec/shaderc.exe" "$@"
  '';
in
runCommand "shaderc-d3d"
  {
    meta = {
      description = "bgfx's shader compiler for Direct3D 11, in Wine";
      platforms = lib.platforms.linux ++ lib.platforms.darwin;
    };
  }
  ''
    mkdir -p $out/bin $out/libexec $out/share
    # Without the parts for the other languages (their libraries take most of an hour).
    ${llvm-mingw}/bin/x86_64-w64-mingw32-clang++ -std=c++20 -O2 -msse4.2 -static -w \
      -DBX_CONFIG_DEBUG=0 -DSHADERC_CONFIG_HAS_DXC=0 -DSHADERC_CONFIG_HAS_GLSLANG=0 -DSHADERC_CONFIG_HAS_TINT=0 \
      -I${bxSrc}/include -I${bxSrc}/include/compat/mingw -I${bxSrc}/3rdparty -I${bimgSrc}/include -I${bgfxSrc}/include \
      ${bgfxSrc}/tools/shaderc/*.cpp ${bgfxSrc}/src/shader.cpp ${bgfxSrc}/src/vertexlayout.cpp \
      ${bxSrc}/src/amalgamated.cpp -lpsapi -o $out/libexec/shaderc.exe
    # Wine looks for DLLs beside the program first.
    ln -s ${bgfxSrc}/tools/bin/windows/d3dcompiler_47.dll $out/libexec/
    ln -s ${bgfxSrc}/src $out/share/bgfx
    cp ${run} $out/bin/shaderc-d3d
  ''
