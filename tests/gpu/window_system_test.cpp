// SPDX-License-Identifier: MPL-2.0
// The window system with several real (hidden) windows: creating and destroying them,
// placing and sizing them, converting between screen and window coordinates, close
// requests, polling, files dropped on them, file dialogs. Where windows can be shown without getting in someone's way (Windows
// in Wine, an X server of the tests' own): placing with the frame, maximizing, full screen.
// Needs a display, like the GPU tests (label "gpu").
#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#if defined(__APPLE__)
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#endif

#if defined(_WIN32)
#include "glfw_native.hpp"
#include "win32_window.hpp"
#include <shlobj.h>
#endif
#if defined(__linux__)
#include "x11_drop.hpp"
#endif

#include <fruit/fruit.h>

#include "plum/core/file.hpp"
#include "plum/platform/window_component.hpp"

namespace {

using namespace plum;

fruit::Component<IWindow, IWindowSystem> getComponent() {
  return fruit::createComponent()
      .registerProvider([] { return WindowConfig{.title = "main", .width = 320, .height = 200, .visible = false}; })
      .install(getWindowComponent);
}

// Polls until `done`: on X11 a window manager moves and sizes windows, hidden ones too, when
// it gets to it.
template <typename F>
bool pollUntil(IWindowSystem& system, const F& done, std::chrono::milliseconds patience = std::chrono::seconds{5}) {
  const auto end = std::chrono::steady_clock::now() + patience;
  while (!done()) {
    if (std::chrono::steady_clock::now() > end) {
      return false;
    }
    system.waitEvents(0.02);
    system.pollEvents();
  }
  return true;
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
  EXPECT_TRUE(pollUntil(system, [&] { return tool->screenPosition() == glm::vec2(120, 140); }));
  // Framebuffers are physical pixels: logical size x content scale.
  const float scale = tool->contentScale();
  std::printf("[ window   ] content scale %.2f\n", static_cast<double>(scale));
  EXPECT_EQ(tool->framebufferSize().width, static_cast<int>(200 * scale));
  EXPECT_EQ(main.framebufferSize().width, static_cast<int>(320 * main.contentScale()));

  tool->setSize({240, 100});
  tool->setScreenPosition({200, 220});
  system.pollEvents();
  const FramebufferSize pixels{static_cast<int>(240 * scale), static_cast<int>(100 * scale)};
  EXPECT_TRUE(pollUntil(system, [&] { return tool->framebufferSize() == pixels && tool->screenPosition() == glm::vec2(200, 220); }));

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

TEST(WindowSystemTest, AProgramAsksAWindowToCloseLikeItsButton) {
  fruit::Injector<IWindow, IWindowSystem> injector(getComponent);
  IWindow& main = *injector.get<IWindow*>();
  main.pollEvents();
  main.requestClose();
  EXPECT_FALSE(main.shouldClose());  // from the next poll on, where a question can stop it
  main.pollEvents();
  EXPECT_TRUE(main.shouldClose());
  EXPECT_TRUE(main.takeCloseRequest());
  EXPECT_FALSE(main.shouldClose());
}

TEST(WindowSystemTest, AWindowOutOfReachMovesOntoAScreen) {
  fruit::Injector<IWindow, IWindowSystem> injector(getComponent);
  IWindowSystem& system = *injector.get<IWindowSystem*>();
  // Made up: the real ones are missing from the list while they sleep (macOS).
  const std::vector<Monitor> monitors{
      {.name = "made up", .size = {1000, 800}, .workPosition = {0, 40}, .workSize = {1000, 760}, .primary = true}};
  const WindowConfig config{.title = "away", .width = 200, .height = 150, .visible = false, .position = glm::vec2{-9000, -9000}, .keepOnScreen = false};
  const std::unique_ptr<IWindow> free = system.createWindow(config);
  system.pollEvents();
  EXPECT_TRUE(pollUntil(system, [&] { return !titleBarInReach(free->titleBar(), monitors); }));
  free->moveOntoScreen(monitors);  // it asked to be left alone
  system.pollEvents();
  EXPECT_FALSE(titleBarInReach(free->titleBar(), monitors));

  WindowConfig keptConfig = config;
  keptConfig.keepOnScreen = true;
  const std::unique_ptr<IWindow> kept = system.createWindow(keptConfig);
  system.pollEvents();
  EXPECT_TRUE(pollUntil(system, [&] { return titleBarInReach(kept->titleBar(), system.monitors()); }));
  const FramebufferSize size = kept->framebufferSize();
  kept->setScreenPosition({-9000, -9000});
  EXPECT_TRUE(pollUntil(system, [&] { return !titleBarInReach(kept->titleBar(), monitors); }));
  kept->moveOntoScreen(monitors);
  EXPECT_TRUE(pollUntil(system, [&] { return titleBarInReach(kept->titleBar(), monitors); }));
  EXPECT_EQ(kept->framebufferSize(), size);
  EXPECT_EQ(system.monitorChanges(), 0U);
}

TEST(WindowSystemTest, AnOwnedWindowOutlivesItsOwner) {
  fruit::Injector<IWindow, IWindowSystem> injector(getComponent);
  IWindowSystem& system = *injector.get<IWindowSystem*>();
  std::unique_ptr<IWindow> owner = system.createWindow({.title = "owner", .width = 200, .height = 150, .visible = false});
  const std::unique_ptr<IWindow> tool =
      system.createWindow({.title = "tool", .width = 200, .height = 150, .visible = false, .owner = owner.get()});
  system.pollEvents();
  owner.reset();
  system.pollEvents();
  tool->setSize({240, 100});
  EXPECT_TRUE(pollUntil(system, [&] { return tool->framebufferSize().width == static_cast<int>(240 * tool->contentScale()); }));
}

#if defined(__APPLE__)
template <typename Result = void, typename... Args>
Result send(void* object, const char* selector, Args... args) {
  return reinterpret_cast<Result (*)(id, SEL, Args...)>(objc_msgSend)(static_cast<id>(object), sel_registerName(selector),
                                                                      args...);
}
#endif

// No letters with accents: macOS gives names decomposed.
const char* const kDroppedNames[] = {"/tmp/plum drop/picture.png", "/tmp/plum drop/Stra\u00DFe \u65E5\u672C\u8A9E.txt"};

// Drops kDroppedNames 30, 40 screen units into the window, as the system does it.
#if defined(__APPLE__)
CGPoint draggedTo;             // in the window's own coordinates, y up
void* draggedFiles = nullptr;  // an NSPasteboard

void dropOn(IWindow& window, IWindowSystem& /*system*/) {
  static const Class dragging = [] {
    const Class made = objc_allocateClassPair(objc_getClass("NSObject"), "PlumTestDragging", 0);
    class_addMethod(made, sel_registerName("draggingLocation"),
                    reinterpret_cast<IMP>(+[](id, SEL) { return draggedTo; }), "{CGPoint=dd}@:");
    class_addMethod(made, sel_registerName("draggingPasteboard"),
                    reinterpret_cast<IMP>(+[](id, SEL) { return static_cast<id>(draggedFiles); }), "@@:");
    objc_registerClassPair(made);
    return made;
  }();
  const auto type = [](const char* name) { return static_cast<void*>(objc_getClass(name)); };
  void* urls = send<id>(type("NSMutableArray"), "array");
  for (const char* name : kDroppedNames) {
    const id path = send<id>(type("NSString"), "stringWithUTF8String:", name);
    send(urls, "addObject:", send<id>(type("NSURL"), "fileURLWithPath:", path));
  }
  draggedFiles = send<id>(type("NSPasteboard"), "pasteboardWithUniqueName");
  send<long>(draggedFiles, "clearContents");
  send<signed char>(draggedFiles, "writeObjects:", static_cast<id>(urls));
  const id view = send<id>(window.nativeHandle().window, "contentView");
  draggedTo = {30, (static_cast<double>(window.framebufferSize().height) / static_cast<double>(window.contentScale())) - 40};
  const id info = class_createInstance(dragging, 0);
  send<signed char>(view, "performDragOperation:", info);
  object_dispose(info);
  send(draggedFiles, "releaseGlobally");
}
#elif defined(_WIN32)
void dropOn(IWindow& window, IWindowSystem& /*system*/) {
  std::wstring names;
  for (const char* name : kDroppedNames) {
    names += pathFromText(name).wstring() + L'\0';
  }
  names += L'\0';
  const HGLOBAL memory = GlobalAlloc(GHND, sizeof(DROPFILES) + (names.size() * sizeof(wchar_t)));
  auto* files = static_cast<DROPFILES*>(GlobalLock(memory));
  *files = {.pFiles = sizeof(DROPFILES), .pt = {30, 40}, .fNC = FALSE, .fWide = TRUE};
  std::copy(names.begin(), names.end(), reinterpret_cast<wchar_t*>(files + 1));
  GlobalUnlock(memory);
  SendMessageW(static_cast<HWND>(window.nativeHandle().window), WM_DROPFILES, reinterpret_cast<WPARAM>(memory), 0);
}
#else
void dropOn(IWindow& window, IWindowSystem& system) {
  const glm::ivec2 at{window.screenPosition() + glm::vec2{30, 40}};
  // The window's events are polled here, but what they brought is wanted by the caller: only waits.
  EXPECT_TRUE(testing_support::dropThroughX11(
      window.nativeHandle().window, at.x, at.y,
      "file:///tmp/plum%20drop/picture.png\r\nfile:///tmp/plum%20drop/Stra%C3%9Fe%20%E6%97%A5%E6%9C%AC%E8%AA%9E.txt\r\n",
      [&system] { system.waitEvents(0.01); }));
}
#endif

TEST(WindowSystemTest, FilesDroppedOnAWindowAreItsInputForOnePoll) {
  fruit::Injector<IWindow, IWindowSystem> injector(getComponent);
  IWindow& main = *injector.get<IWindow*>();
  IWindowSystem& system = *injector.get<IWindowSystem*>();
  const std::unique_ptr<IWindow> tool =
      system.createWindow({.title = "tool", .width = 200, .height = 150, .visible = false});
  system.pollEvents();
  system.pollEvents();
  EXPECT_TRUE(tool->pointer().fileDrops.empty());

  dropOn(*tool, system);
  system.pollEvents();
  EXPECT_TRUE(tool->hadInput());  // on-demand frames draw for it
  const std::vector<FileDrop> drops = tool->pointer().fileDrops;
  ASSERT_EQ(drops.size(), 1U);
  ASSERT_EQ(drops.front().paths.size(), 2U);
  EXPECT_EQ(pathText(drops.front().paths[0]), kDroppedNames[0]);
  EXPECT_EQ(pathText(drops.front().paths[1]), kDroppedNames[1]);
  const glm::vec2 expected = tool->toWindow(tool->screenPosition() + glm::vec2{30, 40});
  EXPECT_NEAR(drops.front().position.x, expected.x, 0.01F);
  EXPECT_NEAR(drops.front().position.y, expected.y, 0.01F);
  EXPECT_TRUE(main.pointer().fileDrops.empty());
  system.pollEvents();
  EXPECT_TRUE(tool->pointer().fileDrops.empty());
}

// ---- File dialogs ----------------------------------------------------------------------

fruit::Component<IWindow, IWindowSystem, IFileDialogs> getDialogComponent() {
  return fruit::createComponent()
      .registerProvider([] { return WindowConfig{.title = "main", .width = 320, .height = 200, .visible = false}; })
      .install(getWindowComponent);
}

class FileDialogSystemTest : public ::testing::Test {
 protected:
  void SetUp() override {
#if defined(__linux__)
    // Whatever the machine has: there is to be none (file_dialog_desktop_test.cpp has fakes).
    setenv("PATH", "/nowhere", 1);
    setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nowhere/bus", 1);
#endif
    dialogs.setPost([this](std::function<void()> action) {
      const std::scoped_lock lock(mutex);
      posted.push_back(std::move(action));
    });
  }
  // Frames until `done` or `seconds` passed.
  void run(double seconds, const std::function<bool()>& done) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while (!done() && std::chrono::steady_clock::now() < end) {
      windows.waitEvents(0.02);
      windows.pollEvents();
      std::vector<std::function<void()>> actions;
      {
        const std::scoped_lock lock(mutex);
        actions.swap(posted);
      }
      for (const std::function<void()>& action : actions) {
        action();
      }
    }
  }
  FileDialogCallback note() {
    return [this](const FileDialogResult& result) { outcomes.push_back(result.outcome); };
  }

  std::mutex mutex;
  std::vector<std::function<void()>> posted;
  std::vector<FileDialogOutcome> outcomes;
  fruit::Injector<IWindow, IWindowSystem, IFileDialogs> injector{getDialogComponent};
  IWindowSystem& windows = *injector.get<IWindowSystem*>();
  IFileDialogs& dialogs = *injector.get<IFileDialogs*>();
};

#if defined(__APPLE__) || defined(_WIN32)
// The Cancel button of the system's dialog; false: none is shown.
bool pressCancel() {
#if defined(__APPLE__)
  const id all = send<id>(send<id>(objc_getClass("NSApplication"), "sharedApplication"), "windows");
  for (unsigned long i = 0; i < send<unsigned long>(all, "count"); ++i) {
    const id window = send<id>(all, "objectAtIndex:", i);
    if (send<signed char>(window, "isKindOfClass:", objc_getClass("NSSavePanel")) != 0 &&
        send<signed char>(window, "isVisible") != 0) {
      send(window, "cancel:", static_cast<id>(nullptr));
      return true;
    }
  }
  return false;
#else
  HWND dialog = nullptr;
  while ((dialog = FindWindowExW(nullptr, dialog, L"#32770", nullptr)) != nullptr) {
    DWORD process = 0;
    GetWindowThreadProcessId(dialog, &process);
    if (process == GetCurrentProcessId() && IsWindowVisible(dialog) != 0) {
      PostMessageW(dialog, WM_COMMAND, IDCANCEL, 0);
      return true;
    }
  }
  return false;
#endif
}

TEST_F(FileDialogSystemTest, EveryKindOpensAndIsCancelledByTheUser) {
  const FileDialogOptions options{.title = "PLUM test (closes by itself)", .filters = {{"Pictures", {"png", "jpg"}}, {"Texts", {"txt"}}}, .folder = std::filesystem::temp_directory_path(), .suggestedName = "\u65E5.png"};
  for (const FileDialogKind kind : {FileDialogKind::Open, FileDialogKind::OpenSeveral, FileDialogKind::Save, FileDialogKind::Folder}) {
    outcomes.clear();
    dialogs.show(kind, options, note());
    EXPECT_TRUE(dialogs.isOpen());
    bool pressed = false;
    run(20, [&] {
      pressed = pressed || pressCancel();
      return !outcomes.empty();
    });
    EXPECT_TRUE(pressed);
    EXPECT_EQ(outcomes, (std::vector{FileDialogOutcome::Cancelled})) << static_cast<int>(kind);
    EXPECT_FALSE(dialogs.isOpen());
  }
}

TEST_F(FileDialogSystemTest, TheProgramClosesADialogShownOrNot) {
  for (const bool shown : {false, true}) {
    outcomes.clear();
    dialogs.open({.title = "PLUM test (closes by itself)"}, note());
    if (shown) {
      run(0.5, [] { return false; });
    }
    const auto before = std::chrono::steady_clock::now();
    dialogs.cancel();
    EXPECT_LT(std::chrono::steady_clock::now() - before, std::chrono::seconds(2));
    EXPECT_FALSE(pressCancel());  // gone at once
    run(5, [&] { return !outcomes.empty(); });
    run(0.2, [] { return false; });
    EXPECT_EQ(outcomes, (std::vector{FileDialogOutcome::Cancelled})) << shown;
  }
}
#endif

#if defined(_WIN32)
TEST_F(FileDialogSystemTest, ADialogGoesWithItsOwner) {
  std::unique_ptr<IWindow> owner = windows.createWindow({.title = "owner", .width = 300, .height = 200});
  windows.pollEvents();
  dialogs.save({.title = "PLUM test", .owner = owner.get()}, note());
  run(1, [] { return false; });
  EXPECT_TRUE(dialogs.isOpen());
  owner.reset();
  EXPECT_FALSE(dialogs.isOpen());
  EXPECT_FALSE(pressCancel());
  run(5, [&] { return !outcomes.empty(); });
  EXPECT_EQ(outcomes, (std::vector{FileDialogOutcome::Cancelled}));
}
#endif

#if defined(__linux__)
TEST_F(FileDialogSystemTest, ADesktopWithoutAnyDialogSaysSo) {
  std::unique_ptr<IWindow> owner = windows.createWindow({.title = "owner", .width = 300, .height = 200});
  dialogs.open({.owner = owner.get()}, note());
  run(10, [&] { return !outcomes.empty(); });
  EXPECT_EQ(outcomes, (std::vector{FileDialogOutcome::Unavailable}));
}
#endif

// Not on macOS: there these tests would flash windows and Spaces at whoever uses the Mac, and
// full screen is the system's own.
#if !defined(__APPLE__)
class ShownWindowTest : public ::testing::Test {
 protected:
  void SetUp() override {
    window = system.createWindow({.title = "shown", .width = 320, .height = 200, .position = kPlace});
    ASSERT_NE(window, nullptr);
    // Frames, maximizing and full screen are a window manager's work on X11. Seen by the
    // title bar it gives the window.
    const bool required = std::getenv("PLUM_TEST_WINDOW_MANAGER") != nullptr;
    const bool framed = eventually([&] { return window->titleBar().position.y < window->screenPosition().y; },
                                   std::chrono::seconds{required ? 10 : 1});
    if (!framed && !required) {
      GTEST_SKIP() << "no window manager: nothing frames, maximizes or restores windows here";
    }
    ASSERT_TRUE(framed) << "PLUM_TEST_WINDOW_MANAGER is set, but no window manager gave the window a frame";
  }

