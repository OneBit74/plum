# SPDX-License-Identifier: MPL-2.0
# Google Fruit installs neither a CMake package nor a pkg-config file, so it is found by
# hand. Used by the build and, installed next to PlumConfig.cmake, by projects using PLUM.
#
# Result: the imported target Fruit::fruit (and Fruit_FOUND).

find_path(Fruit_INCLUDE_DIR fruit/fruit.h)
find_library(Fruit_LIBRARY fruit)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(Fruit REQUIRED_VARS Fruit_LIBRARY Fruit_INCLUDE_DIR)
mark_as_advanced(Fruit_INCLUDE_DIR Fruit_LIBRARY)

if(Fruit_FOUND AND NOT TARGET Fruit::fruit)
  add_library(Fruit::fruit UNKNOWN IMPORTED)
  set_target_properties(Fruit::fruit PROPERTIES
    IMPORTED_LOCATION "${Fruit_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${Fruit_INCLUDE_DIR}")
  if(APPLE OR EMSCRIPTEN OR WIN32 OR PLUM_LINUX_PORTABLE)
    # Fruit 3.7.1's meta/wrappers.h uses std::is_abstract without including <type_traits>;
    # libstdc++ pulls it in indirectly, libc++ (macOS, the web, Windows, portable Linux) does not.
    set_property(TARGET Fruit::fruit PROPERTY INTERFACE_COMPILE_OPTIONS "SHELL:-include type_traits")
  endif()
endif()
