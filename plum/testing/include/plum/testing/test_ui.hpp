// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/accessibility/accessibility.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/platform/input.hpp"
#include "plum/testing/test_renderer.hpp"

namespace plum::testing {

struct TestUiConfig {
  glm::vec2 size{800, 600};            // the window's, logical pixels
  std::filesystem::path assets{};      // where images and fonts are (AssetConfig::root); empty: no caches
  std::filesystem::path font{};        // the default font in it; without one text has no size
};

/// A whole UI for a test: a world with its UiSystem, a scene root, frames when the test says
/// so, and a user's gestures. No window, GPU or test framework is needed; a clock of its own
/// goes on by a sixtieth of a second a frame.
///
///     plum::testing::TestUi test;
///     const flecs::entity box = plum::spawn(test.root(), plum::Checkbox{.label = "Sound"});
///     test.frame();
///     test.click(box);
///     check(box.get<plum::Checkbox>().checked);
class TestUi {
 public:
  explicit TestUi(TestUiConfig config = {});
  ~TestUi();
  TestUi(const TestUi&) = delete;
  TestUi& operator=(const TestUi&) = delete;
  TestUi(TestUi&&) = delete;
  TestUi& operator=(TestUi&&) = delete;

  [[nodiscard]] flecs::world& world();
  [[nodiscard]] flecs::entity root() const;
  [[nodiscard]] UiSystem& ui();
  /// What the last frame drew.
  [[nodiscard]] const TestRenderer& renderer() const;

  /// Updates and draws the UI `count` times, with the pointer where it is.
  void frame(int count = 1);
  /// Moves the pointer to a point of the window (a frame).
  void movePointer(glm::vec2 to);
  /// The left button at the pointer's place (a frame each). A drag: movePointer(), pointerDown(),
  /// movePointer()..., pointerUp().
  void pointerDown();
  void pointerUp();
  /// Moves the pointer there, presses and releases.
  void click(glm::vec2 at);
  void click(flecs::entity entity) { click(center(entity)); }
  /// Presses and releases a key (a frame each); it goes to what has the focus.
  void press(Key key, KeyModifiers modifiers = {});
  /// Types UTF-8 text (a frame).
  void type(std::string_view text);

  /// The middle of an entity's LayoutRect, or else of its BoxVisual or ImageVisual, in the
  /// window: where click() hits it, turned and scaled as it is drawn.
  [[nodiscard]] static glm::vec2 center(flecs::entity entity);
  [[nodiscard]] flecs::entity focused();

  /// What screen readers are told about an entity; nullopt: it is no node of its own.
  [[nodiscard]] std::optional<AccessNode> accessNode(flecs::entity entity);
  /// Asks for something as a screen reader does (a frame).
  void request(flecs::entity entity, AccessAction action, std::optional<double> number = {});

 private:
  struct State;
  void update(std::vector<InputEvent> events = {});
  std::unique_ptr<State> state_;
};

}  // namespace plum::testing