  // Polls until `done` (window managers answer when they get to it).
  template <typename F>
  bool eventually(const F& done, std::chrono::milliseconds patience = std::chrono::seconds{5}) {
    return pollUntil(system, done, patience);
  }
  [[nodiscard]] bool isAt(glm::vec2 position, FramebufferSize size) const {
    return window->screenPosition() == position && window->framebufferSize() == size;
  }
  [[nodiscard]] FramebufferSize pixels(glm::vec2 logical) const {
    const glm::vec2 size = logical * window->contentScale();
    return {static_cast<int>(size.x), static_cast<int>(size.y)};
  }
  [[nodiscard]] Monitor primary() const {
    const std::vector<Monitor> monitors = system.monitors();
    return *std::ranges::find_if(monitors, &Monitor::primary);
  }

  static constexpr glm::vec2 kPlace{150, 160};
  fruit::Injector<IWindow, IWindowSystem> injector{getComponent};
  IWindowSystem& system = *injector.get<IWindowSystem*>();
  std::unique_ptr<IWindow> window;
};

TEST_F(ShownWindowTest, TheContentIsWhereItWasAskedToBeWithTheFrameAroundIt) {
  EXPECT_TRUE(eventually([&] { return isAt(kPlace, pixels({320, 200})); }));
  EXPECT_EQ(window->screenPosition(), kPlace);
  EXPECT_EQ(window->titleBar().position.y + window->titleBar().size.y, kPlace.y);
  window->setScreenPosition({210, 190});
  EXPECT_TRUE(eventually([&] { return isAt({210, 190}, pixels({320, 200})); }));
  EXPECT_EQ(window->screenPosition(), glm::vec2(210, 190));
  // The frame counts: the title bar ends up inside, not just the content.
  window->setScreenPosition(primary().workPosition);
  EXPECT_TRUE(eventually([&] { return window->screenPosition() == primary().workPosition; }));
  window->moveOntoScreen(system.monitors());
  EXPECT_TRUE(eventually([&] { return window->titleBar().position == primary().workPosition; }));
  EXPECT_EQ(window->titleBar().position, primary().workPosition);
}

TEST_F(ShownWindowTest, MaximizedAndBack) {
  ASSERT_TRUE(eventually([&] { return isAt(kPlace, pixels({320, 200})); }));
  window->setMaximized(true);
  EXPECT_TRUE(window->isMaximized());  // at once, however long the window manager takes
  const float wide = primary().workSize.x * 0.9F;
  EXPECT_TRUE(eventually([&] { return static_cast<float>(window->framebufferSize().width) > wide; }));
  EXPECT_TRUE(window->isMaximized());
  EXPECT_FALSE(window->isFullscreen());
  EXPECT_LE(static_cast<float>(window->framebufferSize().height), primary().workSize.y);
  window->setMaximized(false);
  EXPECT_TRUE(eventually([&] { return isAt(kPlace, pixels({320, 200})); }));
  EXPECT_EQ(window->screenPosition(), kPlace);
  EXPECT_FALSE(window->isMaximized());
}

TEST_F(ShownWindowTest, FullScreenAndBack) {
  ASSERT_TRUE(eventually([&] { return isAt(kPlace, pixels({320, 200})); }));
  const Monitor monitor = primary();
  const FramebufferSize whole{static_cast<int>(monitor.size.x), static_cast<int>(monitor.size.y)};
  window->setFullscreen(true);
  EXPECT_TRUE(window->isFullscreen());
  EXPECT_TRUE(eventually([&] { return isAt(monitor.position, whole); }));
  EXPECT_EQ(window->framebufferSize(), whole);
  EXPECT_FALSE(window->isMaximized());
  window->setFullscreen(false);
  EXPECT_TRUE(eventually([&] { return isAt(kPlace, pixels({320, 200})); }));
  EXPECT_EQ(window->screenPosition(), kPlace);
  EXPECT_EQ(window->framebufferSize(), pixels({320, 200}));
  EXPECT_FALSE(window->isFullscreen());
  EXPECT_LT(window->titleBar().position.y, kPlace.y);  // its frame is back
}
#endif

#if defined(_WIN32)
HWND handleOf(const IWindow& window) { return static_cast<HWND>(window.nativeHandle().window); }

TEST(Win32WindowTest, WindowsBelongToTheirOwnerUntilItGoes) {
  fruit::Injector<IWindow, IWindowSystem> injector(getComponent);
  IWindow& main = *injector.get<IWindow*>();
  IWindowSystem& system = *injector.get<IWindowSystem*>();
  std::unique_ptr<IWindow> document =
      system.createWindow({.title = "document", .width = 200, .height = 150, .visible = false, .owner = &main});
  const std::unique_ptr<IWindow> tool =
      system.createWindow({.title = "tool", .width = 200, .height = 150, .visible = false, .owner = document.get()});
  EXPECT_EQ(GetWindow(handleOf(*document), GW_OWNER), handleOf(main));
  EXPECT_EQ(GetWindow(handleOf(*tool), GW_OWNER), handleOf(*document));
  document.reset();
  EXPECT_NE(IsWindow(handleOf(*tool)), 0);  // Windows destroys what is still owned
  EXPECT_EQ(GetWindow(handleOf(*tool), GW_OWNER), nullptr);
}

TEST(Win32WindowTest, HooksComeAndGoInAnyOrder) {
  fruit::Injector<IWindow, IWindowSystem> injector(getComponent);
  const HWND window = handleOf(*injector.get<IWindow*>());
  constexpr UINT kMessage = WM_APP + 1;
  std::string calls;
  detail::MessageHookId second = 0;
  bool removeSecond = false;
  const auto hook = [&calls](char name) {
    return [&calls, name](HWND, UINT message, WPARAM, LPARAM&) -> std::optional<LRESULT> {
      if (message == kMessage) {
        calls += name;
      }
      return std::nullopt;
    };
  };
  const auto send = [&] {
    calls.clear();
    SendMessageW(window, kMessage, 0, 0);
    return calls;
  };
  const detail::MessageHookId first = detail::addMessageHook(window, hook('1'));
  second = detail::addMessageHook(window, hook('2'));
  const detail::MessageHookId third =
      detail::addMessageHook(window, [&](HWND at, UINT message, WPARAM, LPARAM&) -> std::optional<LRESULT> {
        if (message == kMessage && removeSecond) {
          detail::removeMessageHook(at, second);  // while the message is on its way to it
        }
        return message == kMessage + 1 ? std::optional<LRESULT>{42} : std::nullopt;
      });
  EXPECT_EQ(send(), "21");
  EXPECT_EQ(SendMessageW(window, kMessage + 1, 0, 0), 42);
  removeSecond = true;
  EXPECT_EQ(send(), "1");

  // Another wrapper on top (as a screen-reader library adds): ours must stay below it, also
  // without any hooks of ours, and work again when it is gone.
  static WNDPROC below;
  below = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(window, GWLP_WNDPROC));  // NOLINT(performance-no-int-to-ptr)
  const WNDPROC other = [](HWND at, UINT message, WPARAM w, LPARAM l) { return CallWindowProcW(below, at, message, w, l); };
  SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(other));
  detail::removeMessageHook(window, first);
  EXPECT_EQ(send(), "");
  detail::removeMessageHook(window, third);
  EXPECT_EQ(SendMessageW(window, kMessage + 1, 0, 0), 0);
  EXPECT_EQ(reinterpret_cast<WNDPROC>(GetWindowLongPtrW(window, GWLP_WNDPROC)), other);  // NOLINT(performance-no-int-to-ptr)
  SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(below));
  const detail::MessageHookId last = detail::addMessageHook(window, hook('4'));
  EXPECT_EQ(send(), "4");
  detail::removeMessageHook(window, last);
}

