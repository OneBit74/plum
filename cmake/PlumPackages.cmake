# SPDX-License-Identifier: MPL-2.0
# The archives of a portable Linux build (`cpack --preset linux-portable`):
#   plum-sandbox-<version>-linux-<processor>.tar.gz   unpack anywhere, run bin/plum-sandbox
#   plum-sandbox_<version>_<arch>.deb                 the same for apt
#   plum-sdk-<version>-linux-<processor>.tar.gz       PLUM and its dependencies, for projects
# Install rules without a component belong to the SDK (CMAKE_INSTALL_DEFAULT_COMPONENT_NAME).

# The licenses of what is linked into the programs.
install(DIRECTORY "${PROJECT_SOURCE_DIR}/licenses/" "${PLUM_CROSS_DEPENDENCIES_PREFIX}/share/licenses/plum/"
  DESTINATION share/doc/plum-sandbox/licenses COMPONENT sandbox)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/licenses/" DESTINATION share/licenses/plum)

set(CPACK_PACKAGE_NAME plum)
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_VENDOR "PLUM")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "PLUM (Portable Layout & UI Machine)")
set(CPACK_PACKAGE_DIRECTORY "${PROJECT_BINARY_DIR}/packages")
set(CPACK_GENERATOR TGZ)
set(CPACK_STRIP_FILES ON)
set(CPACK_COMPONENTS_ALL sandbox sdk)
set(CPACK_COMPONENTS_GROUPING IGNORE)

set(CPACK_ARCHIVE_COMPONENT_INSTALL ON)
set(CPACK_COMPONENT_INCLUDE_TOPLEVEL_DIRECTORY ON)  # unpacks into one directory
set(_archive_suffix "${PROJECT_VERSION}-linux-${CMAKE_SYSTEM_PROCESSOR}")
set(CPACK_PACKAGE_FILE_NAME "plum-${_archive_suffix}")  # the directory in the archives
set(CPACK_ARCHIVE_SANDBOX_FILE_NAME "plum-sandbox-${_archive_suffix}")
set(CPACK_ARCHIVE_SDK_FILE_NAME "plum-sdk-${_archive_suffix}")

set(CPACK_POST_BUILD_SCRIPTS "${CMAKE_CURRENT_LIST_DIR}/PlumDeb.cmake")
set(CPACK_PLUM_BINARY_DIR "${PROJECT_BINARY_DIR}")
if(CMAKE_SYSTEM_PROCESSOR STREQUAL "aarch64")
  set(CPACK_PLUM_DEB_ARCHITECTURE arm64)
else()
  set(CPACK_PLUM_DEB_ARCHITECTURE amd64)
endif()
set(CPACK_PLUM_DEB_MAINTAINER "PLUM <noreply@invalid>")
# Written by hand: dpkg-shlibdeps exists on Debian only and does not see what GLFW and bgfx
# load at run time (the libraries after libgl1).
set(CPACK_PLUM_DEB_DEPENDS
    "libc6 (>= 2.36), libx11-6, libgl1, libegl1, libxcursor1, libxext6, libxi6, libxinerama1, libxrandr2, libxrender1, libxxf86vm1, libx11-xcb1")
set(CPACK_PLUM_DEB_RECOMMENDS "libvulkan1, mesa-vulkan-drivers")

include(CPack)
