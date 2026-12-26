# SPDX-License-Identifier: MPL-2.0
# Programs as macOS wants them: a bundle, "<title>.app". Part of plum_package (PlumApp.cmake) in
# builds with PLUM's SDK for macOS. The bundle is made by the install rules; in the build
# directory the program stays an ordinary file.
#
#   My app.app/Contents/Info.plist
#                      MacOS/my_app           and assets, a link to the ones in Resources, so that
#                                             programDirectory() / PLUM_APP_ASSETS_DIR finds them
#                      Resources/icon.icns, assets/, doc/<name>/  (notices)

if(PLUM_MACOS_SDK)
  set(PLUM_CODESIGN_IDENTITY "-" CACHE STRING
    "who signs the program's bundle, a \"Developer ID Application: ...\" in the keychain; -: nobody (ad hoc)")
endif()

# _plum_install_mac_bundle(<target> <bundle> <title> <id> <install component>)
#
# The parts of <bundle> besides the program, its assets and its notices, and the signature.
function(_plum_install_mac_bundle target bundle title id component)
  set(directory "${CMAKE_CURRENT_BINARY_DIR}/plum_package/${target}")
  set(contents "${bundle}/Contents")
  file(MAKE_DIRECTORY "${directory}")

  set(entries)
  # A bundle identifier has no "_".
  string(REPLACE "_" "-" identifier "${id}")
  get_target_property(program ${target} OUTPUT_NAME)
  if(NOT program)
    set(program ${target})
  endif()
  set(version "${PROJECT_VERSION}")
  if(NOT version)
    set(version 0)
  endif()
  _plum_plist_entry(CFBundlePackageType APPL)
  _plum_plist_entry(CFBundleInfoDictionaryVersion 6.0)
  _plum_plist_entry(CFBundleName "${title}")
  _plum_plist_entry(CFBundleDisplayName "${title}")
  _plum_plist_entry(CFBundleIdentifier "${identifier}")
  _plum_plist_entry(CFBundleExecutable "${program}")
  _plum_plist_entry(CFBundleShortVersionString "${version}")
  _plum_plist_entry(CFBundleVersion "${version}")
  _plum_plist_entry(NSPrincipalClass NSApplication)
  if(CMAKE_OSX_DEPLOYMENT_TARGET)
    _plum_plist_entry(LSMinimumSystemVersion "${CMAKE_OSX_DEPLOYMENT_TARGET}")
  endif()
  _plum_mac_icon(${target} "${directory}" icon)
  if(icon)
    _plum_plist_entry(CFBundleIconFile icon)
    install(FILES "${icon}" DESTINATION "${contents}/Resources" ${component})
  endif()
  set(plist "<?xml version=\"1.0\" encoding=\"UTF-8\"?>
<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">
<plist version=\"1.0\">
<dict>
${entries}  <key>NSHighResolutionCapable</key>
  <true/>
</dict>
</plist>
")
  file(CONFIGURE OUTPUT "${directory}/Info.plist" CONTENT "@plist@" @ONLY)
  install(FILES "${directory}/Info.plist" DESTINATION "${contents}" ${component})

  # At the end of the CMakeLists.txt, after the files of the libraries (_plum_take_libraries): the
  # signature covers everything in the bundle.
  cmake_language(EVAL CODE
    "cmake_language(DEFER CALL _plum_finish_mac_bundle [[${target}]] [[${bundle}]] [[${component}]])")
endfunction()

# Adds a key with a text to `entries` of the caller.
function(_plum_plist_entry key value)
  string(REPLACE "&" "&amp;" value "${value}")
  string(REPLACE "<" "&lt;" value "${value}")
  string(REPLACE ">" "&gt;" value "${value}")
  set(entries "${entries}  <key>${key}</key>\n  <string>${value}</string>\n" PARENT_SCOPE)
endfunction()

# The icon file for the PNG files of plum_program, or "" without one that fits.
function(_plum_mac_icon target directory result)
  set(${result} "" PARENT_SCOPE)
  get_target_property(images ${target} PLUM_ICONS)
  # A size in pixels is one in points on an ordinary screen, and half of it on a Retina one.
  set(names_16 16x16)
  set(names_32 32x32 16x16@2x)
  set(names_64 32x32@2x)
  set(names_128 128x128)
  set(names_256 256x256 128x128@2x)
  set(names_512 512x512 256x256@2x)
  set(names_1024 512x512@2x)
  set(iconset "${directory}/icon.iconset")
  file(REMOVE_RECURSE "${iconset}")
  set(found OFF)
  foreach(image IN LISTS images)
    if(NOT image MATCHES "\\.png$")
      continue()
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${image}")
    _plum_png_size("${image}" size)
    foreach(name IN LISTS names_${size})
      file(MAKE_DIRECTORY "${iconset}")
      file(COPY_FILE "${image}" "${iconset}/icon_${name}.png")
      set(found ON)
    endforeach()
  endforeach()
  if(NOT found)
    if(images)
      message(WARNING "plum_package: none of the icon's PNG files has a size macOS uses (16, 32, 64, 128, 256, 512, 1024)")
    endif()
    return()
  endif()
  execute_process(COMMAND /usr/bin/iconutil -c icns "${iconset}" -o "${directory}/icon.icns" COMMAND_ERROR_IS_FATAL ANY)
  set(${result} "${directory}/icon.icns" PARENT_SCOPE)
endfunction()

function(_plum_finish_mac_bundle target bundle component)
  get_target_property(has_assets ${target} PLUM_HAS_ASSETS)
  if(has_assets)
    # Only code may be in MacOS/, or the signature is refused; a link is fine.
    set(link "${CMAKE_CURRENT_BINARY_DIR}/plum_package/${target}/assets")
    file(CREATE_LINK "../Resources/assets" "${link}" SYMBOLIC)
    install(FILES "${link}" DESTINATION "${bundle}/Contents/MacOS" ${component})
  endif()
  set(options --force --sign "${PLUM_CODESIGN_IDENTITY}")
  if(NOT PLUM_CODESIGN_IDENTITY STREQUAL "-")
    list(APPEND options --options runtime --timestamp)  # what Apple's notary service asks for
  endif()
  list(JOIN options "]==] [==[" options)
  install(CODE "execute_process(COMMAND /usr/bin/codesign [==[${options}]==]
  \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${bundle}\" COMMAND_ERROR_IS_FATAL ANY)" ${component})
endfunction()
