# SPDX-License-Identifier: MPL-2.0
# AccessKit's C binding (accesskit-c) is not packaged in nixpkgs, so we build it here from
# the pinned flake input (see flake.nix). AccessKit is written in Rust: the Rust toolchain
# is only needed inside this derivation; the engine links the resulting static library
# and includes the checked-in C header like any C library.
#
# Upstream builds through CMake + Corrosion, which FetchContents Corrosion (forbidden in
# the nix sandbox). Building the crate with cargo directly gives the same static library.
# Dependencies come from the source's Cargo.lock (cargoLock), so no vendor hash has to be
# maintained either.
#
# Installs:
#   include/accesskit.h
#   lib/libaccesskit.a
# The engine finds both by hand (cmake/PlumDependencies.cmake, PLUM_ACCESSKIT).
{
  lib,
  rustPlatform,
  src,
  version ? "0.24.0",
}:

rustPlatform.buildRustPackage {
  pname = "accesskit-c";
  inherit version src;

  cargoLock.lockFile = "${src}/Cargo.lock";
  postPatch = ''
    patch -d "$cargoDepsCopy/accesskit_consumer-0.39.3" -p1 < ${./accesskit-size-of-set.patch}
  '';

  # Only the library (crate-type staticlib + cdylib); upstream's release profile (LTO,
  # opt-level "z", panic = "abort") applies.
  cargoBuildFlags = [ "--lib" ];
  doCheck = false;

  installPhase = ''
    runHook preInstall
    mkdir -p $out/include $out/lib
    cp include/accesskit.h $out/include/
    cp "$(find target -name libaccesskit.a -path '*release*' | head -n 1)" $out/lib/
    runHook postInstall
  '';

  meta = {
    description = "C bindings for AccessKit (UI accessibility infrastructure)";
    homepage = "https://github.com/AccessKit/accesskit-c";
    license = with lib.licenses; [
      mit
      asl20
    ];
  };
}
