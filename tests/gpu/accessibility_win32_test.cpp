// SPDX-License-Identifier: MPL-2.0
// What AccessKit's adapter makes of the engine's tree on Windows: a UI Automation client on a
// thread of its own reads and uses a real (hidden) window while this one draws frames, as
// Narrator does from another process. In Wine as far as its UI Automation goes.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <utility>

#include <flecs.h>
#include <fruit/fruit.h>
#include <glm/glm.hpp>

#include "win32_window.hpp"

#include <uiautomation.h>

#include "mocks.hpp"
#include "plum/accessibility/accessibility_component.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/platform/window_component.hpp"
#include "plum/text/slug_font_data.hpp"

namespace {

using namespace plum;
using namespace std::chrono_literals;
using ::testing::_;

fruit::Component<IWindow, IWindowSystem, IAccessibility> getComponent() {
  return fruit::createComponent()
      .registerProvider([] { return WindowConfig{.title = "reader", .width = 400, .height = 300, .visible = false}; })
      .install(getWindowComponent)
      .install(getAccessibilityComponent);
}

// A COM reference.
template <class T>
struct Release {
  void operator()(T* object) const { object->Release(); }
};
template <class T>
using Com = std::unique_ptr<T, Release<T>>;

bool inWine() { return GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr; }

// A property as text; numbers in digits.
std::string property(IUIAutomationElement& element, PROPERTYID id) {
  VARIANT value;
  VariantInit(&value);
  if (FAILED(element.GetCurrentPropertyValueEx(id, FALSE, &value))) {
    return "(failed)";
  }
  std::string text = "(none)";
  if (value.vt == VT_BSTR && value.bstrVal != nullptr) {
    text.clear();
    for (const wchar_t* c = value.bstrVal; *c != 0; ++c) {
      text += static_cast<char>(*c);  // the tests use ASCII
    }
  } else if (value.vt == VT_I4) {
    text = std::to_string(value.lVal);
  } else if (value.vt == VT_BOOL) {
    text = value.boolVal != VARIANT_FALSE ? "true" : "false";
  }
  VariantClear(&value);
  return text;
}

class WindowsReaderTest : public ::testing::Test {
 protected:
  void SetUp() override {
    const auto font = std::make_shared<SlugFont>(
        FontFace{std::filesystem::path{PLUM_TEST_ASSETS_DIR} / "fonts" / "Inter-Regular.ttf"});
    ON_CALL(renderer, font(_)).WillByDefault(::testing::Return(font));
    ON_CALL(renderer, viewportSize()).WillByDefault(::testing::Return(glm::vec2{400, 300}));
    ON_CALL(renderer, contentScale()).WillByDefault(::testing::Return(window->contentScale()));
    ui.setAccessibility(access);
  }
  void frame() {
    window->pollEvents();
    ui.update(root, {.pointer = {}, .window = window}, renderer);
  }
  [[nodiscard]] HWND handle() const { return static_cast<HWND>(window->nativeHandle().window); }

  // Runs `read` as a client on another thread, and frames here meanwhile.
  void asReader(const std::function<void(IUIAutomation&)>& read) {
    std::atomic<bool> done{false};
    std::thread reader{[&] {
      ASSERT_TRUE(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)));
      {
        IUIAutomation* automation = nullptr;
        EXPECT_TRUE(SUCCEEDED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER,
                                               __uuidof(IUIAutomation), reinterpret_cast<void**>(&automation))));
        if (automation != nullptr) {
          const Com<IUIAutomation> owned{automation};
          read(*automation);
        }
      }
      CoUninitialize();
      done = true;
    }};
    while (!done) {
      frame();
      std::this_thread::sleep_for(1ms);
    }
    reader.join();
  }
  // The element called `name` in the window; asked again while the tree is on its way. (Wine
  // knows neither tree walkers nor conditions on names.)
  Com<IUIAutomationElement> find(IUIAutomation& automation, const std::string& name) const {
    IUIAutomationCondition* made = nullptr;
    if (FAILED(automation.CreateTrueCondition(&made)) || made == nullptr) {
      return nullptr;
    }
    const Com<IUIAutomationCondition> all{made};
    for (int attempt = 0; attempt < 100; ++attempt) {
      IUIAutomationElement* top = nullptr;
      if (SUCCEEDED(automation.ElementFromHandle(handle(), &top)) && top != nullptr) {
        const Com<IUIAutomationElement> owned{top};
        IUIAutomationElementArray* found = nullptr;
        if (SUCCEEDED(top->FindAll(TreeScope_Subtree, all.get(), &found)) && found != nullptr) {
          const Com<IUIAutomationElementArray> elements{found};
          int count = 0;
          elements->get_Length(&count);
          for (int i = 0; i < count; ++i) {
            IUIAutomationElement* element = nullptr;
            if (SUCCEEDED(elements->GetElement(i, &element)) && element != nullptr) {
              Com<IUIAutomationElement> kept{element};
              if (property(*kept, UIA_NamePropertyId) == name) {
                return kept;
              }
            }
          }
        }
      }
      std::this_thread::sleep_for(20ms);
    }
    return nullptr;
  }

  fruit::Injector<IWindow, IWindowSystem, IAccessibility> injector{getComponent};
  IWindow* window = injector.get<IWindow*>();
  IAccessibility* access = injector.get<IAccessibility*>();
  ::testing::NiceMock<testing_support::MockRenderer> renderer;
  flecs::world world;
  UiSystem ui{world, nullptr};
  flecs::entity root = world.entity().set<Transform2D>({});
};

