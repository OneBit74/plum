# SPDX-License-Identifier: MPL-2.0
# AccessKit (screen readers) from nix/accesskit-c.nix or, for the cross builds,
# nix/accesskit-c-cross.nix: a static library and one C header, no CMake package.
# Used by the build and, installed next to PlumConfig.cmake, by projects using a PLUM built
# with AccessKit.
#
# Result: the imported target accesskit::accesskit (and AccessKit_FOUND).

find_path(AccessKit_INCLUDE_DIR accesskit.h)
find_library(AccessKit_LIBRARY NAMES libaccesskit.a accesskit)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(AccessKit REQUIRED_VARS AccessKit_LIBRARY AccessKit_INCLUDE_DIR)
mark_as_advanced(AccessKit_INCLUDE_DIR AccessKit_LIBRARY)

if(AccessKit_FOUND AND NOT TARGET accesskit::accesskit)
  add_library(accesskit::accesskit STATIC IMPORTED)
  set_target_properties(accesskit::accesskit PROPERTIES
    IMPORTED_LOCATION "${AccessKit_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${AccessKit_INCLUDE_DIR}")
  if(APPLE)
    set_property(TARGET accesskit::accesskit PROPERTY INTERFACE_LINK_LIBRARIES
      "-framework AppKit;-framework Foundation;-framework CoreFoundation;objc")
  elseif(WIN32)
    # What Rust's standard library uses; its own imports the library brings along.
    set_property(TARGET accesskit::accesskit PROPERTY INTERFACE_LINK_LIBRARIES "ntdll;userenv;ws2_32;dbghelp")
  else()
    set_property(TARGET accesskit::accesskit PROPERTY INTERFACE_LINK_LIBRARIES "pthread;dl;m")
  endif()
endif()
