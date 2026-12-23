// SPDX-License-Identifier: MPL-2.0
// Input methods on X11: real windows, a real XIM server (xim_server.cpp) and keys sent to
// them from a second connection. tools/xim-test.sh runs it: it needs a display without a
// window manager and PLUM_TEST_XIM_SERVER, the server's program.
#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

#include "glfw_keys.hpp"
#include "text_input.hpp"

#include <GLFW/glfw3.h>
#define GLFW_EXPOSE_NATIVE_X11
#include <GLFW/glfw3native.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

namespace {

using namespace plum;

constexpr const char* kName = "plumtest";

// The input method's process.
class Server {
 public:
  Server(const std::filesystem::path& log, const std::vector<std::string>& options) : log_(log) {
    std::filesystem::remove(log);
    process_ = fork();
    if (process_ == 0) {
      const int out = open(log.c_str(), O_CREAT | O_WRONLY | O_APPEND, 0600);
      dup2(out, STDOUT_FILENO);
      const char* program = std::getenv("PLUM_TEST_XIM_SERVER");
      std::vector<std::string> arguments{program, kName};
      arguments.insert(arguments.end(), options.begin(), options.end());
      std::vector<char*> pointers;
      for (std::string& argument : arguments) {
        pointers.push_back(argument.data());
      }
      pointers.push_back(nullptr);
      execv(program, pointers.data());
      _exit(127);
    }
    for (int i = 0; i < 500 && !said("ready"); ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    EXPECT_TRUE(said("ready")) << "the test's input method did not start";
  }
  ~Server() {
    kill(process_, SIGKILL);
    waitpid(process_, nullptr, 0);
  }
  Server(const Server&) = delete;
  Server& operator=(const Server&) = delete;

  [[nodiscard]] bool said(std::string_view line) const {
    std::ifstream file{log_};
    for (std::string read; std::getline(file, read);) {
      if (read == line) {
        return true;
      }
    }
    return false;
  }

 private:
  std::filesystem::path log_;
  pid_t process_{-1};
};

// A window whose events are collected as GlfwWindow does it.
struct TestWindow {
  explicit TestWindow(const char* title) {
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    window = glfwCreateWindow(200, 100, title, nullptr, nullptr);
    glfwSetWindowUserPointer(window, this);
    glfwSetKeyCallback(window, [](GLFWwindow* w, int key, int /*scancode*/, int action, int /*mods*/) {
      const KeyAction kind = action == GLFW_PRESS    ? KeyAction::Press
                             : action == GLFW_REPEAT ? KeyAction::Repeat
                                                     : KeyAction::Release;
      static_cast<TestWindow*>(glfwGetWindowUserPointer(w))->events.emplace_back(KeyEvent{.key = detail::keyFromGlfw(key), .action = kind});
    });
    glfwSetCharCallback(window, [](GLFWwindow* w, unsigned int c) {
      static_cast<TestWindow*>(glfwGetWindowUserPointer(w))->events.emplace_back(TextEvent{static_cast<char32_t>(c)});
    });
    detail::connectTextInput(window, &events);
  }
  ~TestWindow() {
    detail::disconnectTextInput(window);
    glfwDestroyWindow(window);
  }
  TestWindow(const TestWindow&) = delete;
  TestWindow& operator=(const TestWindow&) = delete;

  [[nodiscard]] std::string id() const { return std::to_string(glfwGetX11Window(window)); }

