// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <flecs.h>

#include "plum/accessibility/accessibility.hpp"
#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/after_events.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/linked.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/ui_texture.hpp"
#include "plum/ecs/ui_thread.hpp"
#include "plum/platform/clipboard.hpp"
#include "plum/platform/file_dialog.hpp"
#include "plum/platform/gamepad.hpp"
#include "plum/platform/host_input.hpp"
#include "plum/platform/input.hpp"
#include "plum/platform/menu.hpp"
#include "plum/platform/url_opener.hpp"
#include "plum/platform/window.hpp"
#include "plum/render/renderer.hpp"
#include "plum/settings/settings_store.hpp"

namespace plum {

/// What a UI frame reacts to.
struct UiInput {
  PointerState pointer{};
  std::span<const InputEvent> events{};  // valid for the call (IWindow keeps them until the next poll)
  std::span<const Gamepad> gamepads{};   // valid as long; their buttons' changes are in `events`
  /// A monotonic time in seconds: animations, caret blinking, smooth scrolling.
  double seconds{0.0};
  /// The window the input is from: told where text is typed, for input methods (null: the
  /// one given to setWindowSystem(), if any).
  IWindow* window{nullptr};
};

/// The window's pointer and the events of its last pollEvents(), at `seconds`.
[[nodiscard]] UiInput uiInput(IWindow& window, double seconds);
/// What a program with windows of its own collected (valid until `input`'s nextFrame()).
[[nodiscard]] UiInput uiInput(const HostInput& input, double seconds);

/// The whole UI frame in one place: registers every UI component and runs the per-frame
/// steps in the order they depend on each other, so applications need not know it:
///
///     UiSystem ui(world, clipboard);           // once, before building entities
///     ...
///     ui.update(root, uiInput(window, seconds), renderer);  // each frame
///     ui.draw(root, renderer);
///
/// update() runs: functions posted from other threads (UiPoster), animations, bindings,
/// screen-reader requests (setAccessibility), scrolling (wheel, keys, scrollbar drags), layout of every
/// layout root under `root`, widgets, world transforms, pointer interaction, focus and
/// keyboard, text fields, the actions event handlers queued with afterEvents(), then the
/// bindings again (what the events changed: a clicked checkbox writes its State, a State
/// set in a handler updates its widgets). A layout root is a LayoutContainer whose parent is not one (or
/// that is Floating): each window, popup and free-standing panel is laid out without being
/// named. Each root is sized like updateLayout() does with the renderer's viewport as the
/// available space: by its LayoutItem (fit = its content, grow = the viewport), or the
/// whole viewport without one (a screen-filling root). makeWindow() gives windows a
/// LayoutItem, so they fit their content.
///
/// Several windows: with a window system (setWindowSystem), every NativeWindow entity gets
/// an OS window of its own; update() handles each window with its own pointer, focus,
/// scrolling and viewport (`root` is the main window's scene), and draw() draws each into
/// its window. A window's close button emits CloseRequested (WindowButton) on its entity.
/// A NativeWindow with Modal is application-modal: while it is shown the other windows take
/// no pointer or key input (a press there brings it to the front), and when it goes the
/// main window gets the focus back.
///
/// Widgets and templates are steps of the frame for a program that links them (plum_ecs, or
/// plum_widgets and plum_templates); one that links plum_ui_core alone writes the same and
/// gets the rest of the steps, in the same order.
///
/// Fonts and images by path still need registerFontAssets() / registerImageAssets(),
/// which take the asset caches.
class UiSystem;

#if PLUM_DEV_TOOLS
/// Dev tools (plum/dev) hook into a UiSystem through this; it exists only in builds with
/// PLUM_DEV_TOOLS, so a build without them has no hook and no call to one. Applications use
/// plum/dev/dev_mode.hpp, not this.
class DevHooks {
 public:
  virtual ~DevHooks() = default;
  /// At the start of UiSystem::update: the input the application's UI gets this frame (dev
  /// tools may keep the pointer or the keys for themselves: the Inspector as a window inside
  /// the page). `input`'s events stay valid for the update.
  virtual UiInput beforeUpdate(UiSystem& ui, flecs::entity root, const UiInput& input) = 0;
  /// At the end of UiSystem::update, with its arguments (the input as passed to update).
  virtual void afterUpdate(UiSystem& ui, flecs::entity root, const UiInput& input, IRenderer& renderer) = 0;
  /// In UiSystem::update, for each native window: the pointer its scene gets this frame
  /// (dev tools may keep it: the Inspector's select mode). After beforeUpdate.
  virtual PointerState windowPointer(UiSystem& /*ui*/, flecs::entity /*window*/, const PointerState& pointer) {
    return pointer;
  }
  /// The same for each native window's key and text events, before its windowPointer. What it
  /// returns has to stay valid for the update.
  virtual std::span<const InputEvent> windowEvents(UiSystem& /*ui*/, flecs::entity /*window*/,
                                                   std::span<const InputEvent> events) {
    return events;
  }
  /// In UiSystem::update, for each window that is not behind a modal one: the pointer's shape
  /// where the pointer is on something of the dev tools (or they keep it); nullopt: the
  /// application's.
  [[nodiscard]] virtual std::optional<PointerShape> pointerShape(flecs::entity /*window*/) const { return std::nullopt; }
  /// At the end of UiSystem::draw (the main window's surface is current again).
  virtual void afterDraw(UiSystem& ui, flecs::entity root, IRenderer& renderer) = 0;
};
#endif

/// Which windows a UiSystem's screen-reader connection serves (setAccessibility).
enum class AccessWindows : std::uint8_t {
  All,          // the main window (`root` of update()) and every native window
  NativeOnly,   // only native windows: a second UiSystem whose root is not the main window's scene
};

namespace detail {
class NativeWindowHost;  // the OS windows of NativeWindow entities
class UiTextureHost;     // the textures of UiTexture entities
/// What each window keeps of its input between frames.
struct WindowInput {
  bool primaryWasDown{false};  // for telling whether this frame's input can have run handlers
  TouchInteraction touch;
  ContextClicks contextClicks;
  PointerInteraction pointer;
  FocusManager focus;
  ScrollInteraction scrolling;
  // Input methods: whether the window has them on, and the entity whose text it composes.
  std::optional<bool> textInput;  // unset: not told yet
  bool passwordInput{false};
  // What the window asks when a finger lifts, and the root it looks in.
  std::shared_ptr<const TextInputPicker> textPicker;
  flecs::entity pickedRoot;
  std::shared_ptr<bool> fingerSpent;  // TouchInteraction::spent(), for the picker
  flecs::entity composing;
  PointerShape shape{PointerShape::Arrow};
};
}  // namespace detail

/// The UI of a world: input, layout, widgets and drawing, once per frame. It and the world belong
/// to one thread, the UI thread; others hand work over with uiPoster().
class UiSystem {
 public:
  /// Registers the scene, interaction, layout, focus, text field (with `clipboard`; null:
  /// no copy and paste), scroll, animation, binding and UI-thread components, and those of the
  /// widgets and templates if the program links them.
  explicit UiSystem(flecs::world& world, IClipboard* clipboard = nullptr);
  ~UiSystem();
  UiSystem(UiSystem&&) noexcept;
  UiSystem& operator=(UiSystem&&) noexcept;

