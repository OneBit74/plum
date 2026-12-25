// SPDX-License-Identifier: MPL-2.0
#include "plum/ecs/ui_test.hpp"

#include <algorithm>
#include <stdexcept>

#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/text/utf8.hpp"

namespace plum {
namespace {

constexpr double kFrameSeconds = 1.0 / 60.0;

}  // namespace

UiTest::UiTest(glm::vec2 window) : renderer_(window), ui_(world_), root_(world_.entity().set<Transform2D>({})) {
  pointer_.position = {-1.0F, -1.0F};
}

void UiTest::frame(const PointerState& pointer, const std::vector<InputEvent>& events) {
  ui_.update(root_, {.pointer = pointer, .events = events, .seconds = seconds_}, renderer_);
  seconds_ += kFrameSeconds;
}

// Bindings run at a frame's start and end, layout in between: two frames show every change.
void UiTest::settle() {
  frame(pointer_, {});
  frame(pointer_, {});
}

void UiTest::wait(double seconds) {
  const double end = seconds_ + seconds;
  do {
    frame(pointer_, {});
  } while (seconds_ < end);
}

std::vector<AccessNode> UiTest::nodes() {
  settle();  // what the test itself changed
  return buildAccessTree(root_, 1.0F, {}, nullptr, false);
}

flecs::entity UiTest::find(std::string_view name, AccessRole role) {
  const std::vector<AccessNode> all = nodes();
  const auto found = std::ranges::find_if(all, [&](const AccessNode& node) {
    return node.name == name && node.role != AccessRole::Window && (role == AccessRole::Unknown || node.role == role);
  });
  return found != all.end() ? world_.entity(found->id) : flecs::entity{};
}

std::string UiTest::focused() {
  settle();
  const flecs::entity focused = world_.query_builder<>().with<Focused>().build().first();
  if (focused.id() == 0) {
    return {};
  }
  std::uint64_t id = 0;
  const std::vector<AccessNode> all = buildAccessTree(root_, 1.0F, focused, &id, false);
  const auto node = std::ranges::find(all, id, &AccessNode::id);
  return node != all.end() ? node->name : std::string{};
}

void UiTest::click(flecs::entity entity) {
  settle();
  bool shown = entity.is_alive() && entity.has<WorldTransform2D>();
  for (flecs::entity e = entity; shown && e.id() != 0; e = e.parent()) {
    shown = !e.has<Hidden>();
  }
  if (!shown) {
    throw std::runtime_error("UiTest: a click on an entity that is not shown");
  }
  const LayoutRect* rect = entity.try_get<LayoutRect>();
  const BoxVisual* box = entity.try_get<BoxVisual>();
  const glm::vec2 size = rect != nullptr ? rect->size : box != nullptr ? box->size
                                                                       : glm::vec2{0.0F};
  pointer_.position = transformPoint(entity.get<WorldTransform2D>().matrix, size * 0.5F);
  pointer_.inside = true;
  pointer_.primaryDown = true;
  frame(pointer_, {});
  pointer_.primaryDown = false;
  frame(pointer_, {});
  settle();
}

void UiTest::click(std::string_view name, AccessRole role) {
  const flecs::entity entity = find(name, role);
  if (entity.id() == 0) {
    throw std::runtime_error("UiTest: nothing is called \"" + std::string{name} + "\". There is:\n" + describe());
  }
  click(entity);
}

void UiTest::type(std::string_view text) {
  std::vector<InputEvent> events;
  for (const char32_t c : decodeUtf8(text)) {
    events.emplace_back(TextEvent{c});
  }
  frame(pointer_, events);
  settle();
}

void UiTest::press(Key key, KeyModifiers modifiers) {
  frame(pointer_, {KeyEvent{.key = key, .action = KeyAction::Press, .modifiers = modifiers}});
  frame(pointer_, {KeyEvent{.key = key, .action = KeyAction::Release, .modifiers = modifiers}});
  settle();
}

std::string UiTest::describe() {
  std::string lines;
  for (const AccessNode& node : nodes()) {
    if (node.role != AccessRole::Window) {
      lines += describeAccessNode(node) + "\n";
    }
  }
  return lines;
}

}  // namespace plum
