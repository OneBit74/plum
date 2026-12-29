# SPDX-License-Identifier: MPL-2.0
# The engine is optimized a little in debug builds too: the tests, which are not, spend their time
# in it (three times as long without), and it is a small part of what a build compiles. Not with GCC:
# in the dev shell it already gets -O2 (flake.nix).
if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND NOT MSVC)
  add_compile_options($<$<CONFIG:Debug>:-O1>)
endif()

add_subdirectory(core)
add_subdirectory(settings)
add_subdirectory(platform)
add_subdirectory(accessibility)
add_subdirectory(render)
add_subdirectory(text)
add_subdirectory(assets)
add_subdirectory(ecs)
add_subdirectory(app)
add_subdirectory(dev)
add_subdirectory(testing)

# Everything an application links: Plum::plum. Every module is also available as
# Plum::<module> (Plum::ecs, Plum::render_api, ...), the same names in this build (for
# add_subdirectory/FetchContent) as in the installed package.
add_library(plum INTERFACE)
target_link_libraries(plum INTERFACE plum_accessibility plum_app plum_assets plum_dev plum_ecs plum_platform plum_render)

set(PLUM_EXPORTED_TARGETS
  plum plum_core plum_settings plum_platform_api plum_platform plum_accessibility_api plum_accessibility
  plum_text plum_image plum_render_api plum_render_batching plum_render_pipelines plum_render plum_assets
  plum_ui_core plum_widgets plum_widgets_linked plum_templates plum_templates_linked plum_ecs plum_app plum_dev plum_testing)
foreach(target IN LISTS PLUM_EXPORTED_TARGETS)
  if(target STREQUAL "plum")
    set(export_name plum)
  else()
    string(REGEX REPLACE "^plum_" "" export_name ${target})
  endif()
  set_target_properties(${target} PROPERTIES EXPORT_NAME ${export_name})
  add_library(Plum::${export_name} ALIAS ${target})
endforeach()