TEST(Win32WindowTest, FramesKeepComingInTheSystemsLoops) {
  fruit::Injector<IWindow, IWindowSystem> injector(getComponent);
  IWindow& main = *injector.get<IWindow*>();
  IWindowSystem& system = *injector.get<IWindowSystem*>();
  const HWND window = handleOf(main);
  int frames = 0;
  system.setModalLoopFrame([&frames] { ++frames; });
  // What such a loop does: dispatches messages, and never returns to pollEvents().
  const auto framesDuring = [&frames](std::chrono::milliseconds time) {
    frames = 0;
    const auto end = std::chrono::steady_clock::now() + time;
    while (std::chrono::steady_clock::now() < end) {
      MSG message{};
      while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) != 0) {
        DispatchMessageW(&message);
      }
      Sleep(1);
    }
    return frames;
  };
  constexpr std::chrono::milliseconds kTime{300};
  EXPECT_EQ(framesDuring(kTime), 0);
  EXPECT_FALSE(main.isHeldByUser());
  SendMessageW(window, WM_ENTERSIZEMOVE, 0, 0);
  EXPECT_TRUE(main.isHeldByUser());
  EXPECT_GE(framesDuring(kTime), 5);
  system.pollEvents();
  SendMessageW(window, WM_EXITSIZEMOVE, 0, 0);
  EXPECT_FALSE(main.isHeldByUser());
  system.pollEvents();
  EXPECT_TRUE(main.hadInput());  // a frame that sees the window let go
  EXPECT_EQ(framesDuring(kTime), 0);

  // "Move" from the system menu: the menu's loop may end after the other began.
  SendMessageW(window, WM_ENTERMENULOOP, 0, 0);
  EXPECT_FALSE(main.isHeldByUser());
  EXPECT_GE(framesDuring(kTime), 5);
  SendMessageW(window, WM_ENTERSIZEMOVE, 0, 0);
  SendMessageW(window, WM_EXITMENULOOP, 0, 0);
  EXPECT_GE(framesDuring(kTime), 5);
  SendMessageW(window, WM_EXITSIZEMOVE, 0, 0);
  EXPECT_EQ(framesDuring(kTime), 0);

  // The frame may close the window whose loop it runs in, and end the calls altogether.
  std::unique_ptr<IWindow> tool = system.createWindow({.title = "tool", .width = 200, .height = 150, .visible = false});
  system.setModalLoopFrame([&] {
    ++frames;
    tool.reset();
    system.setModalLoopFrame({});
  });
  SendMessageW(handleOf(*tool), WM_ENTERSIZEMOVE, 0, 0);
  EXPECT_EQ(framesDuring(kTime), 1);
  EXPECT_EQ(tool, nullptr);
}

