# SPDX-License-Identifier: MPL-2.0
# Run by cpack after the archive (CPACK_POST_BUILD_SCRIPTS, see plum_package in PlumApp.cmake):
# installs the program below /usr and packs it with dpkg-deb. Not cpack's own DEB generator,
# which CMake leaves out on macOS.
find_program(DPKG_DEB dpkg-deb)
if(NOT DPKG_DEB)
  message(WARNING "no .deb: dpkg-deb was not found")
  return()
endif()
set(name "${CPACK_PACKAGE_NAME}")
set(root "${CPACK_PACKAGE_DIRECTORY}/${name}-root")
set(component)
if(CPACK_PLUM_COMPONENT)
  set(component --component "${CPACK_PLUM_COMPONENT}")
endif()
file(REMOVE_RECURSE "${root}")
execute_process(COMMAND ${CMAKE_COMMAND} --install "${CPACK_PLUM_BINARY_DIR}" --prefix "${root}/usr"
  ${component} --strip OUTPUT_QUIET COMMAND_ERROR_IS_FATAL ANY)

# The C library the program needs: the newest version its symbols name.
execute_process(COMMAND "${CPACK_PLUM_READELF}" --version-info "${root}/${CPACK_PLUM_PROGRAM}"
  OUTPUT_VARIABLE versions COMMAND_ERROR_IS_FATAL ANY)
string(REGEX MATCHALL "GLIBC_[0-9.]+" versions "${versions}")
list(TRANSFORM versions REPLACE "GLIBC_" "")
list(SORT versions COMPARE NATURAL ORDER DESCENDING)
list(GET versions 0 glibc)

set(maintainer "${CPACK_PLUM_DEB_MAINTAINER}")
if(NOT maintainer)
  message(WARNING "the .deb names no maintainer: pass MAINTAINER \"Name <address>\" to plum_package")
  set(maintainer "unknown <unknown@invalid>")
endif()
file(WRITE "${root}/DEBIAN/control" "Package: ${name}
Version: ${CPACK_PACKAGE_VERSION}
Architecture: ${CPACK_PLUM_DEB_ARCHITECTURE}
Maintainer: ${maintainer}
Section: misc
Priority: optional
Depends: libc6 (>= ${glibc}), ${CPACK_PLUM_DEB_DEPENDS}
Recommends: ${CPACK_PLUM_DEB_RECOMMENDS}
Description: ${CPACK_PACKAGE_DESCRIPTION_SUMMARY}
")
# xz: Debian 12's tools read no zstd in packages.
execute_process(COMMAND "${DPKG_DEB}" --root-owner-group -Zxz --build "${root}"
  "${CPACK_PACKAGE_DIRECTORY}/${name}_${CPACK_PACKAGE_VERSION}_${CPACK_PLUM_DEB_ARCHITECTURE}.deb"
  COMMAND_ERROR_IS_FATAL ANY)
file(REMOVE_RECURSE "${root}")
