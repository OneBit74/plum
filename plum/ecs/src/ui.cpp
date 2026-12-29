// SPDX-License-Identifier: MPL-2.0
#include "plum/ecs/ui.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "plum/core/profiling.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/after_events.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/links.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/text_field.hpp"
#include "access_kinds.hpp"
#include "entity_tree_walk.hpp"
#include "focus_search.hpp"
#include "keep_in_view.hpp"
#include "native_window_host.hpp"
#include "ui_texture_host.hpp"
#include "ui_steps.hpp"
#include "text_field_parts.hpp"

namespace plum {
namespace {

constexpr float kLoadingFrameSeconds = 1.0F / 60.0F;  // how often to look for loaded images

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

// The buttons before this frame.
struct Held {
  bool windowDown;  // the window's primary button
  bool down;        // pressed on the texture and held
};

// `pointer` of a window as a texture shown in it gets it. `hit`: where a point is on the
// texture, if it reaches it; `closest`: the position to use for one that may not. Its presses
// only: one begun elsewhere and dragged over it is not one here, and one begun here goes on
// outside.
template <typename Hit, typename Closest>
PointerState carriedOver(const PointerState& pointer, Held held, const Hit& hit, const Closest& closest) {
  PointerState on{.position = closest(pointer.position),
                  .inside = pointer.inside && hit(pointer.position).has_value(),
                  .touch = pointer.touch,
                  .secondFinger = pointer.secondFinger ? std::optional{closest(*pointer.secondFinger)} : std::nullopt,
                  .modifiers = pointer.modifiers};
  bool down = held.down;
  for (const PointerButtonEvent& event : buttonTransitions(pointer, held.windowDown)) {
    if (event.down) {
      if (const std::optional<glm::vec2> at = hit(event.position)) {
        on.buttonEvents.push_back({true, *at, event.modifiers});
        on.pressPosition = at;
        on.inside = true;  // the press counts, even if the pointer has left since
        down = true;
      }
    } else if (down) {
      on.buttonEvents.push_back({false, closest(event.position), event.modifiers, event.cancelled});
      down = false;
    }
  }
  on.primaryDown = down;
  if (on.inside) {
    on.wheel = pointer.wheel;
    on.pinch = pointer.pinch;
    on.middleDown = pointer.middleDown;
  }
  for (const glm::vec2 press : pointer.secondaryPresses) {
    if (const std::optional<glm::vec2> at = hit(press)) {
      on.secondaryPresses.push_back(*at);
    }
  }
  for (const PointerButtonEvent& event : pointer.middleEvents) {
    if (const std::optional<glm::vec2> at = hit(event.position)) {
      on.middleEvents.push_back({event.down, *at, event.modifiers});
    }
  }
  for (const FileDrop& drop : pointer.fileDrops) {
    if (const std::optional<glm::vec2> at = hit(drop.position)) {
      on.fileDrops.push_back({drop.paths, *at});
    }
  }
  return on;
}

}  // namespace

UiInput uiInput(IWindow& window, double seconds) {
  return {.pointer = window.pointer(), .events = window.inputEvents(), .gamepads = window.gamepads(), .seconds = seconds, .window = &window};
}

UiInput uiInput(const HostInput& input, double seconds) {
  return {.pointer = input.pointer(), .events = input.events(), .gamepads = input.gamepads(), .seconds = seconds};
}

std::vector<flecs::entity> layoutRoots(flecs::entity root) {
  return collectRoots(root.world().query<const LayoutContainer>(), root);
}

UiSystem::UiSystem(flecs::world& world, IClipboard* clipboard)
    : modules_(detail::linkedModules()), natives_(std::make_unique<detail::NativeWindowHost>()), textures_(std::make_unique<detail::UiTextureHost>()) {
  registerSceneComponents(world);
  registerInteractionComponents(world);
  registerLayoutComponents(world);
  registerFocusComponents(world);
  registerTextFieldComponents(world, clipboard);
  registerScrollComponents(world);
  registerLinkComponents(world);
  if (modules_.widgets != nullptr) {
    modules_.widgets->registerComponents(world);
  }
  registerAnimationComponents(world);
  registerBindingComponents(world);
  registerAccessibilityComponents(world);
  registerUiThreadComponents(world);
  registerNativeWindowComponents(world);
  registerUiTextureComponents(world);
  registerPersistenceComponents(world);
  if (modules_.templates != nullptr) {
    modules_.templates->registerComponents(world);
  }
  poster_ = uiPoster(world);
  containers_ = world.query_builder<const LayoutContainer>().cached().build();
}

UiSystem::~UiSystem() = default;
UiSystem::UiSystem(UiSystem&&) noexcept = default;
UiSystem& UiSystem::operator=(UiSystem&&) noexcept = default;

void UiSystem::setFileDialogs(IFileDialogs* dialogs) {
  dialogs_ = dialogs;
  if (dialogs != nullptr) {
    dialogs->setPost([poster = poster_](std::function<void()> action) { poster.post(std::move(action)); });
  }
}

void UiSystem::update(flecs::entity root, const UiInput& frameInput, IRenderer& renderer) {
  PLUM_ZONE_SCOPED_N("UiSystem::update");
#if PLUM_DEV_TOOLS
  // Dev tools see the input first and may keep part of it (the in-page Inspector).
  const UiInput input = dev_ != nullptr ? dev_->beforeUpdate(*this, root, frameInput) : frameInput;
#else
  const UiInput& input = frameInput;
#endif
  const flecs::world world = root.world();
  // Before anything is updated: widgets do not reuse entities for other items while it is on.
  detail::setAccessConnected(world, accessConnected());
  if (opener_ != nullptr) {
    world.set<detail::UrlOpenerRef>({opener_});
  }
  updateWorldState(root, input.seconds, renderer);
  syncNativeWindows(root, renderer);
  textures_->sync(world, renderer);
  updateModals(world);  // modals onto the top layer, before anything picks

  std::vector<Frame> frames = windowFrames(root, input, renderer);
  std::vector<flecs::entity> roots;
  for (const Frame& frame : frames) {
    roots.push_back(frame.root);
  }
  placeMenus(frames, world);
  // One window after the other. Scrolling before layout, so new offsets show in it.
  for (Frame& frame : frames) {
    filterInput(frame, world, input.seconds);
    if (frame.root.is_alive()) {  // else deleted by a handler of a window before it
      frame.input->scrolling.update(frame.root, frame.pointer, frame.input->focus.focused(), frame.events,
                                    input.seconds);
    }
  }
  addDevRoots(roots);
  // Lay out the roots whose inputs changed (the others keep their last layout), then the
  // widgets: they place knobs, grips and popups from it.
  layOutAndPlaceWidgets(roots, renderer, true);
  // Saved scroll offsets whose content is now laid out: scrolled in this frame.
  if (settings_ != nullptr && applyPendingScrolls(world, input.seconds)) {
    layOutAndPlaceWidgets(roots, renderer, true);
  }
  const detail::WidgetSteps* widgetSteps = modules_.widgets;
  if (widgetSteps != nullptr) {
    (void)widgetSteps->takeChanged(world);  // from here on: what event handlers change
  }
  const bool accessed = applyAccessRequests(root);
  const bool chosen = menu_ != nullptr && widgetSteps != nullptr &&
                      widgetSteps->applySystemMenuChoices(world, *menu_, natives_->modal() != 0);
  deliverInput(frames, world, input.seconds, renderer);
  const bool queued = !world.get<AfterEventsQueue>().actions.empty();
  runAfterEvents(world);  // what handlers queued with afterEvents()
  const bool synced = updateTemplates(world);  // that handlers changed, instances that they made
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
  const bool inputRan = endInput(frames);
  // A handler changed a widget's state (opened a menu, toggled a switch): run the widgets
  // again, or its popup or parts would follow one frame late.
  const bool widgets = widgetSteps != nullptr && widgetSteps->takeChanged(world);
  if (widgets || queued || synced || bound || followed || accessed || chosen || inputRan) {
    PLUM_ZONE_SCOPED_N("Layout after events");
    layOutAndPlaceWidgets(roots, renderer, widgets || bound);
  }
  placeFollowers(world);
  updateTextInput(frames);
  updatePointerShape(frames);
  sendMenus(world, mainWindow_ != nullptr ? mainWindow_ : input.window);
  sendAccessTrees(root, renderer);
  if (settings_ != nullptr) {
    saveSettings(world, input.seconds);
  }
  PLUM_PLOT("Scene entities", static_cast<std::int64_t>(world.count<Transform2D>()));
#if PLUM_DEV_TOOLS
  if (dev_ != nullptr) {
    dev_->afterUpdate(*this, root, frameInput, renderer);
  }
#endif
}

// What changes the world before any window is looked at.
void UiSystem::updateWorldState(flecs::entity root, double seconds, IRenderer& renderer) {
  const flecs::world world = root.world();
  runPosted(world);  // what other threads handed over (UiPoster)
  if (IImageCache* images = imageCache(world); images != nullptr && images->uploadLoaded()) {
    requestFrame(world);  // more may be ready, and other worlds may share the cache
  }
  updateTemplates(world);  // changes reach the instances before anything reads them
  updateAnimations(world, seconds);
  updateBindings(world);  // States changed by code, posts and animations reach their widgets
  if (settings_ != nullptr) {
    // Saved view state onto new Persist entities: before their windows are made and before
    // anything is laid out or drawn.
    restorePersisted(world, *settings_, root, renderer.viewportSize());
  }
}

bool UiSystem::updateTemplates(const flecs::world& world) const {
  if (modules_.templates == nullptr) {
    return false;
  }
  const bool synced = modules_.templates->sync(world);
  return modules_.templates->updateBehaviors(world) || synced;
}

// The main window, then the native ones and the textures, each with its input and its size (layout, popups
// and keep-in-view read it from the window's root).
std::vector<UiSystem::Frame> UiSystem::windowFrames(flecs::entity root, const UiInput& input, IRenderer& renderer) {
  std::vector<Frame> frames;
  frames.push_back(
      {.root = root, .input = &main_, .window = input.window != nullptr ? input.window : mainWindow_, .pointer = input.pointer, .events = input.events, .gamepads = input.gamepads, .withoutEscape = {}, .rawEvents = false, .blocked = false, .rawDown = false});
  const bool placed = system_ == nullptr || !system_->supportsWindows() || system_->placesWindows();
  auto place = [placed, count = 0](WindowViewport& viewport, const IWindow& window) mutable {
    const glm::vec2 origin = window.toScreen(glm::vec2{0.0F});
    viewport.screenScale = window.toScreen(glm::vec2{1.0F}) - origin;
    constexpr float kApart = 100000.0F;  // further than a drag can reach
    viewport.screenOrigin = placed ? origin : glm::vec2{kApart * static_cast<float>(count++), 0.0F};
  };
  WindowViewport& mainViewport = root.ensure<WindowViewport>();
  mainViewport.size = renderer.viewportSize();
  if (mainWindow_ != nullptr) {
    place(mainViewport, *mainWindow_);
  }
  natives_->each(root.world(), [&](flecs::entity entity, detail::NativeWindowHost::Window& native) {
    const FramebufferSize size = native.window->framebufferSize();
    const float scale = native.window->contentScale();
    WindowViewport& viewport = entity.ensure<WindowViewport>();
    viewport.size = glm::vec2{static_cast<float>(size.width), static_cast<float>(size.height)} / (scale > 0.0F ? scale : 1.0F);
    place(viewport, *native.window);
    const bool focused = native.window->isFocused();
    if (viewport.raised == 0 || (focused && focusedNative_ != entity.id())) {
      viewport.raised = ++raises_;
    }
    if (focused) {
      focusedNative_ = entity.id();
    }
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
                      .window = native.window.get(),
                      .pointer = std::move(pointer),
                      .events = events,
                      .gamepads = native.window->gamepads(),
                      .withoutEscape = {},
                      .rawEvents = false,
                      .blocked = false,
                      .rawDown = false});
  });
  textures_->each(root.world(), [&](flecs::entity entity, detail::UiTextureHost::Texture& texture) {
    texture.current = std::exchange(texture.sent, {});
    WindowViewport& viewport = entity.ensure<WindowViewport>();
    viewport.size = texture.applied.size;
    viewport.screenOrigin = glm::vec2{-1e6F};  // on no screen: nothing is dragged from or to a window
    frames.push_back({.root = entity,
                      .input = texture.input.get(),
                      .window = nullptr,
                      .pointer = texture.current.pointer,
                      .events = texture.current.events,
                      .gamepads = {},
                      .withoutEscape = {},
                      .rawEvents = false,
                      .blocked = false,
                      .rawDown = false});
  });
  return frames;
}

