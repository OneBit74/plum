// SPDX-License-Identifier: MPL-2.0
// A program with a UI of its own components, without a window, a GPU or a test library. It is
// built once with plum_ui_core alone, and with the same code against plum_widgets,
// plum_templates and both (plum_ecs): what those add shows without a line changed here. Prints
// "core program: ok" and exits with 0 when everything works. tests/package builds it against
// the installed package.
#include <cstdio>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/ecs/bindings.hpp"
#include "plum/ecs/clone.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/render/renderer.hpp"
#include "plum/settings/settings_store.hpp"
#ifdef PLUM_WITH_WIDGETS
#include "plum/ecs/widgets.hpp"
#endif
#ifdef PLUM_WITH_TEMPLATES
#include "plum/ecs/template_file.hpp"
#endif

namespace {

#ifdef PLUM_WITH_WIDGETS
constexpr bool kWithWidgets = true;
#else
constexpr bool kWithWidgets = false;
#endif
#ifdef PLUM_WITH_TEMPLATES
constexpr bool kWithTemplates = true;
#else
constexpr bool kWithTemplates = false;
#endif

// Counts boxes; everything else does nothing.
class CountingRenderer final : public plum::IRenderer {
 public:
  int boxes{0};

  plum::FontId addFont(std::shared_ptr<plum::SlugFont> /*font*/) override { return {}; }
  [[nodiscard]] std::shared_ptr<plum::SlugFont> font(plum::FontId /*font*/) const override { return nullptr; }
  bool removeFont(plum::FontId /*font*/) override { return false; }
  plum::ImageId addImage(const plum::ImageData& /*image*/) override { return {}; }
  bool removeImage(plum::ImageId /*image*/) override { return false; }
  plum::MaterialHandle addMaterial(const plum::MaterialShader& /*shader*/) override { return {}; }
  bool removeMaterial(plum::MaterialHandle /*material*/) override { return false; }
  void beginFrame(plum::FramebufferSize /*size*/, float /*contentScale*/) override {}
  plum::SurfaceId addSurface(plum::IWindow& /*window*/) override { return {}; }
  plum::TextureSurface addTextureSurface(plum::FramebufferSize /*size*/) override { return {}; }
  void removeSurface(plum::SurfaceId /*surface*/) override {}
  void beginSurface(plum::SurfaceId /*surface*/, plum::FramebufferSize /*size*/, float /*contentScale*/) override {}
  [[nodiscard]] plum::SurfaceId currentSurface() const override { return plum::kMainSurface; }
  [[nodiscard]] float contentScale() const override { return 1.0F; }
  [[nodiscard]] glm::vec2 viewportSize() const override { return {400.0F, 300.0F}; }
  void drawBox(const plum::Box& /*box*/) override { ++boxes; }
  plum::ClipId addClip(const plum::Clip& /*clip*/) override { return {}; }
  void drawMaterial(const plum::MaterialBox& /*box*/) override {}
  void drawText(const plum::Text& /*text*/) override {}
  void drawImage(const plum::Image& /*image*/) override {}
  void drawPath(const plum::PathDraw& /*path*/) override {}
  void drawPathImage(const plum::PathImage& /*image*/) override {}
  void endFrame() override {}
  [[nodiscard]] plum::RenderStats stats() const override { return {}; }
  void requestScreenshot(std::function<void(const plum::Screenshot&)> /*done*/, plum::SurfaceId /*surface*/) override {}
  void setPartialRedraw(bool /*enabled*/) override {}
  void debugDrawAtlasPage(std::uint32_t /*page*/, glm::vec2 /*topLeft*/, float /*size*/, std::uint8_t /*layer*/) override {}
};

bool check(bool ok, const char* what) {
  if (!ok) {
    std::fprintf(stderr, "core program: %s failed\n", what);
  }
  return ok;
}

// Layout, input, bindings, copies, saved state and drawing.
bool checkFrames() {
  flecs::world world;
  plum::UiSystem ui{world};
  CountingRenderer renderer;
  plum::SettingsStore settings;
  ui.setSettings(&settings);
  const flecs::entity root = world.entity().set<plum::Transform2D>({});
  const auto frame = [&](glm::vec2 at, bool down) {
    ui.update(root, {.pointer = {.position = at, .primaryDown = down, .inside = true}}, renderer);
  };

  const flecs::entity panel =
      plum::spawn(root, plum::Transform2D{.position = {390.0F, 20.0F}}, plum::LayoutContainer{.direction = plum::LayoutDirection::Column},
                  plum::LayoutItem{}, plum::StackingContext{}, plum::BoxVisual{});
  const plum::LayoutItem size{.width = plum::SizeRule::fixed(80.0F), .height = plum::SizeRule::fixed(24.0F)};
  const flecs::entity button = plum::spawn(panel, size, plum::BoxVisual{}, plum::Interactive{});
  const flecs::entity copy = plum::cloneSubtree(button, panel);
  const flecs::entity label = plum::spawn(panel, plum::TextVisual{});
  const flecs::entity scrolled =
      plum::spawn(panel, size, plum::LayoutContainer{}, plum::ScrollContainer{}, plum::Persist{"list"});
  plum::spawn(scrolled, plum::LayoutItem{.height = plum::SizeRule::fixed(200.0F)}, plum::BoxVisual{});
  const plum::State<int> clicks{0};
  plum::bindText(label, [=] { return "Clicks: " + std::to_string(clicks.get()); });
  button.observe<plum::Click>([=](plum::Click& /*click*/) { clicks.set(clicks.get() + 1); });

  bool ok = true;
  frame({}, false);
  ok &= check(copy.get<plum::LayoutRect>().size == glm::vec2(80.0F, 24.0F), "the layout of a copy");
  // It began past the right edge of the window.
  ok &= check(panel.get<plum::Transform2D>().position == glm::vec2(320.0F, 20.0F), "keeping a window in view");
  frame({330.0F, 30.0F}, true);
  frame({330.0F, 30.0F}, false);
  ok &= check(clicks.get() == 1 && label.get<plum::TextVisual>().text == "Clicks: 1", "a click and a bound text");
  scrolled.ensure<plum::ScrollContainer>().offset.y = 40.0F;
  frame({}, false);
  ok &= check(settings.used("list/scroll"), "saving the scroll offset");
  ui.draw(root, renderer);
  ok &= check(renderer.boxes >= 4, "drawing");
  return ok;
}

// What the program links is known without a UiSystem too, and nothing else.
bool checkReflection() {
  flecs::world world;
  plum::registerReflection(world);
  const flecs::entity box = world.entity().set<plum::BoxVisual>({.size = {40.0F, 20.0F}});
  bool ok = check(plum::writeField<plum::BoxVisual>(box, "size.x", "60") &&
                      box.get<plum::BoxVisual>().size == glm::vec2(60.0F, 20.0F),
                  "writing a field");
  ok &= check(world.lookup("plum::Slider").is_valid() == kWithWidgets, "knowing whether there are widgets");
  ok &= check(world.lookup("plum::Behaviors").is_valid() == kWithTemplates, "knowing whether there are templates");
  return ok;
}

#ifdef PLUM_WITH_WIDGETS
bool checkWidgets() {
  flecs::world world;
  plum::UiSystem ui{world};
  CountingRenderer renderer;
  const flecs::entity root = world.entity().set<plum::Transform2D>({});
  const flecs::entity window = plum::makeWindow(root, {.title = "Widgets"});
  const flecs::entity slider = plum::spawn(window, plum::Slider{.value = 0.5F});
  const flecs::entity native = plum::makeNativeWindow(world, {.title = "In the page"});
  ui.update(root, {}, renderer);
  int parts = 0;
  slider.children([&](flecs::entity) { ++parts; });
  return check(parts > 0, "a slider") && check(native.has<plum::InCanvasWindow>(), "a window inside the main one");
}
#endif

#ifdef PLUM_WITH_TEMPLATES
bool checkTemplates() {
  flecs::world world;
  // Before there is a UiSystem: the file's components are known all the same.
  std::string file = "node(\"Card\", BoxVisual{.size = {10, 20}}";
#ifdef PLUM_WITH_WIDGETS
  file += ", node(Slider{.value = 0.5F})";
#endif
  const auto card = plum::readTemplate(world, file + ")\n");
  if (!check(card.has_value(), "reading a template")) {
    std::fprintf(stderr, "  line %d: %s\n", card.error().line, card.error().message.c_str());
    return false;
  }
  plum::UiSystem ui{world};
  CountingRenderer renderer;
  const flecs::entity root = world.entity().set<plum::Transform2D>({});
  const flecs::entity instance = plum::instantiate(root, *card);
  bool ok = check(plum::writeField<plum::BoxVisual>(*card, "size.x", "30"), "writing a template's field");
  ui.update(root, {}, renderer);
  ok &= check(instance.get<plum::BoxVisual>().size == glm::vec2(30.0F, 20.0F), "an instance following its template");
  return ok;
}
#endif

}  // namespace

int main() {
  try {
    bool ok = checkFrames();
    ok &= checkReflection();
#ifdef PLUM_WITH_WIDGETS
    ok &= checkWidgets();
#endif
#ifdef PLUM_WITH_TEMPLATES
    ok &= checkTemplates();
#endif
    if (ok) {
      std::printf("core program: ok\n");
    }
    return ok ? 0 : 1;
  } catch (const std::exception& e) {
    std::fprintf(stderr, "core program: %s\n", e.what());
    return 1;
  }
}
