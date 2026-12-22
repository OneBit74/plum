# SPDX-License-Identifier: MPL-2.0
# flecs (SanderMertens/flecs) is not packaged in nixpkgs, so we build it ourselves.
#
# Like Fruit, `src` is a non-flake flake input pinned by flake.lock, and the build uses
# the engine's stdenv so the C++ API is compiled with the same compiler and libstdc++.
{
  stdenv,
  cmake,
  ninja,
  src,
  version ? "4.2.0",
}:

stdenv.mkDerivation {
  pname = "flecs";
  inherit version src;

  nativeBuildInputs = [
    cmake
    ninja
  ];

  # flecs has a Bazel BUILD file; on case-insensitive file systems (macOS) the default
  # build directory name "build" collides with it.
  cmakeBuildDir = "cmake-build";

  cmakeFlags = [
    "-DFLECS_SHARED=ON"
    "-DFLECS_STATIC=OFF"
    "-DFLECS_TESTS=OFF"
  ];

  meta = {
    description = "Fast and lightweight Entity Component System";
    homepage = "https://github.com/SanderMertens/flecs";
    license = "MIT";
  };
}
