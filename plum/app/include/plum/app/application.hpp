// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <functional>
#include <limits>
#include <optional>

#include <fruit/fruit.h>

#include "plum/platform/window.hpp"
#include "plum/render/renderer.hpp"

namespace plum {

/// The main loop. Everything it needs is injected, so tests can swap in mocks.
class Application {
 public:
  /// Called once per frame between beginFrame() and endFrame(), to submit draws.
  using FrameCallback = std::function<void(IRenderer&)>;

  INJECT(Application(IWindow* window, IRenderer* renderer))
      : window_(window), renderer_(renderer), start_(steadyNow()) {}
  ~Application();
  Application(const Application&) = delete;
  Application& operator=(const Application&) = delete;

  /// Runs until the window closes. In a browser (Emscripten) the browser drives the frames
  /// and this call does not return. While the window is not visible (minimized; in a
  /// browser: the page is hidden) it pauses: no frames, the desktop loop sleeps in
  /// IWindow::waitEvents() instead of spinning. Wall-clock time keeps passing meanwhile;
  /// seconds() does not.
  void run(const FrameCallback& onFrame = {});
  /// One iteration of the loop: poll events, begin the frame, onFrame, end the frame.
  /// Skipped (after polling) while the window is not visible, and in on-demand mode when
  /// no frame is due.
  void runFrame(const FrameCallback& onFrame);

  /// On-demand frames (off by default: a frame every display refresh). When on, a frame is
  /// drawn only when the window had input (IWindow::hadInput), for a few frames after
  /// that (kSettleFrames: widgets that react a frame later settle), and when requested
  /// with requestFrameIn(). Otherwise the desktop loop sleeps in IWindow::waitEvents() and
  /// a browser frame does nothing, so an idle UI costs (almost) no CPU and no GPU.
  /// Programs with several windows (dialogs, tool panels: see NativeWindow) pass the window
  /// system: the loop then polls and sleeps for all windows, draws when any of them had
  /// input, pauses only when none can be seen and limits the frame rate by whether any has
  /// the focus. The main window still ends the loop when it closes. While the OS runs an
  /// event loop of its own (macOS: a press held on a window's close button, resizing by an
  /// edge; Windows: moving and resizing, the system menu), the window system calls back and run() keeps drawing frames from there.
  void setWindowSystem(IWindowSystem* system);

  void setOnDemand(bool onDemand) { onDemand_ = onDemand; }
  [[nodiscard]] bool onDemand() const { return onDemand_; }
  /// Asks for a frame within `seconds` (0 or less: the next loop iteration; infinity:
  /// nothing). Requests are forgotten when a frame is drawn, so call it from the frame
  /// callback for what the next frame needs (UiSystem::nextFrameIn()), or from other code
  /// on the main thread that changed what is shown.
  void requestFrameIn(double seconds);

  /// Frame rate limits of the desktop loop, on top of vsync (which macOS, for one, stops
  /// applying to windows in the background or covered: the loop would then draw hundreds
  /// of frames per second). The loop sleeps (input still wakes it) for the rest of
  /// 1/limit after a frame. 0: no limit.
  void setMaxFrameRate(double focused, double unfocused) {
    maxFrameRate_ = focused;
    maxUnfocusedFrameRate_ = unfocused;
  }

  /// The application's clock: seconds since the Application was made, not counting the
  /// time it was paused (no window visible; in a browser also stretches of more than
  /// kBrowserPauseSeconds without animation frames, as in a background tab). Pass it to
  /// UiSystem::update (uiInput), so animations, caret blinking and delays continue where
  /// they were after a pause instead of jumping ahead.
  [[nodiscard]] double seconds() const;
  /// Replaces the wall clock that run(), requestFrameIn() and seconds() read (monotonic
  /// seconds); for tests. seconds() counts from this call.
  void setClock(std::function<double()> clock);

  /// Frames skipped so far because the window was not visible.
  [[nodiscard]] std::uint64_t skippedFrames() const { return skippedFrames_; }
  /// Frames drawn so far, and loop iterations in on-demand mode that drew nothing.
  [[nodiscard]] std::uint64_t drawnFrames() const { return drawnFrames_; }
  [[nodiscard]] std::uint64_t idleFrames() const { return idleFrames_; }

  /// How long the paused desktop loop sleeps at most before checking again.
  static constexpr double kPausedWaitSeconds = 0.25;
  /// Frames drawn after input in on-demand mode.
  static constexpr int kSettleFrames = 3;
  /// The longest an idle on-demand desktop loop sleeps before checking again.
  static constexpr double kIdleWaitSeconds = 1.0;
  /// Default frame rate limits (see setMaxFrameRate): 120 Hz displays get every frame;
  /// a window without focus is drawn at most 30 times a second.
  static constexpr double kMaxFrameRate = 120.0;
  static constexpr double kMaxUnfocusedFrameRate = 30.0;
  /// How long after a frame the desktop loop waits at most for the screen to take it, where
  /// presenting does not (Wayland, IWindow::readyForFrame): a window nobody sees gets no more
  /// than 20 frames a second, even before the compositor says that it is hidden.
  static constexpr double kFrameWaitSeconds = 0.05;
  /// In a browser, a gap this long between animation frames counts as a pause (browsers
  /// stop calling a hidden page; the desktop loop sees the window's visibility instead).
  static constexpr double kBrowserPauseSeconds = 0.5;

 private:
  [[nodiscard]] static double steadyNow();
  [[nodiscard]] double now() const { return clock_ ? clock_() : steadyNow(); }
  void pausedNow();   // the loop found nothing visible
  void resumedNow();  // a frame is drawn: a pause before it ends

  // The part of runFrame() after polling; also the frame inside the OS's own event loops.
  void frameAfterPoll(const FrameCallback& onFrame);
  void modalLoopFrame();

  void poll();
  void wait(double seconds);
  [[nodiscard]] bool visible() const;
  [[nodiscard]] bool readyForFrame() const;
  [[nodiscard]] bool hadInput() const;
  [[nodiscard]] bool focused() const;

  IWindow* window_;
  IRenderer* renderer_;
  IWindowSystem* system_{nullptr};
  std::uint64_t skippedFrames_{0};
  std::uint64_t drawnFrames_{0};
  std::uint64_t idleFrames_{0};
  bool onDemand_{false};
  int settle_{kSettleFrames};  // the first frames are drawn
  double nextFrameAt_{-std::numeric_limits<double>::infinity()};
  double maxFrameRate_{kMaxFrameRate};
  double maxUnfocusedFrameRate_{kMaxUnfocusedFrameRate};
  double lastFrameAt_{-std::numeric_limits<double>::infinity()};
  std::function<double()> clock_;
  double start_;                       // now() when seconds() was 0
  double paused_{0.0};                 // seconds paused before the current pause
  std::optional<double> pausedSince_;  // the current pause's start
  double lastIterationAt_{-std::numeric_limits<double>::infinity()};  // browser: the last call
  const FrameCallback* running_{nullptr};  // run()'s callback, while it runs
  bool inFrame_{false};
};

}  // namespace plum
