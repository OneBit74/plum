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

struct UiTestConfig {
  glm::vec2 size{800, 600};            // the window's, logical pixels
  std::filesystem::path assets{};      // where images and fonts are (AssetConfig::root); empty: no caches
  std::filesystem::path font{};        // the default font in it; without one text has no size
};

/// A whole UI for a test: a world with its UiSystem, a scene root, and a user's gestures. No
/// window, GPU or test framework is needed; time goes on by a sixtieth of a second a frame.
///
///     plum::testing::UiTest test;
///     buildScene(test.root());
///     test.click("Add one");
///     check(test.shows("Clicked 1 times"));
///
/// Things are found by the name a screen reader says (docs/GUIDE.md, "Accessibility"): the text of
/// a button or a label, or what Accessible::name says. A test of a widget may use its entities.
///
/// click(), press(), type() and what looks something up by its name run the frames it takes to show
/// every change; frame(), the pointer functions and request() run exactly those they say. Not from
/// inside event handlers.
class UiTest {
 public:
  explicit UiTest(const UiTestConfig& config = {});
  ~UiTest();
  UiTest(const UiTest&) = delete;
  UiTest& operator=(const UiTest&) = delete;
  UiTest(UiTest&&) = delete;
  UiTest& operator=(UiTest&&) = delete;

  /// The entity to build the UI in.
  [[nodiscard]] flecs::entity root() const;
  [[nodiscard]] flecs::world& world();
  [[nodiscard]] UiSystem& ui();
  /// What the last frame drew.
  [[nodiscard]] const TestRenderer& renderer() const;

  /// Updates and draws the UI `count` times, with the pointer where it is.
  void frame(int count = 1);
  /// Runs frames until `seconds` have passed for the UI, without waiting for them.
  void wait(double seconds);

  /// The first entity with this name, of any role or of `role`; invalid when there is none or it is
  /// hidden.
  [[nodiscard]] flecs::entity find(std::string_view name, AccessRole role = AccessRole::Unknown);
  [[nodiscard]] bool shows(std::string_view name, AccessRole role = AccessRole::Unknown) { return find(name, role).id() != 0; }

  /// Moves the pointer to the middle of the entity, wherever that is drawn, presses and releases:
  /// what lies over it gets the click. Throws std::runtime_error when it is not shown.
  void click(flecs::entity entity);
  /// The same for the entity of this name; the error tells what there is instead.
  void click(std::string_view name, AccessRole role = AccessRole::Unknown);
  /// The same for a point of the window.
  void click(glm::vec2 at);
  /// Presses and releases a key; it goes to what has the focus. Key::Tab moves that.
  void press(Key key, KeyModifiers modifiers = {});
  /// Types UTF-8 text into what has the focus.
  void type(std::string_view text);

  /// Moves the pointer to a point of the window (a frame).
  void movePointer(glm::vec2 to);
  /// The left button at the pointer's place (a frame each). A drag: movePointer(), pointerDown(),
  /// movePointer()..., pointerUp().
  void pointerDown();
  void pointerUp();
  /// The middle of an entity's LayoutRect, or else of its BoxVisual or ImageVisual, in the
  /// window: where click() hits it, turned and scaled as it is drawn.
  [[nodiscard]] static glm::vec2 center(flecs::entity entity);

  /// What has the keyboard's focus; invalid when nothing has.
  [[nodiscard]] flecs::entity focused();
  /// Its name; empty when nothing has the focus.
  [[nodiscard]] std::string focusedName();

  /// What screen readers were told about an entity in the last frame; nullopt: it is no node of its own.
  [[nodiscard]] std::optional<AccessNode> accessNode(flecs::entity entity);
  /// Asks for something as a screen reader does (a frame).
  void request(flecs::entity entity, AccessAction action, std::optional<double> number = {});

  /// All that is there, a line for each: `CheckBox "Learn PLUM" checked`. For looking at when a test
  /// fails.
  [[nodiscard]] std::string describe();

 private:
  struct State;
  void update(std::vector<InputEvent> events = {});
  void settle();
  [[nodiscard]] std::vector<AccessNode> nodes();
  std::unique_ptr<State> state_;
};

}  // namespace plum::testing
