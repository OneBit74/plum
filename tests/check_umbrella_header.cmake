# SPDX-License-Identifier: MPL-2.0
# plum/plum.hpp includes every public header but those named here: a new one belongs in one of
# the two.
#   cmake -DROOT=<repository> -P tests/check_umbrella_header.cmake
set(left_out
  plum/ecs/advanced.hpp plum/dev/inspector_parts.hpp  # no compatibility promise
  plum/ecs/linked.hpp plum/core/slot_map.hpp plum/core/profiling.hpp  # the engine's own
  plum/testing/test_renderer.hpp plum/testing/test_ui.hpp  # tests only (Plum::testing)
  plum/ecs/ui_test.hpp plum/render/null_renderer.hpp  # tests only
  plum/render/embedded_renderer.hpp)  # programs with a bgfx of their own
file(READ ${ROOT}/plum/app/include/plum/plum.hpp umbrella)
file(GLOB headers ${ROOT}/plum/*/include/plum/*/*.hpp)
set(wrong "")
set(checked 0)
foreach(header IN LISTS headers)
  string(REGEX REPLACE "^.*/include/" "" name "${header}")
  if(name MATCHES "^plum/text/")
    continue()
  endif()
  math(EXPR checked "${checked} + 1")
  string(FIND "${umbrella}" "#include \"${name}\"" at)
  if(at EQUAL -1 AND NOT name IN_LIST left_out)
    string(APPEND wrong "  ${name} is neither in plum/plum.hpp nor left out in tests/check_umbrella_header.cmake\n")
  elseif(NOT at EQUAL -1 AND name IN_LIST left_out)
    string(APPEND wrong "  ${name} is in plum/plum.hpp and in the list of what is left out\n")
  endif()
endforeach()
if(checked LESS 50)
  message(FATAL_ERROR "only ${checked} headers found in '${ROOT}/plum'")
endif()
if(wrong)
  message(FATAL_ERROR "${wrong}")
endif()
