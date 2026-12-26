// SPDX-License-Identifier: MPL-2.0
// Dev mode: the Inspector lives in a flecs world of its own with its own UiSystem (design
// note, part B and decision D3), driven from the application's UiSystem through its dev hook:
// after each application update the Inspector's world is updated (while dev mode is on),
// after each draw it is drawn. Its native window shares the application's window system,
// renderer, settings store and screen-reader connection.
//
// Inspector (below) opens and closes the window and its dock of panels, splits the input
// between the two worlds and runs the parts in order; they share InspectorState
// (inspector_state.hpp):
//   - AppSelection (app_selection.hpp): select mode and the selection's handles in the
//     application's windows
//   - EntitiesPanel (entities_panel.hpp), TemplatePanel (template_panel.hpp): the trees of the
//     application's entities and templates; TreeCommands (tree_commands.hpp) edits in both
//   - DetailPanel (detail_panel.hpp): the selected entity's components
//   - ViewInteraction (view_interaction.hpp): the selected entity drawn on its own
//     (render_view.hpp), with TemplatePreview (template_preview.hpp) for a template's
//   - AssetBrowser (asset_browser.hpp), AssetDrag (asset_drag.hpp): the application's files
//   - ThemePanel (theme_panel.hpp): its themes
#include "plum/dev/dev_mode.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "plum/dev/inspector_parts.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/ui_thread.hpp"
#include "plum/ecs/undo.hpp"
#include "plum/ecs/widgets.hpp"
#include "app_selection.hpp"
#include "asset_browser.hpp"
#include "asset_drag.hpp"
#include "detail_panel.hpp"
#include "entities_panel.hpp"
#include "handles.hpp"
#include "inspector_state.hpp"
#include "panel_parts.hpp"
#include "render_view.hpp"
#include "template_panel.hpp"
#include "template_preview.hpp"
#include "theme_panel.hpp"
#include "tree_commands.hpp"
#include "tree_edit.hpp"
#include "view_interaction.hpp"

namespace plum::dev {
namespace {

class Inspector final : public DevHooks {
 public:
  explicit Inspector(const DevToolsConfig& config) : config_(config) {
    state_.select = [this](flecs::entity entity) { select(entity); };
    state_.selectQuietly = [this](flecs::entity entity) { select(entity, false); };
  }

  // The toggle key, pressed in the main window; and where the Inspector is a window inside
  // the page, which of the two worlds gets the frame's pointer and keys (part B, item 4 of
  // the design note): the Inspector takes the pointer while it is over it or while a press
  // that began on it is held, and the keys after a press on it, until a press elsewhere.
  // The application then sees the pointer away from everything, without buttons or wheel.
  //
  // Then select mode (and Alt+click) in the main window, where the pointer is not the
  // Inspector's: see AppSelection::takePointer().
  UiInput beforeUpdate(UiSystem& ui, flecs::entity root, const UiInput& frameInput) override {
    UiInput input = frameInput;
    input.events = withoutCancel(root, input.events, app_.mainPointer().events);
    if (pressed(input.events)) {
      enabled_ = !enabled_;
    }
    if (state_.window.is_valid() && selectShortcut(input.events, shortcutStyleOf(root.world()))) {
      setSelectMode(!app_.selectMode());
    }
    devInput_ = {.seconds = input.seconds};
    bool toInspector = false;
    UiInput application = shareInPage(input, toInspector);
    if (state_.window.is_valid() && !toInspector) {
      const bool inside = application.pointer.inside;
      application.pointer = app_.takePointer(root, application.pointer, app_.mainPointer());
      if (inside && !application.pointer.inside) {
        showArrow(input.window != nullptr ? input.window : ui.mainWindow());
      }
    } else {
      app_.mainPointer().wasDown = input.pointer.primaryDown;
      app_.mainPointer().inside = false;
    }
    application.events = withoutNudges(root, application.events, app_.mainPointer().events);
    return application;
  }

  // The application's native windows: Escape during a drag and the arrow keys are the
  // Inspector's there too.
  std::span<const InputEvent> windowEvents(UiSystem& /*ui*/, flecs::entity window,
                                           std::span<const InputEvent> events) override {
    if (!state_.window.is_valid() || !state_.appRoot.is_valid()) {
      return events;
    }
    std::vector<InputEvent>& kept = app_.nativePointer(window).events;
    return withoutNudges(state_.appRoot, withoutCancel(state_.appRoot, events, kept), kept);
  }

  // The application's native windows: select mode and Alt+click there too.
  PointerState windowPointer(UiSystem& ui, flecs::entity window, const PointerState& pointer) override {
    if (!state_.window.is_valid()) {
      app_.forgetNatives();
      return pointer;
    }
    PointerState taken = app_.takePointer(window, pointer, app_.nativePointer(window));
    if (pointer.inside && !taken.inside) {
      showArrow(ui.nativeWindow(window));
    }
    return taken;
  }