TEST(Win32WindowTest, AMonitorWithAnotherScaleGetsExactlyTheLogicalSize) {
  fruit::Injector<IWindow, IWindowSystem> injector(getComponent);
  IWindowSystem& system = *injector.get<IWindowSystem*>();
  const std::unique_ptr<IWindow> tool = system.createWindow({.title = "tool", .width = 301, .height = 201, .visible = false});
  const HWND window = handleOf(*tool);
  EXPECT_EQ(tool->contentScale(), static_cast<float>(GetDpiForWindow(window)) / 96.0F);
  for (const UINT dpi : {96U, 120U, 144U, 192U}) {
    SIZE size{};
    EXPECT_NE(SendMessageW(window, WM_GETDPISCALEDSIZE, dpi, reinterpret_cast<LPARAM>(&size)), 0);
    RECT frame{};
    AdjustWindowRectExForDpi(&frame, static_cast<DWORD>(GetWindowLongPtrW(window, GWL_STYLE)), FALSE,
                             static_cast<DWORD>(GetWindowLongPtrW(window, GWL_EXSTYLE)), dpi);
    const glm::vec2 content{static_cast<float>(size.cx - (frame.right - frame.left)),
                            static_cast<float>(size.cy - (frame.bottom - frame.top))};
    const float scale = static_cast<float>(dpi) / 96.0F;
    EXPECT_EQ(content, glm::round(glm::vec2{301, 201} * scale)) << dpi;
    EXPECT_EQ(glm::round(content / scale), glm::vec2(301, 201)) << dpi;
  }
}

