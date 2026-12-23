# SPDX-License-Identifier: MPL-2.0
# libunibreak (where text may break, UAX #14) installs no CMake package, so it is found by
# hand. Used by the build and, installed next to PlumConfig.cmake, by projects using PLUM.
#
# Result: the imported target Libunibreak::libunibreak (and Libunibreak_FOUND).

find_path(Libunibreak_INCLUDE_DIR linebreak.h)
find_library(Libunibreak_LIBRARY unibreak)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(Libunibreak REQUIRED_VARS Libunibreak_LIBRARY Libunibreak_INCLUDE_DIR)
mark_as_advanced(Libunibreak_INCLUDE_DIR Libunibreak_LIBRARY)

if(Libunibreak_FOUND AND NOT TARGET Libunibreak::libunibreak)
  add_library(Libunibreak::libunibreak UNKNOWN IMPORTED)
  set_target_properties(Libunibreak::libunibreak PROPERTIES
    IMPORTED_LOCATION "${Libunibreak_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${Libunibreak_INCLUDE_DIR}")
endif()
