{
  description = "Engine: cross-platform 2D engine (C++26, bgfx, flecs, Slug text)";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixpkgs-unstable";
    flake-utils.url = "github:numtide/flake-utils";

    # bgfx.cmake vendors bgfx/bx/bimg as submodules and provides shaderc plus the
    # shader-compilation CMake helpers. flake.lock pins the exact revision.
    bgfx-cmake = {
      url = "git+https://github.com/bkaradzic/bgfx.cmake?submodules=1";
      flake = false;
    };

    # Fruit is not in nixpkgs; nix/fruit.nix builds it from this pinned source.
    fruit-src = {
      url = "github:google/fruit/v3.7.1";
      flake = false;
    };
  };

  outputs =
    {
      self,
      nixpkgs,
      flake-utils,
      bgfx-cmake,
      fruit-src,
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

        # Libraries needed to compile and link.
        fruit = pkgs.callPackage ./nix/fruit.nix {
          inherit stdenv;
          src = fruit-src;
        };

        deps =
          (with pkgs; [
            glfw
            glm
            flecs
            tracy
            gtest
            libGL
            xlib
          ])
          ++ [ fruit ];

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

          cmakeFlags = [
            "-DFETCHCONTENT_SOURCE_DIR_BGFX_CMAKE=${bgfx-cmake}"
            "-DFETCHCONTENT_FULLY_DISCONNECTED=ON"
          ];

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

          # Read by cmake/EngineDependencies.cmake so configuring works offline.
          ENGINE_BGFX_CMAKE_SRC = "${bgfx-cmake}";

          # On non-NixOS systems the GPU driver is not in the nix store; use nixGL
          # or the host's driver directory if bgfx cannot find a GL/Vulkan device.
          shellHook = ''
            export LD_LIBRARY_PATH=${lib.makeLibraryPath runtimeLibs}:/run/opengl-driver/lib:$LD_LIBRARY_PATH
          '';
        };
      }
    );
}
