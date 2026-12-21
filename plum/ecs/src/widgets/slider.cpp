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
  float value = slider.min + (t * (slider.max - slider.min));
  if (slider.step > 0.0F) {
    value = slider.min + (std::round((value - slider.min) / slider.step) * slider.step);
  }
  return std::clamp(value, std::min(slider.min, slider.max), std::max(slider.min, slider.max));
}

void setSliderValue(flecs::entity slider, float value) {
  Slider& s = slider.ensure<Slider>();
  if (s.value == value) {
    return;
  }
  s.value = value;
  slider.modified<Slider>();
  slider.emit<ValueChanged>({value});
}
}  // namespace

namespace detail {

void setUpSlider(flecs::entity slider) {
  const Slider s = slider.get<Slider>();
  if (!slider.has<BoxVisual>()) {
    slider.set<BoxVisual>({});
    styleBox(slider, s.trackColor, ThemeColor::Field, false);
  }
  styleCorners(slider, ThemeRadius::Round);
  slider.add<Interactive>().add<SliderReady>();
  const DrawOrder order = slider.has<DrawOrder>() ? slider.get<DrawOrder>() : DrawOrder{};
  const flecs::entity knob = slider.world()
                                 .entity()
                                 .child_of(slider)
                                 .add<WidgetPart>()
                                 .add<SliderKnob>()
                                 .add<Floating>()
                                 .set<Transform2D>({})
                                 .set<DrawOrder>({.layer = order.layer, .z = order.z + 1.0F})
                                 .set<BoxVisual>({.size = glm::vec2{s.knobSize}})
                                 .set<Draggable>({.vertical = false, .threshold = 0.0F});
  styleBox(knob, s.knobColor, ThemeColor::Accent, true);
  styleCorners(knob, ThemeRadius::Round);
  knob.observe<DragMove>([slider](DragMove& move) {
    const LayoutRect* rect = slider.try_get<LayoutRect>();
    if (rect != nullptr) {
      setSliderValue(slider, sliderValueAt(slider.get<Slider>(), move.position.x, rect->size.x));
    }
  });
  // A click on the track jumps there.
  slider.observe<Click>([slider](Click& click) {
    const LayoutRect* rect = slider.try_get<LayoutRect>();
    const WorldTransform2D* world = slider.try_get<WorldTransform2D>();
    if (rect == nullptr || world == nullptr || std::abs(glm::determinant(world->matrix)) < 1e-12F) {
      return;
    }
    const glm::vec2 local{glm::inverse(world->matrix) * glm::vec3{click.position, 1.0F}};
    setSliderValue(slider, sliderValueAt(slider.get<Slider>(), local.x, rect->size.x));
    click.handled = true;
  });
}

void placeKnob(flecs::entity slider, const Slider& s) {
  const LayoutRect* rect = slider.try_get<LayoutRect>();
  if (rect == nullptr) {
    return;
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
