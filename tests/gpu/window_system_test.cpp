// SPDX-License-Identifier: MPL-2.0
// The window system with several real (hidden) windows: creating and destroying them,
// placing and sizing them, converting between screen and window coordinates, close
// requests and polling. Needs a display, like the other windowed tests (label "gpu").
#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <vector>

#if defined(__APPLE__)
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#endif

#include <fruit/fruit.h>

#include "plum/platform/window_component.hpp"

namespace {

using namespace plum;

fruit::Component<IWindow, IWindowSystem> getComponent() {
  return fruit::createComponent()
      .registerProvider([] { return WindowConfig{.title = "main", .width = 320, .height = 200, .visible = false}; })
      .install(getWindowComponent);
}

TEST(WindowSystemTest, MakesMoreWindowsThatAreSizedPlacedAndPolledTogether) {
  fruit::Injector<IWindow, IWindowSystem> injector(getComponent);
  IWindow& main = *injector.get<IWindow*>();
  IWindowSystem& system = *injector.get<IWindowSystem*>();
  ASSERT_TRUE(system.supportsWindows());

  std::unique_ptr<IWindow> tool = system.createWindow(
      {.title = "tool", .width = 200, .height = 150, .visible = false, .position = glm::vec2{120, 140},
       .resizable = false, .floating = true, .owner = &main});
  ASSERT_NE(tool, nullptr);
  system.pollEvents();
  EXPECT_EQ(tool->screenPosition(), glm::vec2(120, 140));
  // Framebuffers are physical pixels: logical size x content scale.
  const float scale = tool->contentScale();
  EXPECT_EQ(tool->framebufferSize().width, static_cast<int>(200 * scale));
  EXPECT_EQ(main.framebufferSize().width, static_cast<int>(320 * main.contentScale()));

  tool->setSize({240, 100});
  tool->setScreenPosition({200, 220});
  system.pollEvents();
  EXPECT_EQ(tool->framebufferSize().width, static_cast<int>(240 * scale));
  EXPECT_EQ(tool->framebufferSize().height, static_cast<int>(100 * scale));
  EXPECT_EQ(tool->screenPosition(), glm::vec2(200, 220));

  // Screen <-> window space: the content's top-left is the window's origin.
  EXPECT_EQ(tool->toWindow(tool->screenPosition()), glm::vec2(0, 0));
  const glm::vec2 local{30, 40};
  const glm::vec2 back = tool->toWindow(tool->toScreen(local));
  EXPECT_NEAR(back.x, local.x, 1e-3F);
  EXPECT_NEAR(back.y, local.y, 1e-3F);

  EXPECT_FALSE(tool->takeCloseRequest());
  EXPECT_FALSE(tool->isVisible());
  EXPECT_FALSE(system.anyVisible());
  tool->setTitle("renamed");
  tool->wake();  // a wake reaches the system's poll like input
  system.pollEvents();
  EXPECT_TRUE(tool->hadInput());
  EXPECT_TRUE(system.hadInput());

  tool.reset();  // destroyed before the system; polling goes on with the main window
  main.pollEvents();
  EXPECT_FALSE(system.hadInput());
}

#if defined(__APPLE__)
template <typename Result = void, typename... Args>
Result send(void* object, const char* selector, Args... args) {
  return reinterpret_cast<Result (*)(id, SEL, Args...)>(objc_msgSend)(static_cast<id>(object), sel_registerName(selector),
                                                                      args...);
}
struct Range {
  unsigned long location;
  unsigned long length;
};
constexpr Range kNowhere{0x7FFFFFFFFFFFFFFFUL, 0};

// What AppKit and an input method do to the window's view, called by hand.
class InputMethod {
 public:
  explicit InputMethod(IWindow& window)
      : window_(window.nativeHandle().window), view_(send<id>(window_, "contentView")) {}

