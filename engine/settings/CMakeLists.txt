# Settings kept between runs (SettingsStore): a file per user on the desktop, localStorage
# in a browser. No third-party code; tests use it with the memory backend or a temporary file.
add_library(engine_settings STATIC src/settings_store.cpp)
target_include_directories(engine_settings PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(engine_settings PUBLIC engine_core)
if(EMSCRIPTEN)
  target_link_options(engine_settings PUBLIC "-sDEFAULT_LIBRARY_FUNCS_TO_INCLUDE=$stringToUTF8,$lengthBytesUTF8")
endif()
engine_target_defaults(engine_settings)
