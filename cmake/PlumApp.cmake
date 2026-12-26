# SPDX-License-Identifier: MPL-2.0
# CMake functions for programs using PLUM: icon and Windows settings, assets, packages. Part of
# the installed package (find_package(Plum)), like plum_add_templates (PlumTemplates.cmake).
include("${CMAKE_CURRENT_LIST_DIR}/PlumNotices.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/PlumLibrary.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/PlumMacBundle.cmake")

# plum_program(<target> [ICON <file or directory>...] [ID <id>] [WEB_PAGE <file>] [CONSOLE])
#
# Makes <target> a program with a window, as the desktop sees it. Call it before plum_package.
#
# ICON: PNG files, square and in several sizes (16, 32, 48 and 256 are a good set), and an SVG
# file if there is one; a directory stands for all of them in it.
# ID: the program's name for the desktop, the same in every version: it connects the program's
# windows with its .desktop file. Default: the target's name in small letters with "-" for
# "_". The code gets it as PLUM_APP_ID: plum::WindowConfig{.applicationId = PLUM_APP_ID}.
#
# On Windows the program opens no console window (its output still goes to the terminal that
# started it), contains the icon, and asks for UTF-8 as its code page, sharp windows on every
# monitor and the current look of the system's own controls. CONSOLE: a program for the
# terminal, which waits for it; no .desktop file is made for it either.
# On Linux plum_package installs the icon and a .desktop file, and with PLUM's SDK for macOS it
# makes a bundle with the icon. ID is the bundle's identifier; Apple wants "com.example.my-app".
# On the web (Emscripten) the program becomes a page, <target>.html, with WebGL 2 and memory that
# grows. WEB_PAGE: the HTML around it instead of PLUM's own, which is a canvas as large as the
# browser's window: Emscripten's "shell file", with @PLUM_APP_ID@ replaced. CONSOLE: no page.
# Elsewhere only PLUM_APP_ID is set.
function(plum_program target)
  cmake_parse_arguments(PARSE_ARGV 1 arg "CONSOLE" "ID;WEB_PAGE" "ICON")
  if(arg_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "plum_program: unknown arguments ${arg_UNPARSED_ARGUMENTS}")
  endif()
  set(id "${arg_ID}")
  if(NOT id)
    string(TOLOWER "${target}" id)
    string(REPLACE "_" "-" id "${id}")
  endif()
  if(NOT id MATCHES "^[A-Za-z0-9][A-Za-z0-9_.-]*$")
    message(FATAL_ERROR "plum_program: \"${id}\" is no ID (letters, digits, - _ .): pass ID")
  endif()

  set(images)
  foreach(icon IN LISTS arg_ICON)
    get_filename_component(icon "${icon}" ABSOLUTE)
    if(IS_DIRECTORY "${icon}")
      file(GLOB found CONFIGURE_DEPENDS "${icon}/*.png" "${icon}/*.svg")
      if(NOT found)
        message(FATAL_ERROR "plum_program: no .png or .svg in ${icon}")
      endif()
      list(APPEND images ${found})
    elseif(EXISTS "${icon}" AND icon MATCHES "\\.(png|svg)$")
      list(APPEND images "${icon}")
    else()
      message(FATAL_ERROR "plum_program: no PNG or SVG file ${icon}")
    endif()
  endforeach()
  set_target_properties(${target} PROPERTIES PLUM_APP_ID "${id}" PLUM_ICONS "${images}" PLUM_CONSOLE "${arg_CONSOLE}")
  target_compile_definitions(${target} PRIVATE PLUM_APP_ID="${id}")
  _plum_take_libraries_later(${target})
  if(EMSCRIPTEN AND NOT arg_CONSOLE)
    set(page "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/PlumWebPage.html")
    if(arg_WEB_PAGE)
      get_filename_component(page "${arg_WEB_PAGE}" ABSOLUTE)
    endif()
    set(PLUM_APP_ID "${id}")
    set(shell "${CMAKE_CURRENT_BINARY_DIR}/plum_program/${target}/page.html")
    configure_file("${page}" "${shell}" @ONLY)
    set_target_properties(${target} PROPERTIES SUFFIX ".html")
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${shell}")
    target_link_options(${target} PRIVATE -sALLOW_MEMORY_GROWTH=1 -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2
      "--shell-file=${shell}")
  endif()
  if(NOT WIN32)
    return()
  endif()

  if(NOT arg_CONSOLE)
    set_target_properties(${target} PROPERTIES WIN32_EXECUTABLE ON)
    target_sources(${target} PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/PlumWindowsConsole.cpp")
  endif()
  # Resources: 24 is RT_MANIFEST, 3 RT_ICON (one image; PNG as it is), 14 RT_GROUP_ICON (the
  # list of images). GLFW gives its windows the icon called GLFW_ICON, and Explorer shows it,
  # the only one.
  set(directory "${CMAKE_CURRENT_BINARY_DIR}/plum_program/${target}")
  set(manifest "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/PlumWindows.manifest")
  set(resources "1 24 \"${manifest}\"\n")
  set(entries)
  set(count 0)
  foreach(image IN LISTS images)
    if(NOT image MATCHES "\\.png$")
      continue()
    endif()
    _plum_png_size("${image}" size)
    if(size GREATER 256)
      continue()  # more than an icon can have
    endif()
    math(EXPR count "${count} + 1")
    file(SIZE "${image}" bytes)
    math(EXPR side "${size} % 256")          # 0 means 256
    math(EXPR sides "${side} * 256 + ${side}")  # two bytes: width, height
    string(APPEND resources "${count} 3 \"${image}\"\n")
    string(APPEND entries ",\n  ${sides}, 0, 1, 32, ${bytes}L, ${count}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${image}")  # for its size
  endforeach()
  if(count GREATER 0)
    string(APPEND resources "GLFW_ICON 14\n{\n  0, 1, ${count}${entries}\n}\n")
  endif()
  file(CONFIGURE OUTPUT "${directory}/program.rc" CONTENT "${resources}" @ONLY)
  # Called by hand: CMake would pass the target's C++ compile options on to the resource compiler.
  set(object "${directory}/program.rc.obj")
  add_custom_command(OUTPUT "${object}"
    COMMAND "${CMAKE_RC_COMPILER}" -O coff -i "${directory}/program.rc" -o "${object}"
    DEPENDS "${directory}/program.rc" "${manifest}" ${images}
    COMMENT "Icon and manifest of ${target}" VERBATIM)
  target_sources(${target} PRIVATE "${object}")
endfunction()

# The width of a square PNG file, from its header.
function(_plum_png_size file result)
  file(READ "${file}" header LIMIT 24 HEX)
  if(NOT header MATCHES "^89504e470d0a1a0a........49484452(........)(........)$")
    message(FATAL_ERROR "plum_program: ${file} is no PNG file")
  endif()
  if(NOT CMAKE_MATCH_1 STREQUAL CMAKE_MATCH_2)
    message(FATAL_ERROR "plum_program: the icon ${file} is not square")
  endif()
  math(EXPR size "0x${CMAKE_MATCH_1}")
  set(${result} "${size}" PARENT_SCOPE)
endfunction()

# The files of plum_add_assets with the ones that belong to them: name@2x.png beside name.png
# (IImageCache::load), or instead of it.
function(_plum_with_double_images result directory)
  set(files)
  foreach(file IN LISTS ARGN)
    set(doubled)
    if(file MATCHES "^(.+)(\\.[^./]+)$")
      set(doubled "${CMAKE_MATCH_1}@2x${CMAKE_MATCH_2}")
      if(NOT EXISTS "${directory}/${doubled}")
        set(doubled)
      endif()
    endif()
    if(NOT doubled OR EXISTS "${directory}/${file}")
      list(APPEND files "${file}")
    endif()
    list(APPEND files ${doubled})
  endforeach()
  list(REMOVE_DUPLICATES files)
  set(${result} "${files}" PARENT_SCOPE)
endfunction()

# plum_add_assets(<target> [<directory> [FILES <file>...]])
#
# Gives <target> the assets in <directory> (or only FILES, relative to it) and defines
# PLUM_APP_ASSETS_DIR for its code:
#
#   plum::AssetConfig{.root = plum::programDirectory() / PLUM_APP_ASSETS_DIR}
#
# An image in FILES brings its name@2x.png along. The assets of libraries that <target> links
# (plum_widget_library) come too, each library's below a directory of its name; without
# <directory> only those.
#
# On Windows, for portable Linux programs and with the SDK for macOS they are copied next to the
# program, on the web packed into the page's data; elsewhere the program reads <directory> itself. The CMake
# variable PLUM_APP_ASSETS_DIR overrides where it looks (a nix package: the installed copy).
function(plum_add_assets target)
  cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "FILES")
  list(POP_FRONT arg_UNPARSED_ARGUMENTS directory)
  if(arg_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "plum_add_assets: unknown arguments ${arg_UNPARSED_ARGUMENTS}")
  endif()
  set(own_assets ON)
  if(NOT directory)
    set(own_assets OFF)
    set(directory "${CMAKE_CURRENT_BINARY_DIR}/plum_assets/none")
    file(MAKE_DIRECTORY "${directory}")
  endif()
  set_target_properties(${target} PROPERTIES PLUM_HAS_ASSETS ON PLUM_HAS_OWN_ASSETS ${own_assets})
  _plum_take_libraries_later(${target})
  get_filename_component(directory "${directory}" ABSOLUTE)
  if(NOT IS_DIRECTORY "${directory}")
    message(FATAL_ERROR "plum_add_assets: no directory ${directory}")
  endif()
  _plum_with_double_images(arg_FILES "${directory}" ${arg_FILES})
  set_target_properties(${target} PROPERTIES PLUM_ASSETS "${directory}" PLUM_ASSET_FILES "${arg_FILES}")

  if(EMSCRIPTEN)
    set(root "/assets")
    if(arg_FILES)
      foreach(file IN LISTS arg_FILES)
        # "@" separates the two paths; one in a name is written twice.
        string(REPLACE "@" "@@" file "${file}")
        target_link_options(${target} PRIVATE "--preload-file=${directory}/${file}@/assets/${file}")
      endforeach()
    else()
      target_link_options(${target} PRIVATE "--preload-file=${directory}@/assets")
    endif()
  elseif(WIN32 OR PLUM_LINUX_PORTABLE OR PLUM_MACOS_SDK)
    # The program runs on another machine than it was built on.
    set(root "assets")
    set(copy "$<TARGET_FILE_DIR:${target}>/assets")
    if(arg_FILES)
      foreach(file IN LISTS arg_FILES)
        get_filename_component(subdirectory "${file}" DIRECTORY)
        add_custom_command(TARGET ${target} POST_BUILD
          COMMAND ${CMAKE_COMMAND} -E make_directory "${copy}/${subdirectory}"
          COMMAND ${CMAKE_COMMAND} -E copy_if_different "${directory}/${file}" "${copy}/${file}")
      endforeach()
    else()
      add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${directory}" "${copy}")
    endif()
  else()
    set(root "${directory}")
  endif()
  if(PLUM_APP_ASSETS_DIR)
    set(root "${PLUM_APP_ASSETS_DIR}")
  endif()
  target_compile_definitions(${target} PRIVATE PLUM_APP_ASSETS_DIR="${root}")
