// SPDX-License-Identifier: MPL-2.0
#pragma once

// The base of tests that run a whole UiSystem: a world, a mock renderer and a scene root,
// frames with a pointer and events, and the usual gestures.

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include <flecs.h>
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <glm/glm.hpp>

#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/platform/input.hpp"
#include "plum/render/affine2d.hpp"
#include "mocks.hpp"

namespace plum::testing_support {

/// The middle of a laid-out entity in window pixels.
[[nodiscard]] inline glm::vec2 centerOf(flecs::entity e) {
  return transformPoint(e.get<WorldTransform2D>().matrix, e.get<LayoutRect>().size * 0.5F);
}

/// Tests whose frames differ (the pointer outside the window, a running clock) define their
/// own frame(); the gestures here use this one.
class UiFixture : public ::testing::Test {
 protected:
  explicit UiFixture(glm::vec2 viewport = {800, 600}, IClipboard* clipboard = nullptr) : ui{world, clipboard} {
    ON_CALL(renderer, viewportSize()).WillByDefault(::testing::Return(viewport));
  }

  /// One update with the pointer in the window.
  float uiSeconds{0.0F};  // the time of frames that name none; tests of animations move it
  void frame(PointerState pointer = {}, std::vector<InputEvent> events = {}, float seconds = 0.0F) {
    pointer.inside = true;
    ui.update(root, {.pointer = std::move(pointer), .events = events, .seconds = std::max(seconds, uiSeconds)}, renderer);
  }
  /// A press and a release, a frame each.
  void click(glm::vec2 at) {
    frame({.position = at, .primaryDown = true});
    frame({.position = at});
  }
  void press(Key key, KeyModifiers modifiers = {}) {
    frame({}, {KeyEvent{.key = key, .action = KeyAction::Press, .modifiers = modifiers}});
  }
  void type(const std::u32string& text) {
    std::vector<InputEvent> events;
    for (const char32_t c : text) {
      events.emplace_back(TextEvent{c});
    }
    frame({}, std::move(events));
  }
  [[nodiscard]] static glm::vec2 center(flecs::entity e) { return centerOf(e); }

  flecs::world world;
  UiSystem ui;
  ::testing::NiceMock<MockRenderer> renderer;
  flecs::entity root = world.entity().set<Transform2D>({});
};

}  // namespace plum::testing_support
