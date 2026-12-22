// Dev mode: the Inspector lives in a flecs world of its own with its own UiSystem (design
// note, part B and decision D3), driven from the application's UiSystem through its dev hook:
// after each application update the Inspector's world is updated (while dev mode is on),
// after each draw it is drawn. Its native window shares the application's window system,
// renderer, settings store and screen-reader connection.
//
// The Inspector's panels so far: the entity tree (entity_tree.hpp), rebuilt from the
// application's world after each of its updates, the selected entity's details
// (detail_panel.hpp), whose edits go onto the Inspector's undo stack, and the selected
// entity drawn on its own (render_view.hpp), where clicks select and the selection's
// handles work as in the application's windows; and the files of the application's asset
// folder with a preview (asset_browser.hpp); and its themes (theme_panel.hpp). In the application's
// windows it outlines what the pointer is over in select mode (select_mode.hpp) and the
// selection with handles that move, scale and turn it (handles.hpp).
#include "plum/dev/dev_mode.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "plum/core/profiling.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/ui_thread.hpp"
#include "plum/ecs/undo.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/render/affine2d.hpp"
#include "asset_browser.hpp"
#include "theme_panel.hpp"
#include "detail_panel.hpp"
#include "handles.hpp"
#include "panel_parts.hpp"
#include "render_view.hpp"
#include "select_mode.hpp"
#include "template_panel.hpp"
#include "tree_edit.hpp"
#include "entity_tree.hpp"

namespace plum::dev {
namespace {

class Inspector final : public DevHooks {
  // Select mode (D5, D6): what one of the application's windows' pointers did.
  struct PointerUse {
    bool wasDown{false};
    bool devHolds{false};  // a press that selected is held: the application sees nothing of it
    bool inside{false};
    glm::vec2 position{0.0F};
    std::vector<InputEvent> events;  // the window's, without what the Inspector took (this frame's)
  };

 public:
  explicit Inspector(const DevToolsConfig& config) : config_(config) {}

  // The toggle key, pressed in the main window; and where the Inspector is a window inside
  // the page, which of the two worlds gets the frame's pointer and keys (part B, item 4 of
  // the design note): the Inspector takes the pointer while it is over it or while a press
  // that began on it is held, and the keys after a press on it, until a press elsewhere.
  // The application then sees the pointer away from everything, without buttons or wheel.
  //
  // Then select mode (and Alt+click) in the main window, where the pointer is not the
  // Inspector's: see takePointer().
  UiInput beforeUpdate(UiSystem& /*ui*/, flecs::entity root, const UiInput& frameInput) override {
    UiInput input = frameInput;
    input.events = withoutCancel(root, input.events, main_.events);
    if (pressed(input.events)) {
      enabled_ = !enabled_;
    }
    if (window_.is_valid() && selectShortcut(input.events, shortcutStyleOf(root.world()))) {
      setSelectMode(!selectMode_);
    }
    devInput_ = {.seconds = input.seconds};
    bool toInspector = false;
    UiInput application = shareInPage(input, toInspector);
    if (window_.is_valid() && !toInspector) {
      application.pointer = takePointer(root, application.pointer, main_);
    } else {
      main_.wasDown = input.pointer.primaryDown;
      main_.inside = false;
    }
    application.events = withoutNudges(root, application.events, main_.events);
    return application;
  }

  // The application's native windows: Escape during a drag and the arrow keys are the
  // Inspector's there too.
  std::span<const InputEvent> windowEvents(UiSystem& /*ui*/, flecs::entity window,
                                           std::span<const InputEvent> events) override {
    if (!window_.is_valid() || !appRoot_.is_valid()) {
      return events;
    }
    std::vector<InputEvent>& kept = natives_[window.id()].events;
    return withoutNudges(appRoot_, withoutCancel(appRoot_, events, kept), kept);
  }

  // The application's native windows: select mode and Alt+click there too.
  PointerState windowPointer(UiSystem& /*ui*/, flecs::entity window, const PointerState& pointer) override {
    if (!window_.is_valid()) {
      natives_.clear();
      return pointer;
    }
    return takePointer(window, pointer, natives_[window.id()]);
  }