  GLFWwindow* window{nullptr};
  std::vector<InputEvent> events;
};

std::string describe(const std::vector<InputEvent>& events) {
  std::ostringstream out;
  for (const InputEvent& event : events) {
    if (const auto* key = std::get_if<KeyEvent>(&event)) {
      out << " key " << static_cast<int>(key->key) << (key->action == KeyAction::Release ? " up" : key->action == KeyAction::Repeat ? " again"
                                                                                                                                    : " down");
    } else if (const auto* text = std::get_if<TextEvent>(&event)) {
      out << " text U+" << std::hex << static_cast<unsigned>(text->codepoint) << std::dec;
    } else if (const auto* composed = std::get_if<CompositionEvent>(&event)) {
      out << " composed '" << composed->text << "' caret " << composed->caret << " clause " << composed->clauseStart << '-' << composed->clauseEnd;
    }
    out << ',';
  }
  return out.str();
}

class XimTest : public ::testing::Test {
 protected:
  void SetUp() override {
    if (std::getenv("PLUM_TEST_XIM_SERVER") == nullptr) {
      GTEST_SKIP() << "PLUM_TEST_XIM_SERVER is not set (tools/xim-test.sh does it)";
    }
    setenv("XMODIFIERS", (std::string{"@im="} + kName).c_str(), 1);
  }
  void TearDown() override {
    second.reset();
    first.reset();
    if (keys != nullptr) {
      XCloseDisplay(keys);
      glfwTerminate();
    }
    server.reset();
  }

  void startServer(const std::vector<std::string>& options = {}) {
    server.reset();
    server = std::make_unique<Server>(std::filesystem::temp_directory_path() / ("plum-xim-" + std::to_string(getpid()) + ".log"), options);
  }
  void openWindow() {
    glfwSetErrorCallback([](int code, const char* text) { ADD_FAILURE() << "GLFW error " << code << ": " << text; });
    glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_X11);
    ASSERT_EQ(glfwInit(), GLFW_TRUE);
    keys = XOpenDisplay(nullptr);
    ASSERT_NE(keys, nullptr);
    first = std::make_unique<TestWindow>("first");
    focus(*first);
  }
  void focus(TestWindow& window) {
    glfwFocusWindow(window.window);
    EXPECT_TRUE(until([&window] { return glfwGetWindowAttrib(window.window, GLFW_FOCUSED) == GLFW_TRUE; }));
  }
  static void takeText(TestWindow& window) {
    detail::setTextInput(window.window, TextInputArea{.position = {10, 20}, .size = {1, 15}});
  }

  static bool until(const std::function<bool()>& done) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds{5};
    while (!done()) {
      if (std::chrono::steady_clock::now() > end) {
        return false;
      }
      glfwWaitEventsTimeout(0.01);
    }
    return true;
  }
  // Waits for the window to have got these events since the last call, and no others.
  static void expectEvents(TestWindow& window, const std::vector<InputEvent>& expected) {
    until([&] { return window.events.size() >= expected.size(); });
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds{100};
    while (std::chrono::steady_clock::now() < end) {  // something more?
      glfwWaitEventsTimeout(0.01);
    }
    EXPECT_TRUE(window.events == expected) << "expected" << describe(expected) << "\ngot" << describe(window.events);
    window.events.clear();
  }

  void send(const TestWindow& window, KeySym key, bool down, unsigned state = 0) {
    XEvent event{};
    event.xkey.type = down ? KeyPress : KeyRelease;
    event.xkey.display = keys;
    event.xkey.window = glfwGetX11Window(window.window);
    event.xkey.root = DefaultRootWindow(keys);
    event.xkey.same_screen = True;
    event.xkey.time = time += 7;
    event.xkey.state = state;
    event.xkey.keycode = XKeysymToKeycode(keys, key);
    ASSERT_NE(event.xkey.keycode, 0U);
    XSendEvent(keys, event.xkey.window, False, KeyPressMask | KeyReleaseMask, &event);
    XSync(keys, False);
  }
  void type(const TestWindow& window, KeySym key, unsigned state = 0) {
    send(window, key, true, state);
    send(window, key, false, state);
  }

  std::unique_ptr<Server> server;
  std::unique_ptr<TestWindow> first;
  std::unique_ptr<TestWindow> second;
  Display* keys{nullptr};  // a connection of its own
  Time time{1000};
};

const KeyEvent kTabDown{.key = Key::Tab};
const KeyEvent kTabUp{.key = Key::Tab, .action = KeyAction::Release};

