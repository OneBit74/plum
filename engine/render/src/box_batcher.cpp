#include "engine/render/box_batcher.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <tuple>

namespace engine {
namespace {

std::uint32_t toByte(float value) {
  return static_cast<std::uint32_t>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F));
}

void appendQuad(const Box& box, std::vector<BoxVertex>& out) {
  const glm::vec2 half = box.size * 0.5F;
  const float c = std::cos(box.rotation);
  const float s = std::sin(box.rotation);
  const std::uint32_t abgr = packPremultiplied(box.color);

  // Top-left, top-right, bottom-right, bottom-left before rotation.
  const std::array<glm::vec2, 4> corners{{{-half.x, -half.y},
                                          {half.x, -half.y},
                                          {half.x, half.y},
                                          {-half.x, half.y}}};
  for (const glm::vec2& corner : corners) {
    const glm::vec2 rotated{(corner.x * c) - (corner.y * s), (corner.x * s) + (corner.y * c)};
    const glm::vec2 position = box.center + rotated;
    out.push_back({position.x, position.y, abgr});
  }
}

}  // namespace

std::uint32_t packPremultiplied(const glm::vec4& color) {
  const float alpha = std::clamp(color.a, 0.0F, 1.0F);
  return (toByte(alpha) << 24U) | (toByte(color.b * alpha) << 16U) |
         (toByte(color.g * alpha) << 8U) | toByte(color.r * alpha);
}

void BoxBatcher::clear() {
  boxes_.clear();
  vertices_.clear();
  batches_.clear();
}

void BoxBatcher::build() {
  vertices_.clear();
  batches_.clear();

  std::ranges::stable_sort(boxes_, [](const Box& a, const Box& b) {
    return std::tie(a.layer, a.z, a.material) < std::tie(b.layer, b.z, b.material);
  });

  vertices_.reserve(boxes_.size() * 4);
  for (std::uint32_t quad = 0; quad < boxes_.size(); ++quad) {
    const Box& box = boxes_[quad];
    appendQuad(box, vertices_);

    const bool startsBatch = batches_.empty() || batches_.back().layer != box.layer ||
                             batches_.back().material != box.material ||
                             batches_.back().quadCount == kMaxQuadsPerBatch;
    if (startsBatch) {
      batches_.push_back({.layer = box.layer, .material = box.material, .firstQuad = quad});
    }
    ++batches_.back().quadCount;
  }
}

}  // namespace engine