// Takes out of the window's input what its scene does not get to see.
void UiSystem::filterInput(Frame& frame, const flecs::world& world, double seconds) {
  if (natives_->modal() != 0 && frame.root.id() != natives_->modal()) {
    // Behind an application-modal window: no input; a press brings the dialog forward.
    const bool pressed =
        std::ranges::any_of(buttonTransitions(frame.pointer, frame.input->primaryWasDown), &PointerButtonEvent::down) ||
        !frame.pointer.secondaryPresses.empty();
    if (pressed) {
      natives_->focusModal();
    }
    frame.blocked = true;
    frame.rawDown = frame.pointer.primaryDown;
    frame.pointer = {.position = frame.pointer.position};
    frame.events = {};
    frame.gamepads = {};
    frame.input->focus.windowLostKeyboard();  // nor hears what is let go
  }
  frame.rawEvents = !frame.events.empty();
  // A finger taps, drags or scrolls.
  frame.pointer = frame.input->touch.filter(frame.root, frame.pointer, seconds);
  // Ctrl+click on a Mac is a right click: before anything sees the buttons.
  frame.pointer = frame.input->contextClicks.filter(frame.pointer, shortcutStyleOf(world));
  // Escape while a tooltip is shown hides it and does nothing else.
  if (modules_.widgets != nullptr && modules_.widgets->tooltipShown(world)) {
    const auto escape = std::ranges::find_if(frame.events, [](const InputEvent& event) {
      const auto* key = std::get_if<KeyEvent>(&event);
      return key != nullptr && key->key == Key::Escape && key->action == KeyAction::Press;
    });
    if (escape != frame.events.end()) {
      modules_.widgets->hideTooltip(world);
      frame.withoutEscape.assign(frame.events.begin(), escape);
      frame.withoutEscape.insert(frame.withoutEscape.end(), escape + 1, frame.events.end());
      frame.events = frame.withoutEscape;
    }
  }
}

