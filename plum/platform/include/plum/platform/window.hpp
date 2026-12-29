// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "plum/platform/gamepad.hpp"
#include "plum/platform/input.hpp"

namespace plum {

class IWindow;

/// Window size in logical pixels (see IWindow::contentScale()).
struct WindowConfig {
  std::string title{"PLUM"};
  int width{1280};
  int height{720};
  bool visible{true};  // false: a hidden window (rendering without showing anything)
  /// Top-left of the content area in screen coordinates (see IWindow::screenPosition());
  /// unset: where the window system puts new windows.
  std::optional<glm::vec2> position{};
  bool resizable{true};
  bool decorated{true};  // title bar and border from the window system
  bool floating{false};  // stays above other windows (tool panels)
  /// Opens maximized (filling the work area; `width`/`height` and `position` are the size
  /// and place it returns to) or in full screen (macOS: a Space of its own; elsewhere the
  /// whole monitor it opens on). Ignored where windows cannot do it (a browser).
  bool maximized{false};
  bool fullscreen{false};
  /// The window this one belongs to: it stays above it and moves to the background and
  /// minimizes with it (tool panels, dialogs). Ignored in a browser; on X11 the window
  /// manager decides what it means.
  const IWindow* owner{nullptr};
  /// With a `position`: the window, frame included, is kept inside the work area of the
  /// monitor showing most of it (else the primary monitor), and made smaller if it does not
  /// fit, so a window restored on a changed setup (a monitor unplugged) can be reached.
  /// Also without a `position`: whether moveOntoScreen() moves the window later.
  bool keepOnScreen{true};
  /// The program's name for the desktop, the same in every version (plum_program's ID in
  /// CMake, PLUM_APP_ID in the code). Linux: the windows' class (X11) or application ID
  /// (Wayland), by which the desktop finds
  /// the program's .desktop file and icon. Windows made without one take the last one given,
  /// so setting it for the main window is enough; without any the class is the title.
  std::string applicationId{};
};

/// A display, in screen coordinates (see IWindow::screenPosition()).
struct Monitor {
  std::string name;
  glm::vec2 position{0.0F};  // top-left
  glm::vec2 size{0.0F};
  /// The part windows should use: without the menu bar, Dock or task bar.
  glm::vec2 workPosition{0.0F};
  glm::vec2 workSize{0.0F};
  float contentScale{1.0F};  // physical pixels per logical pixel
  bool primary{false};       // the main display (menu bar, task bar)
};

/// A rectangle in screen coordinates.
struct ScreenRect {
  glm::vec2 position{0.0F};
  glm::vec2 size{0.0F};

  friend bool operator==(const ScreenRect&, const ScreenRect&) = default;
};

/// `rect` moved (and made smaller if it does not fit) into the work area of the monitor
/// whose work area it overlaps most; when it overlaps none, the primary monitor's (else
/// the first's). Unchanged without monitors. A window lying across two monitors is moved
/// onto the one showing most of it.
[[nodiscard]] inline ScreenRect keepOnScreen(ScreenRect rect, std::span<const Monitor> monitors) {
  if (monitors.empty()) {
    return rect;
  }
  const Monitor* best = nullptr;
  float bestArea = 0.0F;
  for (const Monitor& monitor : monitors) {
    const glm::vec2 low = glm::max(rect.position, monitor.workPosition);
    const glm::vec2 high = glm::min(rect.position + rect.size, monitor.workPosition + monitor.workSize);
    const glm::vec2 overlap = glm::max(high - low, glm::vec2{0.0F});
    if (overlap.x * overlap.y > bestArea) {
      bestArea = overlap.x * overlap.y;
      best = &monitor;
    }
  }
  if (best == nullptr) {
    best = &monitors.front();
    for (const Monitor& monitor : monitors) {
      if (monitor.primary) {
        best = &monitor;
        break;
      }
    }
  }
  ScreenRect kept;
  kept.size = glm::min(rect.size, best->workSize);
  kept.position = glm::clamp(rect.position, best->workPosition, best->workPosition + best->workSize - kept.size);
  return kept;
}

/// Whether enough of a title bar at `title` (screen coordinates) to take hold of lies in some
/// monitor's work area: half its height, over a width of at least its height. True without
/// monitors and for an empty rectangle: nothing known.
[[nodiscard]] inline bool titleBarInReach(const ScreenRect& title, std::span<const Monitor> monitors) {
  if (monitors.empty() || title.size.x <= 0.0F || title.size.y <= 0.0F) {
    return true;
  }
  const glm::vec2 needed{glm::min(title.size.x, title.size.y), title.size.y * 0.5F};
  for (const Monitor& monitor : monitors) {
    const glm::vec2 low = glm::max(title.position, monitor.workPosition);
    const glm::vec2 high = glm::min(title.position + title.size, monitor.workPosition + monitor.workSize);
    if (high.x - low.x >= needed.x && high.y - low.y >= needed.y) {
      return true;
    }
  }
  return false;
}

struct FramebufferSize {
  int width{};
  int height{};

