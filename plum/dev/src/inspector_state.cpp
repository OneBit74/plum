// SPDX-License-Identifier: MPL-2.0
#include "inspector_state.hpp"

#include <algorithm>

#include "plum/ecs/native_window.hpp"
#include "handles.hpp"
#include "tree_edit.hpp"

namespace plum::dev {
namespace {

constexpr float kLargeNudge = 10.0F;  // pixels an arrow key moves with Shift held

bool isThere(flecs::entity entity) { return entity.is_alive() && !isSetAside(entity); }

}  // namespace

flecs::entity InspectorState::selection() const {
  if (isThere(selected.current)) {
    return selected.current;
  }
  const auto next = std::ranges::find_if(selected.others, isThere);
  return next != selected.others.end() ? *next : flecs::entity{};
}

Selection InspectorState::selectedAll() const {
  Selection found{selection()};
  for (const flecs::entity other : selected.others) {
    if (other != found.current && isThere(other)) {
      found.others.push_back(other);
    }
  }
  return found;
}

flecs::entity InspectorState::inApplication() const {
  return pointedOut.is_alive() && !isSetAside(pointedOut) ? pointedOut : selection();
}

Selection InspectorState::allInApplication() const {
  const flecs::entity one = inApplication();
  return one == pointedOut ? Selection{one} : selectedAll();
}

flecs::entity InspectorState::windowOf(flecs::entity panel) const {
  const flecs::entity shownIn = panel.is_valid() ? windowRootOf(panel) : flecs::entity{};
  return shownIn.is_valid() && shownIn.has<NativeWindow>() ? shownIn : window;
}

bool nudgeKey(InspectorState& state, const KeyEvent& key, std::span<const Nudged> entities) {
  if (key.action == KeyAction::Release || (key.modifiers != KeyModifiers{} && key.modifiers != KeyModifiers{.shift = true})) {
    return false;
  }
  const float step = key.modifiers.shift ? kLargeNudge : 1.0F;
  glm::vec2 by{0.0F};
  switch (key.key) {
    case Key::Left: by.x = -step; break;
    case Key::Right: by.x = step; break;
    case Key::Up: by.y = -step; break;
    case Key::Down: by.y = step; break;
    default: return false;
  }
  if (key.action == KeyAction::Press) {
    state.history.endMerge();
  }
  if (!nudge(state.history, entities, by)) {
    return false;
  }
  ++state.writes;
  return true;
}

}  // namespace plum::dev