  // The application no longer sees the pointer, so it leaves the shape as it was.
  static void showArrow(IWindow* window) {
    if (window != nullptr) {
      window->setPointerShape(PointerShape::Arrow);
    }
  }

  // The in-page Inspector's share of the page's input (see beforeUpdate); the rest is the
  // application's.
  UiInput shareInPage(const UiInput& input, bool& toInspector) {
    if (!state_.window.is_valid() || !state_.window.has<InCanvasWindow>()) {
      holder_ = Holder::None;
      keysToInspector_ = false;
      return input;  // an OS window of its own (or none): the window system splits the input
    }
    const PointerState& pointer = input.pointer;
    const auto onInspector = [this](glm::vec2 at) { return pickTopmost(root_, at).is_valid(); };
    for (const PointerButtonEvent& change : buttonTransitions(pointer, wasDown_)) {
      if (change.down) {
        holder_ = onInspector(change.position) ? Holder::Inspector : Holder::Application;
        keysToInspector_ = holder_ == Holder::Inspector;
      }
    }
    bool secondary = false;  // a right click on the Inspector
    for (const glm::vec2 at : pointer.secondaryPresses) {
      secondary = onInspector(at);
      keysToInspector_ = secondary;
    }
    const bool over = pointer.inside && onInspector(pointer.position);
    toInspector = holder_ == Holder::Inspector || (holder_ == Holder::None && over) || secondary ||
                  (view_ && view_->middlePanning());
    wasDown_ = pointer.primaryDown;
    if (!pointer.primaryDown) {
      holder_ = Holder::None;  // released (this frame's release went to the holder)
    }

    UiInput application = input;
    const PointerState away{.position = glm::vec2{-1.0e6F}};  // over nothing: no hover
    if (toInspector) {
      devInput_.pointer = pointer;
      application.pointer = away;
    } else {
      devInput_.pointer = away;
    }
    if (keysToInspector_) {
      devInput_.events = input.events;
      application.events = {};
    }
    return application;
  }

  void afterUpdate(UiSystem& ui, flecs::entity root, const UiInput& input, IRenderer& renderer) override {
    if (state_.window.is_valid() && pressed(inspectorEvents())) {  // in the Inspector's OS window
      enabled_ = !enabled_;
    }
    if (state_.window.is_valid() && selectShortcutElsewhere(ui, root.world())) {
      setSelectMode(!app_.selectMode());
    }
    if (enabled_ && !state_.window.is_valid()) {
      open(ui, root.world());
    } else if (!enabled_ && state_.window.is_valid()) {
      close(ui);
    }
    if (!state_.window.is_valid() && !closing_) {
      return;  // dev mode off: nothing runs
    }
    if (dragging() && escapeInInspector()) {
      cancelDrags(root);
    }
    state_.appRoot = root;
    showCount(root.world());
    entities_.refresh();
    if (templates_) {
      templates_->refresh(root.world(), selected(), state_.writes, input.seconds);
    }
    if (detail_) {
      detail_->show(selected());
      detail_->refresh(input.seconds);
    }
    if (RenderView* render = renderPanel()) {
      view_->showSelection(ui);
      render->refresh(view_->shown(), &renderer);
    }
    if (assets_) {
      assets_->refresh(input.seconds);
    }
    if (theme_) {
      theme_->refresh();
    }
    ui_->update(root_, devInput_, renderer);
    state_.renderer = &renderer;
    if (assetDrag_) {
      assetDrag_->update();
    }
    if (RenderView* render = renderPanel()) {
      const IWindow* os = ui_->nativeWindow(state_.windowOf(render->panel()));
      view_->updateMiddlePan(os != nullptr ? os->pointer() : devInput_.pointer);
      view_->showSelection(ui);  // what that update selected
      const flecs::entity shown = templateHolding(selected());
      preview_.keepOnly(ui, shown.is_valid() ? std::span{&shown, 1} : std::span<const flecs::entity>{});
    }
    recordSelection();
    state_.pointedOut = detail_ && detail_->shown() == selected() ? detail_->pointedOut() : flecs::entity{};
    if (assets_) {
      assets_->fit();
    }
    if (state_.window.is_valid()) {
      app_.updateHover(ui, renderer);
    }
    if (state_.writes != laidOutWrites_) {  // the Inspector's update edited the application's world
      laidOutWrites_ = state_.writes;
      ui.applyDevChanges(root, renderer);  // drawn with its new layout in this frame
    }
    if (RenderView* render = renderPanel()) {
      const IWindow* os = ui_->nativeWindow(state_.windowOf(render->panel()));
      render->fit(&renderer, os != nullptr ? os->contentScale() : renderer.contentScale());
    }
    if (state_.window.is_valid()) {
      updateSelection(ui, renderer);
      view_->updateHover(assetDrag_ ? assetDrag_->target() : flecs::entity{}, renderer);
    }
    if (closeRequested_) {  // the Inspector window's close button, seen by that update
      closeRequested_ = false;
      enabled_ = false;
      close(ui);
      ui_->update(root_, {.seconds = input.seconds}, renderer);  // closes the OS window now
    }
    closing_ = false;
    // The application's loop asks its own world when to draw next: pass the Inspector's
    // demands (its animations, caret, settings writes) on.
    const float in = UiSystem::nextFrameIn(*world_);
    if (std::isfinite(in)) {
      requestFrame(root.world(), in);
    }
  }