endfunction()

# plum_package(<target> [NAME <name>] [DESCRIPTION <text>] [MAINTAINER <"Name <address>">]
#              [DEPENDS <Debian package>...] [TITLE <text>] [CATEGORIES <category>...])
#
# Installs the program with its assets (plum_add_assets), PLUM's licence and the notices of what
# is inside the program on this system (share/doc/<name>/plum; a project can append files to
# the list PLUM_NOTICES), and the assets and notices (share/doc/<name>/<library>) of the
# libraries it links (plum_widget_library). `cpack` in the build directory then makes, in
# packages/, for portable Linux programs, on Windows and with PLUM's SDK for macOS:
#   portable Linux  <name>-<version>-linux-<processor>.tar.gz and <name>_<version>_<arch>.deb
#   Windows         <name>-<version>-windows-<processor>.zip
#   macOS           <name>-<version>-macos-<processor>.dmg, for a program without a window .tar.gz
# Other builds only get the install rules: their programs need the libraries of the machine
# that built them. Call it once per project. NAME: default is the ID of plum_program, or the
# target's name with "-" for "_". The version is the project's. DEPENDS: what the .deb needs
# besides what PLUM does.
#
# Portable Linux programs with a window (plum_program) also get a .desktop file and their icon,
# so they are in the desktop's menu. TITLE: the name shown there (default: NAME). CATEGORIES:
# where in the menu, from the freedesktop.org menu specification (default: Utility).
# With the SDK for macOS they become a bundle, "<TITLE>.app" (PlumMacBundle.cmake). It is signed
# only if the project calls plum_sign_mac_app.
#
# EXTRA_COMPONENTS (PLUM's own build): only the program's install rules go into its package,
# and each of these install components gets an archive of its own.
function(plum_package target)
  cmake_parse_arguments(PARSE_ARGV 1 arg "" "NAME;DESCRIPTION;MAINTAINER;TITLE" "DEPENDS;CATEGORIES;EXTRA_COMPONENTS")
  if(arg_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "plum_package: unknown arguments ${arg_UNPARSED_ARGUMENTS}")
  endif()
  set(name "${arg_NAME}")
  get_target_property(id ${target} PLUM_APP_ID)
  if(NOT name AND id)
    set(name "${id}")
  endif()
  if(NOT name)
    string(TOLOWER "${target}" name)
    string(REPLACE "_" "-" name "${name}")
  endif()
  if(NOT name MATCHES "^[a-z0-9][a-z0-9+.-]+$")
    message(FATAL_ERROR "plum_package: \"${name}\" is no package name (small letters, digits, + - .): pass NAME")
  endif()
  set(component)
  if(arg_EXTRA_COMPONENTS)
    set(component COMPONENT "${name}")
  endif()

  get_target_property(console ${target} PLUM_CONSOLE)
  set(notices_directory "share/doc/${name}")
  set(bundle)
  # Portable Linux: program and assets in a directory of their own and a link in bin/, which
  # works unpacked anywhere and in /usr (programDirectory() follows the link).
  if(PLUM_LINUX_PORTABLE)
    set(program_directory "lib/${name}")
    set(assets_directory "lib/${name}/assets")
    set(link "${CMAKE_CURRENT_BINARY_DIR}/plum_package/${name}")
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/plum_package")
    get_target_property(output ${target} OUTPUT_NAME)
    if(NOT output)
      set(output ${target})
    endif()
    file(CREATE_LINK "../lib/${name}/${output}" "${link}" SYMBOLIC)
    install(FILES "${link}" DESTINATION bin ${component})
    if(id AND NOT console)
      _plum_install_desktop_entry()
    endif()
  elseif(PLUM_MACOS_SDK AND id AND NOT console)
    set(title "${arg_TITLE}")
    if(NOT title)
      set(title "${name}")
    endif()
    string(REGEX REPLACE "[/:;\\\n]" "-" bundle "${title}.app")  # a file name, and one CMake can install
    set(program_directory "${bundle}/Contents/MacOS")
    set(assets_directory "${bundle}/Contents/Resources/assets")
    set(notices_directory "${bundle}/Contents/Resources/doc/${name}")
    _plum_install_mac_bundle(${target} "${bundle}" "${title}" "${id}" "${component}")
  elseif(WIN32 OR PLUM_MACOS_SDK)
    set(program_directory bin)
    set(assets_directory bin/assets)
  else()
    set(program_directory bin)
    set(assets_directory "share/${target}/assets")
  endif()
  install(TARGETS ${target} RUNTIME DESTINATION "${program_directory}" ${component})
  get_target_property(assets ${target} PLUM_ASSETS)
  if(assets)
    get_target_property(files ${target} PLUM_ASSET_FILES)
    if(files)
      foreach(file IN LISTS files)
        get_filename_component(subdirectory "${file}" DIRECTORY)
        install(FILES "${assets}/${file}" DESTINATION "${assets_directory}/${subdirectory}" ${component})
      endforeach()
    else()
      install(DIRECTORY "${assets}/" DESTINATION "${assets_directory}" ${component})
    endif()
  endif()

  # What the libraries it links have (PlumLibrary.cmake).
  set_target_properties(${target} PROPERTIES PLUM_ASSETS_DESTINATION "${assets_directory}"
    PLUM_NOTICES_DESTINATION "${notices_directory}" PLUM_COMPONENT "${component}")
  _plum_take_libraries_later(${target})

  # PLUM's licence and the notices of the libraries inside the program (PlumNotices.cmake).
  plum_install_notices("${PLUM_NOTICES}" "${notices_directory}/plum" ${component})
  if(NOT PLUM_LINUX_PORTABLE AND NOT WIN32 AND NOT PLUM_MACOS_SDK)
    return()
  endif()
  if(NOT PROJECT_IS_TOP_LEVEL)
    return()  # cpack packs the project that is built, not one inside it
  endif()

  if(WIN32)
    set(system windows)
    set(CPACK_GENERATOR ZIP)
  elseif(APPLE)
    set(system macos)
    set(CPACK_GENERATOR TGZ)
    if(bundle AND NOT arg_EXTRA_COMPONENTS)
      set(CPACK_GENERATOR DragNDrop)  # a disk image with the program and a link to /Applications
      set(CPACK_DMG_VOLUME_NAME "${title}")
      get_target_property(profile ${target} PLUM_NOTARY_PROFILE)
      if(profile)
        get_target_property(CPACK_PLUM_SIGN_IDENTITY ${target} PLUM_SIGN_IDENTITY)
        set(CPACK_PLUM_NOTARY_PROFILE "${profile}")
        set(CPACK_POST_BUILD_SCRIPTS "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/PlumNotarize.cmake")
      endif()
    endif()
  else()
    set(system linux)
    set(CPACK_GENERATOR TGZ)
  endif()
  string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" processor)
  set(suffix "${PROJECT_VERSION}-${system}-${processor}")
  set(CPACK_PACKAGE_NAME "${name}")
  set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
  set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${arg_DESCRIPTION}")
  if(NOT arg_DESCRIPTION)
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${name}")
  endif()
  set(CPACK_PACKAGE_FILE_NAME "${name}-${suffix}")
  set(CPACK_PACKAGE_DIRECTORY "${CMAKE_BINARY_DIR}/packages")
  set(CPACK_STRIP_FILES ON)
  if(arg_EXTRA_COMPONENTS)
    set(CPACK_COMPONENTS_ALL ${name} ${arg_EXTRA_COMPONENTS})
    if(APPLE)
      set(CPACK_COMPONENTS_ALL ${arg_EXTRA_COMPONENTS})  # the sandbox is for people who build PLUM
    endif()
    set(CPACK_COMPONENTS_GROUPING IGNORE)
    set(CPACK_ARCHIVE_COMPONENT_INSTALL ON)
    set(CPACK_COMPONENT_INCLUDE_TOPLEVEL_DIRECTORY ON)  # unpacks into one directory
    foreach(part IN LISTS CPACK_COMPONENTS_ALL)
      string(TOUPPER "${part}" upper)
      set(CPACK_ARCHIVE_${upper}_FILE_NAME "${part}-${suffix}")
    endforeach()
    # The directory in the archives, the same in all of them.
    string(TOLOWER "${PROJECT_NAME}-${suffix}" CPACK_PACKAGE_FILE_NAME)
    set(CPACK_PLUM_COMPONENT "${name}")
  endif()

  if(PLUM_LINUX_PORTABLE)
    set(CPACK_POST_BUILD_SCRIPTS "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/PlumDeb.cmake")
    set(CPACK_PLUM_BINARY_DIR "${CMAKE_BINARY_DIR}")
    set(CPACK_PLUM_PROGRAM "usr/${program_directory}/${output}")
    set(CPACK_PLUM_READELF "${CMAKE_READELF}")
    set(CPACK_PLUM_DEB_MAINTAINER "${arg_MAINTAINER}")
    if(processor STREQUAL "aarch64")
      set(CPACK_PLUM_DEB_ARCHITECTURE arm64)
    else()
      set(CPACK_PLUM_DEB_ARCHITECTURE amd64)
    endif()
    # Written by hand: dpkg-shlibdeps exists on Debian only and does not see what GLFW and
    # bgfx load at run time (the libraries after libgl1). PlumDeb.cmake adds the C library.
    set(depends libgcc-s1 libx11-6 libgl1 libegl1 libxcursor1 libxext6 libxi6 libxinerama1 libxrandr2
      libxrender1 libxxf86vm1 libx11-xcb1 ${arg_DEPENDS})
    list(JOIN depends ", " CPACK_PLUM_DEB_DEPENDS)
    set(CPACK_PLUM_DEB_RECOMMENDS "libvulkan1, mesa-vulkan-drivers")
  endif()
  include(CPack)
