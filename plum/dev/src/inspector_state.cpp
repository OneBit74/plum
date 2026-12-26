// SPDX-License-Identifier: MPL-2.0
#include "inspector_state.hpp"

#include "plum/ecs/native_window.hpp"
#include "handles.hpp"
#include "tree_edit.hpp"

namespace plum::dev {
namespace {

constexpr float kLargeNudge = 10.0F;  // pixels an arrow key moves with Shift held

}  // namespace

flecs::entity InspectorState::selection() const {
  return selected.is_alive() && !isSetAside(selected) ? selected : flecs::entity{};
}

flecs::entity InspectorState::inApplication() const {
  return pointedOut.is_alive() && !isSetAside(pointedOut) ? pointedOut : selection();
}

flecs::entity InspectorState::windowOf(flecs::entity panel) const {
  const flecs::entity shownIn = panel.is_valid() ? windowRootOf(panel) : flecs::entity{};
  return shownIn.is_valid() && shownIn.has<NativeWindow>() ? shownIn : window;
}

bool nudgeKey(InspectorState& state, const KeyEvent& key, flecs::entity entity, flecs::entity shown) {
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
  if (!nudge(state.history, entity, shown, by)) {
    return false;
  }
  ++state.writes;
  return true;
}

}  // namespace plum::dev