TEST_F(XimTest, ShowsWhatIsComposedAndKeepsTheKeysUsedForIt) {
  startServer();
  openWindow();
  takeText(*first);
  type(*first, XK_a);
  type(*first, XK_b);
  expectEvents(*first, {CompositionEvent{"\u3042", 3}, CompositionEvent{"\u3042\u3043", 6}});
  type(*first, XK_BackSpace);
  expectEvents(*first, {CompositionEvent{"\u3042", 3}});
  type(*first, XK_c);
  type(*first, XK_Return);
  expectEvents(*first, {CompositionEvent{"\u3042\u3044", 6}, CompositionEvent{}, TextEvent{U'\u3042'}, TextEvent{U'\u3044'}});
  type(*first, XK_a);
  type(*first, XK_Escape);
  expectEvents(*first, {CompositionEvent{"\u3042", 3}, CompositionEvent{}});
}

TEST_F(XimTest, TellsTheClauseBeingConvertedAndTheCaret) {
  startServer();
  openWindow();
  takeText(*first);
  for (const KeySym key : {XK_a, XK_a, XK_b, XK_b}) {
    type(*first, key);
  }
  until([this] { return first->events.size() >= 4; });
  first->events.clear();
  const std::string text = "\u3042\u3042\u3043\u3043";
  type(*first, XK_space);
  expectEvents(*first, {CompositionEvent{.text = text, .caret = 12, .clauseStart = 0, .clauseEnd = 6}});
  type(*first, XK_Right);
  expectEvents(*first, {CompositionEvent{.text = text, .caret = 12, .clauseStart = 6, .clauseEnd = 12}});
  type(*first, XK_Left);
  expectEvents(*first, {CompositionEvent{.text = text, .caret = 0, .clauseStart = 6, .clauseEnd = 12}});
}

TEST_F(XimTest, KeysItDoesNotUseArriveOnceAndInOrder) {
  startServer();
  openWindow();
  takeText(*first);
  type(*first, XK_Tab);
  expectEvents(*first, {kTabDown, kTabUp});
  // The input method accepts the text with it and passes it on: it follows the text.
  type(*first, XK_a);
  type(*first, XK_Tab);
  expectEvents(*first, {CompositionEvent{"\u3042", 3}, CompositionEvent{}, TextEvent{U'\u3042'}, kTabDown, kTabUp});
  EXPECT_EQ(glfwGetKey(first->window, GLFW_KEY_TAB), GLFW_RELEASE);
  type(*first, XK_1);
  expectEvents(*first, {KeyEvent{.key = Key::Num1}, TextEvent{U'1'}, KeyEvent{.key = Key::Num1, .action = KeyAction::Release}});
  // Held down: repeats.
  send(*first, XK_Tab, true);
  send(*first, XK_Tab, true);
  send(*first, XK_Tab, false);
  expectEvents(*first, {kTabDown, KeyEvent{.key = Key::Tab, .action = KeyAction::Repeat}, kTabUp});
}

TEST_F(XimTest, WithoutTextInputKeysAreKeysAndDeadKeysWork) {
  // A key for the acute accent, which the layout has not got.
  Display* setup = XOpenDisplay(nullptr);
  ASSERT_NE(setup, nullptr);
  int least = 0;
  int most = 0;
  XDisplayKeycodes(setup, &least, &most);
  KeySym accent = XK_dead_acute;
  XChangeKeyboardMapping(setup, most, 1, &accent, 1);
  XCloseDisplay(setup);
  startServer();
  openWindow();
  const auto down = [](Key key) { return KeyEvent{.key = key}; };
  const auto up = [](Key key) { return KeyEvent{.key = key, .action = KeyAction::Release}; };
  type(*first, XK_a);
  expectEvents(*first, {down(Key::A), TextEvent{U'a'}, up(Key::A)});
  type(*first, XK_dead_acute);
  until([this] { return first->events.size() >= 2; });
  first->events.clear();  // a key the engine has no name for
  type(*first, XK_e);
  expectEvents(*first, {down(Key::E), TextEvent{U'\u00E9'}, up(Key::E)});
  // On, off, and on again.
  takeText(*first);
  type(*first, XK_a);
  expectEvents(*first, {CompositionEvent{"\u3042", 3}});
  detail::setTextInput(first->window, std::nullopt);
  type(*first, XK_b);
  expectEvents(*first, {down(Key::B), TextEvent{U'b'}, up(Key::B)});
  takeText(*first);
  type(*first, XK_b);
  expectEvents(*first, {CompositionEvent{"\u3043", 3}});
}

