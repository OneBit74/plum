#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "engine/render/box.hpp"

namespace engine {

/// Matches the bgfx vertex layout: Position as 2 floats, Color0 as 4 normalized bytes.
struct BoxVertex {
  float x{};
  float y{};
  std::uint32_t abgr{};  // premultiplied; bytes in memory are R, G, B, A
};

/// A run of quads that shares one layer and one material.
struct BoxBatch {
  std::uint8_t layer{};
  MaterialId material{};
  std::uint32_t firstQuad{};
  std::uint32_t quadCount{};
};

/// Collects boxes for a frame and turns them into sorted quads and batches. Pure CPU code,
/// no bgfx, so the ordering and batching rules are unit-testable.
class BoxBatcher {
 public:
  /// 4 vertices per quad must stay addressable by 16-bit indices.
  static constexpr std::uint32_t kMaxQuadsPerBatch = 65536 / 4;

  void add(const Box& box) { boxes_.push_back(box); }
  void clear();

  /// Sorts by (layer, z, material), keeping submission order for ties so that blending
  /// stays predictable, then emits 4 vertices per box and the batches over them.
  void build();

  [[nodiscard]] std::span<const BoxVertex> vertices() const { return vertices_; }
  [[nodiscard]] std::span<const BoxBatch> batches() const { return batches_; }

 private:
  std::vector<Box> boxes_;
  std::vector<BoxVertex> vertices_;
  std::vector<BoxBatch> batches_;
};

/// Converts straight RGBA in [0, 1] to premultiplied, packed for BoxVertex::abgr.
[[nodiscard]] std::uint32_t packPremultiplied(const glm::vec4& color);

}  // namespace engine
