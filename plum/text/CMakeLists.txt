# SPDX-License-Identifier: MPL-2.0
# CPU side of the Slug text pipeline: font loading (FreeType), shaping (HarfBuzz),
# line breaking (libunibreak) and curve/band texture data.
# No bgfx here, so everything is unit-testable without a GPU.
add_library(plum_text STATIC
  src/bidi.cpp
  src/font_face.cpp
  src/glyph_outline.cpp
  src/line_break.cpp
  src/shaped_run.cpp
  src/shaper.cpp
  src/slug_font_data.cpp
  src/text_editor.cpp
  src/text_layout.cpp
  src/utf8.cpp
  src/word_list.cpp)
target_include_directories(plum_text PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(plum_text PUBLIC plum_core PRIVATE Freetype::Freetype harfbuzz::harfbuzz Libunibreak::libunibreak)
plum_target_defaults(plum_text)