  void afterDraw(UiSystem& ui, flecs::entity /*root*/, IRenderer& renderer) override {
    if (!state_.window.is_valid()) {
      return;
    }
    ui_->draw(root_, renderer);
    if (renderPanel() != nullptr) {
      drawIntoInspector(renderWindow(), renderer, [this](IRenderer& r) { view_->draw(r); });
    }
    if (assets_) {
      drawIntoInspector(state_.windowOf(assets_->preview()), renderer, [this](IRenderer& r) { assets_->draw(r); });
    }
    app_.draw(ui, renderer);
  }

  // Draws into the surface of the Inspector's window `shownIn` (its OS window's; the main
  // window's where it is a window in the page).
  template <typename F>
  void drawIntoInspector(flecs::entity shownIn, IRenderer& renderer, F draw) const {
    if (!drawInOsWindow(*ui_, shownIn, renderer, draw)) {
      draw(renderer);
    }
  }
  // The render view's panel; null while the window is closed.
  [[nodiscard]] RenderView* renderPanel() const { return view_ ? view_->view() : nullptr; }
  [[nodiscard]] flecs::entity renderWindow() const {
    return state_.windowOf(renderPanel() != nullptr ? renderPanel()->panel() : flecs::entity{});
  }

  // --- Canceling a drag of a handle ---

  [[nodiscard]] bool dragging() const { return app_.dragging() || (view_ && view_->dragging()); }

  [[nodiscard]] static bool escapePressed(std::span<const InputEvent> events) {
    return std::ranges::any_of(events, [](const InputEvent& event) {
      const auto* key = std::get_if<KeyEvent>(&event);
      return key != nullptr && key->key == Key::Escape && key->action == KeyAction::Press;
    });
  }

  // Escape pressed in the Inspector's OS window, or in the one the render view is in.
  [[nodiscard]] bool escapeInInspector() const {
    const auto in = [](const IWindow* os) { return os != nullptr && escapePressed(os->inputEvents()); };
    return in(ui_->nativeWindow(state_.window)) || in(ui_->nativeWindow(renderWindow()));
  }

  // An Escape among `events` of a window of the application cancels a drag; the rest is
  // returned, so nobody else sees that Escape.
  std::span<const InputEvent> withoutCancel(flecs::entity root, std::span<const InputEvent> events,
                                            std::vector<InputEvent>& kept) {
    if (!dragging() || !escapePressed(events)) {
      return events;
    }
    cancelDrags(root);
    return without(events, kept, [](const KeyEvent& key) { return key.key == Key::Escape; });
  }

  // In select mode arrow keys in a window of the application move the selection; the rest is
  // returned.
  std::span<const InputEvent> withoutNudges(flecs::entity root, std::span<const InputEvent> events,
                                            std::vector<InputEvent>& kept) {
    const flecs::entity entity = state_.inApplication();
    if (!state_.window.is_valid() || !app_.selectMode() || dragging() || !entity.is_valid() || !handleRules(entity, root).move) {
      return events;
    }
    return without(events, kept, [this, entity](const KeyEvent& key) { return nudgeKey(state_, key, entity, entity); });
  }

  void cancelDrags(flecs::entity appRoot) {
    app_.cancelDrag();
    if (view_) {
      view_->cancelDrag();
    }
    ++state_.writes;
    requestFrame(appRoot.world());
  }

  // `events` (which may lie in `kept`) without the keys `takes` takes, held in `kept`.
  template <typename F>
  static std::span<const InputEvent> without(std::span<const InputEvent> events, std::vector<InputEvent>& kept, F takes) {
    std::vector<InputEvent> rest;
    for (const InputEvent& event : events) {
      const auto* key = std::get_if<KeyEvent>(&event);
      if (key == nullptr || !takes(*key)) {
        rest.push_back(event);
      }
    }
    if (rest.size() == events.size()) {
      return events;
    }
    kept = std::move(rest);
    return kept;
  }

  void configure(const DevToolsConfig& config) { config_ = config; }
  void setEnabled(bool enabled) { enabled_ = enabled; }
  [[nodiscard]] bool enabled() const { return enabled_; }
  [[nodiscard]] flecs::entity window() const { return state_.window; }