TEST_F(WindowsReaderTest, TheWindowAnswersReadersOnly) {
  frame();
  EXPECT_FALSE(access->active());
  EXPECT_EQ(SendMessageW(handle(), WM_GETOBJECT, 0, OBJID_CURSOR), 0) << "not the window's to answer";
  EXPECT_FALSE(access->active());
  EXPECT_NE(SendMessageW(handle(), WM_GETOBJECT, 0, UiaRootObjectId), 0);
  EXPECT_TRUE(access->active());
  EXPECT_EQ(access->activations(), 1U);
  makeButton(root, "Save");
  frame();
  frame();
  EXPECT_NE(SendMessageW(handle(), WM_GETOBJECT, 0, UiaRootObjectId), 0);
  EXPECT_EQ(access->activations(), 1U);
}

// The adapter's hook shares the window's procedure with the platform layer's own hooks, which
// come off after it.
TEST_F(WindowsReaderTest, OtherWindowsComeAndGoWithReaders) {
  IWindowSystem* system = injector.get<IWindowSystem*>();
  std::unique_ptr<IWindow> second =
      system->createWindow({.title = "second", .width = 200, .height = 100, .visible = false});
  ASSERT_NE(second, nullptr);
  const auto hwnd = static_cast<HWND>(second->nativeHandle().window);
  std::unique_ptr<IAccessibility> connection = access->forWindow(*second, "second");
  ASSERT_NE(connection, nullptr);
  EXPECT_NE(SendMessageW(hwnd, WM_GETOBJECT, 0, UiaRootObjectId), 0);
  EXPECT_TRUE(connection->active());
  EXPECT_FALSE(access->active()) << "a window each";
  SendMessageW(hwnd, WM_SETFOCUS, 0, 0);
  SendMessageW(hwnd, WM_KILLFOCUS, 0, 0);
  connection.reset();
  (void)SendMessageW(hwnd, WM_GETOBJECT, 0, UiaRootObjectId);  // nobody of ours is left to ask
  second.reset();
  frame();
}

TEST_F(WindowsReaderTest, AButtonIsFoundAndPressed) {
  const flecs::entity button = makeButton(root, "Press me");
  int presses = 0;
  bool invoked = false;
  button.observe<Click>([&presses](Click&) { ++presses; });
  asReader([&](IUIAutomation& automation) {
    const Com<IUIAutomationElement> element = find(automation, "Press me");
    ASSERT_NE(element, nullptr);
    EXPECT_EQ(property(*element, UIA_ControlTypePropertyId), std::to_string(UIA_ButtonControlTypeId));
    IUIAutomationInvokePattern* invoke = nullptr;
    if (const HRESULT result = element->GetCurrentPatternAs(UIA_InvokePatternId, __uuidof(IUIAutomationInvokePattern),
                                                            reinterpret_cast<void**>(&invoke));
        result == E_NOTIMPL && inWine()) {
      return;  // the client's side of patterns is missing there (11.8)
    }
    ASSERT_NE(invoke, nullptr);
    EXPECT_TRUE(SUCCEEDED(invoke->Invoke()));
    invoke->Release();
    invoked = true;
  });
  frame();
  EXPECT_EQ(presses, invoked ? 1 : 0);
}

TEST_F(WindowsReaderTest, TextAndTreesAreRead) {
  TextField field{};
  field.editor.setText("one two");
  spawn(root, Transform2D{}, LayoutContainer{}, LayoutItem{SizeRule::fixed(136), SizeRule::fixed(30)},
        Accessible{.name = "Title"}, std::move(field));
  spawn(root, Transform2D{.position = {0, 50}},
        TreeView{.items = {{.key = 1, .label = "Fruit", .hasChildren = true},
                           {.key = 2, .label = "Apple", .depth = 1},
                           {.key = 3, .label = "Pear", .depth = 1},
                           {.key = 4, .label = "Bread"}},
                 .expanded = {1}});
  asReader([&](IUIAutomation& automation) {
    const Com<IUIAutomationElement> title = find(automation, "Title");
    ASSERT_NE(title, nullptr);
    if (const std::string value = property(*title, UIA_ValueValuePropertyId); value != "(failed)" || !inWine()) {
      EXPECT_EQ(value, "one two");  // Wine's client does not know this property (11.8)
    }
    const Com<IUIAutomationElement> pear = find(automation, "Pear");
    ASSERT_NE(pear, nullptr);
    EXPECT_EQ(property(*pear, UIA_LevelPropertyId), "2");
    EXPECT_EQ(property(*pear, UIA_PositionInSetPropertyId), "2");
    EXPECT_EQ(property(*pear, UIA_SizeOfSetPropertyId), "2");
  });
}

}  // namespace
