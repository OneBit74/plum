// SPDX-License-Identifier: MPL-2.0
#pragma once

// Testing a UI without a window and a GPU: a test builds the UI as the program does, uses it as a
// person would, and looks at what became of it. Works with any test framework, or none.
//
//     plum::UiTest test;
//     buildScene(test.root());
//     test.click("Add one");
//     EXPECT_TRUE(test.shows("Clicked 1 times"));
//
// Things are found by the name a screen reader says (docs/GUIDE.md, "Accessibility"): the text of
// a button or a label, or what Accessible::name says.

#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/accessibility/accessibility.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/platform/input.hpp"
#include "plum/render/null_renderer.hpp"

namespace plum {

/// A world with a UiSystem and a root that is as large as the window would be. What changes the
/// UI runs the frames it takes to show, so the next line sees the result.
///
/// Not from inside event handlers. Texts have no size (NullRenderer has no fonts): a test of what
/// fits where needs the real ones.
class UiTest {
 public:
  explicit UiTest(glm::vec2 window = {800.0F, 600.0F});
  UiTest(const UiTest&) = delete;
  UiTest& operator=(const UiTest&) = delete;

  /// The entity to build the UI in.
  [[nodiscard]] flecs::entity root() const { return root_; }
  [[nodiscard]] flecs::world& world() { return world_; }
  [[nodiscard]] UiSystem& ui() { return ui_; }

  /// Runs frames, 60 a second, until `seconds` have passed (0: one frame).
  void wait(double seconds = 0.0);

  /// The first entity with this name, of any role or of `role`; invalid when there is none or it is
  /// hidden.
  [[nodiscard]] flecs::entity find(std::string_view name, AccessRole role = AccessRole::Unknown);
  [[nodiscard]] bool shows(std::string_view name, AccessRole role = AccessRole::Unknown) { return find(name, role).id() != 0; }
  /// The name of what has the keyboard's focus; empty when nothing has.
  [[nodiscard]] std::string focused();

  /// Presses and releases the pointer in the middle of the entity, wherever that is drawn: what lies
  /// over it gets the click.
  void click(flecs::entity entity);
  /// The same for the entity of this name. Throws std::runtime_error, with what there is, when it is
  /// not there.
  void click(std::string_view name, AccessRole role = AccessRole::Unknown);
  /// Types UTF-8 text into what has the focus.
  void type(std::string_view text);
  /// Presses and releases a key. Key::Tab moves the focus.
  void press(Key key, KeyModifiers modifiers = {});

  /// All that is there, a line for each: `CheckBox "Learn PLUM" checked`. For looking at when a test
  /// fails.
  [[nodiscard]] std::string describe();

 private:
  void frame(const PointerState& pointer, const std::vector<InputEvent>& events);
  void settle();
  [[nodiscard]] std::vector<AccessNode> nodes();

  NullRenderer renderer_;
  flecs::world world_;
  UiSystem ui_;
  flecs::entity root_;
  PointerState pointer_{};
  double seconds_{0.0};
};

}  // namespace plum