  // The in-page Inspector's share of the page's input (see beforeUpdate); the rest is the
  // application's.
  UiInput shareInPage(const UiInput& input, bool& toInspector) {
    if (!window_.is_valid() || !window_.has<InCanvasWindow>()) {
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
    toInspector = holder_ == Holder::Inspector || (holder_ == Holder::None && over) || secondary || middlePan_.has_value();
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
    if (window_.is_valid() && pressed(inspectorEvents())) {  // in the Inspector's OS window
      enabled_ = !enabled_;
    }
    if (window_.is_valid() && selectShortcutElsewhere(ui, root.world())) {
      setSelectMode(!selectMode_);
    }
    if (enabled_ && !window_.is_valid()) {
      open(ui, root.world());
    } else if (!enabled_ && window_.is_valid()) {
      close(ui);
    }
    if (!window_.is_valid() && !closing_) {
      return;  // dev mode off: nothing runs
    }
    if (dragging() && escapeInInspector()) {
      cancelDrags(root);
    }
    appRoot_ = root;
    showCount(root.world());
    refreshTree();
    if (templates_) {
      templates_->refresh(root.world(), selected(), writes_, input.seconds);
    }
    if (detail_) {
      detail_->show(selected());
      detail_->refresh();
    }
    if (render_) {
      showInView(ui);
      render_->refresh(inView_, &renderer);
    }
    if (assets_) {
      assets_->refresh(input.seconds);
    }
    if (theme_) {
      theme_->refresh();
    }
    ui_->update(root_, devInput_, renderer);
    renderer_ = &renderer;
    updateAssetDrag();
    updateMiddlePan();
    if (render_) {
      showInView(ui);  // what that update selected
    }
    if (assets_) {
      assets_->fit();
    }
    if (window_.is_valid()) {
      updateHover(ui, root, renderer);
    }
    if (writes_ != laidOutWrites_) {  // the Inspector's update edited the application's world
      laidOutWrites_ = writes_;
      ui.applyDevChanges(root, renderer);  // drawn with its new layout in this frame
    }
    if (render_) {
      const IWindow* os = ui_->nativeWindow(renderWindow());
      render_->fit(&renderer, os != nullptr ? os->contentScale() : renderer.contentScale());
    }
    if (window_.is_valid()) {
      updateSelection(ui, root, renderer);
      updateViewHover(root, renderer);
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

  void afterDraw(UiSystem& ui, flecs::entity root, IRenderer& renderer) override {
    if (!window_.is_valid()) {
      return;
    }
    ui_->draw(root_, renderer);
    drawRenderView(renderer);
    if (assets_) {
      drawIntoInspector(windowOf(assets_->preview()), renderer, [this](IRenderer& r) { assets_->draw(r); });
    }
    // The selection's handles, then the hover outline, each into the application's window
    // that shows its entity.
    if (selection_ && selection_->target().is_valid()) {
      drawInto(ui, root, selectionWindow_, renderer, [this](IRenderer& r) { selection_->draw(r); });
    }
    if (overlay_ && overlay_->target().is_valid()) {
      drawInto(ui, root, hoverWindow_, renderer, [this](IRenderer& r) { overlay_->draw(r); });
    }
  }

  // Draws into the surface of the application's window whose scene is `window` (the main
  // window's is current; a native window's is begun, then the main one again, as
  // UiSystem::draw does).
  template <typename F>
  static void drawInto(UiSystem& ui, flecs::entity root, flecs::entity window, IRenderer& renderer, F draw) {
    if (!window.is_alive()) {
      return;
    }
    if (window == root) {
      draw(renderer);
      return;
    }
    const std::optional<SurfaceId> surface = ui.nativeSurface(window);
    const IWindow* os = ui.nativeWindow(window);
    if (!surface || os == nullptr) {
      return;
    }
    const SurfaceId before = renderer.currentSurface();
    const float mainScale = renderer.contentScale();
    const glm::vec2 mainSize = glm::round(renderer.viewportSize() * mainScale);
    renderer.beginSurface(*surface, os->framebufferSize(), os->contentScale());
    draw(renderer);
    renderer.beginSurface(before, {static_cast<int>(mainSize.x), static_cast<int>(mainSize.y)}, mainScale);
  }

  // The Inspector window that shows `panel`: the Inspector's own, or the window its
  // torn-off tab went into.
  [[nodiscard]] flecs::entity windowOf(flecs::entity panel) const {
    const flecs::entity shownIn = panel.is_valid() ? windowRootOf(panel) : flecs::entity{};
    return shownIn.is_valid() && shownIn.has<NativeWindow>() ? shownIn : window_;
  }
  [[nodiscard]] flecs::entity renderWindow() const { return windowOf(render_ ? render_->panel() : flecs::entity{}); }

  // Draws into the surface of the Inspector's window `shownIn` (its OS window's; the main
  // window's where it is a window in the page).
  template <typename F>
  void drawIntoInspector(flecs::entity shownIn, IRenderer& renderer, F draw) const {
    const std::optional<SurfaceId> surface = ui_->nativeSurface(shownIn);
    const IWindow* os = ui_->nativeWindow(shownIn);
    if (!surface || os == nullptr) {
      draw(renderer);  // in the page
      return;
    }
    const SurfaceId before = renderer.currentSurface();
    const float mainScale = renderer.contentScale();
    const glm::vec2 mainSize = glm::round(renderer.viewportSize() * mainScale);
    renderer.beginSurface(*surface, os->framebufferSize(), os->contentScale());
    draw(renderer);
    renderer.beginSurface(before, {static_cast<int>(mainSize.x), static_cast<int>(mainSize.y)}, mainScale);
  }

  // The render view and the selection's handles over it, after the Inspector's scene.
  void drawRenderView(IRenderer& renderer) {
    if (!render_) {
      return;
    }
    drawIntoInspector(renderWindow(), renderer, [this](IRenderer& r) {
      render_->draw(r);
      EffectiveDrawOrder above = render_->order();
      above.z += kSubtreeDepth;
      if (viewSelection_->target().is_valid()) {  // the selection's handles over the view
        viewSelection_->draw(r, render_->area(), above);
      }
      above.z += kSubtreeDepth;
      if (viewHover_->target().is_valid()) {  // then the hover outline and its label
        viewHover_->draw(r, render_->area(), above);
      }
    });
  }

  // A press, hold or release on the render view's panel (in the Inspector's update): a
  // press on a handle of the selection drags it (the view's fit stays as it is until the
  // release), anywhere else it selects what is drawn there in the view's root, as select
  // mode does in the application's windows (again on the same place: the parent).
  //
  // An entity of a template has no place in the application: the view shows an instance
  // made for it (showInView), whose entities stand for the template's.
  void onViewPointer(const PointerHeld& held) {
    const std::optional<glm::mat3> view = render_ ? render_->transform() : std::nullopt;
    if (!viewHeld_) {
      viewHeld_ = true;
      if (viewSpace_ && !drag_) {
        spacePan_ = held.position;
        return;
      }
      const Handle handle = viewSelection_->target().is_valid() ? viewSelection_->hit(held.position) : Handle::None;
      if (handle != Handle::None && !drag_) {
        viewDrag_.emplace(*viewSelection_, handle, held.position, held.modifiers);
        render_->freeze(true);
      } else if (view) {
        selectInView(held.position, *view);
      }
    } else if (spacePan_) {
      panView(*spacePan_, held.position);
    } else if (viewDrag_) {
      viewDrag_->update(held.position, held.modifiers);
      ++writes_;  // laid out after the Inspector's update, drawn in this frame
    }
    if (held.released) {
      viewHeld_ = false;
      spacePan_.reset();
      viewReleasedAt_ = held.position;
      endViewDrag();
    }
  }

  // Keys while the render view has the focus (a click in it gives it): arrows move the
  // selected entity, Space held turns a drag into panning.
  void onViewKey(KeyInput& input) {
    const KeyEvent& key = input.event;
    if (key.key == Key::Space) {
      viewSpace_ = key.action != KeyAction::Release;
      input.handled = true;
    } else if (key.key == Key::Escape && viewHeld_) {
      input.handled = true;  // it canceled the drag: the focus stays
    } else if (!dragging() && inView_.is_alive()) {
      const flecs::entity standsFor = standsForTemplate(inView_);
      if (handleRules(inView_, appRoot_).move && nudgeKey(key, standsFor.is_valid() ? standsFor : inView_, inView_)) {
        input.handled = true;
      }
    }
  }

  // An arrow key moves `entity` by a pixel, with Shift by ten; a held key is one undo step.
  bool nudgeKey(const KeyEvent& key, flecs::entity entity, flecs::entity shown) {
    if (key.action == KeyAction::Release || (key.modifiers != KeyModifiers{} && key.modifiers != KeyModifiers{.shift = true})) {
      return false;
    }
    const float step = key.modifiers.shift ? kLargeNudge : 1.0F;
    glm::vec2 by{0.0F};
    switch (key.key) {
      case Key::Left: by.x = -step; break;
      case Key::Right: by.x = step; break;
      case Key::Up: by.y = -step; break;
      case Key::Down: by.y = step; break;
      default: return false;
    }
    if (key.action == KeyAction::Press) {
      history_.endMerge();
    }
    if (!nudge(history_, entity, shown, by)) {
      return false;
    }
    ++writes_;
    return true;
  }

  // Panning by a drag: the view follows the pointer from `last`.
  void panView(glm::vec2& last, glm::vec2 now) {
    if (now != last) {
      render_->pan(now - last);
      last = now;
      viewPicker_.forget();
    }
  }

  // The middle button held over the render view pans it, from wherever the focus is. No
  // widget gets that button, so it is read from the window that shows the view.
  void updateMiddlePan() {
    if (!render_) {
      return;
    }
    const IWindow* os = ui_->nativeWindow(renderWindow());
    const PointerState pointer = os != nullptr ? os->pointer() : devInput_.pointer;
    if (!pointer.middleDown || viewDrag_) {
      middlePan_.reset();
    } else if (middlePan_) {
      panView(*middlePan_, pointer.position);
    } else if (!middleWasDown_ && pointer.inside && !viewHeld_ && isOnPanel(render_->panel(), pointer.position)) {
      middlePan_ = pointer.position;
    }
    middleWasDown_ = pointer.middleDown;
  }

  // --- Canceling a drag of a handle ---

  [[nodiscard]] bool dragging() const { return drag_ || viewDrag_; }

  [[nodiscard]] static bool escapePressed(std::span<const InputEvent> events) {
    return std::ranges::any_of(events, [](const InputEvent& event) {
      const auto* key = std::get_if<KeyEvent>(&event);
      return key != nullptr && key->key == Key::Escape && key->action == KeyAction::Press;
    });
  }

  // Escape pressed in the Inspector's OS window, or in the one the render view is in.
  [[nodiscard]] bool escapeInInspector() const {
    const auto in = [](const IWindow* os) { return os != nullptr && escapePressed(os->inputEvents()); };
    return in(ui_->nativeWindow(window_)) || in(ui_->nativeWindow(renderWindow()));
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
    const flecs::entity entity = selected();
    if (!window_.is_valid() || !selectMode_ || dragging() || !entity.is_valid() || !handleRules(entity, root).move) {
      return events;
    }
    return without(events, kept, [this, entity](const KeyEvent& key) { return nudgeKey(key, entity, entity); });
  }

  // Everything is as it was before the drag. The button is still down: its release does
  // nothing then, and the application still sees nothing of the press.
  void cancelDrags(flecs::entity appRoot) {
    if (drag_) {
      drag_->cancel();
      drag_.reset();
      picker_.forget();
    }
    if (viewDrag_) {
      viewDrag_->cancel();
      viewDrag_.reset();
      viewPicker_.forget();
      if (render_) {
        render_->freeze(false);
      }
    }
    ++writes_;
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

  // --- Files dragged out of the Assets panel ---

  // What letting the file go would do, and in the application which entity it concerns.
  struct AssetDrop {
    std::string says;
    flecs::entity entity{};     // gets the image or font, or the new child; invalid: nothing happens
    bool child{false};          // a new image in it
    glm::vec2 position{0.0F};   // ... there, in its coordinates
    flecs::entity outlined{};   // in the render view
  };

  // Whether `at` (Inspector window pixels) is on a panel that shows, in its own coordinates.
  [[nodiscard]] bool isOnPanel(flecs::entity panel, glm::vec2 at) const {
    if (!panel.is_valid() || !panel.is_alive() || !isShown(panel) || windowOf(panel) != windowOf(assets_->tree())) {
      return false;
    }
    const WorldTransform2D* world = panel.try_get<WorldTransform2D>();
    const LayoutRect* rect = panel.try_get<LayoutRect>();
    if (world == nullptr || rect == nullptr || std::abs(glm::determinant(world->matrix)) < 1.0e-12F) {
      return false;
    }
    const glm::vec2 local = transformPoint(glm::inverse(world->matrix), at);
    return local.x >= 0.0F && local.y >= 0.0F && local.x <= rect->size.x && local.y <= rect->size.y;
  }

  [[nodiscard]] AssetDrop assetDropAt(const std::string& path, AssetKind kind, glm::vec2 at) const {
    const bool onDetails = detail_ && isOnPanel(detail_->panel(), at);
    const bool onRender = !onDetails && render_ && isOnPanel(render_->panel(), at);
    const std::string file = path.substr(path.rfind('/') + 1);
    if (!onDetails && !onRender) {
      return {.says = file};
    }
    if (kind != AssetKind::Image && kind != AssetKind::Font) {
      return {.says = file + ": only images and fonts can be used"};
    }
    if (!selected().is_valid()) {
      return {.says = file + ": select an entity first"};
    }
    if (onDetails) {
      const flecs::entity entity = selected();
      if (!StructureEditor::canUseAsset(entity, kind)) {
        return {.says = file + ": " + entityShortLabel(entity) + " has no text"};
      }
      return {.says = (kind == AssetKind::Font      ? "Font of "
                       : entity.has<ImageVisual>() ? "New image of "
                                                   : "Image of ") +
                      entityShortLabel(entity),
              .entity = entity};
    }
    const std::optional<glm::mat3> view = render_->transform();
    const flecs::entity root = render_->root();
    if (!view || !root.is_valid() || std::abs(glm::determinant(*view)) < 1.0e-12F) {
      return {.says = file + ": nothing is drawn here"};
    }
    const glm::vec2 inApplication = transformPoint(glm::inverse(*view), at);
    const flecs::entity hit = pickVisual(root, inApplication, renderer_);
    // Up from what is drawn there to the first entity that can use it; for an image one that
    // arranges its children, else the view's root.
    for (flecs::entity e = hit.is_valid() ? hit : root; e.is_valid() && e.id() != 0; e = e.parent()) {
      const flecs::entity standsFor = standsForTemplate(e);
      const flecs::entity entity = standsFor.is_valid() ? standsFor : e;
      if (kind == AssetKind::Font && StructureEditor::canUseAsset(e, kind)) {
        return {.says = "Font of " + entityShortLabel(entity), .entity = entity, .outlined = e};
      }
      if (kind == AssetKind::Image && (e.has<LayoutContainer>() || e == root) && StructureEditor::canHoldChildren(entity) &&
          (!standsFor.is_valid() || !e.has<WidgetPart>())) {
        const WorldTransform2D* world = e.try_get<WorldTransform2D>();
        const bool usable = world != nullptr && std::abs(glm::determinant(world->matrix)) >= 1.0e-12F;
        return {.says = "Add to " + entityShortLabel(entity),
                .entity = entity,
                .child = true,
                .position = usable ? transformPoint(glm::inverse(world->matrix), inApplication) : glm::vec2{0.0F},
                .outlined = e};
      }
      if (e == root) {
        break;
      }
    }
    return {.says = file + (kind == AssetKind::Font ? ": no text here" : ": nothing here can hold it")};
  }

  // A file dragged from the Assets panel: a label at the pointer says what letting it go
  // there does, and the release does it (after the Inspector's update, outside its events).
  void updateAssetDrag() {
    const std::optional<AssetBrowser::Drag> drag = assets_ ? assets_->takeDrag() : std::nullopt;
    if (!drag) {
      return;  // none, or the pointer rests: what is shown stays
    }
    const AssetKind kind = assetKind(std::filesystem::path{std::u8string{drag->path.begin(), drag->path.end()}});
    const AssetDrop drop = assetDropAt(drag->path, kind, drag->position);
    assetTarget_ = drag->released ? flecs::entity{} : drop.outlined;
    if (!drag->released) {
      showAssetLabel(drop.says, drag->position);
      return;
    }
    hideAssetLabel();
    if (!drop.entity.is_valid()) {
      return;
    }
    if (!drop.child) {
      editor_->useAsset(drop.entity, kind, drag->path);
    } else if (const flecs::entity made = editor_->addImage(drop.entity, drag->path, drop.position); made.is_valid()) {
      const flecs::entity shown = render_->root();
      select(made, false);  // the Assets panel stays in front, for the next file
      if (!templateHolding(made).is_valid() && shown.is_valid()) {
        render_->pickedInView(made);  // the view stays on what it shows
      }
    }
    viewPicker_.forget();
  }

  void showAssetLabel(const std::string& text, glm::vec2 at) {
    const flecs::entity window = windowOf(assets_->tree());
    if (!assetLabel_.is_valid() || !assetLabel_.is_alive()) {
      assetLabel_ = spawn(window, floatingAt({0.0F, 0.0F}), DrawOrder{.z = kAssetLabelZ},
                          LayoutContainer{.direction = LayoutDirection::Row, .padding = {8, 4, 8, 4}},
                          LayoutItem{SizeRule::fit(), SizeRule::fit()}, surface(ThemeColor::Raised, ThemeRadius::Control),
                          BorderVisual{.width = 1.0F}, ShadowVisual{});
      assetLabel_.ensure<Themed>().border = ThemeColor::Accent;
      makeLabel(assetLabel_, "", kAssetLabelSize).set<DrawOrder>({.z = kAssetLabelZ + 1.0F});  // z is not inherited
    }
    assetLabel_.children([&](flecs::entity label) {
      if (label.has<TextVisual>()) {
        setText(label, text);
      }
    });
    const WorldTransform2D* world = window.try_get<WorldTransform2D>();
    const glm::vec2 local = world != nullptr ? transformPoint(glm::inverse(world->matrix), at) : at;
    assetLabel_.ensure<Transform2D>().position = local + glm::vec2{14.0F, 10.0F};  // clear of the pointer
    assetLabel_.modified<Transform2D>();
    requestFrame(*world_);
  }
  void hideAssetLabel() {
    if (assetLabel_.is_valid() && assetLabel_.is_alive()) {
      assetLabel_.destruct();
      requestFrame(*world_);
    }
    assetLabel_ = {};
  }

  // The wheel over the render view's panel: pans it; with Ctrl (a pinch in browsers) or the
  // platform's primary modifier, zooms it about the pointer. Not while a handle is dragged.
  void onViewWheel(const WheelTurned& wheel) {
    if (!render_ || viewDrag_) {
      return;
    }
    const ShortcutStyle style = shortcutStyleOf(*world_);
    if (wheel.modifiers.control || primaryModifier(wheel.modifiers, style)) {
      render_->zoomAt(wheel.position, std::pow(kWheelZoom, wheel.steps.y));
    } else {
      render_->pan(wheel.steps * kWheelPan);
    }
    viewPicker_.forget();  // the same place in the view is now another place
  }

  // The entity under the pointer in the render view, outlined there as select mode does in
  // the application's windows (not over a handle, not while the view is pressed).
  void updateViewHover(flecs::entity appRoot, const IRenderer& renderer) {
    flecs::entity target;
    const std::optional<glm::mat3> view = render_ ? render_->transform() : std::nullopt;
    const PointerPosition* pointer = world_->try_get<PointerPosition>();
    if (view && pointer != nullptr && pointer->inside && render_->panel().has<Hovered>() && !viewHeld_ &&
        !viewDrag_ && !middlePan_) {
      const Handle handle =
          viewSelection_->target().is_valid() ? viewSelection_->hit(pointer->position) : Handle::None;
      if (handle == Handle::None || handle == Handle::Move) {
        target = pickVisual(render_->root(), transformPoint(glm::inverse(*view), pointer->position), &renderer);
      }
    }
    if (assetTarget_.is_valid()) {
      target = assetTarget_.is_alive() ? assetTarget_ : flecs::entity{};  // where a dragged file would go
    }
    if (target != viewHover_->target()) {
      requestFrame(appRoot.world());  // drawn where the pointer is now
    }
    if (view) {
      viewHover_->show(target, render_->area(), renderer, *view);
    } else {
      viewHover_->hide();
    }
  }

  void endViewDrag() {
    if (!viewDrag_) {
      return;
    }
    const flecs::entity standsFor = standsForTemplate(viewDrag_->entity());
    const bool moved = viewDrag_->finish(history_, standsFor);
    ++writes_;
    const Handle handle = viewDrag_->handle();
    const glm::vec2 at = viewDrag_->startPoint();
    const glm::mat3 view = viewSelection_->view();
    viewDrag_.reset();
    if (render_) {
      render_->freeze(false);
    }
    // A press on the move area that did not move is a click there; so is one on another
    // handle over the entity released where it went down (on a small entity the handles
    // cover it, and clicks must still reach it).
    const bool still = glm::distance(viewReleasedAt_, at) < kClickReach;
    if ((handle == Handle::Move && !moved) || (handle != Handle::Move && handle != Handle::Rotate && still)) {
      selectInView(at, view);
    } else {
      viewPicker_.forget();  // the next click on the same place selects, it does not step up
    }
  }

  // What a click at `at` in the view (Inspector window pixels) selects, as select mode in
  // the application's windows: the topmost visual of the view's root there, and on the
  // same place again the selection's parent, up to the view's root (the entity the view
  // shows, which it keeps showing).
  void selectInView(glm::vec2 at, const glm::mat3& view) {
    const flecs::entity root = render_ ? render_->root() : flecs::entity{};
    if (!root.is_valid() || std::abs(glm::determinant(view)) < 1.0e-12F) {
      return;
    }
    const flecs::entity hit = viewPicker_.click(root, transformPoint(glm::inverse(view), at), inView_, renderer_);
    bool inside = false;
    for (flecs::entity e = hit; e.id() != 0 && !inside; e = e.parent()) {
      inside = e == root;
    }
    const flecs::entity chosen = inside ? hit : root;  // nothing there, or stepped past the root
    render_->pickedInView(chosen);
    const flecs::entity standsFor = standsForTemplate(chosen);
    inView_ = chosen;
    select(standsFor.is_valid() ? standsFor : chosen);
  }

  void configure(const DevToolsConfig& config) { config_ = config; }
  void setEnabled(bool enabled) { enabled_ = enabled; }
  [[nodiscard]] bool enabled() const { return enabled_; }
  [[nodiscard]] flecs::entity window() const { return window_; }

  // `showTree`: brings the tree that lists it to the front.
  void select(flecs::entity entity, bool showTree = true) {
    selected_ = entity;
    const bool ofTemplate = templateHolding(entity).is_valid();
    revealSelection_ = entity.is_valid() && !ofTemplate;
    if (templates_ && ofTemplate) {
      templates_->reveal();
    }
    if (!showTree) {
      return;
    }
    if (templates_ && ofTemplate) {
      showPage(templates_->page(), "templates");
    } else if (entity.is_valid() && entitiesPage_.is_alive()) {
      showPage(entitiesPage_, "entities");
    }
  }
  [[nodiscard]] flecs::entity selected() const {
    return selected_.is_alive() && !isSetAside(selected_) ? selected_ : flecs::entity{};  // deleted: none
  }
  [[nodiscard]] flecs::entity tree() const { return tree_; }
  [[nodiscard]] UndoStack& history() { return history_; }
  [[nodiscard]] flecs::entity detailEditor(flecs::entity component, std::string_view path) const {
    return detail_ ? detail_->editor(component, path) : flecs::entity{};
  }
  [[nodiscard]] DetailPanel* detail() const { return detail_.get(); }
  [[nodiscard]] const RenderView* renderView() const { return window_.is_valid() ? render_.get() : nullptr; }
  [[nodiscard]] flecs::entity assetTree() const { return assets_ ? assets_->tree() : flecs::entity{}; }
  [[nodiscard]] flecs::entity assetPreview() const { return assets_ ? assets_->preview() : flecs::entity{}; }
  [[nodiscard]] flecs::entity themeList() const { return theme_ ? theme_->list() : flecs::entity{}; }
  [[nodiscard]] flecs::entity themeEditor(std::string_view name) const {
    return theme_ ? theme_->editor(name) : flecs::entity{};
  }
  void selectAsset(std::string_view path) { shownAssets_.select(path); }
  [[nodiscard]] const std::string& selectedAsset() const { return shownAssets_.selected; }
  void setSelectMode(bool on) {
    selectMode_ = on;
    if (selectSwitch_.is_alive() && selectSwitch_.get<ToggleSwitch>().on != on) {
      selectSwitch_.ensure<ToggleSwitch>().on = on;
      selectSwitch_.modified<ToggleSwitch>();
    }
    if (!on && overlay_) {
      overlay_->hide();
    }
  }
  [[nodiscard]] bool selectMode() const { return enabled_ && selectMode_; }
  [[nodiscard]] flecs::entity hovered() const {
    return overlay_ && window_.is_valid() ? overlay_->target() : flecs::entity{};
  }
  [[nodiscard]] const HoverOverlay* overlay() const { return overlay_.get(); }
  [[nodiscard]] flecs::entity viewHovered() const {
    const flecs::entity target = viewHover_ && window_.is_valid() ? viewHover_->target() : flecs::entity{};
    const flecs::entity standsFor = standsForTemplate(target);
    return standsFor.is_valid() ? standsFor : target;
  }
  [[nodiscard]] std::optional<glm::vec2> handlePosition(Handle handle) const {
    return selection_ && window_.is_valid() ? selection_->position(handle) : std::nullopt;
  }
  [[nodiscard]] std::string handleReadout() const {
    if (!window_.is_valid() || !selection_) {
      return {};
    }
    const std::string text = selection_->readout();
    return text.empty() ? viewSelection_->readout() : text;
  }
  [[nodiscard]] std::optional<glm::vec2> viewHandlePosition(Handle handle) const {
    return viewSelection_ && window_.is_valid() ? viewSelection_->position(handle) : std::nullopt;
  }

  [[nodiscard]] flecs::entity templateTree() const { return templates_ ? templates_->tree() : flecs::entity{}; }

 private:
  // --- Templates in the render view ---

  // Sets inView_: the selection, or for an entity of a template the one that stands for it
  // in an instance made to be looked at: outside the application's scene, laid out with it
  // (setDevRoots), without behaviors and what would reach out of it.
  void showInView(UiSystem& ui) {
    const flecs::entity target = selected();
    const flecs::entity templ = templateHolding(target);
    if (!templ.is_valid()) {
      dropPreview(ui);
      inView_ = target;
      return;
    }
    // What takes part in layout is an item of a container around it, as in the application:
    // alone it would be a layout root, which fills the window unless a rule says otherwise.
    const bool inContainer = templ.has<LayoutContainer>() || templ.has<LayoutItem>();
    if (previewed_ != templ || !preview_.is_alive() || !previewRoot().is_valid() ||
        preview_.has<LayoutContainer>() != inContainer) {
      dropPreview(ui);
      previewed_ = templ;
      preview_ = target.world().entity(kPreviewName).set<Transform2D>({}).add<BehaviorsOff>();
      if (inContainer) {
        compose(preview_, LayoutContainer{.align = LayoutAlign::Start}, LayoutItem{SizeRule::fit(), SizeRule::fit()});
      }
      instantiate(preview_, templ);
      ui.setDevRoots({preview_});
      ++writes_;  // laid out in this frame
    }
    const std::function<void(flecs::entity)> strip = [&strip](flecs::entity e) {
      e.remove<Persist>();
      e.remove<NativeWindow>();
      e.remove<Modal>();
      e.children(strip);
    };
    strip(previewRoot());
    // The nearest entity with one that stands for it (a part a widget makes again has none).
    flecs::entity found;
    for (flecs::entity node = target; !found.is_valid(); node = node.parent()) {
      found = node == templ ? previewRoot() : standIn(previewRoot(), node);
    }
    inView_ = found;
    bool shown = false;
    for (flecs::entity e = inView_; e.is_valid() && e.id() != 0; e = e.parent()) {
      shown = shown || e == render_->root();
    }
    if (!shown) {
      render_->showOnly(previewRoot());  // the whole template, with the selection in it
      render_->fitAgain();               // not as another one was zoomed or panned by hand
    }
    render_->pickedInView(inView_);
  }

  void dropPreview(UiSystem& ui) {
    if (preview_.is_valid() && preview_.is_alive()) {
      preview_.destruct();
    }
    if (preview_.is_valid()) {
      ui.setDevRoots({});
    }
    preview_ = {};
    previewed_ = {};
  }

  [[nodiscard]] flecs::entity previewRoot() const {
    flecs::entity found;
    preview_.children([&](flecs::entity child) { found = child; });
    return found;
  }

  static flecs::entity standIn(flecs::entity in, flecs::entity node) {
    flecs::entity found;
    in.children([&](flecs::entity child) {
      if (found.is_valid()) {
        return;
      }
      const InstanceOf* of = child.try_get<InstanceOf>();
      found = of != nullptr && of->node == node.id() ? child : standIn(child, node);
    });
    return found;
  }

  // The template's entity that `entity` of the preview stands for (a widget's part: its
  // widget's); invalid for the application's own entities.
  [[nodiscard]] flecs::entity standsForTemplate(flecs::entity entity) const {
    if (!preview_.is_valid() || !entity.is_valid() || !entity.is_alive() || !isPreview(entity)) {
      return {};
    }
    for (flecs::entity e = entity; e.is_valid() && e.id() != 0; e = e.parent()) {
      if (const InstanceOf* of = e.try_get<InstanceOf>()) {
        const flecs::entity node = e.world().entity(of->node);
        return node.is_alive() ? node : flecs::entity{};
      }
    }
    return previewed_;
  }

  // Brings a panel's tab to the front of its stack.
  static void showPage(flecs::entity page, std::string_view key) {
    flecs::entity tabs = page.parent();
    while (tabs.is_valid() && tabs.id() != 0 && !tabs.has<Tabs>()) {
      tabs = tabs.parent();
    }
    if (!tabs.is_valid() || tabs.id() == 0) {
      return;
    }
    const Tabs& shown = tabs.get<Tabs>();
    for (std::size_t i = 0; i < shown.labels.size(); ++i) {
      if (tabKey(shown, i) == key && shown.selected != static_cast<int>(i)) {
        tabs.ensure<Tabs>().selected = static_cast<int>(i);
        tabs.modified<Tabs>();
        return;
      }
    }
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
    dropPreview(ui);
    if (drag_) {  // what was dragged so far stays, as an undo step
      drag_->finish(history_);
      drag_.reset();
    }
    endViewDrag();
    viewHeld_ = false;
    viewSpace_ = false;
    spacePan_.reset();
    middlePan_.reset();
    if (selection_) {
      selection_->hide();
      viewSelection_->hide();
      viewHover_->hide();
    }
    if (templates_) {
      keptTemplates_ = templates_->tree().get<TreeView>().expanded;
    }
    if (tree_.is_alive()) {
      keptExpanded_ = filter_.text.empty() ? tree_.get<TreeView>().expanded : unfilteredExpanded_;
    }
    // Panels torn off into windows of their own go with it.
    std::vector<flecs::entity> windows;
    world_->each([this, &windows](flecs::entity window, const NativeWindow&) {
      if (window != window_) {
        windows.push_back(window);
      }
    });
    for (const flecs::entity window : windows) {
      window.destruct();
    }
    window_.destruct();  // its OS window closes in the Inspector's next update
    dock_ = {};
    templates_.reset();
    entitiesPage_ = {};
    assetLabel_ = {};
    assetTarget_ = {};
    inView_ = {};
    detail_.reset();     // after its entities and their handlers are gone
    render_.reset();
    assets_.reset();
    theme_.reset();
    window_ = {};
    count_ = {};
    tree_ = {};
    filter_.text.clear();
    closing_ = true;
    holder_ = Holder::None;
    keysToInspector_ = false;
  }

  // What the application's window whose scene is `windowRoot` gets of `pointer`: in select
  // mode nothing (the pointer over nothing, no buttons or wheel), and a press selects what
  // is drawn there (ClickPicker); outside it a press with Alt held does the same, and the
  // application sees nothing of that press until its release.
  //
  // A press on a handle of the selection (in select mode or not) drags it instead. In select
  // mode the pivot moves too, and the area inside the selection's outline moves the entity,
  // once the pointer has gone a few pixels; released before, the press counts as a click
  // there.
  PointerState takePointer(flecs::entity windowRoot, const PointerState& pointer, PointerUse& use) {
    use.position = pointer.position;
    use.inside = pointer.inside;
    for (const PointerButtonEvent& change : buttonTransitions(pointer, use.wasDown)) {
      if (!change.down) {
        if (drag_ && dragWindow_ == windowRoot.id()) {
          drag_->update(change.position, pointer.modifiers);
          endDrag(windowRoot);
        }
        continue;
      }
      const Handle handle = selection_ && selectionWindow_ == windowRoot ? selection_->hit(change.position) : Handle::None;
      // The move area and the pivot lie inside the entity: outside select mode they are
      // the application's.
      const bool inside = handle == Handle::Move || handle == Handle::Pivot;
      if (handle != Handle::None && (!inside || selectMode_) && !drag_) {
        use.devHolds = true;
        drag_.emplace(*selection_, handle, change.position, pointer.modifiers);
        dragWindow_ = windowRoot.id();
      } else if (selectMode_ || pointer.modifiers.alt) {
        use.devHolds = true;
        select(picker_.click(windowRoot, change.position, selected(), renderer_));
      }
    }
    if (drag_ && dragWindow_ == windowRoot.id()) {
      drag_->update(pointer.position, pointer.modifiers);
    }
    use.wasDown = pointer.primaryDown;
    const bool take = selectMode_ || use.devHolds;
    if (!pointer.primaryDown) {
      use.devHolds = false;  // released (this frame's release is still taken)
    }
    return take ? PointerState{.position = glm::vec2{-1.0e6F}} : pointer;
  }

  // A drag of a handle ended: one undo step. A press on the move area that did not move is
  // a click there (what a click selects, see ClickPicker).
  void endDrag(flecs::entity windowRoot) {
    const bool moved = drag_->finish(history_);
    const Handle handle = drag_->handle();
    const glm::vec2 at = drag_->startPoint();
    drag_.reset();
    if (handle == Handle::Move && !moved) {
      select(picker_.click(windowRoot, at, selected(), renderer_));
    } else {
      picker_.forget();  // the next click on the same place selects, it does not step up
    }
  }

  // The selection outlined with its handles, in the application's window that shows it
  // (none for an entity outside every window).
  void updateSelection(UiSystem& ui, flecs::entity root, const IRenderer& renderer) {
    const flecs::entity target = selected();
    selectionWindow_ = {};
    for (flecs::entity e = target; e.id() != 0; e = e.parent()) {
      if (e == root || (e.has<NativeWindow>() && ui.nativeWindow(e) != nullptr)) {
        selectionWindow_ = e;
        break;
      }
    }
    if (!selectionWindow_.is_valid()) {
      selection_->hide();
    } else {
      selection_->show(target, root, renderer);
    }
    // In the render view too, when it shows the selection (its root or inside it).
    const std::optional<glm::mat3> view = render_ ? render_->transform() : std::nullopt;
    bool inView = false;
    const flecs::entity shown = inView_.is_alive() ? inView_ : flecs::entity{};
    for (flecs::entity e = shown; view && e.is_valid() && e.id() != 0; e = e.parent()) {
      inView = inView || e == render_->root();
    }
    if (inView) {
      viewSelection_->show(shown, root, renderer, *view);
      // One pivot for both: the one being dragged gives it to the other.
      if (viewDrag_ && viewDrag_->handle() == Handle::Pivot) {
        selection_->setPivot(viewSelection_->pivot());
        if (selection_->target().is_valid()) {
          selection_->show(target, root, renderer);
        }
      } else if (target.is_valid() && selection_->target() == target && shown == target && viewSelection_->pivot() != selection_->pivot()) {
        viewSelection_->setPivot(selection_->pivot());
        viewSelection_->show(target, root, renderer, *view);
      }
    } else {
      viewSelection_->hide();
    }
    // What a drag has made of it so far, beside the pointer.
    if (selection_->target().is_valid()) {
      const WindowViewport* viewport = selectionWindow_.try_get<WindowViewport>();
      const glm::vec2 size = viewport != nullptr ? viewport->size : renderer.viewportSize();
      selection_->showReadout(drag_ ? drag_->readout() : "", drag_ ? drag_->point() : glm::vec2{0.0F},
                              ClipRect{glm::vec2{0.0F}, size}, renderer);
    }
    if (viewSelection_->target().is_valid()) {
      viewSelection_->showReadout(viewDrag_ ? viewDrag_->readout() : "", viewDrag_ ? viewDrag_->point() : glm::vec2{0.0F},
                                  render_->area(), renderer);
    }
    if (selection_->target() != shownSelection_) {
      shownSelection_ = selection_->target();
      requestFrame(root.world());  // drawn (or gone) in the next frame
    }
  }

  // Whether `point` in the window whose scene is `windowRoot` is on a handle of the
  // selection (the hover outline leaves the handles alone), or a drag goes on.
  [[nodiscard]] bool onHandle(flecs::entity windowRoot, glm::vec2 point) const {
    if (drag_) {
      return true;
    }
    if (!selection_ || selectionWindow_ != windowRoot) {
      return false;
    }
    const Handle handle = selection_->hit(point);
    return handle != Handle::None && handle != Handle::Move && (handle != Handle::Pivot || selectMode_);
  }

  // The entity under the pointer in select mode, outlined: in the main window or the
  // application's native window the pointer is in.
  void updateHover(UiSystem& ui, flecs::entity root, const IRenderer& renderer) {
    flecs::entity target;
    hoverWindow_ = {};
    glm::vec2 size{0.0F};
    if (selectMode_ && main_.inside && !onHandle(root, main_.position)) {
      target = pickVisual(root, main_.position, &renderer);
      hoverWindow_ = root;
      const WindowViewport* viewport = root.try_get<WindowViewport>();
      size = viewport != nullptr ? viewport->size : renderer.viewportSize();
    }
    for (auto it = natives_.begin(); it != natives_.end();) {
      const flecs::entity window{root.world().c_ptr(), it->first};
      if (!window.is_alive() || ui.nativeWindow(window) == nullptr) {
        it = natives_.erase(it);
        continue;
      }
      if (selectMode_ && !hoverWindow_.is_valid() && it->second.inside && !onHandle(window, it->second.position)) {
        target = pickVisual(window, it->second.position, &renderer);
        hoverWindow_ = window;
        const WindowViewport* viewport = window.try_get<WindowViewport>();
        size = viewport != nullptr ? viewport->size : glm::vec2{0.0F};
      }
      ++it;
    }
    if (target != overlay_->target()) {
      requestFrame(root.world());  // drawn where the pointer is now
    }
    overlay_->show(target, ClipRect{glm::vec2{0.0F}, size}, renderer);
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
  [[nodiscard]] bool selectShortcutElsewhere(UiSystem& ui, flecs::world app) const {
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
    const IWindow* window = ui_->nativeWindow(window_);
    return window != nullptr ? window->inputEvents() : std::span<const InputEvent>{};
  }

  void open(UiSystem& ui, flecs::world app) {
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
      useUndoStack(root_, history_);
      overlay_ = std::make_unique<HoverOverlay>(*world_, themeOf(*world_).smallTextSize);
      selection_ = std::make_unique<SelectionOverlay>(*world_, themeOf(*world_).smallTextSize);
      viewSelection_ = std::make_unique<SelectionOverlay>(*world_, themeOf(*world_).smallTextSize);
      viewHover_ = std::make_unique<HoverOverlay>(*world_, themeOf(*world_).smallTextSize);
    }
    selectMode_ = true;  // on when dev mode opens (D5)
    window_ = makeNativeWindow(*world_, {.title = "Inspector", .size = {760.0F, 680.0F}})
                  .set<Persist>({"plum-dev/inspector"});
    window_.observe<CloseRequested>([this](CloseRequested&) { closeRequested_ = true; });
    useUndoStack(window_, history_);  // Ctrl+Z / Ctrl+Shift+Z (Cmd on a Mac) in the Inspector
    const float small = themeOf(*world_).smallTextSize;
    selectSwitch_ = spawn(window_, ToggleSwitch{.on = selectMode_, .label = "Select in the application", .size = small},
                          Tooltip{.text = "Clicks in the application select what is drawn there; a second click on the "
                                          "same place selects its parent. Ctrl+Shift+C (Cmd+Shift+C on a Mac). Off: "
                                          "Alt+click selects."});
    selectSwitch_.observe<Toggled>([this](Toggled& toggled) { setSelectMode(toggled.on); });
    // The panels are tabs of a dock (chunk 11): the entity tree on the left, the
    // templates, the assets and the theme behind it; on the right the selected entity's details and, below them, the entity drawn on its own. Each can
    // be dragged beside or into another stack, or out into a window of its own; the
    // arrangement is kept (Persist).
    const flecs::entity dock = spawn(window_, DockSpace{.group = std::string{kDockGroup}},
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
      return spawn(parent, Tabs{.labels = std::move(labels), .size = small, .detachable = true,
                                .group = std::string{kDockGroup}, .keys = std::move(keys)});
    };
    const flecs::entity leftTabs =
        stack(columns, {"Entities", "Templates", "Assets", "Theme"}, {"entities", "templates", "assets", "theme"});
    const flecs::entity left = page(leftTabs);
    entitiesPage_ = left;
    spawn(left, TextField{.size = small, .placeholder = "Filter"}).observe<TextChanged>([this](flecs::entity field) {
      setFilterText(field.get<TextField>().text());
    });
    const flecs::entity options =
        spawn(left, LayoutContainer{.direction = LayoutDirection::Row, .gap = 16, .align = LayoutAlign::Center});
    spawn(options, Checkbox{.checked = filter_.widgetParts, .label = "Widget parts", .size = small},
          Tooltip{.text = "Show the entities widgets make for themselves (labels, knobs, rows...)"})
        .observe<Toggled>([this](Toggled& toggled) {
          filter_.widgetParts = toggled.on;
          refreshTree();
        });
    spawn(options, Checkbox{.checked = filter_.internals, .label = "Observers", .size = small},
          Tooltip{.text = "Show flecs observers and systems (an entity's event handlers are its children)"})
        .observe<Toggled>([this](Toggled& toggled) {
          filter_.internals = toggled.on;
          refreshTree();
        });
    // Sideways too: along an axis that does not scroll, its content's minimum would be its
    // own, and a long name would push it (clip and scrollbar with it) over the next pane.
    const flecs::entity scroll =
        spawn(left, LayoutContainer{.direction = LayoutDirection::Column, .align = LayoutAlign::Stretch},
              LayoutItem{SizeRule::grow(), SizeRule::grow()}, ScrollContainer{.horizontal = true}, BoxVisual{},
              Themed{.box = ThemeColor::Surface, .radius = ThemeRadius::Control});  // the tree's color below its rows
    tree_ = spawn(scroll, TreeView{.expanded = keptExpanded_, .size = small, .draggable = true},
                  Tooltip{.text = "Drag an entity onto another to move it there (between two rows: beside it). Right "
                                  "click for more: add, duplicate, copy and paste, delete. Keys: Delete, Ctrl+D, "
                                  "Ctrl+C, Ctrl+X, Ctrl+V, Alt+Up and Alt+Down (Cmd on a Mac)."});
    editor_ = std::make_unique<StructureEditor>(history_, writes_);
    tree_.observe<TreeExpanded>([this](TreeExpanded&) { refreshTree(); });
    templates_ = std::make_unique<TemplatePanel>(page(leftTabs), *editor_, small, keptTemplates_,
                                                 [this](flecs::entity e) { select(e); });
    assets_ = std::make_unique<AssetBrowser>(page(leftTabs), assetRoot(app), shownAssets_, config_.clipboard, small);
    theme_ = std::make_unique<ThemePanel>(page(leftTabs), app, history_, writes_, config_.clipboard, small);
    connectTree(tree_, scroll, small);
    connectTree(templates_->tree(), templates_->scroll(), small);
    const flecs::entity rightSplit = spawn(columns, SplitPane{.vertical = true, .ratios = {3.0F, 2.0F}, .minPane = 120.0F});
    const flecs::entity right = page(stack(rightSplit, {"Details"}, {"details"}));
    const flecs::entity below = page(stack(rightSplit, {"Render"}, {"render"}));
    detail_ = std::make_unique<DetailPanel>(right, history_, *editor_, writes_, small, [this](flecs::entity e) { select(e); });
    render_ = std::make_unique<RenderView>(below, small);
    render_->panel().observe<PointerHeld>([this](PointerHeld& held) { onViewPointer(held); });
    render_->panel().observe<WheelTurned>([this](WheelTurned& wheel) { onViewWheel(wheel); });
    render_->panel().observe<KeyInput>([this](KeyInput& input) { onViewKey(input); });
    render_->panel().observe<FocusLost>([this] { viewSpace_ = false; });
    detail_->show(selected());
    count_ = makeLabel(window_, "", small, ThemeColor::TextDim);
    shownCount_ = std::numeric_limits<std::size_t>::max();
    makeLabel(window_, "F12 or closing this window turns dev mode off.", small, ThemeColor::TextDim)
        .ensure<TextVisual>()
        .wrap = true;
    revealSelection_ = selected_.is_valid() && !templateHolding(selected_).is_valid();
    expandRoots_ = keptExpanded_.empty();  // first opened: one level shown
  }

  // What both trees (the scene's entities, the templates) do: structure editing
  // (tree_edit.hpp) by drags, keys and the menu on the scroll area around the rows, for the
  // row a right click selects; and the selection.
  void connectTree(flecs::entity tree, flecs::entity scroll, float small) {
    tree.observe<TreeItemDropped>([this](TreeItemDropped& dropped) {
      editor_->move(appEntity(dropped.key), appEntity(dropped.target), dropped.place);
    });
    scroll.set<ContextMenu>({.items = treeMenuItems({}, {}), .size = small});
    tree.observe<ContextRequested>([this, tree, scroll](ContextRequested& request) {
      if (const flecs::entity row = treeRowAt(tree, request.position); row.is_valid()) {
        select(appEntity(row.get<TreeRow>().key));
      }
      scroll.ensure<ContextMenu>().items = treeMenuItems(selected(), clipboard_);
      scroll.modified<ContextMenu>();
    });
    scroll.observe<MenuChosen>([this](MenuChosen& chosen) {
      if (const auto command = treeMenuCommand(chosen.path)) {
        edit(*command);
      }
    });
    tree.observe<KeyInput>([this](KeyInput& input) { onTreeKey(input); });
    tree.observe<TreeSelectionChanged>([this](TreeSelectionChanged& changed) {
      selected_ = flecs::entity{appRoot_.world().c_ptr(), changed.key};
      detail_->show(selected_);
    });
  }

  // The application's entity with id `key` (the tree's keys).
  [[nodiscard]] flecs::entity appEntity(std::uint64_t key) const {
    return appRoot_.is_valid() ? flecs::entity{appRoot_.world().c_ptr(), key} : flecs::entity{};
  }

  // A structure edit of the selection (menu or key), then the selection where the edit went.
  void edit(const TreeCommand& chosen) {
    const TreeMenu command = chosen.command;
    const flecs::entity target = selected();
    flecs::entity next;
    switch (command) {
      case TreeMenu::AddChild: next = editor_->add(target, chosen.kind); break;
      case TreeMenu::AddInstance: {
        flecs::world app = appRoot_.world();
        if (const std::vector<flecs::entity> all = templatesOf(app); chosen.index < all.size()) {
          next = editor_->addInstance(target, all[chosen.index]);
        }
        break;
      }
      case TreeMenu::MakeTemplate: next = editor_->makeTemplate(target); break;
      case TreeMenu::EditTemplate:
        if (templateOf(target).is_valid()) {
          next = target.world().entity(target.get<InstanceOf>().node);
        }
        break;
      case TreeMenu::Duplicate: next = editor_->duplicate(target); break;
      case TreeMenu::Copy:
      case TreeMenu::Cut:
        if (StructureEditor::canCopy(target)) {
          clipboard_ = target;
          cut_ = command == TreeMenu::Cut && StructureEditor::canMove(target);
        }
        break;
      case TreeMenu::Paste:
        if (cut_ && editor_->move(clipboard_, target, TreeDropPlace::Inside)) {
          next = clipboard_;
          cut_ = false;  // pasted again, it is copied
        } else if (!cut_) {
          next = editor_->paste(clipboard_, target);
        }
        break;
      case TreeMenu::MoveUp: editor_->step(target, -1); break;
      case TreeMenu::MoveDown: editor_->step(target, 1); break;
      case TreeMenu::Delete: {
        if (target.is_valid() && target.has<Template>()) {
          templates_->remove(target);
          break;
        }
        const flecs::entity parent = target.is_valid() ? target.parent() : flecs::entity{};
        if (editor_->remove(target)) {
          next = parent;  // before: the deleted entity is set aside elsewhere
        }
        break;
      }
    }
    if (next.is_valid()) {
      select(next);
    }
  }

  // Keys on the tree for structure editing (Delete, and with the platform's primary
  // modifier D, C, X, V; Alt+Up/Down move among the siblings).
  void onTreeKey(KeyInput& input) {
    const KeyEvent& key = input.event;
    if (key.action == KeyAction::Release) {
      return;
    }
    const ShortcutStyle style = shortcutStyleOf(*world_);
    const bool primary = primaryModifier(key.modifiers, style) && !key.modifiers.alt && !key.modifiers.shift;
    const bool alt = key.modifiers.alt && !key.modifiers.control && !key.modifiers.super && !key.modifiers.shift;
    std::optional<TreeMenu> command;
    if (key.key == Key::Delete && key.modifiers == KeyModifiers{}) {
      command = TreeMenu::Delete;
    } else if (primary && key.key == Key::D) {
      command = TreeMenu::Duplicate;
    } else if (primary && key.key == Key::C) {
      command = TreeMenu::Copy;
    } else if (primary && key.key == Key::X) {
      command = TreeMenu::Cut;
    } else if (primary && key.key == Key::V) {
      command = TreeMenu::Paste;
    } else if (alt && key.key == Key::Up) {
      command = TreeMenu::MoveUp;
    } else if (alt && key.key == Key::Down) {
      command = TreeMenu::MoveDown;
    }
    if (command) {
      input.handled = true;
      edit({.command = *command});
    }
  }

  // The tree's top entities: the application's root and its native windows.
  [[nodiscard]] std::vector<flecs::entity> treeRoots() const {
    std::vector<flecs::entity> roots{appRoot_};
    appRoot_.world().each([&roots](flecs::entity window, const NativeWindow&) {
      if (window.parent().id() == 0) {
        roots.push_back(window);
      }
    });
    return roots;
  }

  void setFilterText(const std::string& text) {
    if (text == filter_.text || !tree_.is_alive()) {
      return;
    }
    TreeView& view = tree_.ensure<TreeView>();
    if (filter_.text.empty()) {
      unfilteredExpanded_ = view.expanded;  // given back when the filter is cleared
    }
    filter_.text = text;
    if (text.empty()) {
      view.expanded = unfilteredExpanded_;
      revealSelection_ = selected_.is_alive();  // what was found stays in sight
    }
    tree_.modified<TreeView>();
    expandMatches_ = !text.empty();
    refreshTree();
  }

  // Rebuilds the tree's items from the application's world (expanded entities only; with
  // a filter, every match). Changes the TreeView only when something differs.
  void refreshTree() {
    if (!tree_.is_alive() || !appRoot_.is_alive()) {
      return;
    }
    PLUM_ZONE_SCOPED_N("Inspector entity tree");
    const std::vector<flecs::entity> roots = treeRoots();
    const TreeView& view = tree_.get<TreeView>();
    std::vector<std::uint64_t> expanded = view.expanded;
    if (!selected_.is_alive()) {
      selected_ = {};
      revealSelection_ = false;
    }
    if (expandRoots_) {
      expandRoots_ = false;
      for (const flecs::entity top : roots) {
        expanded.push_back(top.id());
      }
    }
    if (revealSelection_) {  // selected from code: open its ancestors
      for (flecs::entity e = selected_.parent(); e.id() != 0; e = e.parent()) {
        if (!std::ranges::contains(expanded, e.id())) {
          expanded.push_back(e.id());
        }
      }
      revealSelection_ = false;
    }
    std::vector<TreeItem> items = entityTreeItems(roots, expanded, filter_);
    if (expandMatches_) {  // a new filter text: open everything that leads to a match
      expandMatches_ = false;
      expanded.clear();
      for (std::size_t i = 0; i + 1 < items.size(); ++i) {
        if (items[i + 1].depth > items[i].depth) {
          expanded.push_back(items[i].key);
        }
      }
    }
    const flecs::entity shown = shownInTree(selected_, roots, filter_);
    const std::optional<std::uint64_t> selected =
        shown.is_valid() ? std::optional{shown.id()} : std::optional<std::uint64_t>{};
    if (items != view.items || expanded != view.expanded || selected != view.selected) {
      TreeView& changed = tree_.ensure<TreeView>();
      changed.items = std::move(items);
      changed.expanded = std::move(expanded);
      changed.selected = selected;
      tree_.modified<TreeView>();
    }
  }

  // How many scene entities the application has: the Inspector looks into its world.
  void showCount(flecs::world app) {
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
  UiInput devInput_{};  // the Inspector's share of this frame's input (beforeUpdate)
  Holder holder_{Holder::None};
  bool wasDown_{false};
  bool selectMode_{true};
  PointerUse main_;
  std::map<flecs::entity_t, PointerUse> natives_;  // the application's native windows
  ClickPicker picker_;
  std::unique_ptr<HoverOverlay> overlay_;  // in the Inspector's world (made with it)
  flecs::entity hoverWindow_;  // the application's window root the overlay is drawn in
  std::unique_ptr<SelectionOverlay> selection_;  // the selection's outline and handles
  flecs::entity selectionWindow_;  // the application's window root that shows the selection
  flecs::entity shownSelection_;
  std::optional<HandleDrag> drag_;  // a handle being dragged
  // The selection's handles in the render view (through its fit), a drag of one, and what
  // clicks there select.
  std::unique_ptr<SelectionOverlay> viewSelection_;
  std::optional<HandleDrag> viewDrag_;
  std::unique_ptr<HoverOverlay> viewHover_;  // the hover outline in the render view
  ClickPicker viewPicker_;
  glm::vec2 viewReleasedAt_{0.0F};  // where the last press on the view was released
  static constexpr float kClickReach = 3.0F;  // pixels: a handle press released this close is a click
  static constexpr float kWheelZoom = 1.25F;  // the render view's zoom per wheel step
  static constexpr float kWheelPan = 48.0F;   // pixels it pans per wheel step (a list's wheelStep)
  bool viewHeld_{false};  // a press on the view is held
  bool viewSpace_{false};  // Space is held in the view: a drag pans
  std::optional<glm::vec2> spacePan_;   // panning by such a drag: where the pointer was last
  std::optional<glm::vec2> middlePan_;  // ... by the middle button
  bool middleWasDown_{false};
  static constexpr float kLargeNudge = 10.0F;  // pixels an arrow key moves with Shift held
  flecs::entity_t dragWindow_{0};   // ... in this window of the application
  flecs::entity selectSwitch_;
  const IRenderer* renderer_{nullptr};  // the application's, from the last update (measures text)
  bool keysToInspector_{false};
  bool enabled_{false};
  bool closeRequested_{false};
  bool closing_{false};  // the window's entity is gone; one more update closes its OS window
  // The Inspector's world, made when dev mode is first turned on. The UiSystem goes before
  // the world it was made for.
  std::unique_ptr<flecs::world> world_;
  std::unique_ptr<UiSystem> ui_;
  flecs::entity root_;
  flecs::entity window_;
  flecs::entity dock_;  // the panels' dock space in the window
  static constexpr std::string_view kDockGroup = "plum-dev";
  flecs::entity count_;
  std::size_t shownCount_{0};
  // The entity tree.
  flecs::entity appRoot_;  // the application's root (its world is the inspected one)
  flecs::entity tree_;
  EntityTreeFilter filter_;
  flecs::entity selected_;  // in the application's world
  bool revealSelection_{false};  // selected from code: expand its ancestors at the next refresh
  bool expandRoots_{false};      // opened without kept expansion: expand the top entities
  bool expandMatches_{false};    // the filter text changed: expand the paths to its matches
  std::vector<std::uint64_t> unfilteredExpanded_;  // expanded before the filter text was typed
  std::vector<std::uint64_t> keptExpanded_;        // expanded when the window last closed
  // The detail panel and the undo stack of every edit the Inspector makes (kept while the
  // window is closed: the shortcuts work again when it reopens).
  UndoStack history_;
  int writes_{0};         // changes the Inspector made to the application's world
  int laidOutWrites_{0};  // ... of which the application was laid out again after
  std::unique_ptr<DetailPanel> detail_;
  std::unique_ptr<StructureEditor> editor_;  // the tree's structure edits
  flecs::entity clipboard_;  // copied or cut in the tree (application's world)
  bool cut_{false};
  std::unique_ptr<TemplatePanel> templates_;
  flecs::entity entitiesPage_;
  std::vector<std::uint64_t> keptTemplates_;  // expanded when the window last closed
  // The render view's: what it shows as the selection, and the instance that stands for a
  // template (in the application's world; see showInView).
  flecs::entity inView_;
  flecs::entity preview_;
  flecs::entity previewed_;
  std::unique_ptr<RenderView> render_;
  // The Assets panel; its folders and selection outlive the window.
  AssetBrowserState shownAssets_;
  std::unique_ptr<AssetBrowser> assets_;
  std::unique_ptr<ThemePanel> theme_;
  // A file being dragged out of it: the label at the pointer, and the entity outlined in the
  // render view (in the application's world).
  flecs::entity assetLabel_;
  flecs::entity assetTarget_;
  static constexpr float kAssetLabelZ = 3.0e4F;  // over the panels and what the render view draws
  static constexpr float kAssetLabelSize = 13.0F;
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
