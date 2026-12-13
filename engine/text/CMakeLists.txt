# CPU side of the Slug text pipeline: font loading (FreeType), shaping (HarfBuzz) and
# curve/band texture data.
# No bgfx here, so everything is unit-testable without a GPU.
add_library(engine_text STATIC
  src/font_face.cpp
  src/glyph_outline.cpp
  src/shaped_run.cpp
  src/shaper.cpp
  src/slug_font_data.cpp
  src/text_editor.cpp
  src/text_layout.cpp
  src/utf8.cpp)
target_include_directories(engine_text PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(engine_text PUBLIC engine_core PRIVATE Freetype::Freetype harfbuzz::harfbuzz)
engine_target_defaults(engine_text)
