// SPDX-License-Identifier: MPL-2.0
#include "plum/testing/test_ui.hpp"

#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <utility>

#include <fruit/fruit.h>

#include "plum/assets/font_cache.hpp"
#include "plum/assets/image_cache.hpp"
#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/platform/clipboard.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/text/utf8.hpp"

namespace plum::testing {
namespace {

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
struct TestUi::State {
  explicit State(const TestUiConfig& config) : renderer{config.size}, assets{config.assets}, size{config.size} {}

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

TestUi::TestUi(TestUiConfig config) : state_{std::make_unique<State>(config)} {
  State& s = *state_;
  s.ui.setAccessibility(&s.reader);
  if (!config.assets.empty()) {
    s.caches.emplace(getCaches, static_cast<IRenderer*>(&s.renderer), &s.assets);
    registerImageAssets(s.world, *s.caches->get<IImageCache*>());
    registerFontAssets(s.world, *s.caches->get<IFontCache*>(), config.font);
  }
}

TestUi::~TestUi() = default;

flecs::world& TestUi::world() { return state_->world; }
flecs::entity TestUi::root() const { return state_->root; }
UiSystem& TestUi::ui() { return state_->ui; }
const TestRenderer& TestUi::renderer() const { return state_->renderer; }

void TestUi::update(std::vector<InputEvent> events) {
  State& s = *state_;
  s.seconds += 1.0 / 60.0;
  const glm::ivec2 size{glm::round(s.size)};
  s.renderer.beginFrame({size.x, size.y}, 1.0F);
  s.ui.update(s.root, {.pointer = s.pointer, .events = events, .seconds = s.seconds}, s.renderer);
  s.ui.draw(s.root, s.renderer);
  s.renderer.endFrame();
}

void TestUi::frame(int count) {
  for (int i = 0; i < count; ++i) {
    update();
  }
}

void TestUi::movePointer(glm::vec2 to) {
  state_->pointer.position = to;
  state_->pointer.inside = true;
  update();
}

void TestUi::pointerDown() {
  state_->pointer.primaryDown = true;
  update();
}

void TestUi::pointerUp() {
  state_->pointer.primaryDown = false;
  update();
}

void TestUi::click(glm::vec2 at) {
  movePointer(at);
  pointerDown();
  pointerUp();
}

void TestUi::press(Key key, KeyModifiers modifiers) {
  update({KeyEvent{.key = key, .action = KeyAction::Press, .modifiers = modifiers}});
  update({KeyEvent{.key = key, .action = KeyAction::Release, .modifiers = modifiers}});
}

void TestUi::type(std::string_view text) {
  std::vector<InputEvent> events;
  for (const char32_t c : decodeUtf8(text)) {
    events.emplace_back(TextEvent{c});
  }
  update(std::move(events));
}

glm::vec2 TestUi::center(flecs::entity entity) {
  const WorldTransform2D* world = entity.try_get<WorldTransform2D>();
  if (world == nullptr) {
    return {};
  }
  glm::vec2 middle{0.0F};
  if (const LayoutRect* rect = entity.try_get<LayoutRect>()) {
    middle = rect->size * 0.5F;
  } else if (const BoxVisual* box = entity.try_get<BoxVisual>()) {
    middle = (0.5F - box->pivot) * box->size;
  } else if (const ImageVisual* image = entity.try_get<ImageVisual>()) {
    middle = (0.5F - image->pivot) * image->size;
  }
  return transformPoint(world->matrix, middle);
}

flecs::entity TestUi::focused() { return state_->ui.focus().focused(); }

std::optional<AccessNode> TestUi::accessNode(flecs::entity entity) {
  const auto found = state_->reader.nodes.find(entity.id());
  return found != state_->reader.nodes.end() ? std::optional{found->second} : std::nullopt;
}

void TestUi::request(flecs::entity entity, AccessAction action, std::optional<double> number) {
  state_->reader.actions.push_back({.action = action, .target = entity.id(), .number = number});
  update();
}

}  // namespace plum::testing
