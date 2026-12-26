# SPDX-License-Identifier: MPL-2.0
# Libraries of widgets, and what programs take over from those they link (PlumApp.cmake).

# plum_widget_library(<target> [NAME <name>] [ALIAS <Namespace::name>] [PLUM <version>]
#                     [ASSETS <directory>] [NOTICES <file>...])
#
# Makes <target>, a library, one that programs using PLUM can link, as source (add_subdirectory,
# FetchContent): it links Plum::ecs and passes on its directory include/, if there is one. More
# modules of PLUM it links itself. Template files and shaders: plum_add_templates and
# plum_add_shaders, as for programs.
#
# NAME: what sets its names apart from those of other libraries, in small letters: default is
# the target's name with "-" for "_". Its assets are below a directory of this name; its code
# puts it before the names of its templates, behaviors and materials ("acme-rating/Rating").
# ALIAS: the name programs link, with the author's name before it: Acme::rating.
# PLUM: the version it was written for; a program with a PLUM that does not fit it stops here.
# ASSETS: images and fonts. Programs that call plum_add_assets get them: "star.png" in it is
# "<name>/star.png" for the code. A file of that path in the program's own assets wins.
# NOTICES: licence texts programs have to pass on; plum_package installs them. Default: the
# LICENSE file next to the CMakeLists.txt, if there is one.
function(plum_widget_library target)
  cmake_parse_arguments(PARSE_ARGV 1 arg "" "NAME;ALIAS;PLUM;ASSETS" "NOTICES")
  if(arg_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "plum_widget_library: unknown arguments ${arg_UNPARSED_ARGUMENTS}")
  endif()
  get_target_property(type ${target} TYPE)
  if(type STREQUAL "EXECUTABLE")
    message(FATAL_ERROR "plum_widget_library: ${target} is a program, not a library")
  endif()
  set(name "${arg_NAME}")
  if(NOT name)
    string(TOLOWER "${target}" name)
    string(REPLACE "_" "-" name "${name}")
  endif()
  if(NOT name MATCHES "^[a-z0-9][a-z0-9-]*$")
    message(FATAL_ERROR "plum_widget_library: \"${name}\" is no name (small letters, digits, -): pass NAME")
  endif()
  get_property(version GLOBAL PROPERTY PLUM_VERSION)
  if(arg_PLUM AND version)
    # As find_package(Plum) decides: until 1.0 every minor version may change the API.
    string(REGEX MATCH "^0\\.[0-9]+|^[0-9]+" wanted "${arg_PLUM}")
    string(REGEX MATCH "^0\\.[0-9]+|^[0-9]+" given "${version}")
    if(NOT wanted STREQUAL given OR version VERSION_LESS arg_PLUM)
      message(FATAL_ERROR "${name} is written for PLUM ${arg_PLUM}, this is PLUM ${version}: take a version of ${name} that fits it")
    endif()
  endif()

  set(scope PUBLIC)
  if(type STREQUAL "INTERFACE_LIBRARY")
    set(scope INTERFACE)
  endif()
  if(IS_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_include_directories(${target} ${scope} "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>")
  endif()
  target_link_libraries(${target} ${scope} Plum::ecs)
  if(arg_ALIAS)
    add_library(${arg_ALIAS} ALIAS ${target})
  endif()

  set(assets "")
  if(arg_ASSETS)
    get_filename_component(assets "${arg_ASSETS}" ABSOLUTE)
    if(NOT IS_DIRECTORY "${assets}")
      message(FATAL_ERROR "plum_widget_library: no directory ${assets}")
    endif()
  endif()
  if(NOT arg_NOTICES AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
    set(arg_NOTICES LICENSE)
  endif()
  set(notices "")
  foreach(file IN LISTS arg_NOTICES)
    get_filename_component(file "${file}" ABSOLUTE)
    if(NOT EXISTS "${file}")
      message(FATAL_ERROR "plum_widget_library: no file ${file}")
    endif()
    list(APPEND notices "${file}")
  endforeach()
  set_target_properties(${target} PROPERTIES PLUM_LIBRARY "${name}" PLUM_LIBRARY_ASSETS "${assets}" PLUM_LIBRARY_NOTICES "${notices}")
endfunction()

# The targets of plum_widget_library that <target> links, directly or through others.
function(_plum_linked_libraries target result)
  set(found "")
  set(seen "")
  set(waiting ${target})
  while(waiting)
    list(POP_FRONT waiting next)
    # Of generator expressions only those that CMake itself puts around private links.
    string(REGEX REPLACE "^\\$<(LINK_ONLY|BUILD_INTERFACE):(.*)>$" "\\2" next "${next}")
    if(NOT TARGET "${next}")
      continue()
    endif()
    get_target_property(aliased ${next} ALIASED_TARGET)
    if(aliased)
      set(next ${aliased})
    endif()
    if(next IN_LIST seen)
      continue()
    endif()
    list(APPEND seen ${next})
    get_target_property(name ${next} PLUM_LIBRARY)
    if(name)
      list(APPEND found ${next})
    endif()
    get_target_property(type ${next} TYPE)
    get_target_property(imported ${next} IMPORTED)
    foreach(property LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
      if(property STREQUAL "LINK_LIBRARIES" AND (imported OR type STREQUAL "INTERFACE_LIBRARY"))
        continue()
      endif()
      get_target_property(links ${next} ${property})
      if(links)
        list(APPEND waiting ${links})
      endif()
    endforeach()
  endwhile()
  set(${result} "${found}" PARENT_SCOPE)
endfunction()

# plum_program, plum_add_assets and plum_package call this: at the end of the program's
# CMakeLists.txt, when it is known what it links, _plum_take_libraries runs, once.
function(_plum_take_libraries_later target)
  get_target_property(waiting ${target} PLUM_TAKES_LIBRARIES)
  if(NOT waiting)
    set_target_properties(${target} PROPERTIES PLUM_TAKES_LIBRARIES ON)
    cmake_language(EVAL CODE "cmake_language(DEFER CALL _plum_take_libraries [[${target}]])")
    cmake_language(EVAL CODE "cmake_language(DEFER DIRECTORY [[${CMAKE_SOURCE_DIR}]] CALL _plum_check_libraries [[${target}]])")
  endif()
endfunction()

# At the end of the whole project: a library whose directory is added after the program's was
# no target yet when the program took its files, and only that directory can add them.
function(_plum_check_libraries target)
  _plum_linked_libraries(${target} libraries)
  get_target_property(taken ${target} PLUM_TAKEN_LIBRARIES)
  foreach(library IN LISTS libraries)
    if(NOT library IN_LIST taken)
      message(FATAL_ERROR "${target} links ${library}, which is added after it: move the add_subdirectory (or FetchContent) of ${library} before that of ${target}, so that ${target} gets its assets and notices")
    endif()
  endforeach()
endfunction()

function(_plum_take_libraries target)
  _plum_linked_libraries(${target} libraries)
  set_target_properties(${target} PROPERTIES PLUM_TAKEN_LIBRARIES "${libraries}")
  set(names "")
  set(generated "")
  foreach(property PLUM_HAS_ASSETS PLUM_HAS_OWN_ASSETS PLUM_ASSETS_DESTINATION PLUM_NOTICES_DESTINATION PLUM_COMPONENT)
    get_target_property(${property} ${target} ${property})
    if(NOT ${property})
      set(${property} "")
    endif()
  endforeach()
  foreach(library IN LISTS libraries)
    get_target_property(name ${library} PLUM_LIBRARY)
    get_target_property(assets ${library} PLUM_LIBRARY_ASSETS)
    get_target_property(notices ${library} PLUM_LIBRARY_NOTICES)
    if(name IN_LIST names)
      message(FATAL_ERROR "${target} links two libraries with the name ${name} (plum_widget_library)")
    endif()
    list(APPEND names "${name}")
    list(LENGTH names count)
    if(notices AND PLUM_NOTICES_DESTINATION)
      install(FILES ${notices} DESTINATION "${PLUM_NOTICES_DESTINATION}/${name}" ${PLUM_COMPONENT})
    endif()
    if(NOT assets)
      continue()
    endif()
    if(NOT PLUM_HAS_ASSETS)
      message(WARNING "${target} links ${name}, which has assets: call plum_add_assets(${target}) to get them")
      continue()
    endif()
    if(EMSCRIPTEN)
      target_link_options(${target} PRIVATE "--preload-file=${assets}@/assets/${name}")
    elseif(WIN32 OR PLUM_LINUX_PORTABLE OR PLUM_MACOS_SDK)
      add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${assets}" "$<TARGET_FILE_DIR:${target}>/assets/${name}")
    elseif(NOT PLUM_APP_ASSETS_DIR OR NOT (PLUM_HAS_OWN_ASSETS OR PLUM_ASSETS_DESTINATION))
      # Read where they are, so that a changed file shows while the program runs (dev::watchAssets).
      # PLUM_APP_ASSETS_DIR is where installed programs have theirs; a test with only its
      # libraries' assets is no such program and runs before anything is installed.
      string(APPEND generated "[[maybe_unused]] const bool kAdded${count} = plum::detail::addLibraryAssets(\"${name}\", R\"plum(${assets})plum\");\n")
    endif()
    if(PLUM_ASSETS_DESTINATION)
      install(DIRECTORY "${assets}/" DESTINATION "${PLUM_ASSETS_DESTINATION}/${name}" ${PLUM_COMPONENT})
    endif()
  endforeach()
  if(generated)
    set(source "${CMAKE_CURRENT_BINARY_DIR}/plum_assets/${target}_libraries.cpp")
    file(CONFIGURE OUTPUT "${source}" @ONLY CONTENT [[
// Generated by plum_add_assets (PlumLibrary.cmake): the assets of the libraries @target@ links.
#include "plum/assets/library_assets.hpp"

namespace {
@generated@}  // namespace
]])
    target_sources(${target} PRIVATE "${source}")
    target_link_libraries(${target} PRIVATE Plum::assets)
  endif()
endfunction()