endfunction()

# The rest of plum_package for the desktop's menu, with its variables.
macro(_plum_install_desktop_entry)
  set(title "${arg_TITLE}")
  if(NOT title)
    set(title "${name}")
  endif()
  set(categories "${arg_CATEGORIES}")
  if(NOT categories)
    set(categories Utility)
  endif()
  foreach(text IN ITEMS "${title}" "${arg_DESCRIPTION}")
    if(text MATCHES "[\\\n]")
      message(FATAL_ERROR "plum_package: TITLE and DESCRIPTION are one line without backslashes: ${text}")
    endif()
  endforeach()
  # The file is called like the windows' class (StartupWMClass, WindowConfig::applicationId):
  # desktops use one or the other to find the icon of a window.
  set(entry "[Desktop Entry]\nType=Application\nName=${title}\n")
  if(arg_DESCRIPTION)
    string(APPEND entry "Comment=${arg_DESCRIPTION}\n")
  endif()
  string(APPEND entry "Exec=${name}\n")
  get_target_property(images ${target} PLUM_ICONS)
  if(images)
    string(APPEND entry "Icon=${id}\n")
  endif()
  list(JOIN categories ";" joined)
  string(APPEND entry "Categories=${joined};\nTerminal=false\nStartupWMClass=${id}\n")
  file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/plum_package/${id}.desktop" "${entry}")
  install(FILES "${CMAKE_CURRENT_BINARY_DIR}/plum_package/${id}.desktop" DESTINATION share/applications ${component})
  foreach(image IN LISTS images)
    if(image MATCHES "\\.svg$")
      install(FILES "${image}" DESTINATION share/icons/hicolor/scalable/apps RENAME "${id}.svg" ${component})
    elseif(image)
      _plum_png_size("${image}" size)
      install(FILES "${image}" DESTINATION "share/icons/hicolor/${size}x${size}/apps" RENAME "${id}.png" ${component})
    endif()
  endforeach()
endmacro()
