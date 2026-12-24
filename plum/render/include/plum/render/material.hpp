// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include <glm/glm.hpp>

#include "plum/render/box.hpp"
#include "plum/render/clip_rect.hpp"
#include "plum/render/image.hpp"

// Shaders of a program's own. Experimental: it may change in any version (guide, "What stays compatible").

namespace plum {

/// A fragment shader for UI elements, compiled for the graphics APIs of a platform. The CMake
/// function plum_add_shaders() makes them from a program's .sc files (guide, "Materials").
struct MaterialShader {
  std::string_view name;  // the file's, without .sc: "wave", "effects/glow"
  bool usesTime{false};   // the file defines MATERIAL_USES_TIME
  // bgfx shader binaries; empty where the platform has no such API, `dxbc` (Direct3D 11) also
  // where the build had no compiler for it (PLUM_SHADERC_D3D).
  std::span<const std::uint8_t> glsl{};
  std::span<const std::uint8_t> essl{};
  std::span<const std::uint8_t> spirv{};
  std::span<const std::uint8_t> metal{};
  std::span<const std::uint8_t> dxbc{};
};

/// A material added with IRenderer::addMaterial. Handles of removed materials stay invalid.
struct MaterialHandle {
  std::uint32_t id{0};  // 0: none
  [[nodiscard]] explicit operator bool() const { return id != 0; }
  friend bool operator==(MaterialHandle, MaterialHandle) = default;
};

/// How many vec4 parameters an element has for its material's shader.
inline constexpr std::size_t kMaterialParameters = 4;

/// Shaders see the time modulo this many seconds: a float counts them finely enough for smooth
/// motion only up to there. Motion with a period that divides it goes on without a jump.
inline constexpr float kMaterialTimePeriod = 3600.0F;

/// A rectangle whose pixels a material's shader computes. Placement, corners and clips are those
/// of Box; order among boxes with the same layer, stack and z is the order of the calls.
struct MaterialBox {
  /// An empty, unknown or removed one shows a magenta and black checkerboard.
  MaterialHandle material{};
  glm::vec2 center{0.0F};
  glm::vec2 size{0.0F};
  float rotation{0.0F};
  glm::vec4 color{1.0F};  // straight RGBA, `color` in the shader
  CornerRadii cornerRadii{0.0F};
  std::array<glm::vec4, kMaterialParameters> parameters{};  // `p0` to `p3`
  std::optional<ImageId> image{};  // elementImage(); white without one
  float time{0.0F};                // seconds; ignored by materials that do not use it
  std::uint8_t layer{0};
  float z{0.0F};
  std::uint16_t stack{0};
  glm::mat3 transform{1.0F};
  std::optional<ClipRect> clip{};
  ClipId clipId{kNoClipId};
};

}  // namespace plum
