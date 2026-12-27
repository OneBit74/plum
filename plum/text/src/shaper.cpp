// SPDX-License-Identifier: MPL-2.0
#include "shaper.hpp"
#include "plum/core/profiling.hpp"

#include <algorithm>
#include <stdexcept>
#include <vector>

#include <hb.h>

namespace plum {

Shaper::Shaper(std::span<const unsigned char> fontData) {
  // The bytes are owned by the FontFace; HarfBuzz reads them in place.
  hb_blob_t* blob = hb_blob_create(reinterpret_cast<const char*>(fontData.data()),
                                   static_cast<unsigned int>(fontData.size()),
                                   HB_MEMORY_MODE_READONLY, nullptr, nullptr);
  hb_face_t* face = hb_face_create(blob, 0);
  hb_blob_destroy(blob);
  font_ = hb_font_create(face);
  unitsPerEm_ = static_cast<float>(hb_face_get_upem(face));
  hb_face_destroy(face);
  if (unitsPerEm_ <= 0.0F) {
    hb_font_destroy(font_);
    throw std::runtime_error("HarfBuzz: font without units per em");
  }
  // Positions in font units (no hinting); divided by units per em below.
  hb_font_set_scale(font_, static_cast<int>(unitsPerEm_), static_cast<int>(unitsPerEm_));
  buffer_ = hb_buffer_create();
}

Shaper::~Shaper() {
  hb_buffer_destroy(buffer_);
  hb_font_destroy(font_);
}

namespace {

std::vector<hb_feature_t> parseFeatures(std::string_view features) {
  std::vector<hb_feature_t> parsed;
  while (!features.empty()) {
    const std::size_t comma = features.find(',');
    std::string_view item = features.substr(0, comma);
    features = comma == std::string_view::npos ? std::string_view{} : features.substr(comma + 1);
    while (!item.empty() && item.front() == ' ') {
      item.remove_prefix(1);
    }
    while (!item.empty() && item.back() == ' ') {
      item.remove_suffix(1);
    }
    hb_feature_t feature{};
    if (!item.empty() && hb_feature_from_string(item.data(), static_cast<int>(item.size()), &feature) != 0) {
      parsed.push_back(feature);
    }
  }
  return parsed;
}

}  // namespace

ShapedRun Shaper::shape(std::string_view utf8, std::string_view features) {
  ShapedRun run;
  shapeItem(utf8, 0, utf8.size(), features, 0, false, run.glyphs);
  run.computeCarets(utf8);
  return run;
}

void Shaper::shapeItem(std::string_view utf8, std::size_t offset, std::size_t length,
                       std::string_view features, std::uint8_t font, bool rtl,
                       std::vector<ShapedGlyph>& out) {
  PLUM_ZONE_SCOPED_N("HarfBuzz shape");
  const std::vector<hb_feature_t> parsed = parseFeatures(features);
  hb_buffer_clear_contents(buffer_);
  hb_buffer_add_utf8(buffer_, utf8.data(), static_cast<int>(utf8.size()), static_cast<unsigned int>(offset),
                     static_cast<int>(length));
  // The bidi pass decides the direction; HarfBuzz guesses script and language.
  hb_buffer_set_direction(buffer_, rtl ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
  hb_buffer_guess_segment_properties(buffer_);
  hb_shape(font_, buffer_, parsed.data(), static_cast<unsigned int>(parsed.size()));

  unsigned int count = 0;
  const hb_glyph_info_t* infos = hb_buffer_get_glyph_infos(buffer_, &count);
  const hb_glyph_position_t* positions = hb_buffer_get_glyph_positions(buffer_, &count);
  const float scale = 1.0F / unitsPerEm_;
  for (unsigned int i = 0; i < count; ++i) {
    out.push_back({
        .glyph = infos[i].codepoint,  // after shaping: the glyph index
        .cluster = infos[i].cluster,
        .advance = static_cast<float>(positions[i].x_advance) * scale,
        .offset = {static_cast<float>(positions[i].x_offset) * scale,
                   static_cast<float>(positions[i].y_offset) * scale},
        .font = font,
        .rtl = rtl,
    });
  }
}

bool Shaper::isMark(char32_t codepoint) {
  switch (hb_unicode_general_category(hb_unicode_funcs_get_default(), codepoint)) {
    case HB_UNICODE_GENERAL_CATEGORY_NON_SPACING_MARK:
    case HB_UNICODE_GENERAL_CATEGORY_SPACING_MARK:
    case HB_UNICODE_GENERAL_CATEGORY_ENCLOSING_MARK:
      return true;
    default:
      return false;
  }
}

}  // namespace plum
