// SPDX-License-Identifier: MPL-2.0
#include "plum/testing/ui_test.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <unordered_map>
#include <utility>

#include <fruit/fruit.h>

#include "plum/assets/font_cache.hpp"
#include "plum/assets/image_cache.hpp"
#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/platform/clipboard.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/text/utf8.hpp"

namespace plum::testing {
namespace {

constexpr double kFrameSeconds = 1.0 / 60.0;

class Clipboard final : public IClipboard {
 public:
  [[nodiscard]] std::string clipboardText() const override { return text_; }
  void setClipboardText(std::string_view text) override { text_ = text; }

 private:
  std::string text_;
};

// A screen reader that is always connected and remembers every node.
class Reader final : public IAccessibility {
 public:
  [[nodiscard]] bool active() const override { return true; }
  [[nodiscard]] std::uint64_t activations() const override { return 1; }
  void update(const AccessTreeUpdate& changes) override {
    for (const AccessNode& node : changes.nodes) {
      nodes[node.id] = node;
    }
    for (const std::uint64_t id : changes.removed) {
      nodes.erase(id);
    }
  }
  [[nodiscard]] std::vector<AccessActionRequest> takeActions() override { return std::exchange(actions, {}); }

  std::unordered_map<std::uint64_t, AccessNode> nodes;
  std::vector<AccessActionRequest> actions;
};

fruit::Component<IFontCache, IImageCache> getCaches(IRenderer* renderer, AssetConfig* config) {
  return fruit::createComponent()
      .bindInstance(*renderer)
      .bindInstance(*config)
      .install(getFontCacheComponent)
      .install(getImageCacheComponent);
}

}  // namespace

// Members go in reverse: the world, whose entities hold images and fonts, before the caches.
struct UiTest::State {
  explicit State(const UiTestConfig& config) : renderer{config.size}, assets{.root = config.assets, .imagesInBackground = false}, size{config.size} {}

  TestRenderer renderer;
  AssetConfig assets;
  Clipboard clipboard;
  Reader reader;
  std::optional<fruit::Injector<IFontCache, IImageCache>> caches;
  flecs::world world;
  UiSystem ui{world, &clipboard};
  flecs::entity root = world.entity().set<Transform2D>({});
  PointerState pointer;
  glm::vec2 size;
  double seconds{0.0};
};

UiTest::UiTest(const UiTestConfig& config) : state_{std::make_unique<State>(config)} {
  State& s = *state_;
  s.ui.setAccessibility(&s.reader);
  if (!config.assets.empty()) {
    s.caches.emplace(getCaches, static_cast<IRenderer*>(&s.renderer), &s.assets);
    registerImageAssets(s.world, *s.caches->get<IImageCache*>());
    registerFontAssets(s.world, *s.caches->get<IFontCache*>(), config.font);
  }
}

UiTest::~UiTest() = default;

flecs::world& UiTest::world() { return state_->world; }
flecs::entity UiTest::root() const { return state_->root; }
UiSystem& UiTest::ui() { return state_->ui; }
const TestRenderer& UiTest::renderer() const { return state_->renderer; }

void UiTest::update(std::vector<InputEvent> events) {
  State& s = *state_;
  s.seconds += kFrameSeconds;
  const glm::ivec2 size{glm::round(s.size)};
  s.renderer.beginFrame({size.x, size.y}, 1.0F);
  s.ui.update(s.root, {.pointer = s.pointer, .events = events, .seconds = s.seconds}, s.renderer);
  s.ui.draw(s.root, s.renderer);
  s.renderer.endFrame();
}

void UiTest::frame(int count) {
  for (int i = 0; i < count; ++i) {
    update();
  }
}

// Bindings run at a frame's start and end, layout in between: two frames show every change.
void UiTest::settle() { frame(2); }

void UiTest::wait(double seconds) {
  const double end = state_->seconds + seconds;
  do {
    update();
  } while (state_->seconds < end);
}

std::vector<AccessNode> UiTest::nodes() {
  settle();  // what the test itself changed
  return buildAccessTree(state_->root, 1.0F, {}, nullptr, false);
}

flecs::entity UiTest::find(std::string_view name, AccessRole role) {
  const std::vector<AccessNode> all = nodes();
  const auto found = std::ranges::find_if(all, [&](const AccessNode& node) {
    return node.name == name && node.role != AccessRole::Window && (role == AccessRole::Unknown || node.role == role);
  });
  return found != all.end() ? state_->world.entity(found->id) : flecs::entity{};
}

void UiTest::movePointer(glm::vec2 to) {
  state_->pointer.position = to;
  state_->pointer.inside = true;
  update();
}

void UiTest::pointerDown() {
  state_->pointer.primaryDown = true;
  update();
}

void UiTest::pointerUp() {
  state_->pointer.primaryDown = false;
  update();
}

void UiTest::click(glm::vec2 at) {
  settle();
  movePointer(at);
  pointerDown();
  pointerUp();
  settle();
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
  click(center(entity));
}

void UiTest::click(std::string_view name, AccessRole role) {
  const flecs::entity entity = find(name, role);
  if (entity.id() == 0) {
    throw std::runtime_error("UiTest: nothing is called \"" + std::string{name} + "\". There is:\n" + describe());
  }
  click(entity);
}

void UiTest::press(Key key, KeyModifiers modifiers) {
  update({KeyEvent{.key = key, .action = KeyAction::Press, .modifiers = modifiers}});
  update({KeyEvent{.key = key, .action = KeyAction::Release, .modifiers = modifiers}});
  settle();
}

void UiTest::type(std::string_view text) {
  std::vector<InputEvent> events;
  for (const char32_t c : decodeUtf8(text)) {
    events.emplace_back(TextEvent{c});
  }
  update(std::move(events));
  settle();
}

glm::vec2 UiTest::center(flecs::entity entity) {
  const WorldTransform2D* world = entity.try_get<WorldTransform2D>();
  if (world == nullptr) {
    return {};
  }
  glm::vec2 middle{0.0F};
  if (const std::optional<glm::vec2> size = seenSize(entity)) {
    middle = *size * 0.5F;
  } else if (const BoxVisual* box = entity.try_get<BoxVisual>()) {
    middle = (0.5F - box->pivot) * box->size;
  } else if (const ImageVisual* image = entity.try_get<ImageVisual>()) {
    middle = (0.5F - image->pivot) * image->size;
  }
  return transformPoint(world->matrix, middle);
}

flecs::entity UiTest::focused() { return state_->ui.focus().focused(); }

std::string UiTest::focusedName() {
  settle();
  const flecs::entity entity = focused();
  if (entity.id() == 0) {
    return {};
  }
  std::uint64_t id = 0;
  const std::vector<AccessNode> all = buildAccessTree(state_->root, 1.0F, entity, &id, false);
  const auto node = std::ranges::find(all, id, &AccessNode::id);
  return node != all.end() ? node->name : std::string{};
}

std::optional<AccessNode> UiTest::accessNode(flecs::entity entity) {
  const auto found = state_->reader.nodes.find(entity.id());
  return found != state_->reader.nodes.end() ? std::optional{found->second} : std::nullopt;
}

void UiTest::request(flecs::entity entity, AccessAction action, std::optional<double> number) {
  state_->reader.actions.push_back({.action = action, .target = entity.id(), .number = number});
  update();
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

}  // namespace plum::testing