TEST_F(XimTest, ACancelledCompositionIsGoneWithoutAnEvent) {
  startServer({"--commit-on-reset"});
  openWindow();
  takeText(*first);
  type(*first, XK_a);
  expectEvents(*first, {CompositionEvent{"\u3042", 3}});
  detail::cancelComposition(first->window);
  EXPECT_TRUE(server->said("reset " + first->id()));
  expectEvents(*first, {});  // the text the input method accepts then was dealt with already
  type(*first, XK_b);
  type(*first, XK_Return);
  expectEvents(*first, {CompositionEvent{"\u3043", 3}, CompositionEvent{}, TextEvent{U'\u3043'}});
}

TEST_F(XimTest, WindowsComposeOnTheirOwn) {
  startServer();
  openWindow();
  second = std::make_unique<TestWindow>("second");
  takeText(*first);
  takeText(*second);
  focus(*first);
  type(*first, XK_a);
  expectEvents(*first, {CompositionEvent{"\u3042", 3}});
  focus(*second);
  type(*second, XK_b);
  expectEvents(*second, {CompositionEvent{"\u3043", 3}});
  EXPECT_TRUE(first->events.empty()) << describe(first->events);
  second.reset();  // while composing
  focus(*first);
  type(*first, XK_c);
  expectEvents(*first, {CompositionEvent{"\u3042\u3044", 6}});
}

TEST_F(XimTest, KnowsWhereTheCaretIs) {
  startServer();
  openWindow();
  takeText(*first);
  EXPECT_TRUE(until([this] { return server->said("spot " + first->id() + " 10 35"); }));
  EXPECT_TRUE(until([this] { return server->said("focus " + first->id()); }));
  detail::setTextInput(first->window, TextInputArea{.position = {42, 20}, .size = {1, 15}});
  EXPECT_TRUE(until([this] { return server->said("spot " + first->id() + " 42 35"); }));
  detail::setTextInput(first->window, std::nullopt);
  EXPECT_TRUE(until([this] { return server->said("unfocus " + first->id()); }));
}

TEST_F(XimTest, MayStopAndComeBack) {
  openWindow();  // before there is an input method
  takeText(*first);
  type(*first, XK_1);
  expectEvents(*first, {KeyEvent{.key = Key::Num1}, TextEvent{U'1'}, KeyEvent{.key = Key::Num1, .action = KeyAction::Release}});
  startServer();
  EXPECT_TRUE(until([this] { return server->said("focus " + first->id()); }));
  type(*first, XK_a);
  expectEvents(*first, {CompositionEvent{"\u3042", 3}});
  server.reset();
  expectEvents(*first, {CompositionEvent{}});
  type(*first, XK_Tab);
  expectEvents(*first, {kTabDown, kTabUp});
  startServer();
  EXPECT_TRUE(until([this] { return server->said("focus " + first->id()) && server->said("spot " + first->id() + " 10 35"); }));
  type(*first, XK_b);
  expectEvents(*first, {CompositionEvent{"\u3043", 3}});
}

TEST_F(XimTest, WithoutCallbacksOnlyAcceptedTextArrives) {
  startServer({"--no-callbacks"});
  openWindow();
  takeText(*first);
  type(*first, XK_a);
  type(*first, XK_Return);
  until([this] { return std::ranges::any_of(first->events, [](const InputEvent& e) { return std::holds_alternative<TextEvent>(e); }); });
  const auto text = [this] {
    std::vector<InputEvent> found;
    std::ranges::copy_if(first->events, std::back_inserter(found), [](const InputEvent& e) { return !std::holds_alternative<KeyEvent>(e); });
    return found;
  };
  EXPECT_TRUE(text() == (std::vector<InputEvent>{TextEvent{U'\u3042'}})) << describe(first->events);
}

}  // namespace
