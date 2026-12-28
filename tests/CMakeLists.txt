# SPDX-License-Identifier: MPL-2.0
include(GoogleTest)

add_executable(plum_tests
  accessibility_test.cpp
  ui_test_test.cpp
  access_scroll_test.cpp
  access_text_test.cpp
  adjustable_controls_test.cpp
  animation_test.cpp
  bindings_test.cpp
  application_test.cpp
  atlas_test.cpp
  bidi_test.cpp
  word_list_test.cpp
  docs_examples_test.cpp
  drag_test.cpp
  damage_test.cpp
  d3d_shaders_test.cpp
  draw_list_test.cpp
  ecs_smoke_test.cpp
  guide_examples_test.cpp
  file_dialog_test.cpp
  file_drop_test.cpp
  ${PROJECT_SOURCE_DIR}/plum/platform/src/file_dialogs.cpp
  focus_test.cpp
  ${PROJECT_SOURCE_DIR}/plum/platform/src/glfw_keys.cpp
  ${PROJECT_SOURCE_DIR}/plum/platform/src/gamepads.cpp
  font_assets_test.cpp
  font_cache_test.cpp
  font_face_test.cpp
  image_cache_test.cpp
  image_data_test.cpp
  interaction_test.cpp
  links_test.cpp pointer_shape_test.cpp url_opener_test.cpp
  layout_test.cpp
  scene_test.cpp
  material_test.cpp
  spawn_test.cpp
  themes_test.cpp
  scroll_test.cpp
  settings_test.cpp
  slot_map_test.cpp
  snap_test.cpp
  stacking_test.cpp
  widgets_test.cpp
  widget_removal_test.cpp
  line_break_test.cpp
  slug_font_data_test.cpp
  text_composition_test.cpp
  text_editor_test.cpp
  text_field_test.cpp
  text_layout_test.cpp
  modal_test.cpp
  monitor_test.cpp
  more_widgets_test.cpp
  widget_state_test.cpp
  touch_test.cpp
  tree_view_test.cpp
  virtual_rows_test.cpp
  list_view_test.cpp
  table_view_test.cpp
  varied_rows_test.cpp
  clone_test.cpp
  template_moves_test.cpp
  templates_test.cpp
  behaviors_test.cpp
  template_file_test.cpp
  template_folder_test.cpp
  template_groups_test.cpp
  template_merge_test.cpp
  split_pane_test.cpp
  dock_space_test.cpp
  native_window_test.cpp
  path_test.cpp
  reflection_test.cpp
  message_test.cpp
  undo_test.cpp
  path_fill_test.cpp
  path_chain_test.cpp
  path_hit_test.cpp
  path_through_test.cpp
  persistence_test.cpp
  stroke_test.cpp
  context_menu_test.cpp
  menu_bar_test.cpp
  dev_mode_test.cpp
  dev_detail_panel_test.cpp
  dev_handles_test.cpp
  dev_pinned_panels_test.cpp
  dev_render_view_test.cpp
  dev_selection_trail_test.cpp
  dev_structure_edit_test.cpp
  theme_panel_test.cpp
  asset_browser_test.cpp
  asset_files_test.cpp
  entity_tree_test.cpp
  entity_tree_walk_test.cpp
  value_json_test.cpp
  tooltip_test.cpp
  layout_transition_test.cpp
  layout_verify_test.cpp
  two_worlds_test.cpp
  ui_texture_test.cpp
  host_input_test.cpp
  key_layout_test.cpp
  directional_focus_test.cpp
  gamepad_test.cpp
  own_control_test.cpp
  widget_library_test.cpp
  ui_test.cpp)
target_link_libraries(plum_tests PRIVATE plum_app plum_dev plum_ecs plum_settings plum_render_batching plum_text plum_assets GTest::gtest_main GTest::gmock)
plum_target_defaults(plum_tests)
set_source_files_properties(message_test.cpp PROPERTIES COMPILE_DEFINITIONS
  PLUM_TEST_PROJECT_VERSION="${PROJECT_VERSION}")
target_compile_definitions(plum_tests PRIVATE PLUM_TEST_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets"
  PLUM_TEST_UNICODE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/unicode"
  PLUM_TEST_WORDS_DIR="${PROJECT_SOURCE_DIR}/plum/text/words"
  PLUM_TEMPLATE_FILES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/template_files"
  PLUM_STARTER_DIR="${PROJECT_SOURCE_DIR}/template")
