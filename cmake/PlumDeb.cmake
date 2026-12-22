# SPDX-License-Identifier: MPL-2.0
# Run by cpack after the archives (CPACK_POST_BUILD_SCRIPTS): installs the component "sandbox"
# below /usr and packs it with dpkg-deb. Not cpack's own DEB generator, which CMake leaves out
# on macOS.
find_program(DPKG_DEB dpkg-deb REQUIRED)
set(name plum-sandbox)
set(root "${CPACK_PACKAGE_DIRECTORY}/${name}-root")
file(REMOVE_RECURSE "${root}")
execute_process(COMMAND ${CMAKE_COMMAND} --install "${CPACK_PLUM_BINARY_DIR}" --prefix "${root}/usr"
  --component sandbox --strip OUTPUT_QUIET COMMAND_ERROR_IS_FATAL ANY)
file(WRITE "${root}/DEBIAN/control" "Package: ${name}
Version: ${CPACK_PACKAGE_VERSION}
Architecture: ${CPACK_PLUM_DEB_ARCHITECTURE}
Maintainer: ${CPACK_PLUM_DEB_MAINTAINER}
Section: graphics
Priority: optional
Depends: ${CPACK_PLUM_DEB_DEPENDS}
Recommends: ${CPACK_PLUM_DEB_RECOMMENDS}
Description: ${CPACK_PACKAGE_DESCRIPTION_SUMMARY}
 The sandbox of the PLUM engine: every widget and feature, to try by hand.
")
# xz: Debian 12's tools read no zstd in packages.
execute_process(COMMAND "${DPKG_DEB}" --root-owner-group -Zxz --build "${root}"
  "${CPACK_PACKAGE_DIRECTORY}/${name}_${CPACK_PACKAGE_VERSION}_${CPACK_PLUM_DEB_ARCHITECTURE}.deb"
  COMMAND_ERROR_IS_FATAL ANY)
file(REMOVE_RECURSE "${root}")
