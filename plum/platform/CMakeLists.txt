# SPDX-License-Identifier: MPL-2.0
# Interface only: what other modules (and tests) depend on.
add_library(plum_platform_api INTERFACE)
target_include_directories(plum_platform_api INTERFACE $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(plum_platform_api INTERFACE plum_core)  # plum_core brings glm

# GLFW implementation of IWindow.
# Input methods, per platform.
if(EMSCRIPTEN)
  set(text_input src/text_input_web.cpp)
elseif(APPLE)
  set(text_input src/text_input_cocoa.cpp)
elseif(WIN32)
  set(text_input src/text_input_win32.cpp)
else()
  set(text_input src/text_input_none.cpp)
endif()
add_library(plum_platform STATIC src/glfw_window.cpp src/glfw_native.cpp src/glfw_keys.cpp ${text_input})
target_link_libraries(plum_platform PUBLIC plum_platform_api PRIVATE glfw)
if(WIN32)
  target_link_libraries(plum_platform PRIVATE imm32)
endif()
plum_target_defaults(plum_platform)
