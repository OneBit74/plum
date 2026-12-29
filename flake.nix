# SPDX-License-Identifier: MPL-2.0
{
  description = "PLUM (Portable Layout & UI Machine): cross-platform 2D UI engine (C++26, bgfx, flecs, Slug text)";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixpkgs-unstable";
    flake-utils.url = "github:numtide/flake-utils";

    # Wine for the Windows tests on a Mac: the last nixpkgs with Intel Mac packages (they run
    # in Rosetta). Only the Windows shell on macOS fetches it.
    nixpkgs-wine.url = "github:NixOS/nixpkgs/nixpkgs-26.05-darwin";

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

    # AccessKit's C binding (screen readers on macOS, Windows and Linux) is not in nixpkgs;
    # nix/accesskit-c.nix builds it (a Rust crate) from this pinned source.
    accesskit-c-src = {
      url = "github:AccessKit/accesskit-c/0.24.0";
      flake = false;
    };
  };

  outputs =
    {
      self,
      nixpkgs,
      nixpkgs-wine,
      flake-utils,
      bgfx-cmake,
      bx-src,
      bimg-src,
      bgfx-src,
      fruit-src,
      flecs-src,
      accesskit-c-src,
    }:
    # Linux x86 first; ARM Linux is what the Mac's local check runs in a VM (tools/check.sh);
    # Apple Silicon macOS builds with clang (see `stdenv` below).
    (flake-utils.lib.eachSystem [ "x86_64-linux" "aarch64-linux" "aarch64-darwin" ] (
      system:
      let
        pkgs = import nixpkgs { inherit system; };
        lib = pkgs.lib;
        isLinux = pkgs.stdenv.hostPlatform.isLinux;

        # GCC 16 is the target on Linux. Fall back loudly if this nixpkgs revision lacks it,
        # so the build keeps working while you wait for the package to land.
        # macOS uses clang: GCC cannot parse Apple's Objective-C framework headers, which
        # bgfx's Metal backend needs, and one compiler/standard library for everything
        # avoids mixing libstdc++ and libc++.
        stdenv =
          if isLinux then
            pkgs.gcc16Stdenv or (lib.warn "gcc16Stdenv not found in this nixpkgs, falling back to gcc15" pkgs.gcc15Stdenv)
          else
            pkgs.llvmPackages_22.stdenv;

        # nixpkgs is migrating the X11 libraries out of the `xorg` set.
        xlib = pkgs.libx11 or pkgs.xorg.libX11;
        # glfw3native.h includes X11/extensions/Xrandr.h when exposing X11 handles.
        xrandr = pkgs.libxrandr or pkgs.xorg.libXrandr;

        # Libraries needed to compile and link.
        # Fruit 3.7.1 plus a one-line fix clang needs (nix/fruit-holder-move.patch).
        fruitSrc = pkgs.applyPatches {
          name = "fruit-src";
          src = fruit-src;
          patches = [ ./nix/fruit-holder-move.patch ];
        };
        fruit = pkgs.callPackage ./nix/fruit.nix {
          inherit stdenv;
          src = fruitSrc;
        };
        # flecs plus a fix for programs built with GCC (nix/flecs-type-name-buffer.patch).
        flecsSrc = pkgs.applyPatches {
          name = "flecs-src";
          src = flecs-src;
          patches = [ ./nix/flecs-type-name-buffer.patch ];
        };
        flecs = pkgs.callPackage ./nix/flecs.nix {
          inherit stdenv;
          src = flecsSrc;
        };
        # On Linux bgfx plus two changes for Wayland (nix/bgfx-wayland-present.patch); elsewhere as it is.
        bgfxSrc =
          if isLinux then
            pkgs.applyPatches {
              name = "bgfx-src";
              src = bgfx-src;
              patches = [ ./nix/bgfx-wayland-present.patch ];
            }
          else
            bgfx-src;
        bgfx = pkgs.callPackage ./nix/bgfx.nix {
          inherit stdenv;
          libx11 = xlib;
          libxcb = pkgs.libxcb or pkgs.xorg.libxcb;
          src = bgfx-cmake;
          bxSrc = bx-src;
          bimgSrc = bimg-src;
          inherit bgfxSrc;
          version = bgfx-src.lastModifiedDate or "pinned";
        };
        accesskit-c = pkgs.callPackage ./nix/accesskit-c.nix { src = accesskit-c-src; };
        # For the cross builds (Windows, portable Linux).
        accesskit-c-for = target: pkgs.callPackage ./nix/accesskit-c-cross.nix { inherit target; src = accesskit-c-src; };
        # OpenGL ES 3.0 only (the WebGL2 feature level), for testing the web shader path.
        bgfx-gles = bgfx.override { gles = true; };

        # GLFW plus a fix and composed text for X11, owner windows and a fix for Wayland (nix/glfw-*.patch); elsewhere as it is.
        glfwPatches = [
          ./nix/glfw-x11-wait-timeout.patch
          ./nix/glfw-x11-preedit.patch
          ./nix/glfw-wayland-owner.patch
          ./nix/glfw-wayland-closed-window.patch
          ./nix/glfw-wayland-suspended.patch
        ];
        glfw =
          if isLinux then
            pkgs.glfw.overrideAttrs (old: { patches = (old.patches or [ ]) ++ glfwPatches; })
          else
            pkgs.glfw;

        deps =
          [ glfw ]
          ++ (with pkgs; [
            glm
            freetype
            harfbuzz
            libunibreak
            tracy
            gtest
          ])
          ++ lib.optionals isLinux [
            pkgs.libGL
            xlib
            xrandr
          ]
          ++ [
            fruit
            flecs
            bgfx
            accesskit-c
          ];

        # Libraries bgfx loads with dlopen at runtime.
        runtimeLibs = with pkgs; [
          libGL
          vulkan-loader
          xlib
        ];

        plum = stdenv.mkDerivation {
          pname = "plum";
          version = "0.3.0";
          src = lib.cleanSource ./.;

          nativeBuildInputs = with pkgs; [
            cmake
            ninja
            pkg-config
            makeWrapper
          ];
          buildInputs = deps;

          # The sandbox reads its fonts from the installed copy of assets/.
          cmakeFlags = [
            "-DPLUM_APP_ASSETS_DIR=${placeholder "out"}/share/sandbox/assets"
            "-DPLUM_WARNINGS_AS_ERRORS=ON"
          ];

          doCheck = true;

          # For projects that use PLUM (template/flake.nix): the compiler environment the
          # package was built with, and the libraries bgfx loads at run time.
          passthru = {
            plumStdenv = stdenv;
            inherit runtimeLibs;
          };

          meta.license = lib.licenses.mpl20;  # template, examples, sandbox, tutorial: MIT-0, the logo reserved (README)

          postFixup = lib.optionalString isLinux ''
            wrapProgram $out/bin/sandbox \
              --prefix LD_LIBRARY_PATH : ${lib.makeLibraryPath runtimeLibs}
          '';
        };

        # PLUM with dev tools (the Inspector, template files followed while the program runs):
        # for the dev shells of projects that use PLUM (template/flake.nix), which build their
        # programs against the plain package. The tests ran there; only the libraries here.
        plum-dev = plum.overrideAttrs (old: {
          pname = "plum-dev";
          cmakeFlags = old.cmakeFlags ++ [
            "-DPLUM_DEV_TOOLS=ON"
            "-DPLUM_BUILD_TESTS=OFF"
            "-DPLUM_BUILD_SANDBOX=OFF"
          ];
          doCheck = false;
          postFixup = "";  # no sandbox to wrap
        });

        # The cross builds (web, Windows, portable Linux) compile their dependencies from these pinned
        # sources (cmake/cross-dependencies); shaders are compiled by the native shaderc.
        crossSources = {
          PLUM_BGFX_CMAKE_SRC = "${bgfx-cmake}";
          PLUM_BX_SRC = "${bx-src}";
          PLUM_BIMG_SRC = "${bimg-src}";
          PLUM_BGFX_SRC = "${bgfx-src}";
          PLUM_FLECS_SRC = "${flecsSrc}";
          PLUM_FRUIT_SRC = "${fruitSrc}";
          PLUM_FREETYPE_SRC = "${pkgs.srcOnly pkgs.freetype}";
          PLUM_HARFBUZZ_SRC = "${pkgs.srcOnly pkgs.harfbuzz}";
          PLUM_LIBUNIBREAK_SRC = "${pkgs.srcOnly pkgs.libunibreak}";
          # The sources, not the package: on Linux nixpkgs patches glm to include <endian.h>,
          # which Windows does not have.
          PLUM_GLM_INCLUDE = "${pkgs.glm.src}";
          PLUM_SHADERC = "${bgfx}/bin/shaderc";
        };
        llvm-mingw = pkgs.callPackage ./nix/llvm-mingw.nix { };
        wine =
          if isLinux then pkgs.wine64 else nixpkgs-wine.legacyPackages.x86_64-darwin.wineWow64Packages.staging;

        # What .githooks/pre-commit runs; `tools/check.sh --install-hook` links it.
        hook-tools = pkgs.symlinkJoin {
          name = "plum-hook-tools";
          paths = [ pkgs.clang-tools pkgs.shellcheck-minimal ];
        };

        devShell = pkgs.mkShell.override { inherit stdenv; } {
          inputsFrom = [ plum ];
          packages = with pkgs; [
            clang-tools
            shellcheck
            ccache  # one cache for all worktrees, see shellHook
            gh  # GitHub CLI: CI runs and logs (`gh run watch`, `gh run view --log-failed`)
          ]
          ++ lib.optionals isLinux [ pkgs.gdb ];

          # nixpkgs' compiler wrapper adds -O2 for these two, to debug builds as well: a test file
          # took more than twice as long to compile, and a debugger skipped lines. On Linux they stay:
          # GCC finds some warnings only when it optimizes, and the check's linux lane looks for them.
          hardeningDisable = lib.optionals (!isLinux) [ "fortify" "fortify3" ];

          # On non-NixOS systems the GPU driver is not in the nix store; use nixGL
          # or the host's driver directory if bgfx cannot find a GL/Vulkan device.
          shellHook = ''
            # What one worktree compiled, others take from the cache: paths in the checkout count
            # relative to it. tests/paths keeps them out of the tests' compile definitions.
            export CMAKE_C_COMPILER_LAUNCHER=ccache CMAKE_CXX_COMPILER_LAUNCHER=ccache
            export CCACHE_BASEDIR="$(git rev-parse --show-toplevel 2>/dev/null || pwd)"
            # Absolute paths in warnings and errors all the same.
            export CCACHE_ABSSTDERR=1
            export CCACHE_NOHASHDIR=1 CCACHE_MAXSIZE="''${CCACHE_MAXSIZE:-5G}"
          '' + lib.optionalString isLinux ''
            export LD_LIBRARY_PATH=${lib.makeLibraryPath runtimeLibs}:/run/opengl-driver/lib:$LD_LIBRARY_PATH
          '';
        };
        # Linux programs that run without nix, on Debian 12 and newer (preset "linux-portable").
        linuxPortable = debianArch: pkgs.callPackage ./nix/linux-portable.nix { inherit debianArch; };
        linuxPortableShell = debianArch: pkgs.mkShellNoCC (crossSources // {
          packages = with pkgs; [
            cmake
            ninja
            ccache
            dpkg  # the .deb (cmake/PlumDeb.cmake)
          ];
          PLUM_LINUX_TOOLCHAIN = "${linuxPortable debianArch}";
          # Without nixpkgs' patches: they link the X11 libraries GLFW looks for at run time.
          PLUM_GLFW_SRC = "${pkgs.applyPatches {
            name = "glfw-src";
            src = pkgs.glfw.src;
            patches = glfwPatches;
          }}";
          PLUM_GTEST_SRC = "${pkgs.srcOnly pkgs.gtest}";
          PLUM_ACCESSKIT_DIR = "${accesskit-c-for "${{ amd64 = "x86_64"; arm64 = "aarch64"; }.${debianArch}}-unknown-linux-gnu"}";
        });
        # Windows programs, for one of Rust's names of a processor's Windows.
        windowsShell = target: more: pkgs.mkShellNoCC (crossSources // {
          packages = with pkgs; [
            cmake
            ninja
            ccache
          ];
          PLUM_LLVM_MINGW = "${llvm-mingw}";
          PLUM_GLFW_SRC = "${pkgs.srcOnly pkgs.glfw}";
          PLUM_GTEST_SRC = "${pkgs.srcOnly pkgs.gtest}";
          PLUM_ACCESSKIT_DIR = "${accesskit-c-for target}";
        } // more);
      in
      lib.recursiveUpdate {
        packages.default = plum;
        packages.dev = plum-dev;
        packages.fruit = fruit;
        packages.flecs = flecs;
        packages.bgfx = bgfx;
        packages.bgfx-gles = bgfx-gles;
        packages.accesskit-c = accesskit-c;
        packages.accesskit-c-windows = accesskit-c-for "x86_64-pc-windows-gnullvm";
        packages.accesskit-c-windows-arm64 = accesskit-c-for "aarch64-pc-windows-gnullvm";
        packages.accesskit-c-linux-portable = accesskit-c-for "x86_64-unknown-linux-gnu";
        packages.accesskit-c-linux-portable-arm64 = accesskit-c-for "aarch64-unknown-linux-gnu";
        packages.hook-tools = hook-tools;
        # The compositor of tools/wayland-test.sh (Linux only). As in nixpkgs, but its warnings are
        # no errors: sway 1.12 does not know all values of the newer libinput's enumerations. The
        # patch makes it tell windows that nobody sees them, as other compositors do.
        packages.${if isLinux then "sway" else null} = pkgs.sway-unwrapped.overrideAttrs (old: {
          mesonFlags = (old.mesonFlags or [ ]) ++ [ "-Dwerror=false" ];
          patches = (old.patches or [ ]) ++ [ ./nix/sway-suspended.patch ];
        });
        checks.default = plum;

        apps.default = {
          type = "app";
          program = "${plum}/bin/sandbox";
        };

        packages.linux-portable-toolchain = linuxPortable "amd64";
        packages.linux-portable-toolchain-arm64 = linuxPortable "arm64";

        devShells.default = devShell;
        # Linux programs for other distributions, x86_64 and ARM.
        devShells.linux-portable = linuxPortableShell "amd64";
        devShells.linux-portable-arm64 = linuxPortableShell "arm64";
        # Same, plus the GLES build of bgfx for the "gles" CMake preset.
        devShells.gles = devShell.overrideAttrs { PLUM_BGFX_GLES_DIR = "${bgfx-gles}/lib/cmake/bgfx"; };
        # Emscripten build (WebAssembly + WebGL2), "web" CMake preset.
        devShells.web = pkgs.mkShell (crossSources // {
          packages = with pkgs; [
            emscripten
            cmake
            ninja
            python3
            nodejs
            ccache  # CI caches compiler output through it (bgfx is built here, not by nix)
          ];
          PLUM_EMSCRIPTEN_TOOLCHAIN = "${pkgs.emscripten}/share/emscripten/cmake/Modules/Platform/Emscripten.cmake";
          # Emscripten writes its compiled system libraries into this cache.
          shellHook = ''
            export EM_CACHE="$PWD/build/em-cache"
          '';
        });
      }
      # The Windows toolchain is a release archive, packaged for these systems only.
      (lib.recursiveUpdate (lib.optionalAttrs (!isLinux) {
        # PLUM's SDK for macOS without nix, "macos-sdk" CMake preset. The compiler is the installed
        # Xcode's, which is not nix's to bring (cmake/toolchains/macos-sdk.cmake).
        devShells.macos-sdk = pkgs.mkShellNoCC (crossSources // {
          packages = with pkgs; [
            cmake
            ninja
            ccache
          ];
          PLUM_GLFW_SRC = "${pkgs.srcOnly pkgs.glfw}";
          PLUM_GTEST_SRC = "${pkgs.srcOnly pkgs.gtest}";
          PLUM_ACCESSKIT_DIR = "${accesskit-c}";
        });
      }) (lib.optionalAttrs (system != "aarch64-linux") {
        packages.llvm-mingw = llvm-mingw;
        # Makes Direct3D 11 shaders (tools/d3d-shaders.sh); no build or shell needs it.
        packages.shaderc-d3d = pkgs.callPackage ./nix/shaderc-d3d.nix {
          inherit llvm-mingw wine;
          bxSrc = bx-src;
          bimgSrc = bimg-src;
          bgfxSrc = bgfx-src;
        };
        # Windows x86_64, "windows" CMake preset. The tests run in Wine; on macOS an
        # Intel one in Rosetta (staging: the variant the binary cache has).
        devShells.windows = windowsShell "x86_64-pc-windows-gnullvm" { PLUM_WINE = "${wine}/bin/wine"; };
        # Windows on ARM, "windows-arm64". No Wine here runs ARM64 programs.
        devShells.windows-arm64 = windowsShell "aarch64-pc-windows-gnullvm" { };
      }))
    ))
    // {
      # `nix flake init -t github:OneBit74/plum/release` copies template/ into a new project.
      templates.default = {
        path = ./template;
        description = "A new application using the PLUM engine (CMake, nix flake, main.cpp)";
      };
      # `nix flake init -t github:OneBit74/plum/release#widgets`: widget-template/.
      templates.widgets = {
        path = ./widget-template;
        description = "A new library of widgets for programs using the PLUM engine";
      };
    };
}
