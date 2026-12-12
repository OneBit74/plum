# bgfx (with bx, bimg and the shaderc tool) is not packaged in nixpkgs, so we build it
# ourselves through bgfx.cmake, which installs a CMake package (find_package(bgfx CONFIG),
# targets bgfx::bgfx, bgfx::shaderc, ...) plus bgfxToolUtils.cmake for shader compilation.
#
# bgfx.cmake would FetchContent bx/bimg/bgfx at configure time, which the sandbox forbids,
# so the three sources are passed in as pinned flake inputs via BX_DIR/BIMG_DIR/BGFX_DIR.
# Keep them on the commits that the locked bgfx.cmake revision declares.
#
# Release build only: bgfx's debug checks (BX_CONFIG_DEBUG) are a build-time switch.
{
  lib,
  stdenv,
  cmake,
  ninja,
  pkg-config,
  libx11,
  libGL,
  wayland,
  libxcb,
  src,
  bxSrc,
  bimgSrc,
  bgfxSrc,
}:

stdenv.mkDerivation {
  pname = "bgfx";
  version = "unstable-${bgfxSrc.lastModifiedDate or "pinned"}";
  inherit src;

  nativeBuildInputs = [
    cmake
    ninja
    pkg-config
  ];

  # bgfx is a static library whose exported targets link X11, GL and wayland-egl,
  # so every consumer needs them too.
  propagatedBuildInputs = [
    libx11
    libGL
    wayland
  ];
  # Only needed while compiling: the Vulkan backend includes xcb/xcb.h.
  buildInputs = [ libxcb ];

  cmakeFlags = [
    "-DBX_DIR=${bxSrc}"
    "-DBIMG_DIR=${bimgSrc}"
    "-DBGFX_DIR=${bgfxSrc}"
    "-DBGFX_BUILD_EXAMPLES=OFF"
    "-DBGFX_BUILD_TESTS=OFF"
    "-DBGFX_INSTALL=ON"
    "-DBGFX_CUSTOM_TARGETS=OFF"
    "-DBGFX_BUILD_TOOLS=ON"
    "-DBGFX_BUILD_TOOLS_SHADER=ON"
    "-DBGFX_BUILD_TOOLS_BIN2C=ON"
    "-DBGFX_BUILD_TOOLS_GEOMETRY=OFF"
    "-DBGFX_BUILD_TOOLS_TEXTURE=OFF"
  ];

  meta = {
    description = "Cross-platform rendering library (built via bgfx.cmake, includes shaderc)";
    homepage = "https://github.com/bkaradzic/bgfx";
    license = lib.licenses.bsd2;
    platforms = lib.platforms.linux;
  };
}