# The installed package: libraries, headers, PlumConfig.cmake (find_package(Plum)). The
# web and Windows packages also carry their dependencies (cmake/cross-dependencies), the web
# one the accessibility JavaScript library too, so they are complete in one prefix.
if(PLUM_INSTALL)
  include(GNUInstallDirs)
  include(CMakePackageConfigHelpers)
  # Destinations relative to the prefix, so the package can be moved (and
  # `cmake --install --prefix` works): nix's CMake hook passes absolute directories inside
  # the prefix.
  foreach(kind LIBDIR INCLUDEDIR)
    set(PLUM_INSTALL_${kind} ${CMAKE_INSTALL_${kind}})
    if(IS_ABSOLUTE "${PLUM_INSTALL_${kind}}")
      file(RELATIVE_PATH relative "${CMAKE_INSTALL_PREFIX}" "${PLUM_INSTALL_${kind}}")
      if(NOT relative MATCHES "^\\.\\.")
        set(PLUM_INSTALL_${kind} ${relative})
      endif()
    endif()
  endforeach()
  set(PLUM_CMAKE_DIR ${PLUM_INSTALL_LIBDIR}/cmake/Plum)

  install(TARGETS ${PLUM_EXPORTED_TARGETS} EXPORT PlumTargets
    ARCHIVE DESTINATION ${PLUM_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${PLUM_INSTALL_LIBDIR}
    OBJECTS DESTINATION ${PLUM_INSTALL_LIBDIR}
    INCLUDES DESTINATION ${PLUM_INSTALL_INCLUDEDIR})
  foreach(module core settings platform accessibility text render assets ecs app dev testing)
    install(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/${module}/include/ DESTINATION ${PLUM_INSTALL_INCLUDEDIR})
  endforeach()
  install(EXPORT PlumTargets NAMESPACE Plum:: DESTINATION ${PLUM_CMAKE_DIR})

  configure_package_config_file(${PROJECT_SOURCE_DIR}/cmake/PlumConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/PlumConfig.cmake
    INSTALL_DESTINATION ${PLUM_CMAKE_DIR})
  # 0.x: a new minor version may break the API.
  write_basic_package_version_file(${CMAKE_CURRENT_BINARY_DIR}/PlumConfigVersion.cmake
    COMPATIBILITY SameMinorVersion)
  install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/PlumConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/PlumConfigVersion.cmake
    ${PROJECT_SOURCE_DIR}/cmake/PlumTemplates.cmake
    ${PROJECT_SOURCE_DIR}/cmake/PlumShaders.cmake
    ${PROJECT_SOURCE_DIR}/cmake/PlumCompileShader.cmake
    ${PROJECT_SOURCE_DIR}/cmake/PlumNotices.cmake
    ${PROJECT_SOURCE_DIR}/cmake/PlumApp.cmake
    ${PROJECT_SOURCE_DIR}/cmake/PlumLibrary.cmake
    ${PROJECT_SOURCE_DIR}/cmake/PlumWords.cmake
    ${PROJECT_SOURCE_DIR}/cmake/PlumDeb.cmake
    ${PROJECT_SOURCE_DIR}/cmake/PlumMacBundle.cmake
    ${PROJECT_SOURCE_DIR}/cmake/PlumNotarize.cmake
    ${PROJECT_SOURCE_DIR}/cmake/PlumWebPage.html
    ${PROJECT_SOURCE_DIR}/cmake/PlumWindows.manifest
    ${PROJECT_SOURCE_DIR}/cmake/PlumWindowsConsole.cpp
    ${PROJECT_SOURCE_DIR}/cmake/FindFruit.cmake
    ${PROJECT_SOURCE_DIR}/cmake/FindLibunibreak.cmake
    ${PROJECT_SOURCE_DIR}/cmake/FindAccessKit.cmake
    DESTINATION ${PLUM_CMAKE_DIR})
  if(WIN32)
    # For projects using the package, on Windows and elsewhere.
    # Only the one for the processor these libraries are for.
    set(processor x86_64)
    if(CMAKE_SYSTEM_PROCESSOR STREQUAL "ARM64")
      set(processor arm64)
    endif()
    install(FILES
      ${PROJECT_SOURCE_DIR}/cmake/toolchains/windows-${processor}.cmake
      ${PROJECT_SOURCE_DIR}/cmake/toolchains/windows-llvm-mingw.cmake
      DESTINATION ${PLUM_CMAKE_DIR}/toolchains)
  endif()
  # What plum_add_shaders() puts around a program's shaders.
  set(shader_dir ${CMAKE_CURRENT_SOURCE_DIR}/render/shaders)
  install(FILES ${shader_dir}/material.sh ${shader_dir}/material_main.sh ${shader_dir}/clip.sh ${shader_dir}/color.sh
    ${shader_dir}/varying.def.sc
    DESTINATION ${PLUM_CMAKE_DIR}/shaders)
  # The notices of what is in this package, and what plum_collect_notices needs to pick a
  # program's from them. MIT-0 is the licence of the code people copy.
  plum_collect_notices(package_notices "${PROJECT_SOURCE_DIR}" "${PROJECT_BINARY_DIR}/notices/package" PACKAGE
    OPTIONS ${PLUM_NOTICE_OPTIONS})
  plum_install_notices("${package_notices};${PROJECT_SOURCE_DIR}/licenses/index.json;${PROJECT_SOURCE_DIR}/licenses/MIT-0.txt"
    share/doc/plum)
  # The word lists programs can link (PlumWords.cmake), each with its licence.
  install(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/text/words DESTINATION share/plum)
  if(EMSCRIPTEN)
    # share/plum, as the installed plum_accessibility links it (plum/accessibility).
    install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/accessibility/src/accessibility_web.js DESTINATION share/plum)
  endif()
  if(PLUM_CROSS_BUILT)
    # pkg-config's files name the prefix they were built in; PLUM is found with CMake.
    # bgfx.cmake's share/licences: the notices above have bgfx's licence.
    install(DIRECTORY ${PLUM_CROSS_DEPENDENCIES_PREFIX}/ DESTINATION .
      PATTERN plum-cross-dependencies.stamp EXCLUDE
      PATTERN pkgconfig EXCLUDE
      REGEX "/share/licences$" EXCLUDE)
  endif()
endif()
