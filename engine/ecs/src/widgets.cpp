#include "engine/ecs/widgets.hpp"

#include <algorithm>
#include <cmath>

#include "engine/core/profiling.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/scene.hpp"

namespace engine {
namespace {

// Set-up markers, so each widget part is configured once.
struct ReorderItem {};
struct HandleReady {};
struct SliderReady {};

bool alive(flecs::entity e) { return e.id() != 0 && e.is_alive(); }

// --- ReorderableChildren ---

void setUpReorderItem(flecs::entity container, flecs::entity item, const std::string& kind) {
  item.set<Draggable>({.dropKind = kind}).set<DropTarget>({.accepts = kind}).add<ReorderItem>();
  item.observe<Drop>([item, container](Drop& drop) {
    const LayoutRect* rect = item.try_get<LayoutRect>();
    const LayoutContainer* layout = container.try_get<LayoutContainer>();
    if (rect == nullptr || !alive(drop.dragged) || drop.dragged.parent() != container) {
      return;
    }
    const int axis = layout != nullptr && layout->direction == LayoutDirection::Row ? 0 : 1;
    if (drop.local[axis] < rect->size[axis] * 0.5F) {
      placeBefore(drop.dragged, item);
    } else {
      placeAfter(drop.dragged, item);
    }
    container.emit<Reordered>({drop.dragged});
  });
}

// --- ResizeHandle ---

flecs::entity handleTarget(flecs::entity handle, const ResizeHandle& resize) {
  return alive(resize.target) ? resize.target : handle.parent();
}

void setUpHandle(flecs::entity handle) {
  if (!handle.has<BoxVisual>()) {
    handle.set<BoxVisual>({.color = {0.45F, 0.47F, 0.55F, 0.8F}});
  }
  handle.set<Draggable>({.threshold = 0.0F}).add<HandleReady>();
  handle.observe<DragMove>([handle](DragMove& move) {
    const ResizeHandle& resize = handle.get<ResizeHandle>();
    const flecs::entity target = handleTarget(handle, resize);
    if (!alive(target)) {
      return;
    }
    const LayoutRect* rect = target.try_get<LayoutRect>();
    const glm::vec2 floor = glm::max(resize.min, rect != nullptr ? rect->contentMin : glm::vec2{0.0F});
    const glm::vec2 wanted = glm::clamp(move.position + resize.size, floor, glm::max(resize.max, floor));
    LayoutItem& item = target.ensure<LayoutItem>();
    if (resize.horizontal) {
      item.width = SizeRule::fixed(wanted.x);
    }
    if (resize.vertical) {
      item.height = SizeRule::fixed(wanted.y);
    }
    target.modified<LayoutItem>();
  });
}

void placeHandle(flecs::entity handle, const ResizeHandle& resize) {
  const flecs::entity target = handleTarget(handle, resize);
  const LayoutRect* rect = alive(target) ? target.try_get<LayoutRect>() : nullptr;
  if (rect == nullptr || handle.has<Dragging>()) {
    return;  // while dragged it follows the pointer
  }
  handle.ensure<Transform2D>().position = rect->size - resize.size;
  BoxVisual& box = handle.ensure<BoxVisual>();
  box.size = glm::vec2{resize.size};
  box.pivot = glm::vec2{0.0F};
}

// --- Slider ---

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

void setUpSlider(flecs::entity slider) {
  const Slider& s = slider.get<Slider>();
  if (!slider.has<BoxVisual>()) {
    slider.set<BoxVisual>({.color = s.trackColor});
  }
  slider.add<Interactive>().add<SliderReady>();
  const DrawOrder order = slider.has<DrawOrder>() ? slider.get<DrawOrder>() : DrawOrder{};
  const flecs::entity knob = slider.world()
                                 .entity()
                                 .child_of(slider)
                                 .add<SliderKnob>()
                                 .set<Transform2D>({})
                                 .set<DrawOrder>({.layer = order.layer, .z = order.z + 1.0F})
                                 .set<BoxVisual>({.size = glm::vec2{s.knobSize}, .color = s.knobColor})
                                 .set<InteractiveColors>(InteractiveColors::fromBase(s.knobColor))
                                 .set<Draggable>({.vertical = false, .threshold = 0.0F});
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

}  // namespace

void registerWidgetComponents(flecs::world& world) {
  world.component<ReorderableChildren>();
  world.component<Reordered>();
  world.component<ResizeHandle>();
  world.component<Slider>();
  world.component<SliderKnob>();
  world.component<ValueChanged>();
  world.component<ReorderItem>();
  world.component<HandleReady>();
  world.component<SliderReady>();
}

void updateWidgets(flecs::world& world) {
  ENGINE_ZONE_SCOPED;
  // Set-up first (it adds components and observers), collected so no query is iterated
  // while entities change tables.
  std::vector<std::pair<flecs::entity, flecs::entity>> newItems;
  world.each([&](flecs::entity container, const ReorderableChildren&) {
    container.children([&](flecs::entity child) {
      if (child.has<LayoutItem>() && !child.has<ReorderItem>()) {
        newItems.emplace_back(container, child);
      }
    });
  });
  for (const auto& [container, child] : newItems) {
    setUpReorderItem(container, child, container.get<ReorderableChildren>().kind);
  }
  std::vector<flecs::entity> newHandles;
  std::vector<flecs::entity> newSliders;
  world.each([&](flecs::entity e, const ResizeHandle&) {
    if (!e.has<HandleReady>()) {
      newHandles.push_back(e);
    }
  });
  world.each([&](flecs::entity e, const Slider&) {
    if (!e.has<SliderReady>()) {
      newSliders.push_back(e);
    }
  });
  for (const flecs::entity e : newHandles) {
    setUpHandle(e);
  }
  for (const flecs::entity e : newSliders) {
    setUpSlider(e);
  }
  // Placement from this frame's layout.
  world.each([](flecs::entity e, const ResizeHandle& resize) { placeHandle(e, resize); });
  world.each([](flecs::entity e, const Slider& slider) { placeKnob(e, slider); });
}

}  // namespace engine