  // `showTree`: brings the tree that lists it to the front.
  void select(flecs::entity entity, bool showTree = true) {
    state_.selected = entity;
    state_.pointedOut = {};
    const bool ofTemplate = templateHolding(entity).is_valid();
    entities_.revealSelection(entity.is_valid() && !ofTemplate);
    if (templates_ && ofTemplate) {
      templates_->reveal();
    }
    if (!showTree) {
      return;
    }
    if (templates_ && ofTemplate) {
      showPage(templates_->page(), "templates");
    } else if (entity.is_valid() && entities_.page().is_alive()) {
      showPage(entities_.page(), "entities");
    }
  }
  [[nodiscard]] flecs::entity selected() const { return state_.selection(); }

  // Notes the selection in the trail once per frame, wherever it was made.
  void recordSelection() {
    const flecs::entity now = selected();
    if (now == recorded_) {
      return;
    }
    recorded_ = now;
    state_.trail.record(now, walkingInTree());
    requestFrame(*world_);  // the detail panel shows where the trail leads now
  }
  // Whether this frame's keys go through the rows of a tree.
  [[nodiscard]] bool walkingInTree() const {
    const auto walks = [this](flecs::entity tree) {
      const IWindow* os = ui_->nativeWindow(state_.windowOf(tree));
      return std::ranges::any_of(os != nullptr ? os->inputEvents() : devInput_.events, [](const InputEvent& event) {
        const auto* key = std::get_if<KeyEvent>(&event);
        return key != nullptr && key->action != KeyAction::Release && key->modifiers == KeyModifiers{} &&
               (key->key == Key::Up || key->key == Key::Down || key->key == Key::Left || key->key == Key::Right ||
                key->key == Key::Home || key->key == Key::End);
      });
    };
    return walks(tree()) || walks(templateTree());
  }
  // Ctrl+[ and Ctrl+] (Cmd on a Mac): back to what was selected before, and forward again. Alt
  // with the arrows, as in browsers, moves an entity in the tree.
  void onTrailKey(KeyInput& input) {
    const ShortcutStyle style = shortcutStyleOf(*world_);
    const bool back = matchesShortcut({.key = Key::LeftBracket}, input.event, style);
    if (input.handled || input.event.action == KeyAction::Release ||
        (!back && !matchesShortcut({.key = Key::RightBracket}, input.event, style))) {
      return;
    }
    input.handled = true;
    if (const flecs::entity to = back ? state_.trail.goBack(selected()) : state_.trail.goForward(selected()); to.is_valid()) {
      select(to);
    }
  }
  [[nodiscard]] flecs::entity tree() const { return entities_.tree(); }
  [[nodiscard]] UndoStack& history() { return state_.history; }
  [[nodiscard]] flecs::entity detailEditor(flecs::entity component, std::string_view path) const {
    return detail_ ? detail_->editor(component, path) : flecs::entity{};
  }
  [[nodiscard]] DetailPanel* detail() const { return detail_.get(); }
  [[nodiscard]] const RenderView* renderView() const { return state_.window.is_valid() ? renderPanel() : nullptr; }
  [[nodiscard]] flecs::entity assetTree() const { return assets_ ? assets_->tree() : flecs::entity{}; }
  [[nodiscard]] flecs::entity assetPreview() const { return assets_ ? assets_->preview() : flecs::entity{}; }
  [[nodiscard]] flecs::entity themeList() const { return theme_ ? theme_->list() : flecs::entity{}; }
  [[nodiscard]] flecs::entity themeEditor(std::string_view name) const {
    return theme_ ? theme_->editor(name) : flecs::entity{};
  }
  void selectAsset(std::string_view path) { shownAssets_.select(path); }
  [[nodiscard]] const std::string& selectedAsset() const { return shownAssets_.selected; }
  void setSelectMode(bool on) {
    app_.setSelectMode(on);
    if (selectSwitch_.is_alive() && selectSwitch_.get<ToggleSwitch>().on != on) {
      selectSwitch_.ensure<ToggleSwitch>().on = on;
      selectSwitch_.modified<ToggleSwitch>();
    }
  }
  [[nodiscard]] bool selectMode() const { return enabled_ && app_.selectMode(); }
  [[nodiscard]] flecs::entity hovered() const {
    return app_.hover() != nullptr && state_.window.is_valid() ? app_.hover()->target() : flecs::entity{};
  }
  [[nodiscard]] flecs::entity viewHovered() const {
    return view_ && state_.window.is_valid() ? preview_.edited(view_->hover().target()) : flecs::entity{};
  }
  [[nodiscard]] std::optional<glm::vec2> handlePosition(Handle handle) const {
    return app_.handles() != nullptr && state_.window.is_valid() ? app_.handles()->position(handle) : std::nullopt;
  }
  [[nodiscard]] std::string handleReadout() const {
    if (!state_.window.is_valid() || app_.handles() == nullptr) {
      return {};
    }
    const std::string text = app_.handles()->readout();
    return text.empty() ? view_->handles().readout() : text;
  }
  [[nodiscard]] std::optional<glm::vec2> viewHandlePosition(Handle handle) const {
    return view_ && state_.window.is_valid() ? view_->handles().position(handle) : std::nullopt;
  }

