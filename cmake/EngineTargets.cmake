# Warning flags and per-target defaults for engine code (not for third-party code).

add_library(engine_warnings INTERFACE)
if(MSVC)
  target_compile_options(engine_warnings INTERFACE
    /W4
    $<$<BOOL:${ENGINE_WARNINGS_AS_ERRORS}>:/WX>)
else()
  target_compile_options(engine_warnings INTERFACE
    -Wall -Wextra -Wpedantic -Wshadow
    $<$<BOOL:${ENGINE_WARNINGS_AS_ERRORS}>:-Werror>)
endif()

# C++26 is requested per target through engine_core (cxx_std_26), not globally,
# so third-party code such as bgfx keeps the standard it was written for.
function(engine_target_defaults target)
  get_target_property(_type ${target} TYPE)
  if(_type STREQUAL "INTERFACE_LIBRARY")
    return()
  endif()
  set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF)
  target_link_libraries(${target} PRIVATE engine_warnings)
endfunction()
