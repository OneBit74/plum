#include "plum/ecs/ui.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <variant>
#include <vector>

#include "plum/core/profiling.hpp"
#include "plum/ecs/after_events.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/ecs/theme.hpp"
#include "entity_tree_walk.hpp"
#include "widgets/widget_parts.hpp"

namespace plum {
namespace {

bool isLayoutRoot(flecs::entity container) {
  if (container.has<Hidden>()) {
    return false;
  }
  const flecs::entity parent = container.parent();
  return !parent.is_valid() || !parent.has<LayoutContainer>() || container.has<Floating>();
}

template <typename Query>
std::vector<flecs::entity> collectRoots(const Query& containers, flecs::entity root) {
  std::vector<flecs::entity> roots;
  containers.each([&](flecs::entity e, const LayoutContainer&) {
    if (isLayoutRoot(e) && detail::isWithin(e, root)) {
      roots.push_back(e);
    }
  });
  return roots;
}

}  // namespace

UiInput uiInput(const IWindow& window, float seconds) {
  return {.pointer = window.pointer(), .events = window.inputEvents(), .seconds = seconds};
}

std::vector<flecs::entity> layoutRoots(flecs::entity root) {
  return collectRoots(root.world().query<const LayoutContainer>(), root);
}

UiSystem::UiSystem(flecs::world& world, IClipboard* clipboard) {
  registerSceneComponents(world);
  registerInteractionComponents(world);
  registerLayoutComponents(world);
  registerFocusComponents(world);
  registerTextFieldComponents(world, clipboard);
  registerScrollComponents(world);
  registerWidgetComponents(world);
  registerAnimationComponents(world);
  registerBindingComponents(world);
  registerAccessibilityComponents(world);
  registerUiThreadComponents(world);
  registerNativeWindowComponents(world);
  registerPersistenceComponents(world);
  registerBehaviorComponents(world);
  containers_ = world.query_builder<const LayoutContainer>().cached().build();
}

void UiSystem::update(flecs::entity root, const UiInput& frameInput, IRenderer& renderer) {
  PLUM_ZONE_SCOPED_N("UiSystem::update");
#if PLUM_DEV_TOOLS
  // Dev tools see the input first and may keep part of it (the in-page Inspector).
  const UiInput input = dev_ != nullptr ? dev_->beforeUpdate(*this, root, frameInput) : frameInput;
#else
  const UiInput& input = frameInput;
#endif
  flecs::world world = root.world();
  runPosted(world);  // what other threads handed over (UiPoster)
  syncTemplates(world);  // template changes reach their instances before anything reads them
  updateBehaviors(world);  // code behind new and changed instances
  updateAnimations(world, input.seconds);
  updateBindings(world);  // States changed by code, posts and animations reach their widgets
  if (settings_ != nullptr) {
    // Saved view state onto new Persist entities: before their windows are made and before
    // anything is laid out or drawn.
    restorePersisted(world, *settings_, root, renderer.viewportSize());
  }
  syncNativeWindows(root, renderer);
  updateModals(world);  // modals onto the top layer, before anything picks

  // Every window this frame: the main window, then the native ones, each with its input
  // and its size (layout, popups and keep-in-view read it from the window's root).
  std::vector<Frame> frames;
  frames.push_back(
      {.root = root, .input = &main_, .pointer = input.pointer, .events = input.events, .withoutEscape = {},
       .rawEvents = false, .blocked = false, .rawDown = false});
  const auto place = [](WindowViewport& viewport, const IWindow& window) {
    viewport.screenOrigin = window.toScreen(glm::vec2{0.0F});
    viewport.screenScale = window.toScreen(glm::vec2{1.0F}) - viewport.screenOrigin;
  };
  WindowViewport& mainViewport = root.ensure<WindowViewport>();
  mainViewport.size = renderer.viewportSize();
  if (mainWindow_ != nullptr) {
    place(mainViewport, *mainWindow_);
  }
  for (auto& [id, native] : natives_) {
    const flecs::entity entity = world.entity(id);
    if (!entity.is_alive()) {
      continue;  // deleted by a close handler just now; its window closes in the next update
    }
    const FramebufferSize size = native.window->framebufferSize();
    const float scale = native.window->contentScale();
    WindowViewport& viewport = entity.ensure<WindowViewport>();
    viewport.size = glm::vec2{static_cast<float>(size.width), static_cast<float>(size.height)} / (scale > 0.0F ? scale : 1.0F);
    place(viewport, *native.window);
    PointerState pointer = native.window->pointer();
    std::span<const InputEvent> events = native.window->inputEvents();
#if PLUM_DEV_TOOLS
    if (dev_ != nullptr) {
      events = dev_->windowEvents(*this, entity, events);
      pointer = dev_->windowPointer(*this, entity, pointer);
    }
#endif
    frames.push_back({.root = entity,
                      .input = native.input.get(),
                      .pointer = std::move(pointer),
                      .events = events,
                      .withoutEscape = {},
                      .rawEvents = false,
                      .blocked = false,
                      .rawDown = false});
  }
  std::vector<flecs::entity> roots;
  for (Frame& frame : frames) {
    roots.push_back(frame.root);
    if (modalWindow_ != 0 && frame.root.id() != modalWindow_) {
      // Behind an application-modal window: no input; a press brings the dialog forward.
      const bool pressed =
          std::ranges::any_of(buttonTransitions(frame.pointer, frame.input->primaryWasDown), &PointerButtonEvent::down) ||
          !frame.pointer.secondaryPresses.empty();
      if (pressed) {
        natives_.at(modalWindow_).window->focus();
      }
      frame.blocked = true;
      frame.rawDown = frame.pointer.primaryDown;
      frame.pointer = {.position = frame.pointer.position};
      frame.events = {};
    }
    frame.rawEvents = !frame.events.empty();
    // Ctrl+click on a Mac is a right click: before anything sees the buttons.
    frame.pointer = frame.input->contextClicks.filter(frame.pointer, shortcutStyleOf(world));
    // Escape while a tooltip is shown hides it and does nothing else.
    if (tooltipShown(world)) {
      const auto escape = std::ranges::find_if(frame.events, [](const InputEvent& event) {
        const auto* key = std::get_if<KeyEvent>(&event);
        return key != nullptr && key->key == Key::Escape && key->action == KeyAction::Press;
      });
      if (escape != frame.events.end()) {
        hideTooltip(world);
        frame.withoutEscape.assign(frame.events.begin(), escape);
        frame.withoutEscape.insert(frame.withoutEscape.end(), escape + 1, frame.events.end());
        frame.events = frame.withoutEscape;
      }
    }
    // Scrolling first, so new offsets show in this frame's layout.
    if (!frame.root.is_alive()) {
      continue;  // deleted by a handler of a window before it
    }
    frame.input->scrolling.update(frame.root, frame.pointer, frame.input->focus.focused(), frame.events,
                                  input.seconds);
  }
#if PLUM_DEV_TOOLS
  std::ranges::copy_if(devRoots_, std::back_inserter(roots), [](flecs::entity e) { return e.is_alive(); });
#endif
  // Lay out the roots whose inputs changed (the others keep their last layout), then the
  // widgets: they place knobs, grips and popups from it.
  layOutAndPlaceWidgets(roots, renderer, true);
  // Saved scroll offsets whose content is now laid out: scrolled in this frame.
  if (settings_ != nullptr && applyPendingScrolls(world, input.seconds)) {
    layOutAndPlaceWidgets(roots, renderer, true);
  }
  (void)detail::takeWidgetsChanged(world);  // from here on: what event handlers change
  // Screen-reader requests act like the frame's input (clicks, focus, values).
  bool accessed = access_ != nullptr && accessMain_ && applyAccessActions(root, access_->takeActions());
  for (auto& [id, native] : natives_) {
    if (native.access != nullptr && world.entity(id).is_alive()) {
      accessed = applyAccessActions(world.entity(id), native.access->takeActions()) || accessed;
    }
  }
  for (Frame& frame : frames) {
    if (!frame.root.is_alive()) {
      continue;  // a handler of another window deleted it
    }
    frame.input->pointer.update(frame.root, frame.pointer);
    frame.input->focus.update(frame.root, frame.events, &frame.input->pointer);
    updateTextFields(world, frame.input->pointer, frame.pointer, input.seconds, renderer,
                     frames.size() > 1 ? frame.root : flecs::entity{});
  }
  const bool queued = !world.get<AfterEventsQueue>().actions.empty();
  runAfterEvents(world);  // what handlers queued with afterEvents()
  const bool synced = syncTemplates(world);  // templates that handlers changed
  const bool behaved = updateBehaviors(world);  // instances that handlers made
  // The user changed bound widgets (States follow) or handlers set States (widgets follow).
  const bool bound = updateBindings(world);
  // Followed fields (Transition, Spring) that handlers or bindings set: they start moving
  // from the value shown instead of showing the new one for a frame.
  const bool followed = updateAnimationTargets(world);
  // Handlers may have changed what layout reads (a tab shows another page, a click
  // changes a label, a tab is closed): lay out and place widgets again now, or this frame
  // would draw the old layout (a page never shown before: all its content at its origin)
  // for one frame. Only input runs such handlers: frames with pointer motion alone, or
  // only animations, skip the check.
  bool inputRan = false;
  for (Frame& frame : frames) {
    const PointerState& pointer = frame.pointer;
    const bool buttons = !pointer.buttonEvents.empty() || pointer.primaryDown || frame.input->primaryWasDown ||
                         !pointer.secondaryPresses.empty();
    frame.input->primaryWasDown = frame.blocked ? frame.rawDown : pointer.primaryDown;
    inputRan = inputRan || buttons || frame.rawEvents || pointer.wheel != glm::vec2{0.0F};
  }
  // A handler changed a widget's state (opened a menu, toggled a switch): run the widgets
  // again, or its popup or parts would follow one frame late.
  const bool widgets = detail::takeWidgetsChanged(world);
  if (widgets || queued || synced || behaved || bound || followed || accessed || inputRan) {
    PLUM_ZONE_SCOPED_N("Layout after events");
    layOutAndPlaceWidgets(roots, renderer, widgets || bound);
  }
  // Points moved by this frame's drags and handlers carry their snapped items along.
  updateSnapAttachments(world);
  // Paths through entities follow wherever this frame put them.
  updatePathsThrough(world);
  if (access_ != nullptr && accessMain_ && access_->active()) {
    accessTree_.send(root, *access_, renderer.contentScale(), main_.focus.focused());
  }
  for (auto& [id, native] : natives_) {
    if (native.access != nullptr && native.access->active() && world.entity(id).is_alive()) {
      native.accessTree->send(world.entity(id), *native.access, native.window->contentScale(),
                              native.input->focus.focused());
    }
  }
  if (settings_ != nullptr) {
    savePersisted(world, *settings_);  // view state of Persist entities
    if (!mainWindowKey_.empty() && mainWindow_ != nullptr && system_ != nullptr && system_->supportsWindows()) {
      saveWindowGeometry(*mainWindow_, *settings_, mainWindowKey_);
    }
    settings_->sync();  // persistent States
    const double left = settings_->flushIfDue(input.seconds);
    if (std::isfinite(left)) {
      requestFrame(world, static_cast<float>(left));  // the frame that writes
    }
  }
  PLUM_PLOT("Scene entities", static_cast<std::int64_t>(world.count<Transform2D>()));
#if PLUM_DEV_TOOLS
  if (dev_ != nullptr) {
    dev_->afterUpdate(*this, root, frameInput, renderer);
  }
#endif
}

#if PLUM_DEV_TOOLS
void UiSystem::applyDevChanges(flecs::entity root, IRenderer& renderer) {
  PLUM_ZONE_SCOPED_N("Layout after dev changes");
  flecs::world world = root.world();
  syncTemplates(world);  // an edited template's instances follow
  updateBehaviors(world);
  std::vector<flecs::entity> roots{root};
  for (const auto& [id, native] : natives_) {
    roots.push_back(world.entity(id));
  }
  std::ranges::copy_if(devRoots_, std::back_inserter(roots), [](flecs::entity e) { return e.is_alive(); });
  updateBindings(world);  // a bound widget's field changed: its State follows
  layOutAndPlaceWidgets(roots, renderer, true);
  updateSnapAttachments(world);
  updatePathsThrough(world);
}
#endif

void UiSystem::showInCanvas(flecs::entity root, flecs::entity window, int count, glm::vec2 viewport) {
  const NativeWindow config = window.get<NativeWindow>();
  glm::vec2 at = config.position ? fromScreen(root, *config.position)
                                 : glm::vec2{40.0F + (30.0F * static_cast<float>(count))};
  // At least kInCanvasVisible of it inside the page (a place saved in a larger window).
  constexpr float kInCanvasVisible = 48.0F;
  if (viewport.x > 0.0F && viewport.y > 0.0F) {
    at = glm::clamp(at, glm::vec2{0.0F}, glm::max(viewport - kInCanvasVisible, glm::vec2{0.0F}));
  }
  flecs::world world = root.world();
  // In front of everything, as an OS window opens: on the highest layer in use (set before
  // the StackingContext, whose new order then puts it in front on that layer).
  std::uint8_t highest = 0;
  world.each([&](const DrawOrder& order) { highest = std::max(highest, order.layer); });
  window.child_of(root)
      .set<Transform2D>({.position = at})
      .set<DrawOrder>({.layer = highest})
      // `size` as an OS window's, with the title row inside it (at least the content's
      // minimum, as layout keeps every container).
      .set<LayoutItem>({SizeRule::fixed(config.size.x), SizeRule::fixed(config.size.y)})
      .set<Themed>({.box = ThemeColor::Window, .border = ThemeColor::Border, .radius = ThemeRadius::Window})
      .set<BorderVisual>({.width = 1.0F})
      .set<ShadowVisual>({})
      .set<Draggable>({})  // by its background and title (its controls keep their presses)
      .set<StackingContext>({});
  // A title row first: the title and a close button that asks like an OS window's.
  const flecs::entity row = world.entity().child_of(window).add<WidgetPart>().set<LayoutContainer>(
      {.direction = LayoutDirection::Row, .gap = 6, .align = LayoutAlign::Center});
  const flecs::entity title = makeLabel(row, config.title, themeOf(world).smallTextSize, ThemeColor::TextDim).add<WidgetPart>();
  const flecs::entity close = makeButton(row, "\u00d7", {.role = ThemeColor::Surface, .padding = {6.0F, 0.0F, 6.0F, 0.0F}}).add<WidgetPart>();
  close.ensure<LayoutItem>().pushToEnd = true;
  close.observe<Click>([window](Click& click) {
    click.handled = true;
    window.emit<CloseRequested>({.reason = CloseReason::WindowButton});
    detail::requestClosingDetachedTabs(window);
  });
  flecs::entity first;
  window.children([&](flecs::entity c) {
    if (!first.is_valid() && c != row && c.has<Transform2D>()) {
      first = c;
    }
  });
  if (first.is_valid()) {
    placeBefore(row, first);
  }
  window.set<InCanvasWindow>({.title = title, .close = close, .position = config.position});
}

void UiSystem::syncNativeWindows(flecs::entity root, IRenderer& renderer) {
  flecs::world world = root.world();
  // Windows whose entity is gone (or no longer a NativeWindow): surface first, then window.
  for (auto it = natives_.begin(); it != natives_.end();) {
    const flecs::entity entity = world.entity(it->first);
    if (entity.is_alive() && entity.has<NativeWindow>()) {
      ++it;
      continue;
    }
    renderer.removeSurface(it->second.surface);
    // A dialog, or the window that had the keyboard, closed: back to the main window (and
    // its focused control). macOS leaves no window key when a focused child window closes.
    const bool refocus = it->second.modal || it->second.window->isFocused();
    it = natives_.erase(it);
    if (refocus && mainWindow_ != nullptr) {
      mainWindow_->focus();
    }
  }
  if (system_ == nullptr || !system_->supportsWindows()) {
    // No OS windows here: each NativeWindow becomes a window inside the main one; its
    // title follows the component.
    std::vector<flecs::entity> fresh;
    std::vector<flecs::entity> shownWindows;
    world.each([&](flecs::entity entity, const NativeWindow&) {
      (entity.has<InCanvasWindow>() ? shownWindows : fresh).push_back(entity);
    });
    const int shown = static_cast<int>(shownWindows.size());
    for (const flecs::entity entity : shownWindows) {
      const NativeWindow config = entity.get<NativeWindow>();
      InCanvasWindow& inCanvas = entity.ensure<InCanvasWindow>();
      if (inCanvas.title.is_alive() && inCanvas.title.get<TextVisual>().text != config.title) {
        detail::setLabel(inCanvas.title, config.title);
      }
      // Resized by code: the window follows.
      if (const LayoutItem* item = entity.try_get<LayoutItem>();
          item != nullptr && (item->width.value != config.size.x || item->height.value != config.size.y)) {
        LayoutItem& resized = entity.ensure<LayoutItem>();
        resized.width = SizeRule::fixed(config.size.x);
        resized.height = SizeRule::fixed(config.size.y);
        entity.modified<LayoutItem>();
      }
      // Moved by code: the window follows; dragged by the user: `position` follows.
      if (config.position && config.position != inCanvas.position) {
        inCanvas.position = config.position;
        entity.ensure<Transform2D>().position = fromScreen(root, *config.position);
      } else if (const Transform2D* transform = entity.try_get<Transform2D>(); transform != nullptr) {
        const glm::vec2 screen = toScreen(root, transform->position);
        if (screen != inCanvas.position) {
          inCanvas.position = screen;
          entity.ensure<NativeWindow>().position = screen;
        }
      }
    }
    int count = shown;
    for (const flecs::entity entity : fresh) {
      showInCanvas(root, entity, count++, renderer.viewportSize());
    }
    return;
  }
  std::vector<flecs::entity> created;
  world.each([&](flecs::entity entity, const NativeWindow&) {
    if (!natives_.contains(entity.id())) {
      created.push_back(entity);
    }
  });
  for (const flecs::entity entity : created) {
    const NativeWindow& config = entity.get<NativeWindow>();
    std::optional<glm::vec2> position = config.position;
    if (!position && mainWindow_ != nullptr) {
      // Unplaced: a little in from the main window's top-left, staggered.
      position = mainWindow_->screenPosition() + glm::vec2{60.0F + (30.0F * static_cast<float>(natives_.size()))};
    }
    Native native;
    native.window = system_->createWindow({.title = config.title,
                                           .width = static_cast<int>(config.size.x),
                                           .height = static_cast<int>(config.size.y),
                                           .position = position,
                                           .resizable = config.resizable,
                                           .decorated = config.decorated,
                                           .floating = config.floating,
                                           .maximized = config.maximized,
                                           .fullscreen = config.fullscreen,
                                           .owner = config.ownedByMain ? mainWindow_ : nullptr});
    if (native.window == nullptr) {
      continue;
    }
    native.surface = renderer.addSurface(*native.window);
    native.applied = config;
    native.input = std::make_unique<WindowInput>();
    if (access_ != nullptr) {
      native.access = access_->forWindow(*native.window, config.title);
      native.accessTree = std::make_unique<AccessTreeSender>();
    }
    natives_.emplace(entity.id(), std::move(native));
  }
  // Changes from code reach the window; a size the user dragged reaches the component.
  std::vector<flecs::entity> closing;
  for (auto& [id, native] : natives_) {
    const flecs::entity entity = world.entity(id);
    // At least as large as its content needs (a torn-off tab whose page is taller than the
    // one shown when it was torn off; content that grew): the OS stops resizes below that.
    if (const LayoutRect* laid = entity.try_get<LayoutRect>(); laid != nullptr) {
      const glm::vec2 minimum = glm::ceil(laid->contentMin);
      if (minimum != native.minimum) {
        native.minimum = minimum;
        native.window->setMinimumSize(minimum);
      }
      const glm::vec2 size = entity.get<NativeWindow>().size;
      if (size.x < minimum.x || size.y < minimum.y) {
        entity.ensure<NativeWindow>().size = glm::max(size, minimum);
      }
    }
    const NativeWindow& config = entity.get<NativeWindow>();
    if (config.title != native.applied.title) {
      native.window->setTitle(config.title);
      native.applied.title = config.title;
    }
    if (config.size != native.applied.size) {
      native.window->setSize(config.size);
      native.applied.size = config.size;
    } else {
      const FramebufferSize size = native.window->framebufferSize();
      const float scale = native.window->contentScale();
      const glm::vec2 actual = glm::round(glm::vec2{static_cast<float>(size.width), static_cast<float>(size.height)} /
                                          (scale > 0.0F ? scale : 1.0F));
      if (size.width > 0 && actual != native.applied.size) {
        native.applied.size = actual;
        entity.ensure<NativeWindow>().size = actual;
      }
    }
    // Maximized and full screen: changed by code, the window follows; by the user, the
    // component follows.
    const auto follow = [&](bool NativeWindow::* flag, bool (IWindow::*get)() const, void (IWindow::*set)(bool)) {
      const bool wanted = entity.get<NativeWindow>().*flag;
      if (wanted != native.applied.*flag) {
        (native.window.get()->*set)(wanted);
        native.applied.*flag = wanted;
      } else if (const bool actual = (native.window.get()->*get)(); actual != native.applied.*flag) {
        native.applied.*flag = actual;
        entity.ensure<NativeWindow>().*flag = actual;
      }
    };
    follow(&NativeWindow::maximized, &IWindow::isMaximized, &IWindow::setMaximized);
    follow(&NativeWindow::fullscreen, &IWindow::isFullscreen, &IWindow::setFullscreen);
    // Moved by code: the window follows; moved by the user: `position` follows.
    if (config.position && config.position != native.applied.position) {
      native.window->setScreenPosition(*config.position);
      native.applied.position = config.position;
    } else {
      const glm::vec2 actual = native.window->screenPosition();
      if (!native.applied.position || glm::any(glm::greaterThan(glm::abs(actual - *native.applied.position), glm::vec2{0.25F}))) {
        native.applied.position = actual;
        entity.ensure<NativeWindow>().position = actual;
      }
    }
    if (native.window->takeCloseRequest()) {
      closing.push_back(entity);
    }
  }
  // After the loop: a handler may delete other windows.
  for (const flecs::entity entity : closing) {
    if (entity.is_alive()) {
      entity.emit<CloseRequested>({.reason = CloseReason::WindowButton});
      detail::requestClosingDetachedTabs(entity);
    }
  }
  // The newest shown modal window blocks the others.
  modalWindow_ = 0;
  for (auto& [id, native] : natives_) {
    const flecs::entity entity = world.entity(id);
    native.modal = entity.is_alive() && entity.has<Modal>() && !entity.has<Hidden>();
    if (native.modal) {
      modalWindow_ = id;
    }
  }
}

IWindow* UiSystem::nativeWindow(flecs::entity entity) const {
  const auto it = natives_.find(entity.id());
  return it != natives_.end() ? it->second.window.get() : nullptr;
}

std::optional<SurfaceId> UiSystem::nativeSurface(flecs::entity entity) const {
  const auto it = natives_.find(entity.id());
  return it != natives_.end() ? std::optional{it->second.surface} : std::nullopt;
}

FocusManager* UiSystem::focus(flecs::entity window) {
  const auto it = natives_.find(window.id());
  return it != natives_.end() ? &it->second.input->focus : nullptr;
}

float UiSystem::nextFrameIn(flecs::world world) {
  const float in = takeFrameDemand(world);
  return statesChangedSinceBindings(world) ? 0.0F : in;
}

void UiSystem::layOutAndPlaceWidgets(std::span<const flecs::entity> windows, IRenderer& renderer, bool always) {
  flecs::world world = windows.front().world();
  int laidOut = layOutChangedRoots(windows, renderer, true);
  PLUM_PLOT("Layout roots laid out", static_cast<std::int64_t>(laidOut));
  if (laidOut == 0 && !always) {
    return;  // nothing changed: widgets and transforms are current
  }
  // Widgets may create parts (a rebuilt tab bar, a radio group's new rows) or change
  // sizes, which need layout before they are drawn: repeat until layout is stable.
  constexpr int kMaxRounds = 4;
  for (int round = 0; round < kMaxRounds; ++round) {
    updateWidgets(world, renderer);
    if (layOutChangedRoots(windows, renderer, false) == 0) {
      break;
    }
  }
  for (const flecs::entity window : windows) {
    if (window.is_alive()) {  // a handler may have deleted a native window this frame
      updateWorldTransforms(window);
    }
  }
  updateSnapAttachments(world);  // snapped items onto their points' new places
}

int UiSystem::layOutChangedRoots(std::span<const flecs::entity> windows, IRenderer& renderer, bool detect) {
  PLUM_ZONE_SCOPED_N("Layout roots");
  flecs::world world = windows.front().world();
  if (detect) {
    detectLayoutChanges(world);
  }
  int laidOut = 0;
  [[maybe_unused]] std::size_t count = 0;  // for the profiler (no plots without Tracy)
  for (const flecs::entity window : windows) {
    if (!window.is_alive()) {
      continue;  // a native window deleted by a handler this frame
    }
    // Each window's roots get its size as the available space.
    const WindowViewport* own = window.try_get<WindowViewport>();
    const glm::vec2 viewport = own != nullptr ? own->size : renderer.viewportSize();
    const std::vector<flecs::entity> roots = collectRoots(containers_, window);
    count += roots.size();
    for (const flecs::entity layoutRoot : roots) {
      laidOut += updateLayoutIfChanged(layoutRoot, viewport, renderer) ? 1 : 0;
    }
  }
  PLUM_ZONE_VALUE(laidOut);
  PLUM_PLOT("Layout roots", static_cast<std::int64_t>(count));
  return laidOut;
}

void UiSystem::draw(flecs::entity root, IRenderer& renderer) {
  PLUM_ZONE_SCOPED_N("UiSystem::draw");
  submitDrawables(root, renderer);
  drawNativeWindows(root, renderer);
#if PLUM_DEV_TOOLS
  if (dev_ != nullptr) {
    dev_->afterDraw(*this, root, renderer);
  }
#endif
}

void UiSystem::drawNativeWindows(flecs::entity root, IRenderer& renderer) {
  if (natives_.empty()) {
    return;
  }
  // Each native window into its own surface, then back to the main window (the size it
  // was begun with: viewport x scale).
  const SurfaceId before = renderer.currentSurface();
  const float mainScale = renderer.contentScale();
  const glm::vec2 mainSize = glm::round(renderer.viewportSize() * mainScale);
  flecs::world world = root.world();
  for (auto& [id, native] : natives_) {
    const flecs::entity window = world.entity(id);
    if (!window.is_alive()) {
      continue;  // deleted since the update; its window closes in the next one
    }
    renderer.beginSurface(native.surface, native.window->framebufferSize(), native.window->contentScale());
    submitDrawables(window, renderer);
  }
  renderer.beginSurface(before, {static_cast<int>(mainSize.x), static_cast<int>(mainSize.y)}, mainScale);
}

}  // namespace plum