  [[nodiscard]] flecs::entity templateTree() const { return templates_ ? templates_->tree() : flecs::entity{}; }

 private:
  // The selection outlined with its handles where the application shows it, and in the
  // render view when that shows it (its root or inside it).
  void updateSelection(UiSystem& ui, const IRenderer& renderer) {
    app_.showHandles(ui, renderer);
    if (view_->showHandles(renderer)) {
      // One pivot for both: the one being dragged gives it to the other.
      const SelectionOverlay& inApplication = *app_.handles();
      const SelectionOverlay& inView = view_->handles();
      const flecs::entity target = selected();
      if (view_->draggingPivot()) {
        app_.setPivot(inView.pivot(), renderer);
      } else if (target.is_valid() && inApplication.target() == target && inView.target() == target &&
                 inView.pivot() != inApplication.pivot()) {
        view_->setPivot(inApplication.pivot(), renderer);
      }
    }
    app_.showReadout(renderer);
    view_->showReadout(renderer);
  }

  // Tab `index` of `tabs` (a panel in a window of its own, whose close button was pressed)
  // goes back into the dock: into the first stack there.
  void dockBack(flecs::entity tabs, int index) {
    flecs::entity stack;
    const std::function<void(flecs::entity)> find = [&](flecs::entity e) {
      e.children([&](flecs::entity child) {
        if (stack.is_valid()) {
          return;
        }
        if (child.has<Tabs>()) {
          stack = child;
        } else if (child.has<SplitPane>()) {
          find(child);
        }
      });
    };
    if (dock_.is_alive()) {
      find(dock_);
    }
    if (stack.is_valid() && stack != tabs) {
      dockTab(tabs, index, stack, DockSide::Center);
    }
  }

  void close(UiSystem& ui) {
    preview_.keepOnly(ui, {});
    app_.close();
    view_->endDrags();
    if (templates_) {
      keptTemplates_ = templates_->tree().get<TreeView>().expanded;
    }
    entities_.keepExpanded();
    // Panels torn off into windows of their own go with it.
    std::vector<flecs::entity> windows;
    world_->each([this, &windows](flecs::entity window, const NativeWindow&) {
      if (window != state_.window) {
        windows.push_back(window);
      }
    });
    for (const flecs::entity window : windows) {
      window.destruct();
    }
    state_.window.destruct();  // its OS window closes in the Inspector's next update
    dock_ = {};
    templates_.reset();
    entities_.close();
    assetDrag_.reset();
    detail_.reset();     // after its entities and their handlers are gone
    view_->close();
    assets_.reset();
    theme_.reset();
    state_.window = {};
    count_ = {};
    closing_ = true;
    holder_ = Holder::None;
    keysToInspector_ = false;
  }

  [[nodiscard]] static bool selectShortcut(std::span<const InputEvent> events, ShortcutStyle style) {
    return std::ranges::any_of(events, [style](const InputEvent& event) {
      const auto* key = std::get_if<KeyEvent>(&event);
      return key != nullptr && key->key == Key::C && key->action == KeyAction::Press && key->modifiers.shift &&
             !key->modifiers.alt && primaryModifier(key->modifiers, style);
    });
  }

  // The select-mode shortcut pressed in the Inspector's OS window or in one of the
  // application's native windows (the main window's: beforeUpdate).
  [[nodiscard]] bool selectShortcutElsewhere(UiSystem& ui, const flecs::world& app) const {
    const ShortcutStyle style = shortcutStyleOf(app);
    bool found = selectShortcut(inspectorEvents(), style);
    app.each([&](flecs::entity window, const NativeWindow&) {
      if (const IWindow* os = ui.nativeWindow(window); os != nullptr && selectShortcut(os->inputEvents(), style)) {
        found = true;
      }
    });
    return found;
  }

  [[nodiscard]] bool pressed(std::span<const InputEvent> events) const {
    if (config_.toggleKey == Key::Unknown) {
      return false;
    }
    for (const InputEvent& event : events) {
      const auto* key = std::get_if<KeyEvent>(&event);
      if (key != nullptr && key->key == config_.toggleKey && key->action == KeyAction::Press) {
        return true;
      }
    }
    return false;
  }

