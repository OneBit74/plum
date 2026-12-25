# SPDX-License-Identifier: MPL-2.0
# What plum_widget_library refuses and warns about (cmake/PlumLibrary.cmake). What it does is
# seen in tests/package/library.
#   cmake -DPLUM_SOURCE_DIR=<repository> -DWORK_DIR=<directory> -DGENERATOR=<name>
#         -DCOMPILER=<C++ compiler> -P tests/check_widget_library.cmake
set(assets "ASSETS \"${PLUM_SOURCE_DIR}/widget-template/assets\"")
set(program "add_executable(app x.cpp)\nplum_program(app)\ntarget_link_libraries(app PRIVATE one two)\n")

# expect(<ok|error> <text in the output> <code>)
function(expect outcome text code)
  file(REMOVE_RECURSE "${WORK_DIR}")
  file(WRITE "${WORK_DIR}/x.cpp" "int main() {}\n")
  file(WRITE "${WORK_DIR}/CMakeLists.txt" "cmake_minimum_required(VERSION 3.28)
project(WidgetLibraryCheck LANGUAGES CXX)
set_property(GLOBAL PROPERTY PLUM_VERSION 0.2.1)
include(\"${PLUM_SOURCE_DIR}/cmake/PlumApp.cmake\")
foreach(library Plum_ecs Plum_assets one two)
  add_library(\${library} INTERFACE)
endforeach()
add_library(Plum::ecs ALIAS Plum_ecs)
add_library(Plum::assets ALIAS Plum_assets)
${code}")
  execute_process(COMMAND ${CMAKE_COMMAND} -S "${WORK_DIR}" -B "${WORK_DIR}/build" -G "${GENERATOR}" "-DCMAKE_CXX_COMPILER=${COMPILER}"
    OUTPUT_VARIABLE output ERROR_VARIABLE output RESULT_VARIABLE result)
  string(REGEX REPLACE "[ \n]+" " " output "${output}")
  string(FIND "${output}" "${text}" at)
  if(at EQUAL -1 OR (outcome STREQUAL "ok" AND NOT result EQUAL 0) OR (outcome STREQUAL "error" AND result EQUAL 0))
    message(SEND_ERROR "expected ${outcome} and \"${text}\" from\n${code}\ngot (${result}): ${output}")
  endif()
endfunction()

expect(ok "Generating done" "plum_widget_library(one PLUM 0.2)\nplum_widget_library(two PLUM 0.2.1)\n")
expect(error "one is written for PLUM 0.3, this is PLUM 0.2.1" "plum_widget_library(one PLUM 0.3)\n")
expect(error "one is written for PLUM 0.2.2" "plum_widget_library(one PLUM 0.2.2)\n")
expect(error "app links two libraries with the name same"
  "plum_widget_library(one NAME same)\nplum_widget_library(two NAME same)\n${program}")
expect(ok "app links one, which has assets: call plum_add_assets(app)" "plum_widget_library(one ${assets})\n${program}")
file(WRITE "${WORK_DIR}-late/CMakeLists.txt" "add_library(late INTERFACE)\nplum_widget_library(late)\n")
file(WRITE "${WORK_DIR}-app/x.cpp" "int main() {}\n")
file(WRITE "${WORK_DIR}-app/CMakeLists.txt" "add_executable(app x.cpp)\nplum_program(app)\ntarget_link_libraries(app PRIVATE late)\n")
set(late "add_subdirectory(\"${WORK_DIR}-late\" late)\n")
set(app "add_subdirectory(\"${WORK_DIR}-app\" app)\n")
expect(ok "Generating done" "${late}${app}")
expect(error "app links late, which is added after it" "${app}${late}")
expect(error "\"Bad.name\" is no name" "plum_widget_library(one NAME Bad.name)\n")