// Screen-reader requests act like the frame's input (clicks, focus, values). Whether there
// were any.
bool UiSystem::applyAccessRequests(flecs::entity root) {
  const bool main = access_ != nullptr && accessMain_ && applyAccessActions(root, access_->takeActions());
  return natives_->applyAccessRequests(root.world()) || main;
}

void UiSystem::placeMenus(const std::vector<Frame>& frames, const flecs::world& world) const {
  if (modules_.widgets == nullptr) {
    return;
  }
  std::vector<flecs::entity> windows;
  flecs::entity focused;
  for (const Frame& frame : frames) {
    if (frame.root.has<UiTexture>()) {
      continue;  // a menu bar in there stays there
    }
    windows.push_back(frame.root);
    if (frame.window != nullptr && frame.window->isFocused()) {
      focused = frame.root;
    }
  }
  modules_.widgets->placeMenuBars(world, menu_ != nullptr && menu_->available(), windows, focused);
}

// Last, so that it has what this frame changed; `window`: what a Quit item closes.
void UiSystem::sendMenus(const flecs::world& world, IWindow* window) const {
  if (modules_.widgets == nullptr) {
    return;
  }
  if (menu_ != nullptr) {
    modules_.widgets->sendSystemMenu(world, *menu_, natives_->modal() != 0);
  }
  if (modules_.widgets->takeQuitChosen(world) && window != nullptr) {
    window->requestClose();
  }
}

