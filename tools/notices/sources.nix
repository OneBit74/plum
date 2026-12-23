# SPDX-License-Identifier: MPL-2.0
# The sources the licence notices are taken from, as one directory of links (tools/notices.sh):
# exactly what flake.lock pins. A name here is a `source` in licenses/index.json.
{ flake, system ? builtins.currentSystem }:

let
  inputs = flake.inputs;
  pkgs = import inputs.nixpkgs { inherit system; };
  lib = pkgs.lib;
  sources = {
    inherit (inputs)
      bgfx-src
      bx-src
      bimg-src
      flecs-src
      fruit-src
      accesskit-c-src
      ;
    # Every crate of Cargo.lock, each with the licence files it was published with.
    accesskit-c-crates = pkgs.rustPlatform.importCargoLock { lockFile = "${inputs.accesskit-c-src}/Cargo.lock"; };
    freetype = pkgs.srcOnly pkgs.freetype;
    harfbuzz = pkgs.srcOnly pkgs.harfbuzz;
    libunibreak = pkgs.srcOnly pkgs.libunibreak;
    glfw = pkgs.srcOnly pkgs.glfw;
    glm = pkgs.glm.src;
    tracy = pkgs.tracy.src;
    emscripten = pkgs.emscripten.src;
    libcxx = pkgs.llvmPackages_22.libcxx.src;
    llvm-mingw = flake.packages.${system}.llvm-mingw;
    # Tools of the script itself; the Rust version also names the standard library's sources.
    cargo = pkgs.cargo;
    rustc = pkgs.rustc.unwrapped.out or pkgs.rustc.unwrapped;
    python = pkgs.python3Minimal;
  };
in
pkgs.runCommandLocal "plum-notice-sources" { } ''
  mkdir -p $out
  ${lib.concatStrings (lib.mapAttrsToList (name: path: "ln -s ${path} $out/${name}\n") sources)}
  echo ${pkgs.rustc.version} > $out/rust-version
''
