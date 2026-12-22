# SPDX-License-Identifier: MPL-2.0
# Installs PLUM from a finished build into a prefix inside that build, then configures and
# builds tests/package (a separate project using find_package(Plum)) and runs its
# package_check. Run by ctest (test "package_consumer"); cmake -P with:
#   PLUM_BINARY_DIR   the build to install       PLUM_SOURCE_DIR  the source tree
#   WORK_DIR          scratch directory          CONFIG           the build's configuration
#   GENERATOR, CXX_COMPILER, PREFIX_PATH         as in the build, for the consumer project
#   DEPENDENCY_DIRS   "<package>_DIR=<dir>" entries for the dependencies' CMake packages
#   TOOLCHAIN_FILE    optional: the build's toolchain (the web: Emscripten's; Windows)
#   RELOCATABLE       optional: the package is for machines without nix, no path into its store
#   RUNNER            optional: what runs package_check (the web: node; Windows programs: Wine)
# Lists in PREFIX_PATH and DEPENDENCY_DIRS are separated by "|" (ctest splits arguments at ";").

foreach(var PLUM_BINARY_DIR PLUM_SOURCE_DIR WORK_DIR GENERATOR)
  if(NOT DEFINED ${var} OR "${${var}}" STREQUAL "")
    message(FATAL_ERROR "check_package.cmake: ${var} is not set")
  endif()
endforeach()

function(run what)
  execute_process(COMMAND ${ARGN} RESULT_VARIABLE result)
  if(NOT result EQUAL 0)
    message(FATAL_ERROR "${what} failed (${result})")
  endif()
endfunction()

set(prefix "${WORK_DIR}/prefix")
set(consumer "${WORK_DIR}/consumer")
file(REMOVE_RECURSE "${prefix}" "${consumer}")

set(config_args)
if(CONFIG)
  set(config_args --config "${CONFIG}")
endif()
run("installing PLUM" ${CMAKE_COMMAND} --install "${PLUM_BINARY_DIR}" --prefix "${prefix}" ${config_args})

# Everything lands inside the prefix (absolute install directories would ignore --prefix).
file(GLOB_RECURSE installed_config "${prefix}/*/PlumConfig.cmake")
if(NOT installed_config)
  message(FATAL_ERROR "PlumConfig.cmake was not installed into ${prefix}")
endif()

# The licence texts a program using PLUM has to pass on: every one THIRD_PARTY.md names.
foreach(file LICENSE THIRD_PARTY.md licenses/MIT-0.txt)
  if(NOT EXISTS "${prefix}/share/doc/plum/${file}")
    message(FATAL_ERROR "share/doc/plum/${file} was not installed into ${prefix}")
  endif()
endforeach()
file(READ "${prefix}/share/doc/plum/THIRD_PARTY.md" third_party)
string(REGEX MATCHALL "`[A-Za-z0-9.-]+\\.txt`" license_texts "${third_party}")
if(NOT license_texts)
  message(FATAL_ERROR "THIRD_PARTY.md names no licence texts")
endif()
foreach(text IN LISTS license_texts)
  string(REPLACE "`" "" text "${text}")
  if(NOT EXISTS "${prefix}/share/doc/plum/licenses/${text}")
    message(FATAL_ERROR "THIRD_PARTY.md names ${text}, which is not in licenses/")
  endif()
endforeach()

# Nothing of the build tree may leak into the package: the consumer sees only the prefix.
file(GLOB_RECURSE config_files "${prefix}/*.cmake")
foreach(file IN LISTS config_files)
  file(READ "${file}" text)
  string(FIND "${text}" "${PLUM_BINARY_DIR}" at_build)
  string(FIND "${text}" "${PLUM_SOURCE_DIR}/plum" at_source)
  if(NOT at_build EQUAL -1 OR NOT at_source EQUAL -1)
    message(FATAL_ERROR "${file} refers to PLUM's build or source tree")
  endif()
  if(RELOCATABLE AND text MATCHES "/nix/store/[^\n]*")
    message(FATAL_ERROR "${file} refers to the nix store: ${CMAKE_MATCH_0}")
  endif()
endforeach()

set(dependency_args)
string(REPLACE "|" ";" dependency_dirs "${DEPENDENCY_DIRS}")
foreach(entry IN LISTS dependency_dirs)
  list(APPEND dependency_args "-D${entry}")
endforeach()
string(REPLACE "|" ";" prefix_path "${PREFIX_PATH}")
list(PREPEND prefix_path "${prefix}")

set(toolchain_args)
if(CXX_COMPILER AND NOT TOOLCHAIN_FILE)
  list(APPEND toolchain_args "-DCMAKE_CXX_COMPILER=${CXX_COMPILER}")
endif()
if(TOOLCHAIN_FILE)
  # A cross build (the web, Windows) finds packages below CMAKE_FIND_ROOT_PATH only.
  list(APPEND toolchain_args "-DCMAKE_TOOLCHAIN_FILE=${TOOLCHAIN_FILE}" "-DCMAKE_FIND_ROOT_PATH=${prefix}")
endif()

set(build_type)
if(CONFIG)
  set(build_type "-DCMAKE_BUILD_TYPE=${CONFIG}")
endif()
run("configuring the consumer project" ${CMAKE_COMMAND}
  -S "${PLUM_SOURCE_DIR}/tests/package" -B "${consumer}" -G "${GENERATOR}"
  "-DCMAKE_PREFIX_PATH=${prefix_path}"
  "-DPLUM_SOURCE_DIR=${PLUM_SOURCE_DIR}" ${build_type} ${toolchain_args} ${dependency_args})
run("building the consumer project" ${CMAKE_COMMAND} --build "${consumer}" ${config_args})

find_file(check NAMES package_check package_check.js package_check.exe PATHS "${consumer}" "${consumer}/${CONFIG}"
          NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH REQUIRED)
run("package_check" ${RUNNER} "${check}" "${PLUM_SOURCE_DIR}/assets/fonts/Inter-Regular.ttf")
