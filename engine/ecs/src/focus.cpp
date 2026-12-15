#include "engine/ecs/focus.hpp"

#include <algorithm>
#include <optional>
#include <vector>

#include "engine/core/profiling.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/theme.hpp"

namespace engine {
namespace {

bool alive(flecs::entity entity) { return entity.id() != 0 && entity.is_alive(); }

bool keepsFocus(flecs::entity entity) {
  for (flecs::entity e = entity; alive(e); e = e.parent()) {
    if (e.has<KeepsFocus>() || e.has<ScrollbarTrack>()) {
      return true;
    }
  }
  return false;
}

// Visible means no Hidden on the entity or any ancestor.
bool visible(flecs::entity entity) {
  for (flecs::entity e = entity; e.is_valid(); e = e.parent()) {
    if (e.has<Hidden>()) {
      return false;
    }
  }
  return true;
}

// Focusable entities in scene order, the same order submitDrawables() draws them in.
void collectFocusable(flecs::entity entity, std::vector<flecs::entity>& out) {
  if (entity.has<Hidden>()) {
    return;
  }
  if (entity.has<Focusable>()) {
    out.push_back(entity);
  }
  entity.children([&](flecs::entity child) { collectFocusable(child, out); });
}

}  // namespace

ShortcutStyle shortcutStyleOf(const flecs::world& world) {
  const KeyboardShortcuts* shortcuts = world.try_get<KeyboardShortcuts>();
  return shortcuts != nullptr ? shortcuts->style : hostShortcutStyle();
}

void setShortcutStyle(flecs::world& world, ShortcutStyle style) {
  world.set<KeyboardShortcuts>({style});
}

void registerFocusComponents(flecs::world& world) {
  world.component<KeyboardShortcuts>();
  world.component<KeepsFocus>();
  world.component<FocusRingStyle>();
  world.component<FocusRing>();
  world.component<Focusable>();
  world.component<Focused>();
  world.component<AcceptsText>();
  world.component<FocusGained>();
  world.component<FocusLost>();
  world.component<KeyInput>();
  world.component<TextInput>();
}

void FocusManager::focus(flecs::entity entity) {
  if (entity == focused_) {
    return;
  }
  if (alive(focused_)) {
    focused_.remove<Focused>();
    focused_.emit<FocusLost>();
  }
  focused_ = alive(entity) ? entity : flecs::entity{};
  if (focused_.is_valid()) {
    focused_.add<Focused>();
    focused_.emit<FocusGained>();
  }
}

void FocusManager::moveFocus(flecs::entity root, bool backwards) {
  std::vector<flecs::entity> order;
  collectFocusable(root, order);
  if (order.empty()) {
    focus({});
    return;
  }
  const auto current = std::ranges::find(order, focused_);
  const auto count = static_cast<std::ptrdiff_t>(order.size());
  std::ptrdiff_t index = 0;
  if (current == order.end()) {
    index = backwards ? count - 1 : 0;
  } else {
    index = (current - order.begin() + (backwards ? count - 1 : 1)) % count;
  }
  focus(order[static_cast<std::size_t>(index)]);
}

void FocusManager::update(flecs::entity root, std::span<const InputEvent> events,
                          const PointerInteraction* pointer) {
  ENGINE_ZONE_SCOPED;
  // Deleted or hidden entities cannot keep focus.
  if (focused_.is_valid() && (!alive(focused_) || !visible(focused_))) {
    focus({});
  }

  // Presses on KeepsFocus entities (scrollbars, popup lists) leave focus where it is.
  if (pointer != nullptr && pointer->pressedThisFrame() && !keepsFocus(pointer->pressTopmost())) {
    const flecs::entity target = pointer->pressTarget();
    focus(alive(target) && target.has<Focusable>() ? target : flecs::entity{});
  }

  for (const InputEvent& event : events) {
    if (const auto* key = std::get_if<KeyEvent>(&event)) {
      const bool pressed = key->action != KeyAction::Release;
      if (key->key == Key::Tab && pressed) {
        moveFocus(root, key->modifiers.shift);
        continue;
      }
      KeyInput input{*key};
      const bool handled = bubble(alive(focused_) ? focused_ : root, input);
      if (!alive(focused_)) {
        continue;
      }
      if (!handled && key->key == Key::Escape && key->action == KeyAction::Press) {
        focus({});  // Escape that nobody needed: leave the focused control
        continue;
      }
      const bool activates = key->action == KeyAction::Press &&
                             (key->key == Key::Enter || key->key == Key::Space) &&
                             focused_.has<Interactive>() && !focused_.has<AcceptsText>();
      if (activates && !handled && alive(focused_)) {  // a handler that used the key wins
        Click click{};
        bubble(focused_, click);
      }
    } else if (const auto* text = std::get_if<TextEvent>(&event)) {
      TextInput input{text->codepoint};
      bubble(alive(focused_) ? focused_ : root, input);
    }
  }
  updateRing(root.world());
}

void FocusManager::updateRing(flecs::world world) {
  const FocusRingStyle style = world.has<FocusRingStyle>() ? world.get<FocusRingStyle>() : FocusRingStyle{};
  // The ring is a child of the focused entity, so it is deleted with it: make a new one.
  if (!alive(ring_)) {
    ring_ = world.entity().add<FocusRing>().add<Floating>().set<Transform2D>({}).set<BorderVisual>({}).add<Hidden>();
  }
  // Where the focused entity is drawn: its laid-out rect, else its box or image.
  std::optional<glm::vec4> area;  // top-left x, y, width, height in its local space
  CornerRadii radii{0.0F};        // of the focused entity's box, fitted to its area
  if (alive(focused_)) {
    const BoxVisual* box = focused_.try_get<BoxVisual>();
    if (const LayoutRect* rect = focused_.try_get<LayoutRect>()) {
      area = glm::vec4{0.0F, 0.0F, rect->size};
    } else if (box != nullptr) {
      area = glm::vec4{localCenter(*box) - (box->size * 0.5F), box->size};
    } else if (const ImageVisual* image = focused_.try_get<ImageVisual>()) {
      area = glm::vec4{localCenter(*image) - (image->size * 0.5F), image->size};
    }
    if (area) {
      radii = fitCornerRadii(glm::vec2{area->z, area->w}, cornerRadiiOf(focused_));
    }
  }
  if (!style.enabled || !area) {
    if (!ring_.has<Hidden>()) {
      ring_.add<Hidden>();
    }
    return;
  }
  if (ring_.parent() != focused_) {
    ring_.child_of(focused_);
  }
  const float out = style.gap + style.width;
  const DrawOrder order = focused_.has<DrawOrder>() ? focused_.get<DrawOrder>() : DrawOrder{};
  ring_.set<Transform2D>({.position = glm::vec2{area->x, area->y} - out});
  // Rounded corners stay parallel to the entity's: radius + distance; square ones stay square.
  const CornerRadii ringRadii = glm::mix(CornerRadii{0.0F}, radii + out, glm::greaterThan(radii, CornerRadii{0.0F}));
  ring_.set<BorderVisual>({.size = glm::vec2{area->z, area->w} + (2.0F * out), .width = style.width,
                           .color = style.color.value_or(themeOf(world)[ThemeColor::Focus]),
                           .cornerRadii = ringRadii});
  ring_.set<DrawOrder>({.layer = order.layer, .z = order.z + style.zOffset});
  if (ring_.has<Hidden>()) {
    ring_.remove<Hidden>();
  }
  // World transforms ran before this update: place the ring for this frame's drawing.
  if (const WorldTransform2D* placement = focused_.try_get<WorldTransform2D>()) {
    updateWorldTransforms(ring_, placement->matrix);
  }
}

}  // namespace engine