// Pointer, focus and keys, text fields: from here event handlers run.
void UiSystem::deliverInput(std::vector<Frame>& frames, const flecs::world& world, double seconds, IRenderer& renderer) {
  for (Frame& frame : frames) {
    if (!frame.root.is_alive()) {
      continue;  // a handler of another window deleted it
    }
    frame.input->pointer.update(frame.root, frame.pointer);
    frame.input->touch.contextAnswered(frame.input->pointer.contextHandled());
    if (frame.window != nullptr && !frame.window->isFocused()) {
      frame.input->focus.windowLostKeyboard();
    }
    frame.input->focus.update(frame.root, frame.events, &frame.input->pointer,
                              {.gamepads = frame.gamepads, .seconds = seconds});
    frame.rawEvents = frame.rawEvents || frame.input->focus.movedByHeldGamepad();
    updateTextFields(world, frame.input->pointer, frame.pointer, seconds, renderer,
                     frames.size() > 1 ? frame.root : flecs::entity{});
  }
}

// Keeps the button states for the next frame; whether any window's input can have run
// handlers.
bool UiSystem::endInput(std::vector<Frame>& frames) {
  bool inputRan = false;
  for (Frame& frame : frames) {
    const PointerState& pointer = frame.pointer;
    const bool buttons = !pointer.buttonEvents.empty() || pointer.primaryDown || frame.input->primaryWasDown ||
                         !pointer.secondaryPresses.empty() || !pointer.middleEvents.empty() ||
                         !pointer.fileDrops.empty();
    frame.input->primaryWasDown = frame.blocked ? frame.rawDown : pointer.primaryDown;
    inputRan = inputRan || buttons || frame.rawEvents || pointer.wheel != glm::vec2{0.0F} || pointer.pinch != 0.0F;
  }
  return inputRan;
}

