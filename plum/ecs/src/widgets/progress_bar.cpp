// SPDX-License-Identifier: MPL-2.0
// ProgressBar: a filled track, or a sweeping segment when indeterminate.
#include "widget_parts.hpp"

#include <algorithm>
#include <cmath>

#include "plum/ecs/animation.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/layout.hpp"

namespace plum {

using namespace detail;

namespace {

constexpr float kSegment = 0.3F;  // indeterminate segment, as a fraction of the track
constexpr float kSweepSeconds = 1.4F;

double clockSeconds(const flecs::world& world) {
  const AnimationClock* clock = world.try_get<AnimationClock>();
  return clock != nullptr ? clock->last.seconds : 0.0;
}

}  // namespace

namespace detail {

void setUpProgressBar(flecs::entity bar) {
  bar.add<ProgressBarReady>();
  const ProgressBar p = bar.get<ProgressBar>();
  if (!bar.has<LayoutItem>()) {
    bar.set<LayoutItem>({SizeRule::grow(), SizeRule::fixed(p.height)});
  }
  if (!bar.has<BoxVisual>()) {
    bar.set<BoxVisual>({});
  }
  bar.set<Themed>({.box = ThemeColor::Field, .radius = ThemeRadius::Round});
  const flecs::entity fill = bar.world().entity()
                                 .child_of(bar)
                                 .add<WidgetPart>()
                                 .set<Transform2D>({})
                                 .set<BoxVisual>({.pivot = {0.0F, 0.0F}})
                                 .set<Themed>({.box = ThemeColor::Accent, .radius = ThemeRadius::Round})
                                 .add<Floating>();
  bar.ensure<ProgressBarState>().fill = fill;
}

void updateProgressBar(flecs::entity bar) {
  const ProgressBar& p = bar.get<ProgressBar>();
  const LayoutRect* rect = bar.try_get<LayoutRect>();
  const flecs::entity fill = bar.get<ProgressBarState>().fill;
  if (!alive(fill) || rect == nullptr) {
    return;
  }
  const float width = rect->size.x;
  float from = 0.0F;
  float to = width * std::clamp(p.value, 0.0F, 1.0F);
  if (p.indeterminate && !hiddenInTree(bar)) {
    requestFrame(bar.world());  // it sweeps
  }
  if (p.indeterminate) {
    // A segment entering on the left and leaving on the right, cut to the track.
    const float phase = static_cast<float>(std::fmod(clockSeconds(bar.world()), double{kSweepSeconds})) / kSweepSeconds;
    const float start = ((phase * (1.0F + kSegment)) - kSegment) * width;
    from = std::max(start, 0.0F);
    to = std::min(start + (kSegment * width), width);
  }
  setShown(fill, to - from > 0.5F);
  fill.ensure<Transform2D>().position = {from, 0.0F};
  fill.ensure<BoxVisual>().size = {std::max(to - from, 0.0F), rect->size.y};
}

}  // namespace detail

}  // namespace plum