  friend bool operator==(const FramebufferSize&, const FramebufferSize&) = default;
};

/// A change of the primary button, with the pointer position at that moment.
struct PointerButtonEvent {
  bool down{false};
  glm::vec2 position{0.0F};  // logical pixels
  KeyModifiers modifiers{};  // held at that moment (Ctrl+click on a Mac asks for a context menu)
  bool cancelled{false};     // a release that was none of the user's: the system took the finger away
};

/// Files and folders the user dragged from another program and dropped on the window.
struct FileDrop {
  std::vector<std::filesystem::path> paths;
  glm::vec2 position{0.0F};  // where they were dropped, logical pixels
};

/// Pointer (mouse) state, sampled once per frame by pollEvents().
struct PointerState {
  glm::vec2 position{0.0F};  // logical pixels, origin top-left, y down (the UI's space)
  bool primaryDown{false};   // left mouse button
  bool middleDown{false};    // middle mouse button (the wheel pressed); its changes: middleEvents
  bool inside{false};        // cursor is over the window
  /// The pointer is a finger (web): the primary button is down while it touches, and `position`
  /// stays where it left. UiSystem makes taps, drags and scrolling of it (TouchInteraction).
  bool touch{false};
  /// Where a second finger touches while the first one is down (web). UiSystem makes `pinch` and
  /// `wheel` of what the two do; the first one's press ends as cancelled.
  std::optional<glm::vec2> secondFinger{};
  /// Mouse wheel / touchpad scrolling during the last pollEvents(), in wheel steps
  /// (touchpads give fractions). y > 0: scrolled up (away from the user); x > 0: right.
  /// Shift+wheel arrives as x.
  glm::vec2 wheel{0.0F};
  /// Zooming by two fingers during the last pollEvents(), in wheel steps: > 0 apart, by 1.25
  /// times as far a step. A canvas under them gets it as WheelTurned with Ctrl; nothing else
  /// takes it.
  float pinch{0.0F};
  /// Where the primary button went down, if it went down during the last pollEvents().
  /// `position` is sampled once per frame, so a fast press-and-move has already left the
  /// pressed spot by then; picking a press uses this instead (see pressPoint()).
  std::optional<glm::vec2> pressPosition{};

  /// Every primary-button change during the last pollEvents(), in order (a click shorter
  /// than a frame appears as a press and a release here while `primaryDown` is false).
  /// Empty when the state was built by hand; see buttonTransitions().
  std::vector<PointerButtonEvent> buttonEvents{};
  /// Where the secondary (right) button went down during the last pollEvents(), in order
  /// (logical pixels). Context menus open on these.
  std::vector<glm::vec2> secondaryPresses{};
  /// Every change of the middle button during the last pollEvents(), in order.
  std::vector<PointerButtonEvent> middleEvents{};
  /// Files dropped on the window during the last pollEvents(), one entry per drop. What is
  /// dragged is not known before (GLFW reports the drop only). In a browser the paths are
  /// copies in the page's own file system, a folder of its own per drop.
  std::vector<FileDrop> fileDrops{};
  /// Keyboard modifiers held when the pointer was sampled (Shift+click, Ctrl+click...).
  KeyModifiers modifiers{};