// What hangs on other entities follows them to where this frame put them: snapped items their
// points, paths what they run through.
void UiSystem::placeFollowers(const flecs::world& world) {
  updateSnapAttachments(world);
  updatePathsThrough(world);
}

void UiSystem::updatePointerShape(std::vector<Frame>& frames) const {
  for (Frame& frame : frames) {
#if PLUM_DEV_TOOLS
    if (const auto shape = dev_ != nullptr && !frame.blocked ? dev_->pointerShape(frame.root) : std::nullopt) {
      frame.input->shape = *shape;
      if (frame.window != nullptr) {
        frame.window->setPointerShape(*shape);
      }
      continue;
    }
#endif
    // Outside it is somebody else's: another UiSystem (an in-page Inspector) may share the window.
    if (!frame.pointer.inside && !frame.blocked) {
      continue;
    }
    detail::WindowInput& input = *frame.input;
    const flecs::entity held = input.pointer.pressed();
    const bool holds = detail::alive(held);
    input.shape = frame.blocked ? PointerShape::Arrow : pointerShapeOf(holds ? held : input.pointer.hovered());
    if (frame.window != nullptr) {
      frame.window->setPointerShape(input.shape);
    }
  }
}

// Input methods: on in each window while what has its focus takes text (no password field),
// with the caret's place for their candidate lists. A composition whose field already took
// what was shown (the user pressed the mouse or went elsewhere) is dropped.
void UiSystem::updateTextInput(std::vector<Frame>& frames) {
  for (Frame& frame : frames) {
    if (frame.window == nullptr || !frame.root.is_alive()) {
      continue;
    }
    detail::WindowInput& input = *frame.input;
    if (input.pickedRoot != frame.root) {
      input.pickedRoot = frame.root;
      input.fingerSpent = std::make_shared<bool>(false);
      input.textPicker = std::make_shared<const TextInputPicker>([root = frame.root, spent = input.fingerSpent](glm::vec2 at) {
        return *spent ? TextInputKind::None : detail::textInputAt(root, at);
      });
      frame.window->setTextInputPicker(input.textPicker);
    }
    *input.fingerSpent = input.touch.spent();
    const flecs::entity focused = input.focus.focused();
    const bool alive = detail::alive(focused);
    for (const InputEvent& event : frame.events) {
      if (const auto* composed = std::get_if<CompositionEvent>(&event)) {
        input.composing = composed->text.empty() || !alive ? flecs::entity{} : focused;
      }
    }
    const std::optional<detail::FieldView> field =
        alive && !frame.blocked ? detail::viewField(focused) : std::nullopt;
    if (input.composing.id() != 0 && (input.composing != focused || (field && field->state.composition.empty()))) {
      input.composing = {};
      frame.window->cancelComposition();
    }
    std::optional<TextInputArea> area;
    const bool takesText = alive && !frame.blocked && focused.has<AcceptsText>();
    const bool password = takesText && field && field->options.password;
    const LayoutRect* rect = takesText ? focused.try_get<LayoutRect>() : nullptr;
    const WorldTransform2D* placement = takesText ? focused.try_get<WorldTransform2D>() : nullptr;
    if (takesText && rect != nullptr && placement != nullptr) {
      const glm::vec4 all{0.0F, 0.0F, rect->size};
      const glm::vec4 caret = field ? detail::textFieldCaretRect(*field, rect->size).value_or(all) : all;
      const ClipRect bounds = transformedBounds(placement->matrix, glm::vec2{caret}, glm::vec2{caret.x + caret.z, caret.y + caret.w});
      area = TextInputArea{.position = bounds.min, .size = bounds.max - bounds.min};
    }
    // Only the change to off: another UiSystem (an in-page Inspector) may share the window. On
    // before off, so that a keyboard on the screen stays between a password and another field.
    const bool text = area && !password;
    const bool wasPassword = std::exchange(input.passwordInput, area && password);
    if (input.passwordInput) {
      frame.window->setPasswordInput(area);
    }
    if (text || input.textInput.value_or(true)) {
      frame.window->setTextInput(text ? area : std::nullopt);
    }
    if (wasPassword && !input.passwordInput) {
      frame.window->setPasswordInput(std::nullopt);
    }
    input.textInput = text;
  }
}