TEST(Win32WindowTest, TheSmallestSizeOfTheOldScaleDoesNotHoldBackTheNewOne) {
  fruit::Injector<IWindow, IWindowSystem> injector(getComponent);
  IWindowSystem& system = *injector.get<IWindowSystem*>();
  const std::unique_ptr<IWindow> tool = system.createWindow({.title = "tool", .width = 300, .height = 200, .visible = false});
  tool->setMinimumSize({300, 200});
  const HWND window = handleOf(*tool);
  // Half as large, as a monitor with half the scale asks for. A hook sees what GLFW made of
  // it before the smallest size is set anew (which makes it larger again: in Wine the window's
  // scale stays as it was).
  int smallest = 100000;
  const detail::MessageHookId hook =
      detail::addMessageHook(window, [&smallest](HWND at, UINT message, WPARAM, LPARAM&) -> std::optional<LRESULT> {
        if (message == WM_SIZE) {
          RECT content{};
          GetClientRect(at, &content);
          smallest = std::min(smallest, static_cast<int>(content.right));
        }
        return std::nullopt;
      });
  RECT outer{};
  GetWindowRect(window, &outer);
  RECT suggested{outer.left, outer.top, outer.left + ((outer.right - outer.left) / 2), outer.top + ((outer.bottom - outer.top) / 2)};
  SendMessageW(window, WM_DPICHANGED, MAKEWPARAM(96, 96), reinterpret_cast<LPARAM>(&suggested));
  detail::removeMessageHook(window, hook);
  EXPECT_LT(smallest, static_cast<int>(200 * tool->contentScale()));
  system.pollEvents();
  EXPECT_GE(tool->framebufferSize().width, static_cast<int>(300 * tool->contentScale()));
}
#endif