  /// One frame of UI state, before draw(). Code that reacts to the frame (reads layout
  /// rects, hover, focus) goes between update() and draw(). What event handlers change
  /// (a tab selected, a page shown, a label's text) is laid out within the same update,
  /// so draw() never shows a frame with a stale layout.
  void update(flecs::entity root, const UiInput& input, IRenderer& renderer);
  /// Submits everything under `root` (between IRenderer::beginFrame and endFrame), each
  /// native window's scene into its window and each UiTexture's into its texture.
  void draw(flecs::entity root, IRenderer& renderer);

  /// Native windows (NativeWindow entities become OS windows): `system` makes them, `main`
  /// is the main window (their owner). Without a window system, or where it makes no windows
  /// (a browser page), they are windows inside the main one; those are made of widgets, so
  /// without plum_widgets they are not shown there.
  void setWindowSystem(IWindowSystem* system, IWindow* main) {
    system_ = system;
    mainWindow_ = main;
  }
  /// The OS window of a NativeWindow entity (null: none, or not made yet).
  [[nodiscard]] IWindow* nativeWindow(flecs::entity entity) const;
  /// The renderer surface a NativeWindow entity is drawn into (nullopt: no OS window yet).
  [[nodiscard]] std::optional<SurfaceId> nativeSurface(flecs::entity entity) const;
  /// The focus of a NativeWindow entity's window or a UiTexture (null: none).
  [[nodiscard]] FocusManager* focus(flecs::entity window);

