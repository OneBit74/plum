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
  execute_process(COMMAND /usr/bin/codesign --verify --strict --deep "${bundle}" RESULT_VARIABLE unsigned ERROR_QUIET)
  if(signed AND unsigned)
    message(FATAL_ERROR "the signature of ${bundle} is not valid")
  elseif(NOT signed AND EXISTS "${contents}/_CodeSignature")
    message(FATAL_ERROR "${bundle} was signed without being asked to")
  endif()
  expect_output("my-program" "${contents}/MacOS/my_program")
endfunction()

# Not signed, then (over the same files, twice) as plum_sign_mac_app does it.
foreach(signed OFF ON ON)
  execute_process(COMMAND ${CMAKE_COMMAND} "-DSIGN=${signed}" "${WORK_DIR}/build" OUTPUT_QUIET COMMAND_ERROR_IS_FATAL ANY)
  execute_process(COMMAND ${CMAKE_COMMAND} --install "${WORK_DIR}/build" --prefix "${WORK_DIR}/prefix"
    COMMAND_ERROR_IS_FATAL ANY)
  file(GLOB installed RELATIVE "${WORK_DIR}/prefix" "${WORK_DIR}/prefix/*")
  if(NOT installed STREQUAL "${title}.app")
    message(FATAL_ERROR "installed was ${installed}, not the bundle alone")
  endif()
  check_bundle("${WORK_DIR}/prefix/${title}.app")
endforeach()

# What people get, by default not signed (cpack strips the program, which must still start).
set(signed OFF)
execute_process(COMMAND ${CMAKE_COMMAND} -DSIGN=OFF "${WORK_DIR}/build" OUTPUT_QUIET COMMAND_ERROR_IS_FATAL ANY)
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

# Notarizing, with tools that only write down what they are asked: Apple's need an account.
set(tools "${WORK_DIR}/tools")
foreach(tool codesign xcrun)
  file(WRITE "${tools}/${tool}" "#!/bin/sh\necho \"${tool} $*\" >>\"${tools}/calls\"\necho \"  status: $(cat '${tools}/status')\"\n")
  file(CHMOD "${tools}/${tool}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
endforeach()
foreach(status Accepted Invalid)
  file(WRITE "${tools}/status" "${status}")
  file(WRITE "${tools}/calls" "")
  execute_process(COMMAND ${CMAKE_COMMAND} "-DCPACK_PLUM_TOOLS=${tools}" "-DCPACK_PACKAGE_FILES=my app.dmg"
    "-DCPACK_PLUM_SIGN_IDENTITY=Ada (1)" -DCPACK_PLUM_NOTARY_PROFILE=ada -P "${PLUM_SOURCE_DIR}/cmake/PlumNotarize.cmake"
    RESULT_VARIABLE result OUTPUT_QUIET ERROR_QUIET)
  file(READ "${tools}/calls" calls)
  set(expected "codesign --sign Ada (1) --timestamp my app.dmg
xcrun notarytool submit my app.dmg --keychain-profile ada --wait\n")
  if(status STREQUAL "Accepted")
    string(APPEND expected "xcrun stapler staple my app.dmg\n")
  endif()
  if(NOT calls STREQUAL expected OR (status STREQUAL "Accepted" AND NOT result EQUAL 0)
      OR (status STREQUAL "Invalid" AND result EQUAL 0))
    message(FATAL_ERROR "notarizing, answer ${status}: result ${result}, calls\n${calls}expected\n${expected}")
  endif()
endforeach()