target_include_directories(plum_tests PRIVATE ${PROJECT_SOURCE_DIR}/plum/render/shaders)  # dxbc/
# The same files through the CMake function (template_folder_test.cpp).
plum_add_templates(plum_tests template_files NAME testTemplates INCLUDES template_file_types.hpp)
# The template for widget libraries, whose own test runs here too; package_consumer builds it
# against the package.
target_link_libraries(plum_tests PRIVATE My::widgets plum_testing)
plum_add_assets(plum_tests)  # only the library's
add_executable(widget_template_test ${PROJECT_SOURCE_DIR}/widget-template/tests/rating_test.cpp)
target_link_libraries(widget_template_test PRIVATE My::widgets Plum::testing)
plum_add_assets(widget_template_test)
add_test(NAME widget_template_test COMMAND widget_template_test)
# The guide's example pictures: their code and the guide must agree (guide_examples_test.cpp).
target_link_libraries(plum_tests PRIVATE plum_guide_examples)
target_compile_definitions(plum_tests PRIVATE
  PLUM_GUIDE_PATH="${PROJECT_SOURCE_DIR}/docs/GUIDE.md"
  PLUM_GUIDE_EXAMPLES_SOURCE="${PROJECT_SOURCE_DIR}/docs/examples/guide_examples.cpp")
# The sandbox without its window and GPU (sandbox_test.cpp).
if(TARGET sandbox_scene)
  target_sources(plum_tests PRIVATE sandbox_test.cpp)
  target_link_libraries(plum_tests PRIVATE sandbox_scene)
  target_sources(plum_tests PRIVATE todo_test.cpp)
  target_link_libraries(plum_tests PRIVATE todo_scene)
  target_sources(plum_tests PRIVATE gravity_test.cpp)
  target_link_libraries(plum_tests PRIVATE gravity_scene)
  target_sources(plum_tests PRIVATE tutorial_test.cpp)
  target_link_libraries(plum_tests PRIVATE tutorial_scene)
  target_compile_definitions(plum_tests PRIVATE PLUM_LESSONS_DIR="${PROJECT_SOURCE_DIR}/tutorial/lessons")
