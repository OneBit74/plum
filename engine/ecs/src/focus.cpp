#include "engine/ecs/focus.hpp"

#include <algorithm>
#include <vector>

#include "engine/core/profiling.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/scroll.hpp"

namespace engine {
namespace {

bool alive(flecs::entity entity) { return entity.id() != 0 && entity.is_alive(); }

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

void registerFocusComponents(flecs::world& world) {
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

  // Pressing a scrollbar leaves focus where it is (it only scrolls).
  if (pointer != nullptr && pointer->pressedThisFrame() &&
      !(alive(pointer->pressTarget()) && pointer->pressTarget().has<ScrollbarTrack>())) {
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
      if (activates && alive(focused_)) {
        Click click{};
        bubble(focused_, click);
      }
    } else if (const auto* text = std::get_if<TextEvent>(&event)) {
      TextInput input{text->codepoint};
      bubble(alive(focused_) ? focused_ : root, input);
    }
  }
}

}  // namespace engine
