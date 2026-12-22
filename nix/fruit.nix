# SPDX-License-Identifier: MPL-2.0
# Fruit (google/fruit) is not packaged in nixpkgs, so we build it ourselves.
#
# `src` comes from a non-flake flake input (see flake.nix), which means the exact
# revision is pinned by flake.lock and no source hash has to be maintained here.
#
# It is built with the same `stdenv` as the engine on purpose: Fruit is a C++ library
# with a non-trivial ABI, so it must use the same compiler and libstdc++ (GCC 16).
{
  stdenv,
  cmake,
  ninja,
  src,
  version ? "3.7.1",
}:

stdenv.mkDerivation {
  pname = "fruit";
  inherit version src;

  nativeBuildInputs = [
    cmake
    ninja
  ];

  # Fruit's source has a Bazel BUILD file; on case-insensitive file systems (macOS) the
  # default build directory name "build" collides with it.
  cmakeBuildDir = "cmake-build";

  cmakeFlags = [
    # Without Boost, Fruit uses its own hash map and set implementations.
    "-DFRUIT_USES_BOOST=OFF"
    # Fruit 3.7.1 declares cmake_minimum_required(VERSION 2.8), which CMake 4 rejects.
    "-DCMAKE_POLICY_VERSION_MINIMUM=3.5"
  ];

  # Fruit's test suite is a large set of compile-fail tests that needs Python and pytest.
  doCheck = false;

  meta = {
    description = "Dependency injection framework for C++";
    homepage = "https://github.com/google/fruit";
    license = "Apache-2.0";
  };
}
