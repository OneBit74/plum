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

namespace {

enum class BidiClass : std::uint8_t { L, R, AL, EN, AN, NSM, WS, ON };

BidiClass classify(char32_t c) {
  hb_unicode_funcs_t* funcs = hb_unicode_funcs_get_default();
  const hb_unicode_general_category_t category = hb_unicode_general_category(funcs, c);
  switch (category) {
    case HB_UNICODE_GENERAL_CATEGORY_NON_SPACING_MARK:
    case HB_UNICODE_GENERAL_CATEGORY_ENCLOSING_MARK:
      return BidiClass::NSM;
    case HB_UNICODE_GENERAL_CATEGORY_SPACE_SEPARATOR:
      return BidiClass::WS;
    default:
      break;
  }
  if (c == U'\t') {
    return BidiClass::WS;
  }
  const hb_script_t script = hb_unicode_script(funcs, c);
  if (category == HB_UNICODE_GENERAL_CATEGORY_DECIMAL_NUMBER) {
    return c >= 0x0660 && c <= 0x0669 ? BidiClass::AN : BidiClass::EN;  // Arabic-Indic: AN
  }
  if (hb_script_get_horizontal_direction(script) == HB_DIRECTION_RTL) {
    const bool arabicLetter = script == HB_SCRIPT_ARABIC || script == HB_SCRIPT_SYRIAC ||
                              script == HB_SCRIPT_THAANA || script == HB_SCRIPT_NKO;
    return arabicLetter ? BidiClass::AL : BidiClass::R;
  }
  switch (category) {
    case HB_UNICODE_GENERAL_CATEGORY_UPPERCASE_LETTER:
    case HB_UNICODE_GENERAL_CATEGORY_LOWERCASE_LETTER:
    case HB_UNICODE_GENERAL_CATEGORY_TITLECASE_LETTER:
    case HB_UNICODE_GENERAL_CATEGORY_MODIFIER_LETTER:
    case HB_UNICODE_GENERAL_CATEGORY_OTHER_LETTER:
    case HB_UNICODE_GENERAL_CATEGORY_SPACING_MARK:
    case HB_UNICODE_GENERAL_CATEGORY_LETTER_NUMBER:
      return BidiClass::L;
    default:
      return BidiClass::ON;  // punctuation, symbols, separators
  }
}

bool strong(BidiClass c) { return c == BidiClass::L || c == BidiClass::R || c == BidiClass::AL; }

}  // namespace

std::vector<std::uint8_t> Shaper::bidiLevels(std::u32string_view text, TextDirection direction, bool& rtlParagraph) {
  PLUM_ZONE_SCOPED_N("Bidi levels");
  const std::size_t n = text.size();
  std::vector<BidiClass> types(n);
  for (std::size_t i = 0; i < n; ++i) {
    types[i] = classify(text[i]);
  }
  // P2/P3: the paragraph takes the direction of its first strong character, unless given one.
  rtlParagraph = direction == TextDirection::RightToLeft;
  if (direction == TextDirection::Auto) {
    const auto first = std::ranges::find_if(types, strong);
    rtlParagraph = first != types.end() && *first != BidiClass::L;
  }
  const BidiClass sos = rtlParagraph ? BidiClass::R : BidiClass::L;
  // W1: marks take the type of what precedes them.
  for (std::size_t i = 0; i < n; ++i) {
    if (types[i] == BidiClass::NSM) {
      types[i] = i == 0 ? sos : types[i - 1];
    }
  }
  // W2: European digits after Arabic letters are Arabic numbers. W3: AL becomes R.
  // W7: European digits after L (or at the start of an LTR paragraph) become L.
  BidiClass lastStrong = sos;
  for (std::size_t i = 0; i < n; ++i) {
    if (types[i] == BidiClass::EN) {
      if (lastStrong == BidiClass::AL) {
        types[i] = BidiClass::AN;
      } else if (lastStrong == BidiClass::L) {
        types[i] = BidiClass::L;
      }
    } else if (strong(types[i])) {
      lastStrong = types[i];
    }
  }
  for (BidiClass& t : types) {
    if (t == BidiClass::AL) {
      t = BidiClass::R;
    }
  }
  // N1/N2: runs of neutrals take the direction around them when both sides agree (digits
  // count as R), else the paragraph's.
  const auto sideOf = [](BidiClass t) { return t == BidiClass::L ? BidiClass::L : BidiClass::R; };
  for (std::size_t i = 0; i < n;) {
    if (types[i] != BidiClass::WS && types[i] != BidiClass::ON) {
      ++i;
      continue;
    }
    std::size_t end = i;
    while (end < n && (types[end] == BidiClass::WS || types[end] == BidiClass::ON)) {
      ++end;
    }
    const BidiClass before = i == 0 ? sos : sideOf(types[i - 1]);
    const BidiClass after = end == n ? sos : sideOf(types[end]);
    const BidiClass resolved = before == after ? before : sos;
    for (std::size_t j = i; j < end; ++j) {
      types[j] = resolved;
    }
    i = end;
  }
  // I1/I2: implicit levels.
  const std::uint8_t base = rtlParagraph ? 1 : 0;
  std::vector<std::uint8_t> levels(n, base);
  for (std::size_t i = 0; i < n; ++i) {
    const BidiClass t = types[i];
    if (base == 0) {
      levels[i] = t == BidiClass::R ? 1 : (t == BidiClass::AN || t == BidiClass::EN) ? 2 : 0;
    } else {
      levels[i] = (t == BidiClass::L || t == BidiClass::EN || t == BidiClass::AN) ? 2 : 1;
    }
  }
  resetTrailingSpaces(text, rtlParagraph, levels);
  return levels;
}

void Shaper::resetTrailingSpaces(std::u32string_view line, bool rtlParagraph, std::span<std::uint8_t> levels) {
  for (std::size_t i = line.size(); i > 0 && classify(line[i - 1]) == BidiClass::WS; --i) {
    levels[i - 1] = rtlParagraph ? 1 : 0;
  }
}

}  // namespace plum
