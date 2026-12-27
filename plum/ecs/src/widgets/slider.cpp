// SPDX-License-Identifier: MPL-2.0
// Slider.
#include "widget_parts.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "plum/core/profiling.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/text/utf8.hpp"

namespace plum {

using namespace detail;  // the shared helpers and per-type steps (widget_parts.hpp)

namespace {

float sliderValueAt(const Slider& slider, float x, float width) {
  const float t = width > 0.0F ? std::clamp(x / width, 0.0F, 1.0F) : 0.0F;
  return slider.min + (t * (slider.max - slider.min));
}

void onSliderKey(flecs::entity slider, KeyInput& input) {
  if (!adjusts(input.event) || !slider.has<Slider>()) {
    return;
  }
  const Slider& s = slider.get<Slider>();
  if (const std::optional<LocalArrow> arrow = localArrow(slider, input.event.key)) {
    if (arrow->axis != 0) {
      return;  // across it: the containers around it scroll, or the focus moves on
    }
    stepSlider(slider, arrow->sign, false);
  } else {
    switch (input.event.key) {
      case Key::PageUp:
        stepSlider(slider, 1.0F, true);
        break;
      case Key::PageDown:
        stepSlider(slider, -1.0F, true);
        break;
      case Key::Home:
        setSliderValue(slider, s.min);
        break;
      case Key::End:
        setSliderValue(slider, s.max);
        break;
      default:
        return;
    }
  }
  input.handled = true;
}
}  // namespace

namespace detail {

void setSliderValue(flecs::entity slider, float value) {
  Slider& s = slider.ensure<Slider>();
  if (s.step > 0.0F) {
    value = s.min + (std::round((value - s.min) / s.step) * s.step);
  }
  value = std::clamp(value, std::min(s.min, s.max), std::max(s.min, s.max));
  if (s.value == value) {
    return;
  }
  s.value = value;
  slider.modified<Slider>();
  slider.emit<ValueChanged>({value});
}

void stepSlider(flecs::entity slider, float direction, bool large) {
  const Slider& s = slider.get<Slider>();
  const float range = s.max - s.min;  // negative: the maximum is on the left
  float size = std::abs(range) * (large ? kKeyPage : kKeyStep);
  if (s.step > 0.0F) {
    // A large one is a tenth of the range in whole steps, but never as small as an arrow's.
    size = s.step * (large ? std::max(2.0F, std::round(size / s.step)) : 1.0F);
  }
  setSliderValue(slider, s.value + (range < 0.0F ? -direction : direction) * size);
}

void setUpSlider(flecs::entity slider) {
  const Slider s = slider.get<Slider>();
  if (!slider.has<BoxVisual>()) {
    slider.set<BoxVisual>({});
    styleBox(slider, s.trackColor, ThemeColor::Field, false);
  }
  styleCorners(slider, ThemeRadius::Round);
  makeAdjustable(slider);
  slider.set<FocusRingMargin>({}).add<SliderReady>();
  noteKept(slider, slider.world().component<FocusRingMargin>());  // by placeKnob()
  const DrawOrder order = slider.has<DrawOrder>() ? slider.get<DrawOrder>() : DrawOrder{};
  const flecs::entity knob = slider.world()
                                 .entity()
                                 .child_of(slider)
                                 .add<WidgetPart>()
                                 .add<SliderKnob>()
                                 .add<FocusesParent>()
                                 .add<Floating>()
                                 .set<Transform2D>({})
                                 .set<DrawOrder>({.layer = order.layer, .z = order.z + 1.0F})
                                 .set<BoxVisual>({.size = glm::vec2{s.knobSize}})
                                 .set<Draggable>({.vertical = false, .threshold = 0.0F});
  styleBox(knob, s.knobColor, ThemeColor::Accent, true);
  styleCorners(knob, ThemeRadius::Round);
  knob.observe<DragMove>([slider](DragMove& move) {
    const LayoutRect* rect = slider.try_get<LayoutRect>();
    if (rect != nullptr && slider.has<Slider>()) {
      setSliderValue(slider, sliderValueAt(slider.get<Slider>(), move.position.x, rect->size.x));
    }
  });
  // A click on the track jumps there.
  slider.observe<Click>([slider](Click& click) {
    const LayoutRect* rect = slider.try_get<LayoutRect>();
    const std::optional<glm::vec2> local = toLocal(slider, click.position);
    if (rect == nullptr || !local || !slider.has<Slider>()) {
      return;
    }
    setSliderValue(slider, sliderValueAt(slider.get<Slider>(), local->x, rect->size.x));
    click.handled = true;
  });
  slider.observe<KeyInput>([slider](KeyInput& input) { onSliderKey(slider, input); });
}

void placeKnob(flecs::entity slider, const Slider& s) {
  const LayoutRect* rect = slider.try_get<LayoutRect>();
  if (rect == nullptr) {
    return;
  }
  if (FocusRingMargin* margin = slider.try_get_mut<FocusRingMargin>()) {  // the ring goes around the knob too
    margin->size = {s.knobSize * 0.5F, std::max(0.0F, (s.knobSize - rect->size.y) * 0.5F)};
  }
  slider.children([&](flecs::entity knob) {
    if (!knob.has<SliderKnob>()) {
      return;
    }
    Draggable& drag = knob.ensure<Draggable>();
    drag.min = {0.0F, rect->size.y * 0.5F};
    drag.max = {rect->size.x, rect->size.y * 0.5F};
    if (!knob.has<Dragging>()) {
      const float range = s.max - s.min;
      const float t = range != 0.0F ? std::clamp((s.value - s.min) / range, 0.0F, 1.0F) : 0.0F;
      knob.ensure<Transform2D>().position = {t * rect->size.x, rect->size.y * 0.5F};
    }
  });
}
}  // namespace detail

}  // namespace plum