endif()
# The GLFW key mapping is tested directly; it only needs GLFW's constants.
target_include_directories(plum_tests PRIVATE ${PROJECT_SOURCE_DIR}/plum/platform/src)
target_link_libraries(plum_tests PRIVATE glfw)
# A free desktop's file dialogs, with fakes for the desktop (file_dialog_desktop_test.cpp).
if(UNIX AND NOT EMSCRIPTEN)
  find_package(Threads REQUIRED)
  target_sources(plum_tests PRIVATE file_dialog_desktop_test.cpp
    ${PROJECT_SOURCE_DIR}/plum/platform/src/file_dialog_linux.cpp)
  target_link_libraries(plum_tests PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
endif()
# What the AccessKit adapters of all systems share, without a window or a reader.
if(TARGET accesskit::accesskit)
  target_sources(plum_tests PRIVATE accesskit_window_test.cpp)
  target_include_directories(plum_tests PRIVATE ${PROJECT_SOURCE_DIR}/plum/accessibility/src)
  target_link_libraries(plum_tests PRIVATE plum_accessibility accesskit::accesskit)
endif()
# The Inspector's internals (entity_tree_test.cpp).
target_include_directories(plum_tests PRIVATE ${PROJECT_SOURCE_DIR}/plum/dev/src)
# The ECS module's internal helpers (entity_tree_walk_test.cpp, value_json_test.cpp,
# accessibility_test.cpp...; virtual_rows_test.cpp).
target_include_directories(plum_tests PRIVATE ${PROJECT_SOURCE_DIR}/plum/ecs/internal ${PROJECT_SOURCE_DIR}/plum/ecs/src)

# Every reused layout is checked against a fresh one (layout_verify_test.cpp fails the run
# when one was stale).
if(NOT CMAKE_CROSSCOMPILING)
  gtest_discover_tests(plum_tests PROPERTIES ENVIRONMENT PLUM_VERIFY_LAYOUT=1)
elseif(CMAKE_CROSSCOMPILING_EMULATOR)
  # Windows programs in Wine: every start costs a second or so, so a few processes share the
  # tests instead of one process per test.
  set(_shards 4)
  math(EXPR _last_shard "${_shards} - 1")
  foreach(shard RANGE ${_last_shard})
    add_test(NAME plum_tests_${shard} COMMAND plum_tests)
    set_tests_properties(plum_tests_${shard} PROPERTIES TIMEOUT 600
      ENVIRONMENT "PLUM_VERIFY_LAYOUT=1;GTEST_TOTAL_SHARDS=${_shards};GTEST_SHARD_INDEX=${shard}")
  endforeach()
endif()

# Every source file names its licence (SPDX header).
add_test(NAME license_headers
  COMMAND ${CMAKE_COMMAND} -DROOT=${PROJECT_SOURCE_DIR}
          -P ${CMAKE_CURRENT_SOURCE_DIR}/check_license_headers.cmake)

# The licence notices are from the sources that are pinned now (tools/notices.sh).
add_test(NAME notices_current
  COMMAND ${CMAKE_COMMAND} -DROOT=${PROJECT_SOURCE_DIR} -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/notices
          -P ${CMAKE_CURRENT_SOURCE_DIR}/check_notices.cmake)

# plum/plum.hpp has every public header.
add_test(NAME umbrella_header
  COMMAND ${CMAKE_COMMAND} -DROOT=${PROJECT_SOURCE_DIR}
          -P ${CMAKE_CURRENT_SOURCE_DIR}/check_umbrella_header.cmake)

# The files of plum/ecs use only the layers under them.
add_test(NAME ecs_layers
  COMMAND ${CMAKE_COMMAND} -DROOT=${PROJECT_SOURCE_DIR}
          -P ${CMAKE_CURRENT_SOURCE_DIR}/check_ecs_layers.cmake)

# A program links the parts of plum/ecs it needs: the same small one with the core alone, with
# widgets, with templates and with all. That they link shows that the parts do not need each
# other; the last test, that nothing of the others is in the core's.
foreach(parts core widgets templates all)
  add_executable(ui_${parts}_program core_program/core_program.cpp)
  plum_target_defaults(ui_${parts}_program)
  if(NOT CMAKE_CROSSCOMPILING OR CMAKE_CROSSCOMPILING_EMULATOR)
    add_test(NAME ui_${parts}_program COMMAND ui_${parts}_program)
  endif()
endforeach()
target_link_libraries(ui_core_program PRIVATE plum_ui_core)
target_link_libraries(ui_widgets_program PRIVATE plum_widgets)
target_link_libraries(ui_templates_program PRIVATE plum_templates)
target_link_libraries(ui_all_program PRIVATE plum_ecs)
target_compile_definitions(ui_widgets_program PRIVATE PLUM_WITH_WIDGETS)
target_compile_definitions(ui_templates_program PRIVATE PLUM_WITH_TEMPLATES)
target_compile_definitions(ui_all_program PRIVATE PLUM_WITH_WIDGETS PLUM_WITH_TEMPLATES)
# The same when the UiSystem is made in a library that links the core alone.
add_library(ui_split_program_host STATIC core_program/split_host.cpp)
target_link_libraries(ui_split_program_host PUBLIC plum_ui_core)
plum_target_defaults(ui_split_program_host)
add_executable(ui_split_program core_program/split_program.cpp)
target_link_libraries(ui_split_program PRIVATE ui_split_program_host plum_widgets)
plum_target_defaults(ui_split_program)
if(NOT CMAKE_CROSSCOMPILING OR CMAKE_CROSSCOMPILING_EMULATOR)
  add_test(NAME ui_split_program COMMAND ui_split_program)
endif()
# The other way round: the widgets are linked by a library, privately, and the program that
# makes the UiSystem knows the core alone.
add_library(ui_private_program_widgets STATIC core_program/private_widgets.cpp)
target_link_libraries(ui_private_program_widgets PUBLIC plum_ui_core PRIVATE plum_widgets)
plum_target_defaults(ui_private_program_widgets)
add_executable(ui_private_program core_program/private_program.cpp)
target_link_libraries(ui_private_program PRIVATE ui_private_program_widgets)
plum_target_defaults(ui_private_program)
if(NOT CMAKE_CROSSCOMPILING OR CMAKE_CROSSCOMPILING_EMULATOR)
  add_test(NAME ui_private_program COMMAND ui_private_program)
endif()
if(CMAKE_NM)
  add_test(NAME ui_core_program_contents
    COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM} -DCORE=$<TARGET_FILE:ui_core_program> -DALL=$<TARGET_FILE:ui_all_program>
            -P ${CMAKE_CURRENT_SOURCE_DIR}/check_core_program.cmake)