  /// Input for the scene of a UiTexture, for the next update(): call it before each one while
  /// there is any. Positions are in the texture's logical pixels, whatever way the program
  /// found them (pointerOn(), a ray into a game's world). Without a call the pointer is
  /// outside and its buttons are up. `events`: the keys and text it gets; the program decides
  /// when they are the texture's and not the window's.
  void sendInput(flecs::entity texture, PointerState pointer, std::span<const InputEvent> events = {});
  /// `pointer`, in the window of `shown`, as the UiTexture that `shown` (ShowsUiTexture, with
  /// Interactive) shows gets it: positions on the texture (pointOnTexture()); inside where
  /// nothing covers `shown`; presses made on it, with their release wherever that is; wheel
  /// steps, right and middle presses and dropped files on it. Call it before update(), with
  /// the pointer that update() gets.
  [[nodiscard]] PointerState pointerOn(flecs::entity shown, const PointerState& pointer) const;
  /// The same for a UiTexture that the program shows itself, on a mesh in its world: `find`
  /// gives where a point of the window meets the texture, in the texture's logical pixels
  /// (texture coordinate times UiTexture::size), or nullopt where it does not or something
  /// covers it. `pointer`: the main window's, as update() gets it.
  [[nodiscard]] PointerState pointerOnMesh(flecs::entity texture, const PointerState& pointer,
                                           const std::function<std::optional<glm::vec2>(glm::vec2)>& find) const;
  /// What a UiTexture is drawn into, and its image (nullopt: not made yet).
  [[nodiscard]] std::optional<TextureSurface> textureSurface(flecs::entity texture) const;

  /// Whether the pointer is the UI's and not that of the program behind it (a game's camera):
  /// it is over a window or a control of the main window's scene, a press begun there is
  /// held, or a modal is open. False while a press begun beside the UI is held.
  [[nodiscard]] bool wantsPointer(flecs::entity root, const PointerState& pointer) const;
  /// Whether the main window's focus is where text is typed: keys are not the program's then.
  [[nodiscard]] bool wantsText() const;
  /// The shape the pointer has over the main window's scene as of the last update()
  /// (PointerCursor). UiSystem gives it to the window itself; a program that owns the window
  /// sets it while wantsPointer().
  [[nodiscard]] PointerShape pointerShape() const { return main_.shape; }

  /// For on-demand frames: the seconds until the UI needs its next frame (0: right away,
  /// infinity: only on input), from what this update saw moving (see requestFrame()), or 0
  /// when a State changed after the bindings ran (code between update() and draw()).
  /// Forgets the requests. Pass it on: `app.requestFrameIn(ui.nextFrameIn(world))`.
  [[nodiscard]] static float nextFrameIn(const flecs::world& world);

