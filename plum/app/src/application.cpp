// SPDX-License-Identifier: MPL-2.0
#include "plum/app/application.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

#include "plum/core/profiling.hpp"

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#endif

namespace plum {
namespace {

// Gives a variable a value until the end of the scope, exceptions included.
template <typename T>
class SetWhile {
 public:
  SetWhile(T& variable, T value) : variable_{variable}, before_{std::exchange(variable, value)} {}
  SetWhile(const SetWhile&) = delete;
  SetWhile& operator=(const SetWhile&) = delete;
  ~SetWhile() { variable_ = before_; }

 private:
  T& variable_;
  T before_;
};

}  // namespace

double Application::steadyNow() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void Application::setClock(std::function<double()> clock) {
  clock_ = std::move(clock);
  start_ = now();
  paused_ = 0.0;
  pausedSince_.reset();
  lastIterationAt_ = -std::numeric_limits<double>::infinity();
}

double Application::seconds() const {
  const double t = now();
  const double paused = paused_ + (pausedSince_ ? t - *pausedSince_ : 0.0);
  return t - start_ - paused;
}

void Application::pausedNow() {
  if (!pausedSince_) {
    pausedSince_ = now();
  }
}

void Application::resumedNow() {
  if (pausedSince_) {
    paused_ += now() - *pausedSince_;
    pausedSince_.reset();
  }
}

void Application::requestFrameIn(double seconds) {
  nextFrameAt_ = std::min(nextFrameAt_, now() + std::max(seconds, 0.0));
}

void Application::poll() { system_ != nullptr ? system_->pollEvents() : window_->pollEvents(); }
void Application::wait(double seconds) {
  system_ != nullptr ? system_->waitEvents(seconds) : window_->waitEvents(seconds);
}
bool Application::visible() const { return system_ != nullptr ? system_->anyVisible() : window_->isVisible(); }
bool Application::readyForFrame() const {
  return system_ != nullptr ? system_->readyForFrame() : window_->readyForFrame();
}
bool Application::hadInput() const { return system_ != nullptr ? system_->hadInput() : window_->hadInput(); }
bool Application::focused() const { return system_ != nullptr ? system_->anyFocused() : window_->isFocused(); }

Application::~Application() { setWindowSystem(nullptr); }

void Application::setWindowSystem(IWindowSystem* system) {
  if (system_ != nullptr) {
    system_->setModalLoopFrame({});
  }
  system_ = system;
  if (system_ != nullptr) {
    system_->setModalLoopFrame([this] { modalLoopFrame(); });
  }
}

void Application::modalLoopFrame() {
  // Only while run() waits or polls (not inside a frame, not before or after run()).
  if (running_ == nullptr || inFrame_ || window_->shouldClose()) {
    return;
  }
  PLUM_ZONE_SCOPED_N("Frame in the OS's event loop");
  frameAfterPoll(*running_);
}

void Application::runFrame(const FrameCallback& onFrame) {
  PLUM_ZONE_SCOPED;
#if defined(__EMSCRIPTEN__)
  // Browsers stop calling a hidden page (and slow down a background one): a long gap
  // between calls was a pause, whether or not the page reports itself hidden now.
  const double t = now();
  if (!pausedSince_ && t - lastIterationAt_ > kBrowserPauseSeconds && std::isfinite(lastIterationAt_)) {
    paused_ += t - lastIterationAt_;
  }
  lastIterationAt_ = t;
#endif
  {
    PLUM_ZONE_SCOPED_N("Poll events");
    poll();
  }
  frameAfterPoll(onFrame);
}

void Application::frameAfterPoll(const FrameCallback& onFrame) {
  // Nothing to show (minimized window, hidden page): no update, no rendering.
  if (!visible()) {
    pausedNow();
    ++skippedFrames_;
    return;
  }
  resumedNow();
  if (onDemand_) {
    if (hadInput()) {
      settle_ = kSettleFrames;
    }
    if (settle_ == 0 && now() < nextFrameAt_) {
      ++idleFrames_;  // nothing changed and nothing is due: no update, no rendering
      return;
    }
    settle_ = std::max(settle_ - 1, 0);
    nextFrameAt_ = std::numeric_limits<double>::infinity();  // the frame asks for the next one
  }
  lastFrameAt_ = now();
  const SetWhile inFrame{inFrame_, true};
  renderer_->beginFrame(window_->framebufferSize(), window_->contentScale());
  if (onFrame) {
    PLUM_ZONE_SCOPED_N("Frame callback");
    onFrame(*renderer_);
  }
  renderer_->endFrame();
  ++drawnFrames_;
  PLUM_FRAME_MARK;
}

void Application::run(const FrameCallback& onFrame) {
#if defined(__EMSCRIPTEN__)
  // A web page cannot block in a loop: the browser calls us once per animation frame.
  // With simulate_infinite_loop the call never returns, so the caller's stack (and the
  // objects on it) stay alive while the page runs.
  struct Loop {
    Application* app;
    const FrameCallback* onFrame;
  };
  static Loop loop;
  loop = {this, &onFrame};
  emscripten_set_main_loop_arg(
      [](void* arg) {
        auto* l = static_cast<Loop*>(arg);
        l->app->runFrame(*l->onFrame);
      },
      &loop, 0, true);
#else
  const SetWhile running{running_, &onFrame};
  while (!window_->shouldClose()) {
    if (!visible()) {
      // Paused: sleep until something happens (restoring the window is an event) instead
      // of spinning; the timeout keeps shouldClose() and visibility checks going.
      PLUM_ZONE_SCOPED_N("Paused (window invisible)");
      pausedNow();
      wait(kPausedWaitSeconds);
      poll();
      ++skippedFrames_;
      continue;
    }
    // Where presenting does not wait for the screen: until it has taken the last picture. Input
    // does not end this, as it does not end waiting for vsync. Before the limit's wait, which
    // the screen's answer would end.
    while (!readyForFrame()) {
      const double wait = lastFrameAt_ + kFrameWaitSeconds - now();
      if (wait <= 0.0) {
        break;  // nobody sees the window, or the screen is slow
      }
      PLUM_ZONE_SCOPED_N("Waiting for the screen");
      this->wait(wait);
    }
    // Frame rate limit: not sooner than 1/limit after the last frame (input wakes it).
    const double limit = focused() ? maxFrameRate_ : maxUnfocusedFrameRate_;
    if (limit > 0.0) {
      const double wait = lastFrameAt_ + (1.0 / limit) - now();
      if (wait > 0.0) {
        PLUM_ZONE_SCOPED_N("Frame rate limit");
        this->wait(wait);
      }
    }
    if (onDemand_ && settle_ == 0) {
      // Idle: sleep until input arrives or the next requested frame is due.
      const double wait = nextFrameAt_ - now();
      if (wait > 0.0) {
        PLUM_ZONE_SCOPED_N("Idle (on demand)");
        this->wait(std::min(wait, kIdleWaitSeconds));
      }
    }
    runFrame(onFrame);
  }
#endif
}

}  // namespace plum
