#include "engine/text/shaped_run.hpp"

#include <algorithm>
#include <map>

namespace engine {
namespace {

bool isContinuation(char c) { return (static_cast<unsigned char>(c) & 0xC0U) == 0x80U; }

}  // namespace

void ShapedRun::computeCarets(std::string_view text) {
  boundaries.clear();
  carets.clear();
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (!isContinuation(text[i])) {
      boundaries.push_back(static_cast<std::uint32_t>(i));
    }
  }
  boundaries.push_back(static_cast<std::uint32_t>(text.size()));

  // Each cluster's left edge and width, from the glyphs in visual order.
  struct Span {
    float start{};
    float width{};
  };
  std::map<std::uint32_t, Span> clusters;
  float pen = 0.0F;
  for (const ShapedGlyph& g : glyphs) {
    auto [it, inserted] = clusters.try_emplace(g.cluster, Span{pen, 0.0F});
    if (!inserted) {
      it->second.start = std::min(it->second.start, pen);
    }
    it->second.width += g.advance;
    pen += g.advance;
  }
  width = pen;

  // Characters take their cluster's position; several characters in one cluster share
  // its width evenly.
  carets.resize(boundaries.size(), width);
  for (std::size_t i = 0; i + 1 < boundaries.size(); ++i) {
    const std::uint32_t at = boundaries[i];
    auto it = clusters.upper_bound(at);
    if (it == clusters.begin()) {
      carets[i] = 0.0F;
      continue;
    }
    const auto next = it;
    --it;
    const std::uint32_t clusterEnd =
        next == clusters.end() ? static_cast<std::uint32_t>(text.size()) : next->first;
    const auto first = std::lower_bound(boundaries.begin(), boundaries.end(), it->first);
    const auto last = std::lower_bound(boundaries.begin(), boundaries.end(), clusterEnd);
    const auto count = static_cast<float>(std::max<std::ptrdiff_t>(last - first, 1));
    const auto index = static_cast<float>(std::lower_bound(first, last, at) - first);
    carets[i] = it->second.start + (it->second.width * index / count);
  }
}

float ShapedRun::caretAt(std::size_t byteOffset) const {
  if (boundaries.empty()) {
    return 0.0F;
  }
  const auto it = std::upper_bound(boundaries.begin(), boundaries.end(), byteOffset);
  if (it == boundaries.begin()) {
    return 0.0F;
  }
  return carets[static_cast<std::size_t>(it - boundaries.begin()) - 1];
}

std::size_t ShapedRun::offsetAt(float x) const {
  if (boundaries.empty()) {
    return 0;
  }
  for (std::size_t i = 0; i + 1 < boundaries.size(); ++i) {
    if (x < (carets[i] + carets[i + 1]) * 0.5F) {
      return boundaries[i];  // closer to this character's left edge
    }
  }
  return boundaries.back();
}

}  // namespace engine
