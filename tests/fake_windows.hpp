// SPDX-License-Identifier: MPL-2.0
#pragma once

// Fake windows for UiSystem tests with several native windows: a window whose input and
// size the test sets, a window system that makes them, and a screen-reader connection that
// keeps what it was sent.

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "plum/accessibility/accessibility.hpp"
#include "plum/platform/clipboard.hpp"
#include "plum/platform/page_address.hpp"
#include "plum/platform/window.hpp"

namespace plum::testing_support {

// A clipboard of its own.
class FakeClipboard final : public plum::IClipboard {
 public:
  [[nodiscard]] std::string clipboardText() const override { return text; }
  void setClipboardText(std::string_view copied) override { text = copied; }
  std::string text;
};

// A page's address the test changes as the browser's Back button would.
class FakePageAddress final : public plum::IPageAddress {
 public:
  [[nodiscard]] std::string fragment() const override { return history.back(); }
  void go(std::string_view fragment) override {
    if (fragment != history.back()) {
      history.emplace_back(fragment);
    }
  }
  void replace(std::string_view fragment) override { history.back() = fragment; }
  void onChange(std::function<void(const std::string&)> handler) override { changed = std::move(handler); }
  void goBack() {
    history.pop_back();
    if (changed) {
      changed(history.back());
    }
  }
  std::vector<std::string> history{""};
  std::function<void(const std::string&)> changed;
};

// A window whose input and size the test sets, on a screen with `contentScale` physical
// pixels per logical one. It opens where, and maximized or full screen as, it was asked to.
class FakeWindow final : public plum::IWindow {
 public:
  explicit FakeWindow(plum::WindowConfig windowConfig, float contentScale = 2.0F,
                      std::shared_ptr<bool> destroyed = nullptr)
      : config(std::move(windowConfig)), place(config.position.value_or(glm::vec2{100, 100})), maximized(config.maximized), fullscreen(config.fullscreen), scale(contentScale), destroyed_(std::move(destroyed)) {
    setSize({static_cast<float>(config.width), static_cast<float>(config.height)});
  }
  ~FakeWindow() override {
    if (destroyed_ != nullptr) {
      *destroyed_ = true;
    }
  }
  FakeWindow(const FakeWindow&) = delete;
  FakeWindow& operator=(const FakeWindow&) = delete;

  void pollEvents() override {}
  [[nodiscard]] std::span<const plum::InputEvent> inputEvents() const override { return events; }
  // The gamepads as they are now, as the system would report them.
  void updateGamepads(std::span<const plum::Gamepad> now) {
    tracker.update(now, hasFocus);
    for (const plum::GamepadEvent& event : tracker.takeEvents()) {
      events.emplace_back(event);
    }
  }
  [[nodiscard]] std::span<const plum::Gamepad> gamepads() const override { return tracker.gamepads(); }
  [[nodiscard]] bool hadInput() const override { return !events.empty() || tracker.changed(); }
  bool takeContentLost() override { return false; }
  [[nodiscard]] bool shouldClose() const override { return closeAsked; }
  void requestClose() override { closeAsked = true; }
  [[nodiscard]] bool isVisible() const override { return visible; }
  [[nodiscard]] bool isFocused() const override { return hasFocus; }
  void waitEvents(double) override {}
  void wake() override {}
  [[nodiscard]] plum::FramebufferSize framebufferSize() const override { return size; }
  [[nodiscard]] float contentScale() const override { return scale; }
  [[nodiscard]] plum::PointerState pointer() const override { return pointerState; }
  [[nodiscard]] plum::NativeWindowHandle nativeHandle() const override { return handle; }
  [[nodiscard]] glm::vec2 screenPosition() const override { return place; }
  void setScreenPosition(glm::vec2 position) override { place = position; }
  [[nodiscard]] bool isMaximized() const override { return maximized; }
  void setMaximized(bool on) override { maximized = on; }
  [[nodiscard]] bool isFullscreen() const override { return fullscreen; }
  void setFullscreen(bool on) override { fullscreen = on; }
  // Screen units are logical pixels here (as on macOS); the main mock window maps 1:1.
  [[nodiscard]] glm::vec2 toScreen(glm::vec2 local) const override { return screenPosition() + local; }
  [[nodiscard]] glm::vec2 toWindow(glm::vec2 screen) const override { return screen - screenPosition(); }
  void setTitle(std::string_view title) override { config.title = title; }
  void setSize(glm::vec2 logical) override {
    size = {static_cast<int>(logical.x * scale), static_cast<int>(logical.y * scale)};
  }
  // Onto a monitor with another scale: as many logical pixels as before.
  void moveToScale(float newScale) {
    const glm::vec2 logical = logicalSize();
    scale = newScale;
    setSize(logical);
  }
  [[nodiscard]] glm::vec2 logicalSize() const {
    return glm::vec2{static_cast<float>(size.width), static_cast<float>(size.height)} / scale;
  }
  // A title bar above the content, no other frame.
  static constexpr float kTitleBar = 28.0F;
  [[nodiscard]] plum::ScreenRect titleBar() const override {
    return {.position = place - glm::vec2{0.0F, kTitleBar}, .size = {logicalSize().x, kTitleBar}};
  }
  [[nodiscard]] bool isHeldByUser() const override { return held; }
  void moveOntoScreen(std::span<const plum::Monitor> monitors) override {
    const glm::vec2 title{0.0F, kTitleBar};
    const plum::ScreenRect kept = plum::keepOnScreen({.position = place - title, .size = logicalSize() + title}, monitors);
    place = kept.position + title;
    setSize(kept.size - title);
    ++movedOntoScreen;
  }
  void setMinimumSize(glm::vec2 logical) override { minimum = logical; }
  bool takeCloseRequest() override { return std::exchange(closeRequested, false); }
  void focus() override { ++focused; }
  void setTextInput(const std::optional<plum::TextInputArea>& area) override { textInput = area; }
  void setPasswordInput(const std::optional<plum::TextInputArea>& area) override { passwordInput = area; }
  void setTextInputPicker(std::weak_ptr<const plum::TextInputPicker> asked) override {
    if (picker.expired()) {
      picker = std::move(asked);
    }
  }
  void cancelComposition() override { ++cancelled; }
  void setPointerShape(plum::PointerShape shape) override { pointerShape = shape; }