  static id string(const char* utf8) {
    return reinterpret_cast<id (*)(id, SEL, const char*)>(objc_msgSend)(
        reinterpret_cast<id>(objc_getClass("NSString")), sel_registerName("stringWithUTF8String:"), utf8);
  }
  void mark(const char* text, unsigned long caret) const {
    send(view_, "setMarkedText:selectedRange:replacementRange:", string(text), Range{caret, 0}, kNowhere);
  }
  void insert(const char* text) const { send(view_, "insertText:replacementRange:", string(text), kNowhere); }
  void unmark() const { send(view_, "unmarkText"); }
  [[nodiscard]] bool marked() const { return send<signed char>(view_, "hasMarkedText") != 0; }
  [[nodiscard]] CGRect candidates() const {
    return send<CGRect>(view_, "firstRectForCharacterRange:actualRange:", Range{0, 0}, static_cast<void*>(nullptr));
  }
  void key(const char* characters, unsigned short code) const {
    using Make = id (*)(id, SEL, unsigned long, CGPoint, unsigned long, double, long, id, id, id, signed char, unsigned short);
    const id event = reinterpret_cast<Make>(objc_msgSend)(
        reinterpret_cast<id>(objc_getClass("NSEvent")),
        sel_registerName("keyEventWithType:location:modifierFlags:timestamp:windowNumber:context:characters:"
                         "charactersIgnoringModifiers:isARepeat:keyCode:"),
        10UL, CGPoint{0, 0}, 0UL, 0.0, send<long>(window_, "windowNumber"), nullptr, string(characters),
        string(characters), 0, code);
    send(view_, "keyDown:", event);
  }

 private:
  void* window_;
  id view_;
};

std::vector<InputEvent> polled(IWindow& window) {
  window.pollEvents();
  return {window.inputEvents().begin(), window.inputEvents().end()};
}

TEST(MacTextInputTest, ReportsWhatAnInputMethodComposesAndCommits) {
  fruit::Injector<IWindow, IWindowSystem> injector(getComponent);
  IWindow& window = *injector.get<IWindow*>();
  const InputMethod ime{window};
  window.setTextInput(TextInputArea{.position = {40, 50}, .size = {2, 20}});
  (void)polled(window);

  ime.mark("\xE3\x81\x8B\xE3\x81\xAA", 1);  // two kana, the caret between them
  EXPECT_EQ(polled(window), (std::vector<InputEvent>{CompositionEvent{"\xE3\x81\x8B\xE3\x81\xAA", 3}}));
  ime.insert("\xE4\xBB\xAE");
  EXPECT_EQ(polled(window), (std::vector<InputEvent>{CompositionEvent{}, TextEvent{U'\u4EEE'}}));
  EXPECT_FALSE(ime.marked());

  // Taken as it is by the system.
  ime.mark("ni", 2);
  (void)polled(window);
  ime.unmark();
  EXPECT_EQ(polled(window), (std::vector<InputEvent>{CompositionEvent{}, TextEvent{U'n'}, TextEvent{U'i'}}));

  // Dropped by the program: no events.
  ime.mark("ni", 2);
  (void)polled(window);
  window.cancelComposition();
  EXPECT_FALSE(ime.marked());
  EXPECT_TRUE(polled(window).empty());
}

TEST(MacTextInputTest, TheCandidateListOpensAtTheCaret) {
  fruit::Injector<IWindow, IWindowSystem> injector(getComponent);
  IWindow& window = *injector.get<IWindow*>();
  const InputMethod ime{window};
  window.setTextInput(TextInputArea{.position = {40, 50}, .size = {2, 20}});
  const CGRect at = ime.candidates();
  const glm::vec2 content = window.screenPosition();  // y down from the primary display's top
  const double top = CGDisplayBounds(CGMainDisplayID()).size.height - at.origin.y - at.size.height;
  EXPECT_NEAR(at.origin.x, content.x + 40, 1.0);
  EXPECT_NEAR(top, content.y + 50, 1.0);
  EXPECT_NEAR(at.size.height, 20, 0.01);
}

TEST(MacTextInputTest, KeysAreCharactersWhileInputMethodsAreOff) {
  fruit::Injector<IWindow, IWindowSystem> injector(getComponent);
  IWindow& window = *injector.get<IWindow*>();
  const InputMethod ime{window};
  window.setTextInput(std::nullopt);
  (void)polled(window);
  ime.key("a", 0);
  EXPECT_EQ(polled(window), (std::vector<InputEvent>{KeyEvent{.key = Key::A}, TextEvent{U'a'}}));
}
#endif

}  // namespace
