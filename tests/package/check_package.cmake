# SPDX-License-Identifier: MPL-2.0
# Installs PLUM from a finished build into a prefix inside that build, then configures and
# builds tests/package (a separate project using find_package(Plum)) and runs its
# package_check and core_check. Run by ctest (test "package_consumer"); cmake -P with:
#   PLUM_BINARY_DIR   the build to install       PLUM_SOURCE_DIR  the source tree
#   WORK_DIR          scratch directory          CONFIG           the build's configuration
#   GENERATOR, CXX_COMPILER, PREFIX_PATH         as in the build, for the consumer project
#   DEPENDENCY_DIRS   "<package>_DIR=<dir>" entries for the dependencies' CMake packages
#   TOOLCHAIN_FILE    optional: the build's toolchain (the web: Emscripten's; Windows)
#   RELOCATABLE       optional: the package is for machines without nix, no path into its store
#   RUNNER            optional: what runs the two (the web: node; Windows programs: Wine)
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
file(REMOVE_RECURSE "${prefix}" "${consumer}" "${WORK_DIR}/program")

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

# The licence texts in a package: every one its THIRD_PARTY.md names, no others (but MIT-0, of
# the code people copy), and those of the options PLUM was built with.
file(STRINGS "${PLUM_BINARY_DIR}/plum/PlumConfig.cmake" options REGEX "^set\\(PLUM_(PROFILING|ACCESSKIT|CROSS_BUILT|MACOS_SDK) ")
function(check_notices directory for_package)
  foreach(file LICENSE THIRD_PARTY.md)
    if(NOT EXISTS "${directory}/${file}")
      message(FATAL_ERROR "${directory}/${file} was not installed")
    endif()
  endforeach()
  file(READ "${directory}/THIRD_PARTY.md" third_party)
  string(REGEX MATCHALL "`[A-Za-z0-9.-]+\\.txt`" named "${third_party}")
  list(TRANSFORM named REPLACE "`" "")
  list(REMOVE_DUPLICATES named)
  file(GLOB present RELATIVE "${directory}/licenses" "${directory}/licenses/*.txt")
  if(for_package)
    list(APPEND named MIT-0.txt)
  endif()
  set(needed bgfx-bx-bimg.txt freetype-FTL.txt flecs-bundled.txt ${named})
  if(options MATCHES "PLUM_ACCESSKIT (ON|TRUE|1)\\)")
    list(APPEND needed accesskit-MIT.txt accesskit-chromium.txt "accesskit-rust-[a-z]+\\.txt")
  endif()
  if(options MATCHES "PLUM_PROFILING (ON|TRUE|1)\\)")
    list(APPEND needed tracy.txt tracy-bundled.txt)
  endif()
  # macOS has its own libc++, the other systems' packages bring one.
  if(options MATCHES "PLUM_CROSS_BUILT (ON|TRUE|1)\\)" AND NOT options MATCHES "PLUM_MACOS_SDK \"ON\"\\)")
    list(APPEND needed llvm-runtimes.txt)
  endif()
  foreach(text IN LISTS needed)
    set(found "${present}")
    list(FILTER found INCLUDE REGEX "^${text}$")
    list(LENGTH found count)
    if(NOT count EQUAL 1)
      message(FATAL_ERROR "${directory}/licenses lacks ${text}, whose library is in the package")
    endif()
    file(SIZE "${directory}/licenses/${found}" size)
    if(size LESS 100)
      message(FATAL_ERROR "${directory}/licenses/${found} is empty")
    endif()
  endforeach()
  list(REMOVE_ITEM present ${named})
  if(present)
    message(FATAL_ERROR "${directory}/licenses has texts THIRD_PARTY.md does not name: ${present}")
  endif()
endfunction()
check_notices("${prefix}/share/doc/plum" ON)
# In that place only: the dependencies' own install rules must not add folders beside it.
file(GLOB strays "${prefix}/share/licen[cs]es")
if(strays)
  message(FATAL_ERROR "licences outside share/doc/plum: ${strays}")
endif()