bool UiSystem::accessConnected() const {
  return (access_ != nullptr && accessMain_ && access_->active()) || natives_->accessConnected();
}

void UiSystem::sendAccessTrees(flecs::entity root, IRenderer& renderer) {
  if (access_ != nullptr && accessMain_ && access_->active()) {
    accessTree_.send(root, *access_, renderer.contentScale(), main_.focus.focused());
  }
  natives_->sendAccessTrees(root.world());
}

// View state, the main window's place and the persistent States; writes the store when due.
void UiSystem::saveSettings(const flecs::world& world, double seconds) {
  savePersisted(world, *settings_);  // view state of Persist entities
  if (!mainWindowKey_.empty() && mainWindow_ != nullptr && system_ != nullptr && system_->supportsWindows()) {
    saveWindowGeometry(*mainWindow_, *settings_, mainWindowKey_, system_->placesWindows());
  }
  settings_->sync();  // persistent States
  const double left = settings_->flushIfDue(seconds);
  if (std::isfinite(left)) {
    requestFrame(world, static_cast<float>(left));  // the frame that writes
  }
}

void UiSystem::addDevRoots([[maybe_unused]] std::vector<flecs::entity>& roots) const {
#if PLUM_DEV_TOOLS
  std::ranges::copy_if(devRoots_, std::back_inserter(roots), [](flecs::entity e) { return e.is_alive(); });
#endif
}

#if PLUM_DEV_TOOLS
void UiSystem::applyDevChanges(flecs::entity root, IRenderer& renderer) {
  PLUM_ZONE_SCOPED_N("Layout after dev changes");
  const flecs::world world = root.world();
  updateTemplates(world);  // an edited template's instances follow
  std::vector<flecs::entity> roots{root};
  natives_->each(world, [&roots](flecs::entity entity, const auto&) { roots.push_back(entity); });
  textures_->each(world, [&roots](flecs::entity entity, const auto&) { roots.push_back(entity); });
  addDevRoots(roots);
  updateBindings(world);  // a bound widget's field changed: its State follows
  layOutAndPlaceWidgets(roots, renderer, true);
  placeFollowers(world);
}
#endif

void UiSystem::syncNativeWindows(flecs::entity root, IRenderer& renderer) {
  const flecs::world world = root.world();
  const detail::NativeWindowHost::Services services{
      .system = system_,
      .main = mainWindow_,
      .access = access_,
      .closing = modules_.widgets != nullptr ? modules_.widgets->windowClosing : nullptr};
  if (system_ != nullptr && system_->supportsWindows()) {
    natives_->sync(world, services, renderer);
  } else {
    natives_->closeGone(world, services, renderer);
    if (modules_.widgets != nullptr) {
      modules_.widgets->syncInPageWindows(root, renderer.viewportSize());
    }
  }
}

IWindow* UiSystem::nativeWindow(flecs::entity entity) const {
  const detail::NativeWindowHost::Window* native = natives_->find(entity);
  return native != nullptr ? native->window.get() : nullptr;
}

std::optional<SurfaceId> UiSystem::nativeSurface(flecs::entity entity) const {
  const detail::NativeWindowHost::Window* native = natives_->find(entity);
  return native != nullptr ? std::optional{native->surface} : std::nullopt;
}

FocusManager* UiSystem::focus(flecs::entity window) {
  const detail::NativeWindowHost::Window* native = natives_->find(window);
  if (native != nullptr) {
    return &native->input->focus;
  }
  const detail::UiTextureHost::Texture* texture = textures_->find(window);
  return texture != nullptr ? &texture->input->focus : nullptr;
}

void UiSystem::sendInput(flecs::entity texture, PointerState pointer, std::span<const InputEvent> events) {
  textures_->send(texture, {.pointer = std::move(pointer), .events = {events.begin(), events.end()}});
}