  // The keys the Inspector's own OS window received (none where it is a window in the page:
  // the application's main window gets them).
  [[nodiscard]] std::span<const InputEvent> inspectorEvents() const {
    const IWindow* window = ui_->nativeWindow(state_.window);
    return window != nullptr ? window->inputEvents() : std::span<const InputEvent>{};
  }

  void open(UiSystem& ui, const flecs::world& app) {
    if (world_ == nullptr) {
      registerReflection(app);  // the Inspector reads and edits the application's fields by name
      world_ = std::make_unique<flecs::world>();
      ui_ = std::make_unique<UiSystem>(*world_, config_.clipboard);
      ui_->setWindowSystem(ui.windowSystem(), ui.mainWindow());
      ui_->setSettings(ui.settings());  // no main window key: the application saves that
      if (ui.accessibility() != nullptr) {
        ui_->setAccessibility(ui.accessibility(), AccessWindows::NativeOnly);
      }
      if (IWindow* main = ui.mainWindow(); main != nullptr) {
        setUiWakeup(*world_, [main] { main->wake(); });
      }
      shareAssets(app, *world_);
      // Where the Inspector is a window inside the page (no OS windows), it opens on the
      // highest layer in use in its world: the dev layer, above the application.
      root_ = world_->entity("plum-dev").set<Transform2D>({}).set<DrawOrder>({.layer = kDevLayer});
      // The undo shortcuts with nothing focused in an in-page Inspector (keys then go to
      // this root; an OS window's go to the window, see open()).
      useUndoStack(root_, state_.history);
      app_.makeOverlays(*world_, themeOf(*world_).smallTextSize);
      view_ = std::make_unique<ViewInteraction>(state_, app_, preview_, *world_);
    }
    app_.setSelectMode(true);  // on when dev mode opens (D5)
    state_.window = makeNativeWindow(*world_, {.title = "Inspector", .size = {760.0F, 680.0F}})
                        .set<Persist>({"plum-dev/inspector"});
    state_.window.observe<CloseRequested>([this](CloseRequested&) { closeRequested_ = true; });
    useUndoStack(state_.window, state_.history);  // Ctrl+Z / Ctrl+Shift+Z (Cmd on a Mac) in the Inspector
    state_.window.observe<KeyInput>([this](KeyInput& input) { onTrailKey(input); });
    const float small = themeOf(*world_).smallTextSize;
    selectSwitch_ = spawn(state_.window, ToggleSwitch{.on = app_.selectMode(), .label = "Select in the application", .textSize = small},
                          Tooltip{.text = "Clicks in the application select what is drawn there; a second click on the "
                                          "same place selects its parent. Ctrl+Shift+C (Cmd+Shift+C on a Mac). Off: "
                                          "Alt+click selects."});
    selectSwitch_.observe<Toggled>([this](Toggled& toggled) { setSelectMode(toggled.on); });
    // The panels are tabs of a dock (chunk 11): the entity tree on the left, the templates,
    // the assets and the theme behind it; on the right the selected entity's details and,
    // below them, the entity drawn on its own. Each can be dragged beside or into another
    // stack, or out into a window of its own; the arrangement is kept (Persist).
    const flecs::entity dock = spawn(state_.window, DockSpace{.group = std::string{kDockGroup}},
                                     LayoutItem{SizeRule::grow(), SizeRule::grow()}, Persist{"plum-dev/dock"});
    dock_ = dock;
    dock.observe<TabDockRequested>([](TabDockRequested& r) { dockTab(r.tabs, r.index, r.stack, r.side); });
    dock.observe<TabMoveRequested>([](TabMoveRequested& r) { moveTab(r.tabs, r.index, r.to, r.at); });
    dock.observe<TabDetachRequested>([](TabDetachRequested& r) { detachTab(r.tabs, r.index, r.screenPosition); });
    // A panel's own window closed: the panel goes back into the dock (they are never closed).
    dock.observe<TabCloseRequested>([this](TabCloseRequested& r) { dockBack(r.tabs, r.index); });
    const flecs::entity columns = spawn(dock, SplitPane{.ratios = {320.0F, 430.0F}, .minPane = 120.0F});
    const auto page = [](flecs::entity tabs) {
      return spawn(tabs, LayoutContainer{.direction = LayoutDirection::Column, .gap = 6, .align = LayoutAlign::Stretch},
                   LayoutItem{SizeRule::grow(), SizeRule::grow()});
    };
    const auto stack = [small](flecs::entity parent, std::vector<std::string> labels, std::vector<std::string> keys) {
      return spawn(parent, Tabs{.labels = std::move(labels), .textSize = small, .detachable = true, .group = std::string{kDockGroup}, .keys = std::move(keys)});
    };
    const flecs::entity leftTabs =
        stack(columns, {"Entities", "Templates", "Assets", "Theme"}, {"entities", "templates", "assets", "theme"});
    const flecs::entity left = page(leftTabs);
    entities_.open(left, small);
    commands_.connect(entities_.tree(), entities_.scroll(), small);
    templates_ = std::make_unique<TemplatePanel>(page(leftTabs), commands_.editor(), small, keptTemplates_,
                                                 [this](flecs::entity e) { select(e); });
    assets_ = std::make_unique<AssetBrowser>(page(leftTabs), assetRoot(app), shownAssets_, config_.clipboard, small);
    theme_ = std::make_unique<ThemePanel>(page(leftTabs), app, state_.history, state_.writes, config_.clipboard, small);
    commands_.connect(templates_->tree(), templates_->scroll(), small);
    const flecs::entity rightSplit = spawn(columns, SplitPane{.vertical = true, .ratios = {3.0F, 2.0F}, .minPane = 120.0F});
    const flecs::entity right = page(stack(rightSplit, {"Details"}, {"details"}));
    const flecs::entity below = page(stack(rightSplit, {"Render"}, {"render"}));
    detail_ = std::make_unique<DetailPanel>(right, state_.history, state_.trail, commands_.editor(), state_.writes, small,
                                            [this](flecs::entity e) { select(e); });
    view_->open(below, small);
    assetDrag_ = std::make_unique<AssetDrag>(state_, *assets_, *detail_, *view_, preview_, commands_.editor());
    detail_->show(selected());
    count_ = makeLabel(state_.window, "", small, ThemeColor::TextDim);
    shownCount_ = std::numeric_limits<std::size_t>::max();
    makeLabel(state_.window, "F12 or closing this window turns dev mode off.", small, ThemeColor::TextDim)
        .ensure<TextVisual>()
        .wrap = true;
  }

