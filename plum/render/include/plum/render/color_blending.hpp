// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cmath>
#include <cstdint>

namespace plum {

/// What the renderer calculates with where colors mix: translucent and antialiased pixels,
/// shadows, scaled images.
enum class ColorBlending : std::uint8_t {
  /// The colors' sRGB values as they are, like browsers and most toolkits.
  Srgb,
  /// The amounts of light they stand for, as light mixes (half white over black is a brighter
  /// gray). Opaque colors and gradients between them look the same as with Srgb.
  /// Experimental: how it looks may change in any version (guide, "What stays compatible").
  Linear,
};

/// What a renderer uses that was not told otherwise. PLUM_COLOR_BLENDING=srgb|linear overrides
/// it, and what a program asks for, at start.
inline constexpr ColorBlending kDefaultColorBlending = ColorBlending::Srgb;

/// The amount of light of an sRGB value, both in [0, 1].
[[nodiscard]] inline float srgbToLinear(float value) {
  return value <= 0.04045F ? value / 12.92F : std::pow((value + 0.055F) / 1.055F, 2.4F);
}

/// The sRGB value of an amount of light.
[[nodiscard]] inline float linearToSrgb(float light) {
  return light <= 0.0031308F ? light * 12.92F : (1.055F * std::pow(light, 1.0F / 2.4F)) - 0.055F;
}

}  // namespace plum
