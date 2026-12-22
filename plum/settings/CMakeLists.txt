# SPDX-License-Identifier: MPL-2.0
# Settings kept between runs (SettingsStore): a file per user on the desktop, localStorage
# in a browser. No third-party code; tests use it with the memory backend or a temporary file.
add_library(plum_settings STATIC src/settings_store.cpp)
target_include_directories(plum_settings PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(plum_settings PUBLIC plum_core)
if(EMSCRIPTEN)
  target_link_options(plum_settings PUBLIC "-sDEFAULT_LIBRARY_FUNCS_TO_INCLUDE=$stringToUTF8,$lengthBytesUTF8")
endif()
plum_target_defaults(plum_settings)