  /// Connects screen readers (null: none). While `access` is active, update() applies
  /// its requests with the frame's input and sends the changed parts of the accessibility
  /// tree at its end; while no screen reader is connected nothing is built.
  /// With AccessWindows::NativeOnly the main window's tree is left alone (another UiSystem
  /// sends it) and only native windows get connections (IAccessibility::forWindow).
  void setAccessibility(IAccessibility* access, AccessWindows windows = AccessWindows::All) {
    access_ = access;
    accessMain_ = windows == AccessWindows::All;
  }
  [[nodiscard]] IAccessibility* accessibility() const { return access_; }
  /// What setWindowSystem() was given (null: none).
  [[nodiscard]] IWindowSystem* windowSystem() const { return system_; }
  [[nodiscard]] IWindow* mainWindow() const { return mainWindow_; }

  /// The system's file dialogs (null: none; `dialogs` outlives this): their results then
  /// arrive at the start of update() like everything posted (UiPoster).
  void setFileDialogs(IFileDialogs* dialogs);
  [[nodiscard]] IFileDialogs* fileDialogs() const { return dialogs_; }

  /// Opens the addresses of links (Link, TextSpan::url) that no handler of LinkOpened took
  /// (null: they only warn; `opener` outlives this).
  void setUrlOpener(IUrlOpener* opener) { opener_ = opener; }

  /// The system's menu bar (null: none; `menu` outlives this). Where there is one (macOS) it
  /// shows the MenuBar of the window with the keyboard, whose entity is Hidden then; elsewhere
  /// every MenuBar is in its window.
  void setSystemMenu(ISystemMenu* menu) { menu_ = menu; }
  [[nodiscard]] ISystemMenu* systemMenu() const { return menu_; }

  /// Keeps settings and view state between runs in `store` (null: none). Each update then
  /// restores Persist entities new since the last one (before layout; saved scroll offsets
  /// once their content is laid out, see Persist), and ends by saving the view state of
  /// Persist entities and the main window (under `mainWindowKey`, if not empty: its
  /// position and size, see restoredWindowConfig), the persistent States that changed
  /// (SettingsStore::sync), and writing the store once its backend's delay has passed
  /// (SettingsStore::flushIfDue with the update's `seconds`, asking for the frame that
  /// writes, so an idle on-demand loop still saves).
  void setSettings(SettingsStore* store, std::string mainWindowKey = {}) {
    settings_ = store;
    mainWindowKey_ = std::move(mainWindowKey);
  }
  [[nodiscard]] SettingsStore* settings() const { return settings_; }

  /// The main window's.
  [[nodiscard]] PointerInteraction& pointer() { return main_.pointer; }
  [[nodiscard]] FocusManager& focus() { return main_.focus; }
  [[nodiscard]] ScrollInteraction& scrolling() { return main_.scrolling; }

