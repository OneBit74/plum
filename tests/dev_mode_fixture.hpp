// SPDX-License-Identifier: MPL-2.0
#pragma once

// The base of the Inspector's tests: an application with a fake window system and a mock
// renderer, whose boxes are counted per surface, and ways into the Inspector's world.
// Without PLUM_DEV_TOOLS there is nothing here.
#if PLUM_DEV_TOOLS

#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include "plum/dev/dev_mode.hpp"
#include "plum/dev/inspector_parts.hpp"
#include "plum/ecs/after_events.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/ui.hpp"
#include "ids.hpp"
#include "fake_windows.hpp"
#include "mocks.hpp"

namespace plum::testing_support {

class DevModeTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ON_CALL(renderer, viewportSize()).WillByDefault(::testing::Return(glm::vec2{800, 600}));
    ON_CALL(renderer, contentScale()).WillByDefault(::testing::Return(1.0F));
    ON_CALL(renderer, addSurface(::testing::_)).WillByDefault([this](IWindow&) { return testing_support::next(lastSurface); });
    ON_CALL(renderer, currentSurface()).WillByDefault([this] { return current; });
    ON_CALL(renderer, beginSurface(::testing::_, ::testing::_, ::testing::_)).WillByDefault([this](SurfaceId id, FramebufferSize, float) {
      current = id;
    });
    ON_CALL(renderer, drawBox(::testing::_)).WillByDefault([this](const Box& box) {
      ++boxes[current];
      if (box.layer == dev::kDevLayer) {
        ++devBoxes[current];
      }
      if (box.z >= 1.0e4F) {  // the render view's (kViewZ above its panel)
        ++viewBoxes[current];
      }
    });
    ui.setWindowSystem(&system, &mainWindow);
  }

  void frame(std::vector<InputEvent> events = {}, PointerState pointer = {}) {
    ui.update(root, {.pointer = std::move(pointer), .events = events}, renderer);
    boxes.clear();
    devBoxes.clear();
    viewBoxes.clear();
    ui.draw(root, renderer);
  }
  static InputEvent press(Key key) { return KeyEvent{.key = key, .action = KeyAction::Press}; }

  // The text of the Inspector's labels.
  [[nodiscard]] std::vector<std::string> inspectorTexts() const {
    std::vector<std::string> found;
    const flecs::entity window = dev::inspectorWindow(ui);
    window.world().each([&](flecs::entity e, const TextVisual& text) {
      for (flecs::entity p = e; p.is_valid(); p = p.parent()) {
        if (p == window) {
          found.push_back(text.text);
          break;
        }
      }
    });
    return found;
  }

  ::testing::NiceMock<MockRenderer> renderer;
  ::testing::NiceMock<MockWindow> mainWindow;
  FakeWindowSystem system;
  SurfaceId lastSurface{0};
  SurfaceId current{kMainSurface};
  std::map<SurfaceId, int> boxes;  // drawn in the last frame, per surface
  std::map<SurfaceId, int> devBoxes;  // ... of them on the dev layer
  std::map<SurfaceId, int> viewBoxes;  // drawn by the render view, per surface
  flecs::world world;
  UiSystem ui{world};
  flecs::entity root = world.entity().set<Transform2D>({});
};

// In the Inspector's world: the first entity whose component C passes `match`.
template <typename C, typename F>
flecs::entity findInInspector(const UiSystem& ui, F match) {
  flecs::entity found;
  dev::inspectorWindow(ui).world().each([&](flecs::entity e, const C& c) {
    if (!found.is_valid() && match(c)) {
      found = e;
    }
  });
  return found;
}

// Something the user does in the Inspector: run during its next update, as input would be
// (the frame then lays out what it changed in the application).
inline void inInspector(const UiSystem& ui, std::function<void()> action) {
  afterEvents(dev::inspectorWindow(ui).world(), std::move(action));
}

}  // namespace plum::testing_support

#endif
