# SPDX-License-Identifier: MPL-2.0
# Interface only: what other modules (and tests) depend on.
add_library(plum_platform_api INTERFACE)
target_include_directories(plum_platform_api INTERFACE $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(plum_platform_api INTERFACE plum_core)  # plum_core brings glm

# GLFW implementation of IWindow.
# Input methods, file dialogs, the menu bar, per platform.
if(EMSCRIPTEN)
  set(per_platform src/text_input_web.cpp src/web_files.cpp src/file_dialog_web.cpp src/system_menu_web.cpp)
elseif(APPLE)
  set(per_platform src/text_input_cocoa.cpp src/file_dialog_cocoa.cpp src/system_menu_cocoa.cpp)
elseif(WIN32)
  set(per_platform src/text_input_win32.cpp src/win32_window.cpp src/file_dialog_win32.cpp src/system_menu_none.cpp)
else()
  set(per_platform src/text_input_x11.cpp src/file_dialog_linux.cpp src/system_menu_none.cpp)
endif()
add_library(plum_platform STATIC src/glfw_window.cpp src/glfw_native.cpp src/glfw_keys.cpp src/gamepads.cpp src/file_dialogs.cpp src/open_url.cpp src/page_address.cpp ${per_platform})
target_link_libraries(plum_platform PUBLIC plum_platform_api PRIVATE glfw)
if(WIN32)
  target_link_libraries(plum_platform PRIVATE imm32 ole32 shell32 uuid)
  # Declares Windows 10's functions; win32_window.cpp looks them up at run time.
  target_compile_definitions(plum_platform PRIVATE _WIN32_WINNT=0x0A00)
elseif(APPLE)
  target_link_libraries(plum_platform PRIVATE "-framework CoreFoundation" "-framework Foundation" objc)
elseif(NOT EMSCRIPTEN)
  find_package(Threads REQUIRED)
  # X11: glfw_native.cpp; GLFW loads it at run time. libdbus is loaded at run time too.
  target_link_libraries(plum_platform PRIVATE X11 Threads::Threads ${CMAKE_DL_LIBS})
endif()
plum_target_defaults(plum_platform)