 private:
  // One window in this frame.
  struct Frame {
    flecs::entity root;
    detail::WindowInput* input;
    IWindow* window;  // null: unknown (the main one, without a window system)
    PointerState pointer;
    std::span<const InputEvent> events;
    std::span<const Gamepad> gamepads;
    std::vector<InputEvent> withoutEscape;
    bool rawEvents{false};  // the window had key or text events
    bool blocked{false};    // behind an application-modal window
    bool rawDown{false};    // its button, held or not (the blocked pointer shows none)
  };
  // The steps of update(), in their order (syncNativeWindows after the first; layout before
  // applyAccessRequests, and again after endInput when something changed).
  void updateWorldState(flecs::entity root, double seconds, IRenderer& renderer);
  // Changed templates to their instances, then the behaviors of new and changed ones; whether
  // there were any (false without templates).
  bool updateTemplates(const flecs::world& world) const;
  [[nodiscard]] std::vector<Frame> windowFrames(flecs::entity root, const UiInput& input, IRenderer& renderer);
  void filterInput(Frame& frame, const flecs::world& world, double seconds);  // then the window scrolls
  bool applyAccessRequests(flecs::entity root);
  // The system's menu bar: which MenuBar it shows (before layout), and what it is sent.
  void placeMenus(const std::vector<Frame>& frames, const flecs::world& world) const;
  void sendMenus(const flecs::world& world, IWindow* window) const;
  // The input state of the window or texture that `entity` is in.
  [[nodiscard]] const detail::WindowInput& inputOf(flecs::entity entity) const;
  static void deliverInput(std::vector<Frame>& frames, const flecs::world& world, double seconds, IRenderer& renderer);
  static bool endInput(std::vector<Frame>& frames);
  static void placeFollowers(const flecs::world& world);
  static void updateTextInput(std::vector<Frame>& frames);
  void updatePointerShape(std::vector<Frame>& frames) const;
  [[nodiscard]] bool accessConnected() const;
  void sendAccessTrees(flecs::entity root, IRenderer& renderer);
  void saveSettings(const flecs::world& world, double seconds);
  // Dev tools' own layout roots, if any (setDevRoots).
  void addDevRoots(std::vector<flecs::entity>& roots) const;
  // NativeWindow entities get and keep their window: an OS window, or where none can be made
  // a window inside the main one.
  void syncNativeWindows(flecs::entity root, IRenderer& renderer);
  // Lays out the roots that are marked dirty or new, after comparing every laid-out
  // entity's layout inputs with its components when `detect` (detectLayoutChanges: the
  // costly part). Returns how many roots it laid out.
  int layOutChangedRoots(std::span<const flecs::entity> windows, IRenderer& renderer, bool detect);
  // Layout, then widgets, repeated while the widgets change layout inputs (new parts and
  // labels mark their root, so the repeats need no detection); then world transforms.
  // Without `always` it does nothing when no layout input changed.
  void layOutAndPlaceWidgets(std::span<const flecs::entity> windows, IRenderer& renderer, bool always);

  detail::LinkedModules modules_;  // their steps run at the places update() names
  flecs::query<const LayoutContainer> containers_;
  detail::WindowInput main_;
  IFileDialogs* dialogs_{nullptr};
  ISystemMenu* menu_{nullptr};
  IUrlOpener* opener_{nullptr};
  UiPoster poster_;  // the world's
  IWindowSystem* system_{nullptr};
  IWindow* mainWindow_{nullptr};
  std::unique_ptr<detail::NativeWindowHost> natives_;
  std::unique_ptr<detail::UiTextureHost> textures_;
  IAccessibility* access_{nullptr};
  AccessTreeSender accessTree_;
  SettingsStore* settings_{nullptr};
  std::string mainWindowKey_;
  std::uint32_t raises_{0};            // WindowViewport::raised of the window last raised
  flecs::entity_t focusedNative_{0};  // the native window that had the focus last
  bool accessMain_{true};

#if PLUM_DEV_TOOLS
 public:
  /// Dev tools (plum/dev) install their hook here; applications use plum/dev/dev_mode.hpp.
  void setDevHooks(std::unique_ptr<DevHooks> hooks) { dev_ = std::move(hooks); }
  [[nodiscard]] DevHooks* devHooks() const { return dev_.get(); }
  /// Dev tools changed the world after update() (an Inspector edit, its undo): lays out
  /// and places widgets again, so the next draw() shows the change with its layout.
  void applyDevChanges(flecs::entity root, IRenderer& renderer);
  /// Entities outside the application's scene that are laid out with it (the Inspector's
  /// preview of a template); not drawn, not picked.
  void setDevRoots(std::vector<flecs::entity> roots) { devRoots_ = std::move(roots); }

 private:
  std::unique_ptr<DevHooks> dev_;
  std::vector<flecs::entity> devRoots_;
#endif
};

/// The layout roots under `root` (or `root` itself): LayoutContainers whose parent has no
/// LayoutContainer, or that are Floating. Hidden ones are left out.
[[nodiscard]] std::vector<flecs::entity> layoutRoots(flecs::entity root);

}  // namespace plum
