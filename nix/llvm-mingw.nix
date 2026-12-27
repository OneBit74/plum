# SPDX-License-Identifier: MPL-2.0
# llvm-mingw: clang, lld, libc++ and mingw-w64 (UCRT) as a cross toolchain for Windows, from
# the project's own release archives. nixpkgs' mingw cross compilers are not in its binary
# cache (it would build GCC from source), and this one has the clang version the engine
# uses on macOS.
{
  lib,
  stdenvNoCC,
  fetchurl,
  autoPatchelfHook,
  gcc-unwrapped,
  zlib,
  zstd,
}:

let
  version = "20260616"; # LLVM 22.1.8; with the checksums of its Windows archives in .github/workflows/release.yml
  archives = {
    aarch64-darwin = {
      host = "macos-universal";
      hash = "sha256:2cab02a2e964bd4aae981150a45985d07c657cfa8d244959eb9e2dcc5eedd7b1";
    };
    x86_64-linux = {
      host = "ubuntu-22.04-x86_64";
      hash = "sha256:534b92e067b22a6b4441f48ae9240a3341b17825d04d577eab0cf85c44b4deda";
    };
  };
  archive = archives.${stdenvNoCC.hostPlatform.system};
in
stdenvNoCC.mkDerivation {
  pname = "llvm-mingw";
  inherit version;

  src = fetchurl {
    url = "https://github.com/mstorsjo/llvm-mingw/releases/download/${version}/llvm-mingw-${version}-ucrt-${archive.host}.tar.xz";
    inherit (archive) hash;
  };

  nativeBuildInputs = lib.optionals stdenvNoCC.hostPlatform.isLinux [ autoPatchelfHook ];
  buildInputs = lib.optionals stdenvNoCC.hostPlatform.isLinux [
    gcc-unwrapped.lib
    zlib
    zstd
  ];

  dontConfigure = true;
  dontBuild = true;
  # Stripping would damage the Windows libraries (and the macOS programs' signatures).
  dontStrip = true;

  # Only the 64-bit Windows targets, and no debugger (on Linux it needs more libraries).
  installPhase = ''
    runHook preInstall
    rm -rf i686-w64-mingw32 armv7-w64-mingw32 bin/*lldb* lib/liblldb*
    mkdir -p $out
    cp -R . $out/
    runHook postInstall
  '';

  meta = {
    description = "LLVM/clang/libc++ based mingw-w64 toolchain";
    homepage = "https://github.com/mstorsjo/llvm-mingw";
    platforms = builtins.attrNames archives;
  };
}
