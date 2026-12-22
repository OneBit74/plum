# SPDX-License-Identifier: MPL-2.0
# The toolchain for Linux programs that run on Debian 12 and newer distributions (glibc 2.36),
# not only where nix is: clang and lld from nixpkgs, and a sysroot with Debian 12's C library,
# X11 and GL files plus libc++ as a static library, built here against them. Used by
# cmake/toolchains/linux-portable.cmake; it runs on macOS and Linux and makes programs for
# `debianArch` whatever machine it runs on.
#
# debian-12-packages.json names the Debian packages, from one snapshot of the archive, with
# their checksums.
{
  lib,
  stdenvNoCC,
  fetchurl,
  dpkg,
  cmake,
  ninja,
  python3,
  llvmPackages_22,
  debianArch, # "amd64" or "arm64"
}:

let
  llvm = llvmPackages_22;
  lock = builtins.fromJSON (builtins.readFile ./debian-12-packages.json);
  triple = { amd64 = "x86_64-linux-gnu"; arm64 = "aarch64-linux-gnu"; }.${debianArch};

  debs = map (
    package:
    fetchurl {
      urls = [
        "https://snapshot.debian.org/archive/debian/${lock.snapshot}/${package.path}"
        "https://deb.debian.org/debian/${package.path}"
      ];
      inherit (package) sha256;
      # Some versions have characters a store path cannot have ("~").
      name = lib.strings.sanitizeDerivationName (baseNameOf package.path);
    }
  ) lock.packages.${debianArch};

  debian = stdenvNoCC.mkDerivation {
    name = "debian-12-sysroot-${debianArch}";
    nativeBuildInputs = [ dpkg ];
    dontUnpack = true;
    dontConfigure = true;
    dontBuild = true;
    dontFixup = true; # nothing here is for the machine that builds
    installPhase = ''
      mkdir -p $out
      for deb in ${toString debs}; do
        dpkg-deb --fsys-tarfile "$deb" | tar -x -C $out --no-same-owner --no-same-permissions
      done
      rm -rf $out/usr/share $out/etc $out/var
      # Absolute links mean the running system's files: point them into the sysroot.
      find $out -type l | while read -r link; do
        target=$(readlink "$link")
        case "$target" in
          /*) ln -sfn "$out$target" "$link" ;;
        esac
      done
    '';
  };

  clang = "${llvm.clang-unwrapped}/bin";
  resourceDir = "${lib.getLib llvm.clang-unwrapped}/lib/clang/${lib.versions.major llvm.clang-unwrapped.version}";
  flags = "-resource-dir=${resourceDir}";

  libcxx = stdenvNoCC.mkDerivation {
    name = "libcxx-${llvm.libcxx.version}-debian-12-${debianArch}";
    inherit (llvm.libcxx) src;
    sourceRoot = "${llvm.libcxx.src.name}/runtimes";
    nativeBuildInputs = [
      cmake
      ninja
      python3
    ];
    dontFixup = true;
    # Static only, libc++abi inside it, with GCC's unwinder (libgcc_eh.a, linked statically).
    cmakeFlags = [
      "-DCMAKE_SYSTEM_NAME=Linux"
      "-DCMAKE_SYSTEM_PROCESSOR=${lib.head (lib.splitString "-" triple)}"
      "-DCMAKE_SYSROOT=${debian}"
      "-DCMAKE_C_COMPILER=${clang}/clang"
      "-DCMAKE_CXX_COMPILER=${clang}/clang++"
      "-DCMAKE_ASM_COMPILER=${clang}/clang"
      "-DCMAKE_C_COMPILER_TARGET=${triple}"
      "-DCMAKE_CXX_COMPILER_TARGET=${triple}"
      "-DCMAKE_ASM_COMPILER_TARGET=${triple}"
      "-DCMAKE_C_FLAGS=${flags}"
      "-DCMAKE_CXX_FLAGS=${flags}"
      "-DCMAKE_AR=${llvm.llvm}/bin/llvm-ar"
      "-DCMAKE_RANLIB=${llvm.llvm}/bin/llvm-ranlib"
      "-DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY"
      "-DLLVM_ENABLE_RUNTIMES=libcxx;libcxxabi"
      "-DLLVM_INCLUDE_TESTS=OFF"
      "-DLIBCXX_INCLUDE_BENCHMARKS=OFF"
      "-DLIBCXX_ENABLE_SHARED=OFF"
      "-DLIBCXX_ENABLE_STATIC_ABI_LIBRARY=ON"
      "-DLIBCXX_CXX_ABI=libcxxabi"
      "-DLIBCXXABI_ENABLE_SHARED=OFF"
      "-DLIBCXXABI_USE_LLVM_UNWINDER=OFF"
    ];
  };
in
stdenvNoCC.mkDerivation {
  name = "linux-portable-toolchain-${debianArch}";
  dontUnpack = true;
  dontConfigure = true;
  dontBuild = true;
  dontFixup = true;
  installPhase = ''
    mkdir -p $out/bin
    cp -R ${debian} $out/sysroot
    chmod -R u+w $out/sysroot
    find $out/sysroot -type l -lname '${debian}/*' | while read -r link; do
      target=$(readlink "$link")
      ln -sfn "$out/sysroot''${target#${debian}}" "$link"
    done
    # Where clang looks for libc++ in a sysroot.
    mkdir -p $out/sysroot/usr/include/c++ $out/sysroot/usr/lib/${triple}
    cp -R ${libcxx}/include/c++/v1 $out/sysroot/usr/include/c++/v1
    cp ${libcxx}/lib/libc++*.a $out/sysroot/usr/lib/${triple}/
    # Programs contain libc++, so they need its license.
    mkdir -p $out/licenses
    cp ${llvm.libcxx.src}/libcxx/LICENSE.TXT $out/licenses/libcxx.txt
    # clang's own headers (-resource-dir).
    ln -s ${resourceDir} $out/resource
    for tool in clang clang++; do ln -s ${clang}/$tool $out/bin/$tool; done
    for tool in llvm-ar llvm-ranlib llvm-strip llvm-objcopy llvm-readelf; do
      ln -s ${llvm.llvm}/bin/$tool $out/bin/$tool
    done
    ln -s ${llvm.lld}/bin/ld.lld $out/bin/ld.lld
    echo ${triple} > $out/triple
  '';

  meta = {
    description = "clang with a Debian 12 sysroot and static libc++";
    platforms = lib.platforms.linux ++ lib.platforms.darwin;
  };
}