  /// The spot a press this frame should act on: pressPosition, else position.
  [[nodiscard]] glm::vec2 pressPoint() const { return pressPosition.value_or(position); }
};

/// The button changes to act on this frame: `buttonEvents` when there are any, otherwise
/// the change from `wasDown` to `primaryDown` (a press at pressPoint(), or a release at
/// `position`), so hand-built states keep working.
[[nodiscard]] inline std::vector<PointerButtonEvent> buttonTransitions(const PointerState& pointer,
                                                                       bool wasDown) {
  if (!pointer.buttonEvents.empty()) {
    return pointer.buttonEvents;
  }
  if (pointer.primaryDown && !wasDown) {
    return {{true, pointer.pressPoint(), pointer.modifiers}};
  }
  if (!pointer.primaryDown && wasDown) {
    return {{false, pointer.position, pointer.modifiers}};
  }
  return {};
}

/// Where text is being typed: the caret's upright rectangle in logical pixels of the window.
/// Input methods open their candidate list next to it.
struct TextInputArea {
  glm::vec2 position{0.0F};
  glm::vec2 size{0.0F};

  friend bool operator==(const TextInputArea&, const TextInputArea&) = default;
};

/// What is typed at a place.
enum class TextInputKind : std::uint8_t {
  None,
  Text,
  Password,
};

/// What a tap at a point (logical pixels of the window) would let the user type.
using TextInputPicker = std::function<TextInputKind(glm::vec2)>;

/// What the mouse pointer looks like, as the system draws it. The Resize shapes name the
/// direction of their arrows; ResizeDownRight is the one for a bottom-right corner.
enum class PointerShape : std::uint8_t {
  Arrow,
  Hand,  // over a link
  Text,  // over text to select or edit
  Crosshair,
  Move,
  NotAllowed,
  ResizeHorizontal,
  ResizeDownRight,
  ResizeVertical,
  ResizeDownLeft,
};

/// Which window system a NativeWindowHandle is of.
enum class NativeWindowKind : std::uint8_t {
  Default,  // the platform's; X11 on Linux
  Wayland,
};

/// Opaque handles the renderer needs to attach to a window.
struct NativeWindowHandle {
  void* window{};   // X11 Window / wl_surface* / HWND / NSWindow*
  void* display{};  // X11 Display* / wl_display*, null on other platforms
  NativeWindowKind kind{NativeWindowKind::Default};
};

/// A window. It belongs to the UI thread, the one that main() runs on (macOS asks for that); only
/// wake() may be called from others.
class IWindow {
 public:
  virtual ~IWindow() = default;

