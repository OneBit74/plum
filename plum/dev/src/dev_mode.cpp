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
//   - PinnedPanels (pinned_panels.hpp): more of those two, which stay on an entity
//   - HistoryButtons (history_buttons.hpp): Undo and Redo, above the panels
//   - AssetBrowser (asset_browser.hpp), AssetDrag (asset_drag.hpp): the application's files
//   - ThemePanel (theme_panel.hpp): its themes
#include "plum/dev/dev_mode.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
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
#include "history_buttons.hpp"
#include "inspector_state.hpp"
#include "panel_parts.hpp"
#include "pinned_panels.hpp"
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
    state_.select = [this](const Selection& selection) { select(selection); };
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
  UiInput beforeUpdate(UiSystem& /*ui*/, flecs::entity root, const UiInput& frameInput) override {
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
      application.pointer = app_.takePointer(root, application.pointer, app_.mainPointer());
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
  PointerState windowPointer(UiSystem& /*ui*/, flecs::entity window, const PointerState& pointer) override {
    if (!state_.window.is_valid()) {
      app_.forgetNatives();
      return pointer;
    }
    return app_.takePointer(window, pointer, app_.nativePointer(window));
  }

  // On a handle of the selection, in select mode and outside it, and wherever the application
  // does not see the pointer (it would leave the shape as it was).
  [[nodiscard]] std::optional<PointerShape> pointerShape(flecs::entity window) const override {
    return state_.window.is_valid() ? app_.pointerShape(window) : std::nullopt;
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
                  anyView([](const ViewInteraction& v) { return v.middlePanning(); });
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
    if (updatePins()) {
      requestFrame(*world_);
    }
    history_.refresh();
    entities_.refresh();
    if (templates_) {
      templates_->refresh(root.world(), state_.selectedAll(), state_.writes, input.seconds);
    }
    if (detail_) {
      detail_->show(state_.selectedAll());
      detail_->refresh(input.seconds);
    }
    pins_.refresh(input.seconds);
    forEachView([&](ViewInteraction& view) {
      view.showSelection(ui);
      view.view()->refresh(view.toShow(), &renderer);
    });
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
    std::vector<flecs::entity> templates;  // that a view shows
    forEachView([&](ViewInteraction& view) {
      const IWindow* os = ui_->nativeWindow(state_.windowOf(view.view()->panel()));
      view.updateMiddlePan(os != nullptr ? os->pointer() : devInput_.pointer);
      view.showSelection(ui);  // what that update selected
      templates.push_back(templateHolding(preview_.edited(view.view()->root())));
      templates.push_back(templateHolding(preview_.edited(view.shown())));
    });
    if (renderPanel() != nullptr) {
      preview_.keepOnly(ui, templates);
    }
    recordSelection();
    state_.pointedOut = pointing_ != nullptr ? pointing_->pointedOut() : flecs::entity{};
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
    forEachView([&](ViewInteraction& view) {
      const IWindow* os = ui_->nativeWindow(state_.windowOf(view.view()->panel()));
      view.view()->fit(&renderer, os != nullptr ? os->contentScale() : renderer.contentScale());
    });
    if (state_.window.is_valid()) {
      updateSelection(ui, renderer);
      forEachView([&](ViewInteraction& view) {
        view.updateHover(assetDrag_ ? assetDrag_->target(view) : flecs::entity{}, renderer);
      });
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
    forEachView([&](const ViewInteraction& view) {
      drawIntoInspector(state_.windowOf(view.view()->panel()), renderer, [&view](IRenderer& r) { view.draw(r); });
    });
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
  // The open render views: the one that shows the selection, then the pinned ones.
  template <typename F>
  void forEachView(F f) const {
    if (view_ && view_->view() != nullptr) {
      f(*view_);
    }
    for (const PinnedPanels::Pin& pin : pins_.pins()) {
      if (pin.view && pin.view->view() != nullptr) {
        f(*pin.view);
      }
    }
  }
  template <typename F>
  [[nodiscard]] bool anyView(F f) const {
    bool any = false;
    forEachView([&](const ViewInteraction& view) { any = any || f(view); });
    return any;
  }
  // Opens and closes pinned panels, and puts others back, as asked for in the last update.
  bool updatePins() {
    if (!detail_ || renderPanel() == nullptr) {
      return false;
    }
    const bool back = dockAllBack();
    return pins_.update(detailPage_, renderPage_) || back;
  }
  // The render view's panel; null while the window is closed.
  [[nodiscard]] RenderView* renderPanel() const { return view_ ? view_->view() : nullptr; }

  // --- Canceling a drag of a handle ---

  [[nodiscard]] bool dragging() const {
    return app_.dragging() || anyView([](const ViewInteraction& v) { return v.dragging(); });
  }

  [[nodiscard]] static bool escapePressed(std::span<const InputEvent> events) {
    return std::ranges::any_of(events, [](const InputEvent& event) {
      const auto* key = std::get_if<KeyEvent>(&event);
      return key != nullptr && key->key == Key::Escape && key->action == KeyAction::Press;
    });
  }

  // Escape pressed in the Inspector's OS window, or in one a render view is in.
  [[nodiscard]] bool escapeInInspector() const {
    const auto in = [](const IWindow* os) { return os != nullptr && escapePressed(os->inputEvents()); };
    return in(ui_->nativeWindow(state_.window)) ||
           anyView([&](const ViewInteraction& v) { return in(ui_->nativeWindow(state_.windowOf(v.view()->panel()))); });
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
    if (events.empty() || !state_.window.is_valid() || !app_.selectMode() || dragging()) {
      return events;
    }
    std::vector<Nudged> moved;
    for (const flecs::entity entity : movable(state_.allInApplication().all(), root)) {
      moved.push_back({.entity = entity, .shown = entity});
    }
    if (moved.empty()) {
      return events;
    }
    return without(events, kept, [&](const KeyEvent& key) { return nudgeKey(state_, key, moved); });
  }

  void cancelDrags(flecs::entity appRoot) {
    app_.cancelDrag();
    forEachView([](ViewInteraction& view) { view.cancelDrag(); });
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
  void select(const Selection& selection, bool showTree = true) {
    const flecs::entity entity = selection.current;
    state_.selected = selection;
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
  [[nodiscard]] std::vector<flecs::entity> selectedAll() const { return state_.selectedAll().all(); }

  // Notes the selection in the trail once per frame, wherever it was made.
  void recordSelection() {
    const Selection now = state_.selectedAll();
    if (now == recorded_) {
      return;
    }
    entities_.say("");
    recorded_ = now;
    pointing_ = nullptr;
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
    const Selection now = state_.selectedAll();
    if (const Selection to = back ? state_.trail.goBack(now) : state_.trail.goForward(now); to.is_valid()) {
      select(to);
    }
  }
  [[nodiscard]] flecs::entity tree() const { return entities_.tree(); }
  [[nodiscard]] UndoStack& history() { return state_.history; }
  // `pinned`: in the panel pinned on that entity; invalid: in the one that follows the selection.
  [[nodiscard]] flecs::entity detailEditor(flecs::entity component, std::string_view path, flecs::entity pinned) const {
    const DetailPanel* panel = pinned.is_valid() ? pinOf(pinned, PinKind::Details).details.get() : detail_.get();
    return panel != nullptr ? panel->editor(component, path) : flecs::entity{};
  }
  [[nodiscard]] const PinnedPanels::Pin& pinOf(flecs::entity entity, PinKind kind) const {
    static const PinnedPanels::Pin kNone;
    const auto at = std::ranges::find_if(pins_.pins(), [&](const auto& p) { return p.entity == entity && p.kind == kind; });
    return at != pins_.pins().end() ? *at : kNone;
  }
  [[nodiscard]] PinnedPanels& pins() { return pins_; }
  [[nodiscard]] const PinnedPanels& pins() const { return pins_; }
  // The open view pinned on `pinned`, or the one that follows the selection; null: none.
  [[nodiscard]] const ViewInteraction* openView(flecs::entity pinned) const {
    const ViewInteraction* view = pinned.is_valid() ? pinOf(pinned, PinKind::Render).view.get() : view_.get();
    return view != nullptr && view->view() != nullptr && state_.window.is_valid() ? view : nullptr;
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
    flecs::entity found;
    forEachView([&](const ViewInteraction& view) {
      found = view.hover().target().is_valid() ? preview_.edited(view.hover().target()) : found;
    });
    return found;
  }
  [[nodiscard]] std::optional<glm::vec2> handlePosition(Handle handle) const {
    return app_.handles() != nullptr && state_.window.is_valid() ? app_.handles()->position(handle) : std::nullopt;
  }
  [[nodiscard]] std::string handleReadout() const {
    if (!state_.window.is_valid() || app_.handles() == nullptr) {
      return {};
    }
    std::string text = app_.handles()->readout();
    forEachView([&](const ViewInteraction& view) { text = text.empty() ? view.handles().readout() : text; });
    return text;
  }
  [[nodiscard]] std::optional<glm::vec2> viewHandlePosition(Handle handle, flecs::entity pinned) const {
    const ViewInteraction* view = openView(pinned);
    return view != nullptr ? view->handles().position(handle) : std::nullopt;
  }

  [[nodiscard]] flecs::entity templateTree() const { return templates_ ? templates_->tree() : flecs::entity{}; }

 private:
  // The selection outlined with its handles where the application shows it, and in the
  // render views that show it (their root or inside it).
  void updateSelection(UiSystem& ui, const IRenderer& renderer) {
    app_.showHandles(ui, renderer);
    std::vector<ViewInteraction*> all;
    std::vector<ViewInteraction*> showing;  // one entity: several turn about their center
    forEachView([&](ViewInteraction& view) {
      if (view.showHandles(renderer)) {
        all.push_back(&view);
        if (!view.handles().group()) {
          showing.push_back(&view);
        }
      }
    });
    // One pivot for all: the one being dragged gives it to the others, else the application's.
    const auto dragged = std::ranges::find_if(showing, &ViewInteraction::draggingPivot);
    const SelectionOverlay* from = dragged != showing.end()                                          ? &(*dragged)->handles()
                                   : app_.handles()->target().is_valid() && !app_.handles()->group() ? app_.handles()
                                   : !showing.empty()                                                ? &showing.front()->handles()
                                                                                                     : nullptr;
    if (from != nullptr && from->target().is_valid()) {
      const flecs::entity target = from->target();
      const glm::vec2 pivot = from->pivot();
      if (from != app_.handles() && app_.handles()->target() == target && !app_.handles()->group()) {
        app_.setPivot(pivot, renderer);
      }
      for (ViewInteraction* view : showing) {
        if (view->handles().target() == target && view->handles().pivot() != pivot) {
          view->setPivot(pivot, renderer);
        }
      }
    }
    app_.showReadout(renderer);
    for (ViewInteraction* view : all) {
      view->showReadout(renderer);
    }
  }

  // The stack that has the tab `key`, and its index there; in the dock, or in any window.
  [[nodiscard]] std::pair<flecs::entity, int> stackWith(std::string_view key, bool inDock) const {
    std::pair<flecs::entity, int> found{flecs::entity{}, -1};
    world_->each([&](flecs::entity stack, const Tabs& tabs) {
      if (tabs.group != kDockGroup || (inDock && state_.windowOf(stack) != state_.window)) {
        return;
      }
      for (std::size_t i = 0; i < tabs.labels.size(); ++i) {
        if (tabKey(tabs, i) == key) {
          found = {stack, static_cast<int>(i)};
        }
      }
    });
    return found;
  }

  // The panel `key`, whose window was closed, goes back into the Inspector's: the trees and lists
  // together, the render view below them, the details right of both.
  void dockBack(std::string_view key) {
    const auto [from, index] = stackWith(key, false);
    if (index < 0 || state_.windowOf(from) == state_.window) {
      return;
    }
    const auto dockAt = [&, tabs = from, at = index](std::string_view beside, DockSide side) {
      const flecs::entity stack = stackWith(beside, true).first;
      return stack.is_valid() && dockTab(tabs, at, stack, side);
    };
    constexpr std::array<std::string_view, 4> kLists{"entities", "templates", "assets", "theme"};
    flecs::entity lists;  // the stack of the first list in the dock
    for (const std::string_view list : kLists) {
      lists = lists.is_valid() ? lists : stackWith(list, true).first;
    }
    const auto dockAtLists = [&, tabs = from, at = index](DockSide side) { return lists.is_valid() && dockTab(tabs, at, lists, side); };
    if (std::ranges::contains(kLists, key)) {
      if (dockAtLists(DockSide::Center) || dockAt("render", DockSide::Top) || dockAt("details", DockSide::Left)) {
        return;
      }
    } else if (key == "render") {
      if (dockAtLists(DockSide::Bottom) || dockAt("details", DockSide::Left)) {
        return;
      }
    } else if (key == "details") {
      const auto [render, at] = stackWith("render", true);
      const SplitPane* around = lists.is_valid() ? lists.parent().try_get<SplitPane>() : nullptr;
      const bool below = around != nullptr && around->vertical && render.is_valid() && render.parent() == lists.parent();
      if (dockAtLists(DockSide::Right)) {
        if (below) {  // it is under both now: back below the lists, so that the details have the full height
          dockTab(render, at, lists, DockSide::Bottom);
        }
        return;
      }
      if (dockAt("render", DockSide::Right)) {
        return;
      }
    }
    // Only pinned panels there, or nothing.
    flecs::entity any;
    world_->each([&](flecs::entity stack, const Tabs& tabs) {
      if (tabs.group == kDockGroup && state_.windowOf(stack) == state_.window) {
        any = stack;
      }
    });
    if (any.is_valid()) {
      dockTab(from, index, any, any.get<Tabs>().labels.empty() ? DockSide::Center : DockSide::Left);
    }
  }

  // The panels whose windows were closed in the last update; outside its events, so each one
  // finds those before it in their places.
  bool dockAllBack() {
    const std::vector<std::string> keys = std::exchange(closedPanels_, {});
    for (const std::string& key : keys) {
      dockBack(key);
    }
    return !keys.empty();
  }

  void close(UiSystem& ui) {
    preview_.keepOnly(ui, {});
    app_.close();
    view_->endDrags();
    pins_.endDrags();
    pointing_ = nullptr;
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
    pins_.close();
    detailPage_ = {};
    renderPage_ = {};
    assets_.reset();
    theme_.reset();
    state_.window = {};
    history_.close();
    closing_ = true;
    closedPanels_.clear();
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
    connectKeys(state_.window);
    const float small = themeOf(*world_).smallTextSize;
    const flecs::entity top = spawn(state_.window, rowLayout(6));
    selectSwitch_ = spawn(top, ToggleSwitch{.on = app_.selectMode(), .label = "Select in the application", .textSize = small},
                          Tooltip{.text = "Clicks in the application select what is drawn there; a second click on the "
                                          "same place selects its parent. Ctrl+Shift+C (Cmd+Shift+C on a Mac). Off: "
                                          "Alt+click selects." +
                                          turnOffTip()});
    spawn(top, LayoutItem{SizeRule::grow(), SizeRule::fixed(1)});  // the rest at the right
    history_.open(top, state_.history, small);
    selectSwitch_.observe<Toggled>([this](Toggled& toggled) { setSelectMode(toggled.on); });
    // The panels are tabs of a dock (chunk 11): the entity tree on the left, the templates,
    // the assets and the theme behind it, below them the selected entity drawn on its own; on the
    // right its details, which need the most height. Each can be dragged beside or into another
    // stack, or out into a window of its own; the arrangement is kept (Persist).
    const flecs::entity dock = spawn(state_.window, DockSpace{.group = std::string{kDockGroup}},
                                     LayoutItem{SizeRule::grow(), SizeRule::grow()}, Persist{"plum-dev/dock"});
    dock_ = dock;
    dock.observe<TabDockRequested>([](TabDockRequested& r) { dockTab(r.tabs, r.index, r.stack, r.side); });
    dock.observe<TabMoveRequested>([](TabMoveRequested& r) { moveTab(r.tabs, r.index, r.to, r.at); });
    dock.observe<TabDetachRequested>([this](TabDetachRequested& r) {
      if (const flecs::entity window = detachTab(r.tabs, r.index, r.screenPosition); window.is_valid()) {
        connectKeys(window);  // the buttons are in the main window only
      }
    });
    // A panel's own window closed: the panel goes back into the dock (they are never closed), a pinned one ends.
    dock.observe<TabCloseRequested>([this](TabCloseRequested& r) {
      const std::string key = tabKey(r.tabs.get<Tabs>(), static_cast<std::size_t>(r.index));
      if (pins_.isPin(key)) {
        pins_.unpin(key);
      } else {
        closedPanels_.push_back(key);
      }
      requestFrame(*world_);
    });
    const flecs::entity columns = spawn(dock, SplitPane{.ratios = {320.0F, 430.0F}, .minPane = 120.0F});
    const auto page = [](flecs::entity tabs) {
      return spawn(tabs, LayoutContainer{.direction = LayoutDirection::Column, .gap = 6, .align = LayoutAlign::Stretch},
                   LayoutItem{SizeRule::grow(), SizeRule::grow()});
    };
    const auto stack = [small](flecs::entity parent, std::vector<std::string> labels, std::vector<std::string> keys) {
      return spawn(parent, Tabs{.labels = std::move(labels), .textSize = small, .detachable = true, .group = std::string{kDockGroup}, .keys = std::move(keys)});
    };
    const flecs::entity leftSplit = spawn(columns, SplitPane{.vertical = true, .ratios = {3.0F, 2.0F}, .minPane = 120.0F});
    const flecs::entity leftTabs =
        stack(leftSplit, {"Entities", "Templates", "Assets", "Theme"}, {"entities", "templates", "assets", "theme"});
    const flecs::entity left = page(leftTabs);
    entities_.open(left, small);
    commands_.connect(entities_.tree(), entities_.scroll(), small);
    templates_ = std::make_unique<TemplatePanel>(page(leftTabs), commands_.editor(), small, keptTemplates_,
                                                 [this](flecs::entity e) { select(e); });
    assets_ = std::make_unique<AssetBrowser>(page(leftTabs), assetRoot(app), shownAssets_, config_.clipboard, small);
    theme_ = std::make_unique<ThemePanel>(page(leftTabs), app, state_.history, state_.writes, config_.clipboard, small);
    commands_.connect(templates_->tree(), templates_->scroll(), small);
    const flecs::entity renderTabs = stack(leftSplit, {"Render"}, {"render"});
    const flecs::entity detailTabs = stack(columns, {"Details"}, {"details"});
    detailPage_ = page(detailTabs);
    renderPage_ = page(renderTabs);
    const auto pointOut = [this](const DetailPanel* panel) { pointing_ = panel; };
    detail_ = std::make_unique<DetailPanel>(detailPage_, state_.history, &state_.trail, commands_.editor(), state_.writes, small,
                                            DetailActions{.select = state_.select, .pointOut = pointOut, .pin = {.press = [this] { pins_.pin(detail_->shown(), PinKind::Details); }}});
    view_->open(renderPage_, small, {.press = [this] { pins_.pin(preview_.edited(view_->view()->root()), PinKind::Render); }});
    pins_.open(*world_, detailTabs, renderTabs, small, pointOut);
    assetDrag_ = std::make_unique<AssetDrag>(state_, *assets_, [this] { return dropPanels(); }, preview_, commands_.editor());
    detail_->show(state_.selectedAll());
  }

  [[nodiscard]] DropPanels dropPanels() const {
    DropPanels panels{.details = {detail_.get()}, .views = {}};
    for (const PinnedPanels::Pin& pin : pins_.pins()) {
      if (pin.details) {
        panels.details.push_back(pin.details.get());
      }
    }
    forEachView([&](ViewInteraction& view) { panels.views.push_back(&view); });
    return panels;
  }

  // The keys of the undo stack and of back and forward, in the Inspector's window or one torn off it.
  void connectKeys(flecs::entity window) {
    useUndoStack(window, state_.history);  // Ctrl+Z / Ctrl+Shift+Z (Cmd on a Mac)
    window.observe<KeyInput>([this](KeyInput& input) { onTrailKey(input); });
  }

  [[nodiscard]] std::string turnOffTip() const {
    const std::string key =
        config_.toggleKey == Key::Unknown ? "" : shortcutText({.key = config_.toggleKey, .primary = false}, shortcutStyleOf(*world_)) + " or c";
    return "\n\n" + (key.empty() ? "C" : key) + "losing this window turns dev mode off.";
  }

  // Who holds the primary button pressed (an in-page Inspector): the press's world keeps the
  // pointer until the release.
  enum class Holder : std::uint8_t { None, Application, Inspector };

  DevToolsConfig config_;
  InspectorState state_;
  Selection recorded_;  // the selection when the trail last looked
  AppSelection app_{state_};
  UiInput devInput_{};  // the Inspector's share of this frame's input (beforeUpdate)
  Holder holder_{Holder::None};
  bool wasDown_{false};
  TemplatePreview preview_{state_};
  EntitiesPanel entities_{state_};
  TreeCommands commands_{state_, [this](flecs::entity templ) { templates_->remove(templ); },
                         [this] { detail_->show(state_.selectedAll()); },
                         [this](const std::string& why) {
                           const bool ofTemplate = templateHolding(selected()).is_valid();
                           templates_->say(ofTemplate ? why : "");
                           entities_.say(ofTemplate ? "" : why);
                         },
                         [this](flecs::entity entity, PinKind kind) { pins_.pin(entity, kind); }};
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
  PinnedPanels pins_{state_, app_, preview_, commands_.editor()};  // after the world: its panels go before it
  flecs::entity root_;
  flecs::entity dock_;  // the panels' dock space in the window
  static constexpr std::string_view kDockGroup = "plum-dev";
  HistoryButtons history_;
  int laidOutWrites_{0};  // the edits the application was laid out again after (InspectorState::writes)
  std::unique_ptr<DetailPanel> detail_;
  flecs::entity detailPage_;  // the tabs' pages of the two that follow the selection
  flecs::entity renderPage_;
  std::vector<std::string> closedPanels_;  // keys of panels whose windows were closed: they go back
  const DetailPanel* pointing_{nullptr};  // whose list of instances was used since the last selection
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

void selectSeveral(UiSystem& ui, const std::vector<flecs::entity>& entities) {
  if (inspectorOf(ui) == nullptr) {
    install(ui);
  }
  inspectorOf(ui)->select(Selection::of(entities));
}

std::vector<flecs::entity> selectedAll(const UiSystem& ui) {
  const Inspector* inspector = inspectorOf(ui);
  return inspector != nullptr ? inspector->selectedAll() : std::vector<flecs::entity>{};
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

flecs::entity detailEditor(const UiSystem& ui, flecs::entity component, std::string_view path, flecs::entity pinned) {
  const Inspector* inspector = inspectorOf(ui);
  return inspector != nullptr ? inspector->detailEditor(component, path, pinned) : flecs::entity{};
}

flecs::entity overrideNote(const UiSystem& ui, flecs::entity component, std::string_view field) {
  const Inspector* inspector = inspectorOf(ui);
  const DetailPanel* panel = inspector != nullptr ? inspector->detail() : nullptr;
  return panel != nullptr ? panel->overrideNote(component, field) : flecs::entity{};
}

void pin(UiSystem& ui, flecs::entity entity, PinKind kind) {
  if (Inspector* inspector = inspectorOf(ui); inspector != nullptr) {
    inspector->pins().pin(entity, kind);
  }
}

void unpin(UiSystem& ui, flecs::entity entity, PinKind kind) {
  if (Inspector* inspector = inspectorOf(ui); inspector != nullptr) {
    inspector->pins().unpin(entity, kind);
  }
}

std::vector<PinnedPanel> pinned(const UiSystem& ui) {
  std::vector<PinnedPanel> found;
  if (const Inspector* inspector = inspectorOf(ui); inspector != nullptr) {
    for (const PinnedPanels::Pin& pin : inspector->pins().pins()) {
      found.push_back({.entity = pin.entity, .kind = pin.kind, .page = pin.page});
    }
  }
  return found;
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

std::optional<glm::vec2> renderViewHandlePosition(const UiSystem& ui, Handle handle, flecs::entity pinned) {
  const Inspector* inspector = inspectorOf(ui);
  return inspector != nullptr ? inspector->viewHandlePosition(handle, pinned) : std::nullopt;
}

std::optional<glm::mat3> renderViewTransform(const UiSystem& ui, flecs::entity pinned) {
  const Inspector* inspector = inspectorOf(ui);
  const ViewInteraction* view = inspector != nullptr ? inspector->openView(pinned) : nullptr;
  return view != nullptr ? view->view()->transform() : std::nullopt;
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