endif()

# The shaders compiled ahead for Direct3D are those of the current sources.
add_test(NAME d3d_shaders
  COMMAND ${CMAKE_COMMAND} -DROOT=${PROJECT_SOURCE_DIR} -DCHECK=ON -P ${PROJECT_SOURCE_DIR}/tools/d3d-shaders.cmake)

# Shaders of a program that do not compile (plum_add_shaders).
if(NOT CMAKE_CROSSCOMPILING)
  add_test(NAME shader_errors COMMAND ${CMAKE_COMMAND} -DROOT=${PROJECT_SOURCE_DIR}
    -DSHADERC=$<TARGET_FILE:bgfx::shaderc> "-DBGFX=${BGFX_SHADER_INCLUDE_PATH}"
    -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/shader_errors -P ${CMAKE_CURRENT_SOURCE_DIR}/check_shader_errors.cmake)
endif()

# Programs as the desktop sees them (plum_program, plum_package).
if(WIN32)
  add_executable(windows_program program/windows_program.cpp)
  plum_program(windows_program ICON ${PROJECT_SOURCE_DIR}/logo/icon)
  target_compile_features(windows_program PRIVATE cxx_std_26)
  plum_target_defaults(windows_program)
  add_executable(windows_program_test program/windows_program_test.cpp)
  target_link_libraries(windows_program_test PRIVATE plum_assets GTest::gtest_main)
  add_dependencies(windows_program_test windows_program)
  plum_target_defaults(windows_program_test)
  if(NOT CMAKE_CROSSCOMPILING OR CMAKE_CROSSCOMPILING_EMULATOR)
    add_test(NAME windows_program COMMAND windows_program_test)
    set_tests_properties(windows_program PROPERTIES TIMEOUT 120)
  endif()
elseif(NOT CMAKE_CROSSCOMPILING)
  add_test(NAME desktop_entry COMMAND ${CMAKE_COMMAND} -DPLUM_SOURCE_DIR=${PROJECT_SOURCE_DIR}
    -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/desktop_entry "-DGENERATOR=${CMAKE_GENERATOR}"
    -DCXX_COMPILER=${CMAKE_CXX_COMPILER} -P ${CMAKE_CURRENT_SOURCE_DIR}/program/check_desktop_entry.cmake)
  if(APPLE)
    add_test(NAME mac_bundle COMMAND ${CMAKE_COMMAND} -DPLUM_SOURCE_DIR=${PROJECT_SOURCE_DIR}
      -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/mac_bundle "-DGENERATOR=${CMAKE_GENERATOR}"
      -DCXX_COMPILER=${CMAKE_CXX_COMPILER} -P ${CMAKE_CURRENT_SOURCE_DIR}/program/check_mac_bundle.cmake)
    set_tests_properties(mac_bundle PROPERTIES LABELS package TIMEOUT 300)
  endif()
endif()
if(NOT CMAKE_CROSSCOMPILING)
  add_test(NAME widget_library_cmake COMMAND ${CMAKE_COMMAND} -DPLUM_SOURCE_DIR=${PROJECT_SOURCE_DIR}
    -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/widget_library "-DGENERATOR=${CMAKE_GENERATOR}"
    -DCOMPILER=${CMAKE_CXX_COMPILER} -P ${CMAKE_CURRENT_SOURCE_DIR}/check_widget_library.cmake)
endif()

# A build without dev tools has none of their code: no Inspector in the sandbox's binary.
if(NOT PLUM_DEV_TOOLS AND PLUM_BUILD_SANDBOX AND NOT EMSCRIPTEN)
  add_test(NAME dev_tools_compiled_out
    COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM} -DBINARY=$<TARGET_FILE:sandbox>
            -P ${CMAKE_CURRENT_SOURCE_DIR}/check_no_dev_tools.cmake)
endif()

