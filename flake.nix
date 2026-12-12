{
  description = "Engine: cross-platform 2D engine (C++26, bgfx, flecs, Slug text)";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixpkgs-unstable";
    flake-utils.url = "github:numtide/flake-utils";

    # bgfx is built by nix/bgfx.nix through bgfx.cmake, which also provides shaderc and the
    # shader-compilation CMake helpers. bgfx.cmake no longer vendors bx/bimg/bgfx as
    # submodules but FetchContents them, which the nix sandbox forbids. So they are inputs
    # too, pinned to the commits the locked bgfx.cmake revision declares
    # (cmake/dependency-pins.cmake there); bump all four together.
    bgfx-cmake = {
      url = "github:bkaradzic/bgfx.cmake";
      flake = false;
    };
    bx-src = {
      url = "github:bkaradzic/bx/65b866cbbfca746c6b58ed65e4ca08d1aee90e2d";
      flake = false;
    };
    bimg-src = {
      url = "github:bkaradzic/bimg/8ac8ecf85671fb4923bf8e4ca53c1af38563298a";
      flake = false;
    };
    bgfx-src = {
      url = "github:bkaradzic/bgfx/61b4c8ba29208d443000a970c15680b58a38b6e4";
      flake = false;
    };

    # Fruit is not in nixpkgs; nix/fruit.nix builds it from this pinned source.
    fruit-src = {
      url = "github:google/fruit/v3.7.1";
      flake = false;
    };

    # flecs is not in nixpkgs either; nix/flecs.nix builds it. Must stay on the v4 API.
    flecs-src = {
      url = "github:SanderMertens/flecs/v4.2.0";
      flake = false;
    };
  };

  outputs =
    {
      self,
      nixpkgs,
      flake-utils,
      bgfx-cmake,
      bx-src,
      bimg-src,
      bgfx-src,
      fruit-src,
      flecs-src,
    }:
    # Linux x86 first. Add "aarch64-linux", "aarch64-darwin", ... when you get there.
    flake-utils.lib.eachSystem [ "x86_64-linux" ] (
      system:
      let
        pkgs = import nixpkgs { inherit system; };
        lib = pkgs.lib;

        # GCC 16 is the target. Fall back loudly if this nixpkgs revision lacks it,
        # so the build keeps working while you wait for the package to land.
        stdenv =
          pkgs.gcc16Stdenv or (lib.warn "gcc16Stdenv not found in this nixpkgs, falling back to gcc15" pkgs.gcc15Stdenv);

        # nixpkgs is migrating the X11 libraries out of the `xorg` set.
        xlib = pkgs.libx11 or pkgs.xorg.libX11;
        # glfw3native.h includes X11/extensions/Xrandr.h when exposing X11 handles.
        xrandr = pkgs.libxrandr or pkgs.xorg.libXrandr;

        # Libraries needed to compile and link.
        fruit = pkgs.callPackage ./nix/fruit.nix {
          inherit stdenv;
          src = fruit-src;
        };
        flecs = pkgs.callPackage ./nix/flecs.nix {
          inherit stdenv;
          src = flecs-src;
        };
        bgfx = pkgs.callPackage ./nix/bgfx.nix {
          inherit stdenv;
          libx11 = xlib;
          libxcb = pkgs.libxcb or pkgs.xorg.libxcb;
          src = bgfx-cmake;
          bxSrc = bx-src;
          bimgSrc = bimg-src;
          bgfxSrc = bgfx-src;
        };

        deps =
          (with pkgs; [
            glfw
            glm
            freetype
            tracy
            gtest
            libGL
            xlib
            xrandr
          ])
          ++ [
            fruit
            flecs
            bgfx
          ];

        # Libraries bgfx loads with dlopen at runtime.
        runtimeLibs = with pkgs; [
          libGL
          vulkan-loader
          xlib
        ];

        engine = stdenv.mkDerivation {
          pname = "engine";
          version = "0.1.0";
          src = lib.cleanSource ./.;

          nativeBuildInputs = with pkgs; [
            cmake
            ninja
            pkg-config
            makeWrapper
          ];
          buildInputs = deps;

          # The sandbox reads its fonts from the installed copy of assets/.
          cmakeFlags = [ "-DENGINE_SANDBOX_ASSETS_DIR=${placeholder "out"}/share/engine/assets" ];

          doCheck = true;

          postFixup = ''
            wrapProgram $out/bin/sandbox \
              --prefix LD_LIBRARY_PATH : ${lib.makeLibraryPath runtimeLibs}
          '';
        };
      in
      {
        packages.default = engine;
        packages.fruit = fruit;
        packages.flecs = flecs;
        packages.bgfx = bgfx;
        checks.default = engine;

        apps.default = {
          type = "app";
          program = "${engine}/bin/sandbox";
        };

        devShells.default = pkgs.mkShell.override { inherit stdenv; } {
          inputsFrom = [ engine ];
          packages = with pkgs; [
            gdb
            clang-tools
          ];

          # On non-NixOS systems the GPU driver is not in the nix store; use nixGL
          # or the host's driver directory if bgfx cannot find a GL/Vulkan device.
          shellHook = ''
            export LD_LIBRARY_PATH=${lib.makeLibraryPath runtimeLibs}:/run/opengl-driver/lib:$LD_LIBRARY_PATH
          '';
        };
      }
    );
}
