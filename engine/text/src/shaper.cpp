#include "shaper.hpp"

#include <stdexcept>
#include <vector>

#include <hb.h>

namespace engine {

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

ShapedRun Shaper::shape(std::string_view utf8, std::string_view features) {
  ShapedRun run;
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
  hb_buffer_clear_contents(buffer_);
  hb_buffer_add_utf8(buffer_, utf8.data(), static_cast<int>(utf8.size()), 0,
                     static_cast<int>(utf8.size()));
  hb_buffer_guess_segment_properties(buffer_);
  hb_shape(font_, buffer_, parsed.data(), static_cast<unsigned int>(parsed.size()));

  unsigned int count = 0;
  const hb_glyph_info_t* infos = hb_buffer_get_glyph_infos(buffer_, &count);
  const hb_glyph_position_t* positions = hb_buffer_get_glyph_positions(buffer_, &count);
  run.glyphs.reserve(count);
  const float scale = 1.0F / unitsPerEm_;
  for (unsigned int i = 0; i < count; ++i) {
    run.glyphs.push_back({
        .glyph = infos[i].codepoint,  // after shaping: the glyph index
        .cluster = infos[i].cluster,
        .advance = static_cast<float>(positions[i].x_advance) * scale,
        .offset = {static_cast<float>(positions[i].x_offset) * scale,
                   static_cast<float>(positions[i].y_offset) * scale},
    });
  }
  run.computeCarets(utf8);
  return run;
}

}  // namespace engine
