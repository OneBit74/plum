// SPDX-License-Identifier: MIT-0
#include "scene.hpp"

#include "my_widgets/rating.hpp"
#include "plum/dev/asset_files.hpp"
#include "plum/dev/dev_mode.hpp"
#include "plum/dev/template_files.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/template_folder.hpp"
#include "plum/ecs/widgets.hpp"
#include "sandbox.hpp"
#include "sandbox_shaders.hpp"
#include "sandbox_templates.hpp"

namespace sandbox {

Scene::Scene(const flecs::world& world, UiSystem& ui, const SceneServices& services) : ui_(&ui), access_(services.access), address_(services.address) {
  // The font starts with ASCII; other characters get glyphs when text first uses them.
  font_ = services.fonts->load("fonts/Inter-Regular.ttf");
  // Hebrew, Arabic, Thai, Chinese, Japanese and Korean come from fallback fonts (Inter has none
  // of them). The handle keeps them loaded; the scene's default font is the same cached
  // font, so it gets them too.
  font_.setFallbacks({services.fonts->load("fonts/NotoSansHebrew-Regular.ttf"),
                      services.fonts->load("fonts/NotoSansArabic-Regular.ttf"),
                      services.fonts->load("fonts/NotoSansThai-Regular.ttf"),
                      services.fonts->load("fonts/NotoSansCJK-Regular.otf")});
  // Thai is written without spaces: with this list lines break between its words.
  services.fonts->loadWords(kThaiWords);
  icon_ = services.images->load("images/icon-128.png");
  // Dev mode: F12 (or Settings > Dev mode) opens the Inspector. After the window system,
  // settings and screen readers are set: the Inspector shares them. Nothing in builds
  // without dev tools.
  dev::install(ui, {.clipboard = services.clipboard});
  // The sandbox's own components for the Inspector, which calls them "not described" otherwise.
  // Editable ones are edited there, and listed under "Sandbox" in its Add component list.
  reflect<ClickCounter>(world, ComponentRole::Editable, "Sandbox").member(&ClickCounter::clicks, "clicks");
  reflect<Home>(world, ComponentRole::Editable, "Sandbox").member(&Home::position, "position");
  // Shown, not edited: pauseMotion() sets it together with the animations it pauses.
  reflect<DemoMotion>(world, ComponentRole::Computed).member(&DemoMotion::paused, "paused");
  reflect<Anchor>(world, ComponentRole::Internal);  // for the tests only: not shown
  describePicture(world);
  // The template files of sandbox/templates, compiled in. With dev tools the running
  // sandbox follows the files in the source tree: change gallery_card.plum and the
  // Gallery's cards change. Those named *.parchment.plum are versions for the template group
  // "Parchment", shown while the theme of that name is used (scroll_list.cpp) or the
  // Templates page's Ornate button is on.
  const auto reloaded = [](const dev::TemplateReload& reload) {
    report("template file %s %s", reload.file.c_str(),
           reload.error.empty() ? "taken" : ("line " + std::to_string(reload.line) + ": " + reload.error).c_str());
  };
  my_widgets::install(world);  // a library's widgets (widget-template/)
  for (const TemplateProblem& problem : defineTemplates(world, sandbox_templates())) {
    report("template file %s: %s", problem.file.c_str(), problem.message.c_str());
  }
  dev::watchTemplates(world, sandbox_templates(), {.reloaded = reloaded});
  uiSystem = &ui;
  registerImageAssets(world, *services.images);
  // Text in the scene without a font of its own uses this one.
  registerFontAssets(world, *services.fonts, "fonts/Inter-Regular.ttf");
  // With dev tools a saved image or font shows at once: change
  // assets/images/icon-128.png and every icon made from it changes.
  dev::watchAssets(world, {.reloaded = [](const dev::AssetReload& reload) {
                     report("asset %s %s", reload.file.c_str(),
                            reload.error.empty() ? "loaded again" : ("keeps what was loaded: " + reload.error).c_str());
                   }});
  // The shaders of sandbox/shaders, compiled in: MaterialVisual names them.
  registerMaterials(world, *services.renderer, sandbox_shaders());
  root_ = world.entity("scene").set<Transform2D>({});
  // First, so its entities draw before the windows' where layer and z are equal.
  buildDemo(root_, icon_, *services.images);
  if (debugAtlasEnabled()) {
    buildAtlasDebug(root_);
  }
  remembered(buildCard(root_), "card");
  const flecs::entity panel = buildLayoutPanel(root_);
  // Resize grip (the engine widget): drag it to change the panel's width; its rows and
  // fields shrink with it, down to what their content needs.
  spawn(panel, DrawOrder{.z = 1.0F}, ResizeHandle{.max = {640.0F, 0.0F}}, Persist{"layout panel/grip"});
  buildScrollList(root_, *services.settings);
  buildAccentPicker(root_);
  buildSettings(root_, *services.settings, services.ownTextures);
  buildWidgets(root_);
  buildGallery(root_);
  // In a browser each page of the Gallery has an address (#Text), and Back goes to the one before.
  whenGalleryPageShows = [this](const std::string& page) { address_->go(page); };
  address_->onChange([this](const std::string& page) { showGalleryPage(root_.world(), page); });
  buildMenuBar(root_);

  inspectorReporter_.emplace(ui, root_);
}

void Scene::update(IWindow& window, double seconds, IRenderer& target) {
  ++frame_;
  updateAccessView(root_, *access_, target.contentScale());  // the Gallery's screen-reader page
  // The Full screen switch shows the window's state, whoever changed it.
  if (const ToggleSwitch* toggle = fullscreenSwitch.try_get<ToggleSwitch>();
      toggle != nullptr && toggle->on != window.isFullscreen()) {
    fullscreenSwitch.ensure<ToggleSwitch>().on = window.isFullscreen();
    fullscreenSwitch.modified<ToggleSwitch>();
  }
  showMenuState();
  const UiInput input = uiInput(window, seconds);
  sendScreenInput(*ui_, root_, input);  // to the UI in the Screen window's texture
  ui_->update(root_, input, target);  // animations, layout, input, widgets
  // The Dev mode switch shows whether dev mode is on, whoever changed it (F12, the
  // Inspector's close button); shown from the next frame.
  if (const ToggleSwitch* toggle = devModeSwitch.try_get<ToggleSwitch>();
      toggle != nullptr && toggle->on != dev::isEnabled(*ui_)) {
    devModeSwitch.ensure<ToggleSwitch>().on = dev::isEnabled(*ui_);
    devModeSwitch.modified<ToggleSwitch>();
    report("dev mode %s", dev::isEnabled(*ui_) ? "on" : "off");
  }
  if (frame_ == 1) {  // after the saved tab came back: the address decides
    showGalleryPage(root_.world(), address_->fragment());
  }
  updateMirror(root_.world());
  inspectorReporter_->update();  // for the browser test
  if (frame_ == 2) {  // after the first full layout (the frame counter counts from 0)
    const flecs::world world = root_.world();
    logAnchors(world);
  }
}

}  // namespace sandbox
