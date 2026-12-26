{
  description = "Widgets for programs made with PLUM";

  inputs = {
    # While developing PLUM next to your project, point this at your checkout:
    #   nix develop --override-input plum path:../plum
    plum.url = "github:OneBit74/plum/v0.2.0"; # a release
    # One nixpkgs for everything: the engine and your program must share the toolchain.
    nixpkgs.follows = "plum/nixpkgs";
    flake-utils.follows = "plum/flake-utils";
  };

  outputs =
    {
      self,
      nixpkgs,
      flake-utils,
      plum,
    }:
    flake-utils.lib.eachSystem [ "x86_64-linux" "aarch64-linux" "aarch64-darwin" ] (
      system:
      let
        pkgs = nixpkgs.legacyPackages.${system};
        lib = pkgs.lib;
        plumPackage = plum.packages.${system}.default;
        # The same with dev tools (the Inspector, live template files), for the dev shell only.
        plumDev = plum.packages.${system}.dev;
        # The compiler PLUM was built with (GCC 16 on Linux, clang 22 on macOS): C++ libraries
        # must not be mixed across standard libraries.
        stdenv = plumPackage.plumStdenv;
        runtimeLibs = plumPackage.runtimeLibs;
        isLinux = pkgs.stdenv.hostPlatform.isLinux;

        # The library's test and its gallery. Programs do not use this package: they take the
        # library as source (README.md, "Using it in a program").
        myWidgets = plumLibrary: stdenv.mkDerivation {
          pname = "my-widgets";
          version = "0.1.0";
          src = lib.cleanSource ./.;

          nativeBuildInputs = with pkgs; [
            cmake
            ninja
            pkg-config
          ];
          # PLUM and everything it was built with: its CMake package finds them again.
          buildInputs = [ plumLibrary ] ++ plumLibrary.buildInputs;

          doCheck = true;  # ctest
          installPhase = "touch $out";
        };
      in
      {
        # `nix flake check` builds the library and runs its test.
        checks.default = myWidgets plumPackage;

        # `nix develop`, then: cmake --preset debug && cmake --build --preset debug
        devShells.default = pkgs.mkShell.override { inherit stdenv; } {
          inputsFrom = [ (myWidgets plumDev) ];
          packages =
            with pkgs;
            [ clang-tools ]  # clangd for editors (compile_commands.json is written by the debug preset)
            ++ lib.optionals isLinux [ gdb ];

          # On non-NixOS Linux the GPU driver is not in the nix store: if bgfx finds no
          # device, use nixGL or the host's driver directory.
          shellHook = lib.optionalString isLinux ''
            export LD_LIBRARY_PATH=${lib.makeLibraryPath runtimeLibs}:/run/opengl-driver/lib:$LD_LIBRARY_PATH
          '' + ''
            # A reminder; if you do without the binary cache on purpose, delete it.
            if substituters="$(nix config show substituters 2>/dev/null)" && [[ "$substituters" != *plum.cachix.org* ]]; then
              echo "Tip: Nix compiles PLUM itself here. To download it instead: https://github.com/OneBit74/plum/blob/main/template/README.md#plums-binary-cache" >&2
            fi
          '';
        };
      }
    );
}
