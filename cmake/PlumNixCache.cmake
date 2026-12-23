# SPDX-License-Identifier: MPL-2.0
# Packages found in an earlier nix shell stay in CMake's cache when the shell changes (a new
# pin or patch), while the compiler gets the headers of the new ones: a build of two versions.
# Forgets what was found in the Nix store then, so that it is looked for again.
if(NOT DEFINED ENV{NIXPKGS_CMAKE_PREFIX_PATH})
  return()
endif()
if(NOT "$ENV{NIXPKGS_CMAKE_PREFIX_PATH}" STREQUAL "$CACHE{PLUM_NIX_PACKAGES}")
  get_cmake_property(_plum_cached CACHE_VARIABLES)
  foreach(_plum_name IN LISTS _plum_cached)
    get_property(_plum_type CACHE ${_plum_name} PROPERTY TYPE)
    if(_plum_type MATCHES "^(PATH|FILEPATH)$" AND "$CACHE{${_plum_name}}" MATCHES "^/nix/store/"
       AND NOT _plum_name MATCHES "^(CMAKE|PLUM)_")
      unset(${_plum_name} CACHE)
    endif()
  endforeach()
  set(PLUM_NIX_PACKAGES "$ENV{NIXPKGS_CMAKE_PREFIX_PATH}" CACHE INTERNAL "Nix packages the cache was filled from")
endif()