  plum::WindowConfig config;
  plum::NativeWindowHandle handle;
  plum::FramebufferSize size{};
  plum::PointerState pointerState{};
  std::vector<plum::InputEvent> events;
  plum::GamepadTracker tracker;
  bool closeRequested{false};
  bool hasFocus{true};
  bool closeAsked{false};  // requestClose()
  int focused{0};
  std::optional<plum::TextInputArea> textInput;  // where text is typed (unset: input methods off)
  std::optional<plum::TextInputArea> passwordInput;  // the same in a password field
  std::weak_ptr<const plum::TextInputPicker> picker;
  int cancelled{0};                              // compositions dropped
  std::optional<plum::PointerShape> pointerShape;  // unset: never told
  glm::vec2 minimum{0.0F};
  glm::vec2 place;  // on screen
  bool maximized{false};
  bool fullscreen{false};
  bool visible{true};
  float scale;               // set alone: the size does not follow (yet)
  bool held{false};          // the user moves or resizes it
  int movedOntoScreen{0};    // moveOntoScreen() calls

 private:
  std::shared_ptr<bool> destroyed_;  // shared: a UiSystem may keep windows longer than the system lives
};

class FakeWindowSystem final : public plum::IWindowSystem {
 public:
  explicit FakeWindowSystem(float contentScale = 2.0F) : scale_(contentScale) {}
  [[nodiscard]] bool supportsWindows() const override { return true; }
  [[nodiscard]] bool placesWindows() const override { return places; }
  [[nodiscard]] std::unique_ptr<plum::IWindow> createWindow(const plum::WindowConfig& config) override {
    auto window = std::make_unique<FakeWindow>(config, scale_, destroyed_);
    window->place = opensAt.value_or(window->place);
    made.push_back(window.get());
    return window;
  }
  void pollEvents() override {}
  void waitEvents(double) override {}
  [[nodiscard]] bool hadInput() const override { return false; }
  [[nodiscard]] bool anyVisible() const override { return true; }
  [[nodiscard]] bool anyFocused() const override { return true; }
  [[nodiscard]] glm::vec2 cursorScreenPosition() const override { return {}; }
  [[nodiscard]] std::vector<plum::Monitor> monitors() const override { return displays; }
  [[nodiscard]] std::uint64_t monitorChanges() const override { return displayChanges; }
  void setDisplays(std::vector<plum::Monitor> connected) {
    displays = std::move(connected);
    ++displayChanges;
  }

  bool places{true};                    // false: as on Wayland (set `opensAt` to {0, 0} with it)
  std::vector<plum::Monitor> displays;  // none: windows are left where they are
  std::uint64_t displayChanges{0};
  std::vector<FakeWindow*> made;
  std::optional<glm::vec2> opensAt;  // the system puts windows there, wherever they asked to be
  /// Whether one of its windows is gone.
  [[nodiscard]] bool destroyed() const { return *destroyed_; }

 private:
  std::shared_ptr<bool> destroyed_ = std::make_shared<bool>(false);
  float scale_;
};

// A screen-reader connection that is always active and keeps what it was sent.
class FakeAccess final : public plum::IAccessibility {
 public:
  [[nodiscard]] bool active() const override { return true; }
  [[nodiscard]] std::uint64_t activations() const override { return 1; }
  void update(const plum::AccessTreeUpdate& changes) override {
    for (const plum::AccessNode& node : changes.nodes) {
      names.push_back(node.name);
    }
  }
  [[nodiscard]] std::vector<plum::AccessActionRequest> takeActions() override { return std::exchange(actions, {}); }
  [[nodiscard]] std::unique_ptr<plum::IAccessibility> forWindow(plum::IWindow&, const std::string& name) override {
    auto other = std::make_unique<FakeAccess>();
    other->title = name;
    others.push_back(other.get());
    return other;
  }
  std::string title;
  std::vector<std::string> names;
  std::vector<plum::AccessActionRequest> actions;
  std::vector<FakeAccess*> others;
};

}  // namespace plum::testing_support
