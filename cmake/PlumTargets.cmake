# SPDX-License-Identifier: MPL-2.0
# Warning flags and per-target defaults for engine code (not for third-party code).

add_library(plum_warnings INTERFACE)
if(MSVC)
  target_compile_options(plum_warnings INTERFACE
    /W4
    $<$<BOOL:${PLUM_WARNINGS_AS_ERRORS}>:/WX>)
else()
  target_compile_options(plum_warnings INTERFACE
    -Wall -Wextra -Wpedantic -Wshadow
    $<$<BOOL:${PLUM_WARNINGS_AS_ERRORS}>:-Werror>)
endif()

# C++26 is requested per target through plum_core (cxx_std_26), not globally,
# so third-party code such as bgfx keeps the standard it was written for.
function(plum_target_defaults target)
  get_target_property(_type ${target} TYPE)
  if(_type STREQUAL "INTERFACE_LIBRARY")
    return()
  endif()
  set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF)
  # Compile options rather than a link to plum_warnings, so the installed package does not
  # mention it.
  target_compile_options(${target} PRIVATE $<TARGET_PROPERTY:plum_warnings,INTERFACE_COMPILE_OPTIONS>)
endfunction()

# Copies an assets directory next to a program after linking it ("assets" beside the .exe).
function(plum_copy_assets target directory)
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${directory}" "$<TARGET_FILE_DIR:${target}>/assets")
endfunction()
