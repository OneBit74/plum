#pragma once

#include <span>
#include <string_view>

#include "engine/text/shaped_run.hpp"

struct hb_font_t;
struct hb_buffer_t;

namespace engine {

/// HarfBuzz behind a small interface (internal to engine_text, so HarfBuzz stays out of
/// public headers). Reads the font from `fontData`, which must outlive the shaper.
class Shaper {
 public:
  explicit Shaper(std::span<const unsigned char> fontData);
  ~Shaper();
  Shaper(const Shaper&) = delete;
  Shaper& operator=(const Shaper&) = delete;

  /// Shapes one line (no line breaks) with the font's default features (kerning,
  /// standard ligatures, mark positioning). Script, language and direction are guessed
  /// from the text.
  /// `features`: comma-separated HarfBuzz feature strings ("tnum", "-liga", "ss01=1");
  /// unparsable entries are ignored.
  [[nodiscard]] ShapedRun shape(std::string_view utf8, std::string_view features = {});

 private:
  hb_font_t* font_{nullptr};
  hb_buffer_t* buffer_{nullptr};
  float unitsPerEm_{1.0F};
};

}  // namespace engine
