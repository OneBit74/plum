# SPDX-License-Identifier: MIT-0
# A game with a window, bgfx and frames of its own that draws its UI with PLUM. Of the engine it
# links neither plum_platform (windows) nor plum_app (the main loop).
set(shaders ${CMAKE_CURRENT_BINARY_DIR}/shaders)
set(profiles)
if(WIN32)
  set(profiles PROFILES spirv 430 300_es)  # Direct3D's need a shaderc running on Windows
endif()
foreach(type VERTEX FRAGMENT)
  string(SUBSTRING ${type} 0 1 letter)
  string(TOLOWER ${letter} letter)
  bgfx_compile_shaders(
    TYPE ${type}
    SHADERS shaders/${letter}s_cube.sc
    VARYING_DEF ${CMAKE_CURRENT_SOURCE_DIR}/shaders/varying.def.sc
    OUTPUT_DIR ${shaders}
    OUT_FILES_VAR compiled_${type}
    ${profiles}
    AS_HEADERS)
endforeach()

add_executable(embedded main.cpp game.cpp native_window.cpp ${compiled_VERTEX} ${compiled_FRAGMENT})
target_include_directories(embedded PRIVATE ${shaders})
target_link_libraries(embedded PRIVATE plum_assets plum_ecs plum_render bgfx::bgfx bgfx::bx glfw)
plum_program(embedded ICON ${PROJECT_SOURCE_DIR}/sandbox/icon)
plum_add_assets(embedded ${PROJECT_SOURCE_DIR}/assets FILES fonts/Inter-Regular.ttf fonts/LICENSE.txt)
plum_target_defaults(embedded)