std::optional<TextureSurface> UiSystem::textureSurface(flecs::entity texture) const {
  const detail::UiTextureHost::Texture* made = textures_->find(texture);
  return made != nullptr && made->image ? std::optional{made->target} : std::nullopt;
}

const detail::WindowInput& UiSystem::inputOf(flecs::entity entity) const {
  const flecs::entity root = windowRootOf(entity);
  if (const detail::NativeWindowHost::Window* native = natives_->find(root)) {
    return *native->input;
  }
  const detail::UiTextureHost::Texture* texture = textures_->find(root);
  return texture != nullptr ? *texture->input : main_;
}

PointerState UiSystem::pointerOn(flecs::entity shown, const PointerState& pointer) const {
  const std::optional<glm::vec2> position = pointOnTexture(shown, pointer.position);
  if (!position) {
    return {};
  }
  const flecs::entity root = windowRootOf(shown);
  const auto hit = [&](glm::vec2 point) {
    return pickTopmost(root, point) == shown ? pointOnTexture(shown, point) : std::nullopt;
  };
  const auto closest = [&](glm::vec2 point) { return pointOnTexture(shown, point).value_or(*position); };
  const detail::WindowInput& input = inputOf(shown);
  if (pointer.touch) {
    // What the window made of the finger (a pinch presses nothing) is not what the texture will.
    const ShowsUiTexture* shows = shown.try_get<ShowsUiTexture>();
    const detail::UiTextureHost::Texture* texture = shows != nullptr ? textures_->find(shows->texture) : nullptr;
    const bool down = texture != nullptr && texture->input->touch.down();
    return carriedOver(pointer, {.windowDown = input.touch.down(), .down = down}, hit, closest);
  }
  return carriedOver(pointer, {.windowDown = input.primaryWasDown, .down = shown.has<Pressed>()}, hit, closest);
}

PointerState UiSystem::pointerOnMesh(flecs::entity texture, const PointerState& pointer,
                                     const std::function<std::optional<glm::vec2>(glm::vec2)>& find) const {
  const detail::UiTextureHost::Texture* made = textures_->find(texture);
  if (made == nullptr) {
    return {};
  }
  // Off the mesh there is no position: a drag that leaves it stays where it was last.
  glm::vec2 last = made->current.pointer.position;
  const auto closest = [&](glm::vec2 point) { return last = find(point).value_or(last); };
  const Held held = pointer.touch ? Held{.windowDown = main_.touch.down(), .down = made->input->touch.down()}
                                  : Held{.windowDown = main_.primaryWasDown, .down = made->input->primaryWasDown};
  return carriedOver(pointer, held, find, closest);
}

bool UiSystem::wantsPointer(flecs::entity root, const PointerState& pointer) const {
  if (activeModal(root).is_valid()) {
    return true;
  }
  if (pointer.primaryDown && main_.primaryWasDown) {
    return main_.pointer.pressTopmost().id() != 0;  // where it began, even if that is gone by now
  }
  return pointer.inside && pickTopmost(root, pointer.position).is_valid();
}

bool UiSystem::wantsText() const {
  const flecs::entity focused = main_.focus.focused();
  return detail::alive(focused) && focused.has<AcceptsText>();
}

float UiSystem::nextFrameIn(const flecs::world& world) {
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
    if (modules_.widgets != nullptr) {
      modules_.widgets->update(world, renderer);
    } else {
      detail::keepWindowsInView(world, renderer.viewportSize());
    }
    if (layOutChangedRoots(windows, renderer, false) == 0) {
      break;
    }
  }
  updateLayoutTransitions(world, renderer);  // layout is stable: what it moved, not what it tried
  detail::placeTextLinks(world);             // on their texts as they are seen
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
  natives_->draw(root.world(), renderer);
  textures_->draw(root.world(), renderer);
#if PLUM_DEV_TOOLS
  if (dev_ != nullptr) {
    dev_->afterDraw(*this, root, renderer);
  }
#endif
  // What is loading shows as soon as it is there. Asked here, as drawing starts loading files too.
  if (const IImageCache* images = imageCache(root.world()); images != nullptr && images->isLoading()) {
    requestFrame(root.world(), kLoadingFrameSeconds);
  }
}

}  // namespace plum
