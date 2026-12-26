# SPDX-License-Identifier: MPL-2.0
# Signs a program's disk image and has Apple check it ("notarize"). Run by cpack after the image
# (CPACK_POST_BUILD_SCRIPTS) when the project called plum_sign_mac_app with NOTARY_PROFILE.
# CPACK_PLUM_TOOLS: where codesign and xcrun are, for the test.
if(NOT CPACK_PLUM_TOOLS)
  set(CPACK_PLUM_TOOLS /usr/bin)
endif()
foreach(image IN LISTS CPACK_PACKAGE_FILES)
  message(STATUS "Sending ${image} to Apple's notary service (takes minutes)")
  execute_process(COMMAND "${CPACK_PLUM_TOOLS}/codesign" --sign "${CPACK_PLUM_SIGN_IDENTITY}" --timestamp "${image}"
    COMMAND_ERROR_IS_FATAL ANY)
  # It ends without an error for a program that was refused, too: the word counts.
  execute_process(COMMAND "${CPACK_PLUM_TOOLS}/xcrun" notarytool submit "${image}"
    --keychain-profile "${CPACK_PLUM_NOTARY_PROFILE}" --wait
    OUTPUT_VARIABLE answer ECHO_OUTPUT_VARIABLE COMMAND_ERROR_IS_FATAL ANY)
  if(NOT answer MATCHES "status: Accepted")
    message(FATAL_ERROR "Apple did not accept ${image}: xcrun notarytool log <id above> "
      "--keychain-profile ${CPACK_PLUM_NOTARY_PROFILE} says why")
  endif()
  execute_process(COMMAND "${CPACK_PLUM_TOOLS}/xcrun" stapler staple "${image}" COMMAND_ERROR_IS_FATAL ANY)
endforeach()