# Every library the package carries (cross builds: the dependencies too) has a line there.
file(READ "${prefix}/share/doc/plum/THIRD_PARTY.md" third_party)
file(READ "${prefix}/share/doc/plum/licenses/index.json" index)
file(GLOB libraries RELATIVE "${prefix}/lib" "${prefix}/lib/*.a")
list(FILTER libraries EXCLUDE REGEX "^libplum_")
string(JSON count LENGTH "${index}" components)
math(EXPR last "${count} - 1")
foreach(library IN LISTS libraries)
  string(REGEX REPLACE "^lib(.*)\\.a$" "\\1" library "${library}")
  set(listed OFF)
  foreach(i RANGE ${last})
    string(JSON archives ERROR_VARIABLE none GET "${index}" components ${i} archives)
    string(JSON name GET "${index}" components ${i} name)
    string(FIND "${third_party}" "| ${name} |" at)
    if(NOT none AND archives MATCHES "\"${library}\"" AND NOT at EQUAL -1)
      set(listed ON)
    endif()
  endforeach()
  if(NOT listed)
    message(FATAL_ERROR "the package has lib${library}.a, but its THIRD_PARTY.md has no notice for it "
      "(licenses/index.json, \"archives\")")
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
set(configure_args -G "${GENERATOR}" "-DCMAKE_PREFIX_PATH=${prefix_path}" ${build_type} ${toolchain_args} ${dependency_args})
run("configuring the consumer project" ${CMAKE_COMMAND}
  -S "${PLUM_SOURCE_DIR}/tests/package" -B "${consumer}" "-DPLUM_SOURCE_DIR=${PLUM_SOURCE_DIR}" ${configure_args})
run("building the consumer project" ${CMAKE_COMMAND} --build "${consumer}" ${config_args})

find_file(check NAMES package_check package_check.js package_check.exe PATHS "${consumer}" "${consumer}/${CONFIG}"
          NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH REQUIRED)
run("package_check" ${RUNNER} "${check}" "${PLUM_SOURCE_DIR}/assets/fonts/Inter-Regular.ttf")

find_file(core_check NAMES core_check core_check.js core_check.exe PATHS "${consumer}" "${consumer}/${CONFIG}"
          NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH REQUIRED)
run("core_check" ${RUNNER} "${core_check}")

# The template for widget libraries (widget-template/) as a project of its own: gallery and test.
set(widgets "${WORK_DIR}/widgets")
file(REMOVE_RECURSE "${widgets}")
run("configuring widget-template" ${CMAKE_COMMAND} -S "${PLUM_SOURCE_DIR}/widget-template" -B "${widgets}" ${configure_args})
run("building widget-template" ${CMAKE_COMMAND} --build "${widgets}" ${config_args})
if(RUNNER)
  find_file(rating_test NAMES rating_test rating_test.js rating_test.exe PATHS "${widgets}" "${widgets}/${CONFIG}"
            NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH REQUIRED)
  get_filename_component(rating_test_directory "${rating_test}" DIRECTORY)
  run("the test of widget-template" ${RUNNER} "${rating_test}" WORKING_DIRECTORY "${rating_test_directory}")
else()
  run("the test of widget-template" ${CMAKE_CTEST_COMMAND} --test-dir "${widgets}" --output-on-failure --no-tests=error -C "${CONFIG}")
endif()

find_file(library_check NAMES library_check library_check.js library_check.exe PATHS "${consumer}/library" "${consumer}/library/${CONFIG}"
          NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH REQUIRED)
get_filename_component(library_check_directory "${library_check}" DIRECTORY)
execute_process(COMMAND ${RUNNER} "${library_check}" WORKING_DIRECTORY "${library_check_directory}" RESULT_VARIABLE result)
if(NOT result EQUAL 0)
  message(FATAL_ERROR "library_check failed (${result})")
endif()

# A program made with the package (template/, plum_package) passes the notices on, only its own.
run("installing the consumer project" ${CMAKE_COMMAND} --install "${consumer}" --prefix "${WORK_DIR}/program" ${config_args})
set(notices "${WORK_DIR}/program/share/doc/my-app/plum")
if(options MATCHES "PLUM_MACOS_SDK \"ON\"\\)")
  set(notices "${WORK_DIR}/program/My app.app/Contents/Resources/doc/my-app/plum")
endif()
check_notices("${notices}" OFF)
if(EXISTS "${notices}/licenses/bimg-encode.txt")
  message(FATAL_ERROR "the program has the notice of a library only PLUM's package carries")
endif()
# What the libraries it links bring: directly, and one through the other.
file(GLOB_RECURSE installed "${WORK_DIR}/program/*")
foreach(file my-widgets/star.png my-widgets/star@2x.png test-notes/icons/note.png fonts/Inter-Regular.ttf
        words-thai/thai.words words-thai/LICENSE.txt)
  set(found "${installed}")
  list(FILTER found INCLUDE REGEX "/assets/${file}$")
  if(NOT found AND NOT EXISTS "${consumer}/library/library_check.data")  # the web: packed into one file
    message(FATAL_ERROR "library_check was installed without its asset ${file}")
  endif()
endforeach()
if(NOT EXISTS "${WORK_DIR}/program/share/doc/library-check/test-notes/COPYING")
  message(FATAL_ERROR "library_check was installed without the notice of a library it links")
endif()