  /// Processes window-system events. Replaces the input events of the previous call.
  virtual void pollEvents() = 0;
  /// Key, text and gamepad events received by the last pollEvents(), in order.
  [[nodiscard]] virtual std::span<const InputEvent> inputEvents() const = 0;
  /// The connected gamepads at the last pollEvents(), dead zones applied. All at rest while
  /// the window does not have the keyboard focus, and what is held when it gets it stays so
  /// until it is let go.
  [[nodiscard]] virtual std::span<const Gamepad> gamepads() const { return {}; }
  /// Whether the last pollEvents() received anything that may change what the UI shows:
  /// keys, text, buttons, the wheel, pointer motion, gamepads, the pointer entering or leaving, a
  /// resize, focus or a request from the window system to redraw. On-demand frames
  /// (Application::setOnDemand) draw when this is true.
  [[nodiscard]] virtual bool hadInput() const = 0;
  /// Whether the window may have lost what it showed since the last call (the window
  /// system asked for a redraw: exposed, restored, resized), and clears that. The renderer
  /// keeps the window's content while nothing changes (no copy, no GPU frame), so it asks
  /// this to know when it must present again anyway.
  virtual bool takeContentLost() = 0;
  [[nodiscard]] virtual bool shouldClose() const = 0;
  /// Whether anything of the window can be seen: false while it is minimized (or has no
  /// drawable area), on Wayland while the compositor says that nobody sees it (covered, on
  /// another workspace) and, in a browser, while the page is hidden (another tab, a
  /// minimized browser). The Application skips frames then.
  [[nodiscard]] virtual bool isVisible() const = 0;
  /// The renderer calls it just before it presents a picture into the window.
  virtual void beforePresent() {}
  /// Whether it is time for the program's next frame. False on Wayland from presenting until the
  /// screen has taken the picture, of any window: presenting does not wait for the screen there,
  /// as that never ends for a window nobody sees. Always true where presenting waits. It
  /// may stay false for ever, so wait for it with a limit (Application does), in waitEvents().
  [[nodiscard]] virtual bool readyForFrame() const { return true; }
  /// Whether the window has the keyboard focus (in a browser: always true).
  [[nodiscard]] virtual bool isFocused() const = 0;
  /// Sleeps until a window-system event arrives (e.g. the window is restored) or
  /// `timeoutSeconds` passed. Gamepads send no events: while one is connected and a window has
  /// the focus it looks at them 60 times a second. Events received meanwhile are kept for the next
  /// pollEvents(). Returns at once in a browser (the browser schedules frames there).
  virtual void waitEvents(double timeoutSeconds) = 0;
  /// Ends a waitEvents() sleeping on the UI thread and makes the next pollEvents() report
  /// hadInput(), so on-demand frames draw one. Safe from any thread (UiPoster calls it
  /// after work was posted to the UI thread).
  virtual void wake() = 0;
  /// The drawable size in physical pixels.
  [[nodiscard]] virtual FramebufferSize framebufferSize() const = 0;
  /// Physical pixels per logical pixel: 1 on ordinary screens, e.g. 2 on HiDPI ones
  /// (desktop: the monitor's content scale; browser: devicePixelRatio). The environment
  /// variable PLUM_CONTENT_SCALE overrides it (to try HiDPI layouts on any screen).
  [[nodiscard]] virtual float contentScale() const = 0;
  [[nodiscard]] virtual PointerState pointer() const = 0;
  [[nodiscard]] virtual NativeWindowHandle nativeHandle() const = 0;

  /// Turns input methods on, with the caret at `area`, or off (unset: keys arrive as plain
  /// keys and characters). Off until the first call. UiSystem calls it every frame for the
  /// focused text field. Does nothing where input methods are not supported.
  virtual void setTextInput(const std::optional<TextInputArea>& /*area*/) {}
  /// A password field has the focus, with the caret at `area`, or none any more (unset): input
  /// methods stay off, but a touch screen shows its keyboard. UiSystem calls it every frame
  /// for such a field. Does nothing where there is no keyboard on the screen.
  virtual void setPasswordInput(const std::optional<TextInputArea>& /*area*/) {}
  /// Asked in the moment a finger lifts, between two updates: a phone's browser shows its keyboard
  /// only for what gets the focus then. UiSystem sets it once and keeps it alive. A window has
  /// one: while that lives, others are ignored.
  virtual void setTextInputPicker(const std::weak_ptr<const TextInputPicker>& /*picker*/) {}
  /// Drops the text being composed, without any event: whoever showed it has dealt with it.
  virtual void cancelComposition() {}

  /// The shape of the mouse pointer while it is over the window. UiSystem calls it every
  /// frame the pointer is in the window. Does nothing where there is no pointer; a shape the
  /// system lacks becomes the arrow.
  virtual void setPointerShape(PointerShape /*shape*/) {}

  // Placing and managing the window (dialogs, tool panels, tear-off tabs). Screen
  // coordinates are the window system's: logical points on macOS and in browsers, physical
  // pixels on Windows and X11; convert with toWindow()/toScreen(). A window that cannot do
  // something (a browser canvas) ignores it; the defaults are those of such a window. Where
  // windows have no place (IWindowSystem::placesWindows(), Wayland), each window's top-left
  // is (0, 0).