# The window system with real windows: needs a display (Wine makes one up), no GPU, but the
# label and the lock of the GPU tests, as it must not run beside them. On Linux without a
# window manager some of it skips itself; with PLUM_TEST_WINDOW_MANAGER=1 it waits for one and
# fails without.
if(PLUM_BUILD_GPU_TESTS OR (WIN32 AND CMAKE_CROSSCOMPILING_EMULATOR))
  add_executable(plum_window_tests gpu/window_system_test.cpp)
  target_include_directories(plum_window_tests PRIVATE ${PROJECT_SOURCE_DIR}/plum/platform/src)
  target_link_libraries(plum_window_tests PRIVATE plum_platform glfw GTest::gtest_main)
  if(APPLE)
    target_link_libraries(plum_window_tests PRIVATE "-framework CoreGraphics" objc)
  elseif(WIN32)
    target_compile_definitions(plum_window_tests PRIVATE _WIN32_WINNT=0x0A00)
  else()
    target_sources(plum_window_tests PRIVATE gpu/x11_drop.cpp)
    target_link_libraries(plum_window_tests PRIVATE X11)
  endif()
  plum_target_defaults(plum_window_tests)
  add_test(NAME window_system COMMAND plum_window_tests)
  set_tests_properties(window_system PROPERTIES LABELS gpu TIMEOUT 120 RESOURCE_LOCK window)
endif()

# Input methods on X11: needs one of the tests' own, which tools/xim-test.sh compiles and starts
# (the `linux` lane).
if(PLUM_BUILD_GPU_TESTS AND UNIX AND NOT APPLE)
  add_executable(plum_xim_tests xim/xim_test.cpp)
  target_include_directories(plum_xim_tests PRIVATE ${PROJECT_SOURCE_DIR}/plum/platform/src)
  target_link_libraries(plum_xim_tests PRIVATE plum_platform glfw X11 GTest::gtest_main)
  plum_target_defaults(plum_xim_tests)
endif()

# Windows on Wayland, in a compositor tools/wayland-test.sh starts (the `linux` lane).
if(PLUM_BUILD_GPU_TESTS AND UNIX AND NOT APPLE)
  add_executable(plum_wayland_tests wayland/wayland_test.cpp gpu/window_pixels_x11.cpp gpu/window_pixels_wayland.cpp)
  target_include_directories(plum_wayland_tests PRIVATE gpu)
  target_link_libraries(plum_wayland_tests PRIVATE plum_app plum_platform plum_render glfw X11 GTest::gtest_main)
  plum_target_defaults(plum_wayland_tests)
endif()