  // How many scene entities the application has: the Inspector looks into its world.
  void showCount(const flecs::world& app) {
    if (!count_.is_alive()) {
      return;
    }
    const auto count = static_cast<std::size_t>(app.count<Transform2D>());
    if (count != shownCount_) {
      shownCount_ = count;
      count_.ensure<TextVisual>().text = "Application: " + std::to_string(count) + " scene entities";
      count_.modified<TextVisual>();
    }
  }

  // Who holds the primary button pressed (an in-page Inspector): the press's world keeps the
  // pointer until the release.
  enum class Holder : std::uint8_t { None, Application, Inspector };

  DevToolsConfig config_;
  InspectorState state_;
  flecs::entity recorded_;  // the selection when the trail last looked
  AppSelection app_{state_};
  UiInput devInput_{};  // the Inspector's share of this frame's input (beforeUpdate)
  Holder holder_{Holder::None};
  bool wasDown_{false};
  TemplatePreview preview_{state_};
  EntitiesPanel entities_{state_};
  TreeCommands commands_{state_, [this](flecs::entity templ) { templates_->remove(templ); },
                         [this](flecs::entity picked) { detail_->show(picked); },
                         [this](const std::string& why) { templates_->say(why); }};
  flecs::entity selectSwitch_;
  bool keysToInspector_{false};
  bool enabled_{false};
  bool closeRequested_{false};
  bool closing_{false};  // the window's entity is gone; one more update closes its OS window
  // The Inspector's world, made when dev mode is first turned on. The UiSystem goes before
  // the world it was made for.
  std::unique_ptr<flecs::world> world_;
  std::unique_ptr<UiSystem> ui_;
  std::unique_ptr<ViewInteraction> view_;  // made with the world
  flecs::entity root_;
  flecs::entity dock_;  // the panels' dock space in the window
  static constexpr std::string_view kDockGroup = "plum-dev";
  flecs::entity count_;
  std::size_t shownCount_{0};
  int laidOutWrites_{0};  // the edits the application was laid out again after (InspectorState::writes)
  std::unique_ptr<DetailPanel> detail_;
  std::unique_ptr<TemplatePanel> templates_;
  std::vector<std::uint64_t> keptTemplates_;  // expanded when the window last closed
  // The Assets panel; its folders and selection outlive the window.
  AssetBrowserState shownAssets_;
  std::unique_ptr<AssetBrowser> assets_;
  std::unique_ptr<ThemePanel> theme_;
  std::unique_ptr<AssetDrag> assetDrag_;
};

Inspector* inspectorOf(const UiSystem& ui) { return dynamic_cast<Inspector*>(ui.devHooks()); }

}  // namespace

void install(UiSystem& ui, const DevToolsConfig& config) {
  if (Inspector* inspector = inspectorOf(ui); inspector != nullptr) {
    inspector->configure(config);
    return;
  }
  ui.setDevHooks(std::make_unique<Inspector>(config));
}

void setEnabled(UiSystem& ui, bool enabled) {
  if (inspectorOf(ui) == nullptr) {
    install(ui);
  }
  inspectorOf(ui)->setEnabled(enabled);
}

bool isEnabled(const UiSystem& ui) {
  const Inspector* inspector = inspectorOf(ui);
  return inspector != nullptr && inspector->enabled();
}

flecs::entity inspectorWindow(const UiSystem& ui) {
  const Inspector* inspector = inspectorOf(ui);
  return inspector != nullptr ? inspector->window() : flecs::entity{};
}

void select(UiSystem& ui, flecs::entity entity) {
  if (inspectorOf(ui) == nullptr) {
    install(ui);
  }
  inspectorOf(ui)->select(entity);
}

flecs::entity selected(const UiSystem& ui) {
  const Inspector* inspector = inspectorOf(ui);
  return inspector != nullptr ? inspector->selected() : flecs::entity{};
}

flecs::entity templateTree(const UiSystem& ui) {
  const Inspector* inspector = inspectorOf(ui);
  return inspector != nullptr && inspector->window().is_valid() ? inspector->templateTree() : flecs::entity{};
}

void setSelectMode(UiSystem& ui, bool on) {
  if (inspectorOf(ui) == nullptr) {
    install(ui);
  }
  inspectorOf(ui)->setSelectMode(on);
}

bool selectMode(const UiSystem& ui) {
  const Inspector* inspector = inspectorOf(ui);
  return inspector != nullptr && inspector->selectMode();
}

std::optional<glm::vec2> handlePosition(const UiSystem& ui, Handle handle) {
  const Inspector* inspector = inspectorOf(ui);
  return inspector != nullptr ? inspector->handlePosition(handle) : std::nullopt;
}

flecs::entity hovered(const UiSystem& ui) {
  const Inspector* inspector = inspectorOf(ui);
  return inspector != nullptr ? inspector->hovered() : flecs::entity{};
}

UndoStack* undoStack(const UiSystem& ui) {
  Inspector* inspector = inspectorOf(ui);
  return inspector != nullptr ? &inspector->history() : nullptr;
}

flecs::entity detailEditor(const UiSystem& ui, flecs::entity component, std::string_view path) {
  const Inspector* inspector = inspectorOf(ui);
  return inspector != nullptr ? inspector->detailEditor(component, path) : flecs::entity{};
}

flecs::entity renderView(const UiSystem& ui) {
  const Inspector* inspector = inspectorOf(ui);
  const RenderView* view = inspector != nullptr ? inspector->renderView() : nullptr;
  return view != nullptr ? view->panel() : flecs::entity{};
}

std::string handleReadout(const UiSystem& ui) {
  const Inspector* inspector = inspectorOf(ui);
  return inspector != nullptr ? inspector->handleReadout() : std::string{};
}

std::optional<glm::vec2> renderViewHandlePosition(const UiSystem& ui, Handle handle) {
  const Inspector* inspector = inspectorOf(ui);
  return inspector != nullptr ? inspector->viewHandlePosition(handle) : std::nullopt;
}

std::optional<glm::mat3> renderViewTransform(const UiSystem& ui) {
  const Inspector* inspector = inspectorOf(ui);
  const RenderView* view = inspector != nullptr ? inspector->renderView() : nullptr;
  return view != nullptr ? view->transform() : std::nullopt;
}

flecs::entity renderViewHovered(const UiSystem& ui) {
  const Inspector* inspector = inspectorOf(ui);
  return inspector != nullptr ? inspector->viewHovered() : flecs::entity{};
}

flecs::entity assetTree(const UiSystem& ui) {
  const Inspector* inspector = inspectorOf(ui);
  return inspector != nullptr ? inspector->assetTree() : flecs::entity{};
}

flecs::entity themeList(const UiSystem& ui) {
  const Inspector* inspector = inspectorOf(ui);
  return inspector != nullptr ? inspector->themeList() : flecs::entity{};
}

flecs::entity themeEditor(const UiSystem& ui, std::string_view name) {
  const Inspector* inspector = inspectorOf(ui);
  return inspector != nullptr ? inspector->themeEditor(name) : flecs::entity{};
}

flecs::entity assetPreview(const UiSystem& ui) {
  const Inspector* inspector = inspectorOf(ui);
  return inspector != nullptr ? inspector->assetPreview() : flecs::entity{};
}

void selectAsset(UiSystem& ui, std::string_view path) {
  if (inspectorOf(ui) == nullptr) {
    install(ui);
  }
  inspectorOf(ui)->selectAsset(path);
}

std::string selectedAsset(const UiSystem& ui) {
  const Inspector* inspector = inspectorOf(ui);
  return inspector != nullptr ? inspector->selectedAsset() : std::string{};
}

flecs::entity entityTree(const UiSystem& ui) {
  const Inspector* inspector = inspectorOf(ui);
  return inspector != nullptr ? inspector->tree() : flecs::entity{};
}

}  // namespace plum::dev