  /// Top-left of the content area in screen coordinates.
  [[nodiscard]] virtual glm::vec2 screenPosition() const { return glm::vec2{0.0F}; }
  virtual void setScreenPosition(glm::vec2 /*position*/) {}
  /// Sets the content size in logical pixels.
  virtual void setSize(glm::vec2 /*size*/) {}
  /// The smallest content size (logical pixels) the user can resize the window to.
  virtual void setMinimumSize(glm::vec2 /*size*/) {}
  virtual void setTitle(std::string_view /*title*/) {}
  /// Shows or hides the window (hidden windows get no input and are not drawn).
  virtual void setVisible(bool /*visible*/) {}
  /// Brings the window to the front and gives it the keyboard focus.
  virtual void focus() {}
  /// Maximized: filling the work area of its monitor (macOS: zoomed); false restores the
  /// size and place it had before. Full screen: macOS's own (a Space of its own, as with
  /// the green title-bar button), elsewhere the whole monitor the window is on. Changes
  /// that the system animates report the requested state until they are done (at most
  /// two seconds), so a request is not mistaken for the user changing it back.
  [[nodiscard]] virtual bool isMaximized() const { return false; }
  virtual void setMaximized(bool /*maximized*/) {}
  [[nodiscard]] virtual bool isFullscreen() const { return false; }
  virtual void setFullscreen(bool /*fullscreen*/) {}
  /// Whether the user asked to close the window (its close button, Cmd+W from the system
  /// menu) since the last call, and clears that. A window closes only when its owner
  /// destroys it; for the main window the Application ends instead (shouldClose()).
  virtual bool takeCloseRequest() { return false; }
  /// Asks to close the window as its close button does, from the next pollEvents() on (a
  /// menu's Quit). Nothing where there is nothing to close (a browser page).
  virtual void requestClose() {}
  /// The strip at the window's top the user takes hold of to move it, in screen coordinates:
  /// the title bar; without one the top of the content. Empty where windows have no place.
  [[nodiscard]] virtual ScreenRect titleBar() const { return {}; }
  /// Whether the user may be moving or resizing the window right now (macOS, X11: a mouse
  /// button is down anywhere; Windows: the system's own move and resize loop runs).
  [[nodiscard]] virtual bool isHeldByUser() const { return false; }
  /// Moves (and shrinks) the window into a work area, by the rule of keepOnScreen(), its
  /// frame included. Does nothing without monitors or with WindowConfig::keepOnScreen off.
  virtual void moveOntoScreen(std::span<const Monitor> /*monitors*/) {}
  /// A point in screen coordinates as a point in the window's UI space (logical pixels,
  /// origin at the content's top-left), and back.
  [[nodiscard]] virtual glm::vec2 toWindow(glm::vec2 screen) const { return screen; }
  [[nodiscard]] virtual glm::vec2 toScreen(glm::vec2 local) const { return local; }
};

/// The program's windows together: the main window (IWindow, from getWindowComponent())
/// and those made later (dialogs, tool panels). The window system delivers the input of
/// all windows at once, so a program with several windows polls and waits here. For the UI
/// thread only.
class IWindowSystem {
 public:
  virtual ~IWindowSystem() = default;