# AccessKit's adapter as AppKit sees it: a real window, no GPU.
if(PLUM_BUILD_GPU_TESTS AND APPLE AND PLUM_ACCESSKIT AND TARGET accesskit::accesskit)
  add_executable(plum_accessibility_tests gpu/accessibility_macos_test.cpp)
  target_include_directories(plum_accessibility_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/plum/platform/src)
  target_link_libraries(plum_accessibility_tests PRIVATE plum_accessibility plum_ecs plum_platform plum_render_batching
    plum_text GTest::gtest_main GTest::gmock objc)
  target_compile_definitions(plum_accessibility_tests PRIVATE PLUM_TEST_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets")
  plum_target_defaults(plum_accessibility_tests)
  add_test(NAME accessibility_macos COMMAND plum_accessibility_tests)
  set_tests_properties(accessibility_macos PROPERTIES LABELS gpu TIMEOUT 120 RESOURCE_LOCK window)
endif()

# The same on Windows, as a UI Automation client sees it.
if(WIN32 AND CMAKE_CROSSCOMPILING_EMULATOR AND TARGET accesskit::accesskit)
  add_executable(plum_accessibility_tests gpu/accessibility_win32_test.cpp)
  target_include_directories(plum_accessibility_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/plum/platform/src)
  target_link_libraries(plum_accessibility_tests PRIVATE plum_accessibility plum_ecs plum_platform plum_render_batching
    plum_text glfw GTest::gtest_main GTest::gmock ole32 oleaut32 uuid)
  target_compile_definitions(plum_accessibility_tests PRIVATE _WIN32_WINNT=0x0A00 PLUM_TEST_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets")
  plum_target_defaults(plum_accessibility_tests)
  add_test(NAME accessibility_win32 COMMAND plum_accessibility_tests)
  set_tests_properties(accessibility_win32 PROPERTIES LABELS gpu TIMEOUT 120 RESOURCE_LOCK window)
endif()

# The same on Linux: a program with a window (built on a Mac too, so that a mistake shows
# there), read by a client on the accessibility bus (tools/atspi-test.sh, the `linux` lane).
if(PLUM_BUILD_GPU_TESTS AND UNIX AND TARGET accesskit::accesskit)
  add_executable(accessibility_unix_program gpu/accessibility_unix_program.cpp)
  target_include_directories(accessibility_unix_program PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(accessibility_unix_program PRIVATE plum_accessibility plum_ecs plum_platform plum_render_batching
    plum_text GTest::gmock)
  target_compile_definitions(accessibility_unix_program PRIVATE PLUM_TEST_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets")
  plum_target_defaults(accessibility_unix_program)
endif()

# GPU tests render offscreen through the real bgfx pipeline and compare against the CPU
# reference. They need a GPU and an X display, so they are opt-in (the debug preset
# enables them; nix builds do not) and labelled "gpu".
if(PLUM_BUILD_GPU_TESTS)
  add_executable(plum_gpu_tests gpu/text_render_test.cpp ${PROJECT_SOURCE_DIR}/plum/platform/src/glfw_native.cpp)
  target_include_directories(plum_gpu_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/plum/platform/src)
  target_link_libraries(plum_gpu_tests PRIVATE plum_render_pipelines plum_text plum_image
    plum_platform_api glfw GTest::gtest_main)
  target_compile_definitions(plum_gpu_tests PRIVATE PLUM_TEST_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets")
  plum_target_defaults(plum_gpu_tests)
  # Windowed tests never run at the same time (RESOURCE_LOCK window): on macOS, glfwInit in
  # two processes starting together sometimes never returns (AppKit's launch never
  # completes in one of them; seen about 1 in 6 times with two in parallel, never alone).
  foreach(backend IN LISTS PLUM_GPU_TEST_BACKENDS)
    add_test(NAME gpu_text_render_${backend} COMMAND plum_gpu_tests)
    set_tests_properties(gpu_text_render_${backend} PROPERTIES
      LABELS gpu ENVIRONMENT PLUM_BGFX_RENDERER=${backend} TIMEOUT 120
      RESOURCE_LOCK window)
  endforeach()

  # Partial redraws through the real renderer (its own process: it starts bgfx itself).
  add_executable(plum_gpu_renderer_tests gpu/partial_redraw_test.cpp gpu/path_render_test.cpp gpu/texture_surface_test.cpp
    gpu/embedded_renderer_test.cpp gpu/external_image_test.cpp gpu/linear_blending_test.cpp gpu/material_test.cpp)
  plum_add_shaders(plum_gpu_renderer_tests gpu/materials NAME test_materials)
  target_include_directories(plum_gpu_renderer_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(plum_gpu_renderer_tests PRIVATE plum_platform plum_render plum_render_batching plum_render_pipelines
    plum_text GTest::gtest_main GTest::gmock)
  # Shows windows and reads them from the X server. Compiled everywhere, so that a mistake
  # shows on a Mac too; part of the tests on X11 only.
  add_library(plum_window_content_test OBJECT gpu/window_content_test.cpp)
  target_link_libraries(plum_window_content_test PRIVATE plum_platform plum_render GTest::gtest)
  plum_target_defaults(plum_window_content_test)
  if(UNIX AND NOT APPLE)
    target_sources(plum_gpu_renderer_tests PRIVATE gpu/window_pixels_x11.cpp gpu/window_pixels_wayland.cpp)
    target_link_libraries(plum_gpu_renderer_tests PRIVATE plum_window_content_test X11)
  endif()
  target_compile_definitions(plum_gpu_renderer_tests PRIVATE PLUM_TEST_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets")
  plum_target_defaults(plum_gpu_renderer_tests)
  foreach(backend IN LISTS PLUM_GPU_TEST_BACKENDS)
    add_test(NAME gpu_partial_redraw_${backend} COMMAND plum_gpu_renderer_tests)
    set_tests_properties(gpu_partial_redraw_${backend} PROPERTIES
      LABELS gpu ENVIRONMENT PLUM_BGFX_RENDERER=${backend} TIMEOUT 120
      RESOURCE_LOCK window)
  endforeach()

  # Partial redraws of examples/gravity: windows that do not move are not drawn.
  add_executable(plum_gpu_gravity_tests gpu/gravity_test.cpp)
  target_link_libraries(plum_gpu_gravity_tests PRIVATE gravity_scene plum_ecs plum_assets plum_platform plum_render
    GTest::gtest_main)
  target_compile_definitions(plum_gpu_gravity_tests PRIVATE PLUM_TEST_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets")
  plum_target_defaults(plum_gpu_gravity_tests)
  foreach(backend IN LISTS PLUM_GPU_TEST_BACKENDS)
    add_test(NAME gpu_gravity_${backend} COMMAND plum_gpu_gravity_tests)
    set_tests_properties(gpu_gravity_${backend} PROPERTIES
      LABELS gpu ENVIRONMENT PLUM_BGFX_RENDERER=${backend} TIMEOUT 120
      RESOURCE_LOCK window)
  endforeach()

  # The Inspector's overlays under partial redraws and kept frames, its render view (dev tools only).
  if(PLUM_DEV_TOOLS)
    add_executable(plum_gpu_dev_tests gpu/asset_browser_test.cpp gpu/dev_overlay_test.cpp gpu/images_test.cpp gpu/render_view_test.cpp
      gpu/text_composition_test.cpp)
    target_include_directories(plum_gpu_dev_tests PRIVATE ${PROJECT_SOURCE_DIR}/plum/ecs/src)  # text_field_parts.hpp
    target_link_libraries(plum_gpu_dev_tests PRIVATE plum_dev plum_ecs plum_assets plum_platform plum_render
      plum_render_batching plum_text GTest::gtest_main)
    target_compile_definitions(plum_gpu_dev_tests PRIVATE PLUM_TEST_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets")
    plum_target_defaults(plum_gpu_dev_tests)
    foreach(backend IN LISTS PLUM_GPU_TEST_BACKENDS)
      add_test(NAME gpu_dev_overlay_${backend} COMMAND plum_gpu_dev_tests)
      set_tests_properties(gpu_dev_overlay_${backend} PROPERTIES
        LABELS gpu ENVIRONMENT PLUM_BGFX_RENDERER=${backend} TIMEOUT 120
        RESOURCE_LOCK window)
    endforeach()
  endif()
endif()

# The installed package as another project uses it: installs this build into a prefix,
# builds tests/package (find_package(Plum)) against it and runs its check. The consumer
# finds the dependencies where this build found them.
if(PLUM_INSTALL AND (NOT CMAKE_CROSSCOMPILING OR CMAKE_CROSSCOMPILING_EMULATOR))
  set(_plum_dependency_dirs)
  foreach(package glm glfw3 flecs harfbuzz bgfx Tracy)
    if(${package}_DIR AND NOT PLUM_CROSS_BUILT)  # else they are in the installed prefix
      list(APPEND _plum_dependency_dirs "${package}_DIR=${${package}_DIR}")
    endif()
  endforeach()
  string(REPLACE ";" "|" _plum_dependency_dirs "${_plum_dependency_dirs}")
  string(REPLACE ";" "|" _plum_prefix_path "${CMAKE_PREFIX_PATH}")
  set(_plum_cross_arguments)
  if(PLUM_CROSS_BUILT)
    set(_plum_prefix_path)
    list(APPEND _plum_cross_arguments "-DTOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}"
      "-DRUNNER=${CMAKE_CROSSCOMPILING_EMULATOR}")
  endif()
  add_test(NAME package_consumer COMMAND ${CMAKE_COMMAND}
    -DPLUM_BINARY_DIR=${PROJECT_BINARY_DIR} -DPLUM_SOURCE_DIR=${PROJECT_SOURCE_DIR}
    -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/package -DCONFIG=$<CONFIG>
    "-DGENERATOR=${CMAKE_GENERATOR}" -DCXX_COMPILER=${CMAKE_CXX_COMPILER}
    "-DPREFIX_PATH=${_plum_prefix_path}" "-DDEPENDENCY_DIRS=${_plum_dependency_dirs}"
    ${_plum_cross_arguments}
    -P ${CMAKE_CURRENT_SOURCE_DIR}/package/check_package.cmake)
  set_tests_properties(package_consumer PROPERTIES LABELS package TIMEOUT 600)
endif()
