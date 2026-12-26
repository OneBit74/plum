# SPDX-License-Identifier: MPL-2.0
# The bundle and the disk image plum_package makes with PLUM's SDK for macOS: built with this
# machine's compiler, since only the packaging is looked at. cmake -P with PLUM_SOURCE_DIR,
# WORK_DIR, GENERATOR, CXX_COMPILER.
if("$ENV{HOME}" STREQUAL "/homeless-shelter")
  message(STATUS "skipped: `nix build` may have no disk images")
  return()
endif()
file(REMOVE_RECURSE "${WORK_DIR}")
set(title "Pens & <Paper>")  # what a property list has to escape
execute_process(COMMAND ${CMAKE_COMMAND} -S "${PLUM_SOURCE_DIR}/tests/program" -B "${WORK_DIR}/build" -G "${GENERATOR}"
  "-DCMAKE_CXX_COMPILER=${CXX_COMPILER}" "-DPLUM_SOURCE_DIR=${PLUM_SOURCE_DIR}" -DPLUM_MACOS_SDK=ON
  "-DPROGRAM_TITLE=${title}" -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0 -DCMAKE_BUILD_TYPE=Release COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND ${CMAKE_COMMAND} --build "${WORK_DIR}/build" COMMAND_ERROR_IS_FATAL ANY)

function(expect_output expected)
  execute_process(COMMAND ${ARGN} OUTPUT_VARIABLE output OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
  if(NOT output STREQUAL expected)
    list(JOIN ARGN " " command)
    message(FATAL_ERROR "${command}\nsays \"${output}\", expected \"${expected}\"")
  endif()
endfunction()

# In the build directory: a program as on the other systems, its assets beside it.
expect_output("assets" "${WORK_DIR}/build/my_program" where)
if(NOT EXISTS "${WORK_DIR}/build/assets/images/rope.png")
  message(FATAL_ERROR "the assets are not beside the built program")
endif()

function(check_bundle bundle)
  set(contents "${bundle}/Contents")
  foreach(entry "CFBundleName=${title}" CFBundleIdentifier=my-program CFBundleExecutable=my_program
      CFBundleShortVersionString=1.2.3 CFBundleIconFile=icon LSMinimumSystemVersion=14.0)
    string(REGEX MATCH "^([^=]+)=(.*)$" matched "${entry}")
    expect_output("${CMAKE_MATCH_2}" /usr/bin/plutil -extract "${CMAKE_MATCH_1}" raw "${contents}/Info.plist")
  endforeach()
  foreach(file Resources/icon.icns Resources/assets/images/density@2x.png MacOS/assets/images/rope.png)
    if(NOT EXISTS "${contents}/${file}")
      message(FATAL_ERROR "the bundle has no ${file}")
    endif()
  endforeach()
  execute_process(COMMAND /usr/bin/codesign --verify --strict --deep "${bundle}" COMMAND_ERROR_IS_FATAL ANY)
  expect_output("my-program" "${contents}/MacOS/my_program")
endfunction()

# Twice: the second time over a bundle that is signed.
foreach(time first second)
  execute_process(COMMAND ${CMAKE_COMMAND} --install "${WORK_DIR}/build" --prefix "${WORK_DIR}/prefix"
    COMMAND_ERROR_IS_FATAL ANY)
endforeach()
file(GLOB installed RELATIVE "${WORK_DIR}/prefix" "${WORK_DIR}/prefix/*")
if(NOT installed STREQUAL "${title}.app")
  message(FATAL_ERROR "installed was ${installed}, not the bundle alone")
endif()
check_bundle("${WORK_DIR}/prefix/${title}.app")

# What people get.
execute_process(COMMAND "${CMAKE_CPACK_COMMAND}" WORKING_DIRECTORY "${WORK_DIR}/build" COMMAND_ERROR_IS_FATAL ANY)
file(GLOB image "${WORK_DIR}/build/packages/my-program-1.2.3-macos-*.dmg")
set(mounted "${WORK_DIR}/mounted")
file(MAKE_DIRECTORY "${mounted}")
execute_process(COMMAND /usr/bin/hdiutil attach -readonly -nobrowse -noautoopen -mountpoint "${mounted}" "${image}"
  OUTPUT_QUIET COMMAND_ERROR_IS_FATAL ANY)
file(COPY "${mounted}/${title}.app" DESTINATION "${WORK_DIR}/copied")
file(READ_SYMLINK "${mounted}/Applications" applications)
execute_process(COMMAND /usr/bin/hdiutil detach -force "${mounted}" OUTPUT_QUIET COMMAND_ERROR_IS_FATAL ANY)
if(NOT applications STREQUAL "/Applications")
  message(FATAL_ERROR "the disk image has no link to /Applications")
endif()
check_bundle("${WORK_DIR}/copied/${title}.app")