  /// Whether createWindow() makes OS windows (desktop) or not (a browser page has one
  /// canvas: in-canvas windows stand in for others there, see NativeWindow).
  [[nodiscard]] virtual bool supportsWindows() const = 0;
  /// Whether windows have a place on the screen that the program can read and set. Not on
  /// Wayland, where only the compositor knows and decides: WindowConfig::position and
  /// setScreenPosition() do nothing there and screenPosition() is (0, 0), so a point of one
  /// window says nothing about another.
  [[nodiscard]] virtual bool placesWindows() const { return supportsWindows(); }
  /// A new OS window; null where supportsWindows() is false. Destroy it before the system.
  [[nodiscard]] virtual std::unique_ptr<IWindow> createWindow(const WindowConfig& config) = 0;
  /// Processes the events of every window: each window's inputEvents(), pointer() and
  /// hadInput() then hold what it received. (IWindow::pollEvents() of any window does the
  /// same: call one of them once per frame.)
  virtual void pollEvents() = 0;
  /// Like IWindow::waitEvents(), for events of any window.
  virtual void waitEvents(double timeoutSeconds) = 0;
  /// Whether any window received input in the last poll (or was woken).
  [[nodiscard]] virtual bool hadInput() const = 0;
  /// Whether any window can be seen / has the keyboard focus.
  [[nodiscard]] virtual bool anyVisible() const = 0;
  [[nodiscard]] virtual bool anyFocused() const = 0;
  /// See IWindow::readyForFrame(), which says the same.
  [[nodiscard]] virtual bool readyForFrame() const { return true; }
  /// The cursor in screen coordinates (where it is, over a window or not).
  [[nodiscard]] virtual glm::vec2 cursorScreenPosition() const = 0;
  /// The displays (empty where the platform does not tell: a browser). The primary one is
  /// marked; work areas leave out the menu bar, Dock and task bar.
  [[nodiscard]] virtual std::vector<Monitor> monitors() const { return {}; }
  /// Called about 60 times a second while the OS keeps the thread in an event loop of its
  /// own, so pollEvents() and waitEvents() do not return (macOS: a press held on a title-bar
  /// button, resizing a window by its edge; Windows: moving and resizing a window, its
  /// system menu), after handing every window the input collected
  /// so far (as pollEvents() does). Without it the program draws nothing meanwhile.
  /// Application sets it to keep drawing; empty removes it. Default: no such loops.
  // NOLINTNEXTLINE(performance-unnecessary-value-param): implementations keep it
  virtual void setModalLoopFrame(std::function<void()> /*frame*/) {}
  /// Goes up whenever a display was connected or disconnected (see ScreenGuard).
  [[nodiscard]] virtual std::uint64_t monitorChanges() const { return 0; }
};

/// Keeps one window reachable while it is open: call update() once per frame. The window is
/// moved onto a screen (IWindow::moveOntoScreen) when the displays are others than before (not
/// when they only slept: then there are none, or fewer, for a while), or when it was
/// moved or resized and its title bar is out of reach, and never while the user still holds
/// it. One pushed partly off a screen stays where it is. UiSystem has one for the main window
/// and one per NativeWindow.
class ScreenGuard {
 public:
  /// Whether it waits for the user to let go (nothing reports that everywhere): call again
  /// soon, also without input.
  bool update(IWindow& window, const IWindowSystem& system) {
    if (!system.placesWindows() || !window.isVisible() || window.isMaximized() || window.isFullscreen()) {
      return false;  // looked at once it is an ordinary window again
    }
    const std::uint64_t changes = system.monitorChanges();
    const ScreenRect title = window.titleBar();
    if (changes == changes_ && title == title_) {
      return false;
    }
    if (window.isHeldByUser()) {
      return true;
    }
    const std::vector<Monitor> monitors = system.monitors();
    if (monitors.empty()) {
      return false;  // nothing known, or all displays asleep: looked at again when there are some
    }
    std::vector<ScreenRect> areas;
    for (const Monitor& monitor : monitors) {
      areas.push_back({.position = monitor.workPosition, .size = monitor.workSize});
    }
    const bool othersThanBefore = changes_ && changes != *changes_ && areas != areas_;
    if (othersThanBefore || !titleBarInReach(title, monitors)) {
      window.moveOntoScreen(monitors);
    }
    changes_ = changes;
    areas_ = std::move(areas);
    title_ = window.titleBar();
    return false;
  }

 private:
  std::optional<std::uint64_t> changes_;  // IWindowSystem::monitorChanges() last acted on
  std::vector<ScreenRect> areas_;         // the displays' work areas then
  std::optional<ScreenRect> title_;       // the title bar last looked at
};

}  // namespace plum
