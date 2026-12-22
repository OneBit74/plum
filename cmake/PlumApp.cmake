# SPDX-License-Identifier: MPL-2.0
# CMake functions for programs using PLUM: assets and packages. Part of the installed package
# (find_package(Plum)), like plum_add_templates (PlumTemplates.cmake).

# plum_add_assets(<target> <directory> [FILES <file>...])
#
# Gives <target> the assets in <directory> (or only FILES, relative to it) and defines
# PLUM_APP_ASSETS_DIR for its code:
#
#   plum::AssetConfig{.root = plum::programDirectory() / PLUM_APP_ASSETS_DIR}
#
# On Windows and for portable Linux programs they are copied next to the program, on the web
# packed into the page's data; elsewhere the program reads <directory> itself. The CMake
# variable PLUM_APP_ASSETS_DIR overrides where it looks (a nix package: the installed copy).
function(plum_add_assets target directory)
  cmake_parse_arguments(PARSE_ARGV 2 arg "" "" "FILES")
  if(arg_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "plum_add_assets: unknown arguments ${arg_UNPARSED_ARGUMENTS}")
  endif()
  get_filename_component(directory "${directory}" ABSOLUTE)
  if(NOT IS_DIRECTORY "${directory}")
    message(FATAL_ERROR "plum_add_assets: no directory ${directory}")
  endif()
  set_target_properties(${target} PROPERTIES PLUM_ASSETS "${directory}" PLUM_ASSET_FILES "${arg_FILES}")

  if(EMSCRIPTEN)
    set(root "/assets")
    if(arg_FILES)
      foreach(file IN LISTS arg_FILES)
        target_link_options(${target} PRIVATE "--preload-file=${directory}/${file}@/assets/${file}")
      endforeach()
    else()
      target_link_options(${target} PRIVATE "--preload-file=${directory}@/assets")
    endif()
  elseif(WIN32 OR PLUM_LINUX_PORTABLE)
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
#              [DEPENDS <Debian package>...])
#
# Installs the program with its assets (plum_add_assets) and, for portable Linux programs and
# on Windows, PLUM's licence and the notices of the libraries inside it. `cpack` in the build directory then
# makes, in packages/:
#   portable Linux  <name>-<version>-linux-<processor>.tar.gz and <name>_<version>_<arch>.deb
#   Windows         <name>-<version>-windows-<processor>.zip
# Other builds only get the install rules: their programs need the libraries of the machine
# that built them. Call it once per project. NAME: default is the target's name with "-" for
# "_". The version is the project's. DEPENDS: what the .deb needs besides what PLUM does.
#
# EXTRA_COMPONENTS (PLUM's own build): only the program's install rules go into its package,
# and each of these install components gets an archive of its own.
function(plum_package target)
  cmake_parse_arguments(PARSE_ARGV 1 arg "" "NAME;DESCRIPTION;MAINTAINER" "DEPENDS;EXTRA_COMPONENTS")
  if(arg_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "plum_package: unknown arguments ${arg_UNPARSED_ARGUMENTS}")
  endif()
  set(name "${arg_NAME}")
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
  elseif(WIN32)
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

  if(NOT PLUM_LINUX_PORTABLE AND NOT WIN32)
    return()
  endif()
  # PLUM's licence and the notices of the libraries inside the program (THIRD_PARTY.md).
  foreach(notice IN LISTS PLUM_NOTICES)
    if(IS_DIRECTORY "${notice}")
      install(DIRECTORY "${notice}" DESTINATION "share/doc/${name}/plum" ${component})
    elseif(EXISTS "${notice}")
      install(FILES "${notice}" DESTINATION "share/doc/${name}/plum" ${component})
    endif()
  endforeach()
  if(NOT PROJECT_IS_TOP_LEVEL)
    return()  # cpack packs the project that is built, not one inside it
  endif()

  if(WIN32)
    set(system windows)
    set(CPACK_GENERATOR ZIP)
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