#if defined(__APPLE__)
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
  // As converting input methods do: attributed text, underlined, the clause `thick` thicker.
  void markClause(const char* text, Range thick, Range selected) const {
    const auto type = [](const char* name) { return reinterpret_cast<id>(objc_getClass(name)); };
    const id attributed = send<id>(send<id>(type("NSMutableAttributedString"), "alloc"), "initWithString:", string(text));
    const auto underline = [&](int style, Range range) {
      send(attributed, "addAttribute:value:range:", string("NSUnderline"), send<id>(type("NSNumber"), "numberWithInt:", style), range);
    };
    underline(1, Range{0, send<unsigned long>(attributed, "length")});
    underline(2, thick);
    send(view_, "setMarkedText:selectedRange:replacementRange:", attributed, selected, kNowhere);
    send(attributed, "release");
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

TEST(MacTextInputTest, ReportsTheClauseBeingConverted) {
  fruit::Injector<IWindow, IWindowSystem> injector(getComponent);
  IWindow& window = *injector.get<IWindow*>();
  const InputMethod ime{window};
  window.setTextInput(TextInputArea{.position = {40, 50}, .size = {2, 20}});
  (void)polled(window);
  const auto clause = [&window] {
    const std::vector<InputEvent> events = polled(window);
    const auto* event = events.size() == 1 ? std::get_if<CompositionEvent>(events.data()) : nullptr;
    return event != nullptr ? std::pair{event->clauseStart, event->clauseEnd} : std::pair<std::size_t, std::size_t>{99, 99};
  };
  using Clause = std::pair<std::size_t, std::size_t>;
  ime.markClause("abcde", {1, 2}, {3, 0});  // by its underline
  EXPECT_EQ(clause(), (Clause{1, 3}));
  ime.markClause("abcde", {3, 2}, {0, 1});  // which counts more than the selection
  EXPECT_EQ(clause(), (Clause{3, 5}));
  ime.markClause("abcde", {0, 0}, {1, 3});  // all the same: what is selected
  EXPECT_EQ(clause(), (Clause{1, 4}));
  ime.markClause("abcde", {0, 0}, {5, 0});
  EXPECT_EQ(clause(), (Clause{0, 0}));
  window.cancelComposition();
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
  EXPECT_EQ(polled(window), (std::vector<InputEvent>{KeyEvent{.key = Key::A, .place = Key::A}, TextEvent{U'a'}}));
}

// The real menu bar, looked at and chosen in by code: nothing is shown.
class MacMenuTest : public ::testing::Test {
 protected:
  static fruit::Component<IWindow, IWindowSystem, ISystemMenu> component() {
    return fruit::createComponent()
        .registerProvider([] { return WindowConfig{.title = "main", .width = 320, .height = 200, .visible = false}; })
        .install(getWindowComponent);
  }
  void SetUp() override { usual = titles(bar()); }

  static id app() { return send<id>(type("NSApplication"), "sharedApplication"); }
  static id bar() { return send<id>(app(), "mainMenu"); }
  static id type(const char* name) { return reinterpret_cast<id>(objc_getClass(name)); }
  static id item(id menu, long index) { return send<id>(menu, "itemAtIndex:", index); }
  static id submenu(id menu, long index) { return send<id>(item(menu, index), "submenu"); }
  static std::string utf8(id string) { return send<const char*>(string, "UTF8String"); }
  static std::string title(id of) { return utf8(send<id>(of, "title")); }
  // "-": a line.
  static std::vector<std::string> titles(id menu) {
    std::vector<std::string> all;
    for (long i = 0; i < send<long>(menu, "numberOfItems"); ++i) {
      all.push_back(send<signed char>(item(menu, i), "isSeparatorItem") != 0 ? "-" : title(item(menu, i)));
    }
    return all;
  }
  static void choose(id menu, long index) { send(menu, "performActionForItemAtIndex:", index); }
  // As the system does with a key before a window gets it; whether the menus used it.
  static bool pressed(const char* character, unsigned long modifiers) {
    using Make = id (*)(id, SEL, unsigned long, CGPoint, unsigned long, double, long, id, id, id, signed char, unsigned short);
    const id text = InputMethod::string(character);
    const id event = reinterpret_cast<Make>(objc_msgSend)(
        type("NSEvent"),
        sel_registerName("keyEventWithType:location:modifierFlags:timestamp:windowNumber:context:characters:"
                         "charactersIgnoringModifiers:isARepeat:keyCode:"),
        10UL, CGPoint{0, 0}, modifiers, 0.0, 0L, nullptr, text, text, 0, 0);
    return send<signed char>(bar(), "performKeyEquivalent:", event) != 0;
  }
  static constexpr unsigned long kCommand = 1UL << 20U;
  static constexpr unsigned long kShift = 1UL << 17U;

  static std::vector<MenuItem> menus() {
    return {{.label = "File",
             .submenu = {{.label = "New", .shortcut = {.key = Key::N}, .id = "new"},
                         {.label = "Save", .enabled = false, .shortcut = {.key = Key::S}},
                         {.label = "Recent", .submenu = {{.label = "a.txt"}, {.label = "b.txt", .shortcut = {.key = Key::B, .shift = true}}}},
                         {.separator = true},
                         {.label = "Preferences", .role = MenuRole::Settings},
                         {.label = "Exit", .role = MenuRole::Quit}}},
            editMenu(),
            {.label = "Window", .submenu = {{.label = "Next", .checked = true}}, .role = MenuRole::Window},
            {.label = "Help", .submenu = {{.label = "Manual"}, {.label = "About it", .role = MenuRole::About}}, .role = MenuRole::Help}};
  }

  fruit::Injector<IWindow, IWindowSystem, ISystemMenu> injector{component};
  IWindow& window{*injector.get<IWindow*>()};
  ISystemMenu& menu{*injector.get<ISystemMenu*>()};
  std::vector<std::string> usual;
};

TEST_F(MacMenuTest, TheMenusGoBetweenAndIntoTheSystems) {
  ASSERT_TRUE(menu.available());
  const std::vector<std::string> application = titles(submenu(bar(), 0));
  const id windowMenu = send<id>(app(), "windowsMenu");
  const std::vector<std::string> windows = titles(windowMenu);
  menu.setMenus(menus());
  std::vector<std::string> wanted = usual;
  wanted.insert(wanted.begin() + 1, {"File", "Edit"});
  wanted.emplace_back("Help");
  EXPECT_EQ(titles(bar()), wanted);
  EXPECT_EQ(send<id>(app(), "helpMenu"), submenu(bar(), static_cast<long>(wanted.size()) - 1));
  // Without Settings and Quit, which are in the application menu, and the line before them.
  const id file = submenu(bar(), 1);
  EXPECT_EQ(titles(file), (std::vector<std::string>{"New", "Save", "Recent"}));
  EXPECT_EQ(titles(submenu(file, 2)), (std::vector<std::string>{"a.txt", "b.txt"}));
  std::vector<std::string> withSettings = application;
  withSettings.insert(withSettings.begin() + 2, {"Preferences", "-"});
  EXPECT_EQ(titles(submenu(bar(), 0)), withSettings);
  EXPECT_EQ(titles(windowMenu)[0], "Next");
  EXPECT_EQ(titles(windowMenu)[1], "-");
  EXPECT_EQ(send<long>(item(windowMenu, 0), "state"), 1);
  EXPECT_EQ(utf8(send<id>(item(file, 0), "keyEquivalent")), "n");
  EXPECT_EQ(send<unsigned long>(item(submenu(file, 2), 1), "keyEquivalentModifierMask"), kCommand | kShift);

  menu.setMenus({});
  EXPECT_EQ(titles(bar()), usual);
  EXPECT_EQ(titles(submenu(bar(), 0)), application);
  EXPECT_EQ(titles(windowMenu), windows);
}

TEST_F(MacMenuTest, ItemsThatStayAreChangedNotReplaced) {
  menu.setMenus(menus());
  const id file = submenu(bar(), 1);
  const id first = item(file, 0);
  std::vector<MenuItem> changed = menus();
  changed[0].submenu[0].checked = true;
  changed[0].submenu[1].enabled = true;
  changed[0].submenu.insert(changed[0].submenu.begin() + 2, MenuItem{.label = "Close"});
  menu.setMenus(changed);
  EXPECT_EQ(submenu(bar(), 1), file);
  EXPECT_EQ(item(file, 0), first);
  EXPECT_EQ(send<long>(first, "state"), 1);
  EXPECT_EQ(titles(file), (std::vector<std::string>{"New", "Save", "Close", "Recent"}));
  choose(submenu(file, 3), 1);
  EXPECT_EQ(menu.takeChoices(), (std::vector<std::vector<int>>{{0, 3, 1}}));
}

TEST_F(MacMenuTest, ChoicesAndShortcutsArriveOnce) {
  menu.setMenus(menus());
  window.pollEvents();
  const id file = submenu(bar(), 1);
  choose(file, 0);
  choose(file, 1);  // disabled
  EXPECT_EQ(menu.takeChoices(), (std::vector<std::vector<int>>{{0, 0}}));
  EXPECT_TRUE(menu.takeChoices().empty());
  window.pollEvents();
  EXPECT_TRUE(window.hadInput());  // woken for it
  EXPECT_TRUE(pressed("n", kCommand));
  EXPECT_TRUE(pressed(",", kCommand));
  EXPECT_TRUE(pressed("q", kCommand));
  (void)pressed("s", kCommand);  // disabled
  EXPECT_FALSE(pressed("j", kCommand));
  EXPECT_EQ(menu.takeChoices(), (std::vector<std::vector<int>>{{0, 0}, {0, 4}, {0, 5}}));
  window.pollEvents();
  EXPECT_FALSE(window.shouldClose());  // Quit is the program's now
  choose(submenu(bar(), 0), 0);        // About
  EXPECT_EQ(menu.takeChoices(), (std::vector<std::vector<int>>{{3, 1}}));
}

TEST_F(MacMenuTest, KeysThatCouldBeTypingStayWithTheWindow) {
  menu.setMenus({{.label = "File", .submenu = {{.label = "Remove", .shortcut = {.key = Key::Delete, .primary = false}}, {.label = "Run", .shortcut = {.key = Key::F5, .primary = false}}}}});
  EXPECT_EQ(utf8(send<id>(item(submenu(bar(), 1), 0), "keyEquivalent")), "");
  EXPECT_NE(utf8(send<id>(item(submenu(bar(), 1), 1), "keyEquivalent")), "");
}

TEST_F(MacMenuTest, EditCommandsAreKeysOfTheWindow) {
  menu.setMenus(menus());
  const id edit = submenu(bar(), 2);
  EXPECT_EQ(send<id>(item(edit, 4), "target"), nullptr);  // whatever has the keyboard
  EXPECT_EQ(send<SEL>(item(edit, 4), "action"), sel_registerName("copy:"));
  const id view = send<id>(static_cast<id>(window.nativeHandle().window), "contentView");
  (void)polled(window);
  send(view, "copy:", static_cast<id>(nullptr));
  const KeyModifiers command{.super = true};
  EXPECT_EQ(polled(window), (std::vector<InputEvent>{KeyEvent{.key = Key::C, .modifiers = command, .place = Key::C},
                                                     KeyEvent{.key = Key::C, .action = KeyAction::Release, .modifiers = command, .place = Key::C}}));
  send(view, "redo:", static_cast<id>(nullptr));
  const std::vector<InputEvent> redo = polled(window);
  ASSERT_EQ(redo.size(), 2U);
  EXPECT_TRUE(matchesShortcut(menuShortcut({.role = MenuRole::Redo}, ShortcutStyle::Mac), std::get<KeyEvent>(redo[0]), ShortcutStyle::Mac));
}
#endif

}  // namespace
