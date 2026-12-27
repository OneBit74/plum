# SPDX-License-Identifier: MPL-2.0
# accesskit-c (see accesskit-c.nix) as a static library for another system: Windows and the
# portable Linux programs (PLUM_ACCESSKIT_DIR, cmake/cross-dependencies).
#
# nixpkgs has Rust's standard library only for the machine it runs on. What it does have is
# the Rust project's own compiler (it builds its own with that one); the standard library
# for `target` comes from the same release, which must be the same version: with a new
# nixpkgs, take the new hashes (stdHashes; the build says which version it wants).
# A static library needs no linker, so no C toolchain for the target either.
{
  lib,
  fetchurl,
  makeRustPlatform,
  perl,
  rust,
  src,
  target, # Rust's name, a key of stdHashes
  version ? "0.24.0",
}:

let
  toolchain = rust.packages.prebuilt;
  stdVersion = "1.99.1";
  # https://static.rust-lang.org/dist/rust-std-<version>-<target>.tar.xz.sha256
  stdHashes = {
    x86_64-pc-windows-gnullvm = "8ddc26705e13c46530c898524b0d2657b7d416a25e8d9ffe369a97b23a619bf6";
    aarch64-pc-windows-gnullvm = "cf14a1b1fb7f32b90369d91f97fa157fe1ca43edb64235df951006baab677a95";
    x86_64-unknown-linux-gnu = "109b074225bf5b9ea3820890876bfdf4ed161adbfaf94b2b4b5984c85ee5d958";
    aarch64-unknown-linux-gnu = "e25668477083d6a9ddb87b9beb9c00742225f38233ccb4bfba3afa7a07427f52";
  };
  std = fetchurl {
    url = "https://static.rust-lang.org/dist/rust-std-${stdVersion}-${target}.tar.xz";
    sha256 = stdHashes.${target};
  };
in
assert lib.assertMsg (toolchain.rustc.version == stdVersion)
  "nix/accesskit-c-cross.nix: nixpkgs has Rust ${toolchain.rustc.version}; set stdVersion and stdHashes to it";

(makeRustPlatform { inherit (toolchain) rustc cargo; }).buildRustPackage {
  pname = "accesskit-c-${target}";
  inherit version src;

  cargoLock.lockFile = "${src}/Cargo.lock";
  postPatch = ''
    patch -d "$cargoDepsCopy/accesskit_consumer-0.39.3" -p1 < ${./accesskit-size-of-set.patch}
  ''
  # A UI Automation method without a result ("no parent") has to clear where the result goes.
  # The windows crate leaves it as it is; Wine takes what is there for an object and crashes.
  + lib.optionalString (lib.hasInfix "windows" target) ''
    accessibility="$cargoDepsCopy/windows-0.62.2/src/Windows/Win32/UI/Accessibility/mod.rs"
    perl -0pi -e 's/(\b(\w+)\.write\(core::mem::transmute\(ok__\)\);\s*windows_core::HRESULT\(0\)\s*\}\s*)Err\(err\) => err\.into\(\),/$1Err(err) => { $2.write(core::mem::zeroed()); err.into() }/g' \
      "$accessibility"
    if grep -n 'Err(err) => err.into(),' "$accessibility"; then
      echo "the windows crate changed: see above" >&2
      exit 1
    fi
  '';

  nativeBuildInputs = [ perl ];

  # Upstream's release profile, without the debug information nobody would strip here.
  # Flags for the target only: with --target, build scripts and macros get none.
  buildPhase = ''
    runHook preBuild
    mkdir -p "$NIX_BUILD_TOP/std"
    tar -xJf ${std} -C "$NIX_BUILD_TOP/std" --strip-components=2
    CARGO_PROFILE_RELEASE_DEBUG=false RUSTFLAGS="--sysroot=$NIX_BUILD_TOP/std" \
      cargo rustc --offline --release --lib --crate-type staticlib --target ${target} -j "$NIX_BUILD_CORES"
    runHook postBuild
  '';
  doCheck = false;

  installPhase = ''
    runHook preInstall
    mkdir -p $out/include $out/lib
    cp include/accesskit.h $out/include/
    cp target/${target}/release/libaccesskit.a $out/lib/
    cp LICENSE-MIT LICENSE-APACHE LICENSE.chromium $out/
    runHook postInstall
  '';
  dontFixup = true; # this machine's strip would damage the library

  meta = {
    description = "C bindings for AccessKit, for ${target}";
    homepage = "https://github.com/AccessKit/accesskit-c";
    license = with lib.licenses; [
      mit
      asl20
    ];
  };
}
