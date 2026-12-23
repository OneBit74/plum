// SPDX-License-Identifier: MPL-2.0
// What AccessKit's adapters have in common (plum/accessibility/src/accesskit_window.hpp),
// with an adapter of the tests' own that calls the handlers from another thread, as the one
// for Linux always does.
#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <accesskit.h>

#include "accesskit_nodes.hpp"
#include "accesskit_window.hpp"

namespace {

using namespace plum;

// Counts what other threads than the one that made it ask for.
class ThreadWindow final : public IWindow {
 public:
  void pollEvents() override { ask(); }
  [[nodiscard]] std::span<const InputEvent> inputEvents() const override { return ask(), std::span<const InputEvent>{}; }
  [[nodiscard]] bool hadInput() const override { return ask(), false; }
  bool takeContentLost() override { return ask(), false; }
  [[nodiscard]] bool shouldClose() const override { return ask(), false; }
  [[nodiscard]] bool isVisible() const override { return ask(), true; }
  [[nodiscard]] bool isFocused() const override { return ask(), true; }
  void waitEvents(double) override { ask(); }
  void wake() override { ++wakes; }
  [[nodiscard]] FramebufferSize framebufferSize() const override { return ask(), FramebufferSize{}; }
  [[nodiscard]] float contentScale() const override { return ask(), scale; }
  [[nodiscard]] PointerState pointer() const override { return ask(), PointerState{}; }
  [[nodiscard]] NativeWindowHandle nativeHandle() const override { return ask(), NativeWindowHandle{}; }

  float scale{2.0F};
  std::atomic<int> wakes{0};
  mutable std::atomic<int> asked{0};

 private:
  void ask() const {
    if (std::this_thread::get_id() != thread_) {
      ++asked;
    }
  }
  std::thread::id thread_{std::this_thread::get_id()};
};

// Takes over an update; what is in it as text.
std::string take(accesskit_tree_update* update) {
  if (update == nullptr) {
    return "(none)";
  }
  char* text = accesskit_tree_update_debug(update);
  std::string result = text;
  accesskit_string_free(text);
  accesskit_tree_update_free(update);
  return result;
}

class FakeAdapter final : public detail::AccessKitWindow {
 public:
  FakeAdapter(IWindow* window, std::string title) : AccessKitWindow(window, std::move(title)) {}

  std::string connect() const { return connect(handlerData()); }
  // The tree the handler gives, called from another thread.
  static std::string connect(void* data) {
    std::string tree;
    std::thread{[&] { tree = take(activate(data)); }}.join();
    return tree;
  }
  void disconnect() const {
    std::thread{[data = handlerData()] { deactivate(data); }}.join();
  }
  [[nodiscard]] void* data() const { return handlerData(); }

  std::optional<std::string> pushed;  // the last update
  bool reconnects{false};             // another reader connects just before AccessKit asks for it

 private:
  void push(accesskit_tree_update_factory make, void* data) override {
    if (std::exchange(reconnects, false)) {
      connect();
    }
    pushed = take(make(data));
  }
};

class AccessKitWindowTest : public ::testing::Test {
 protected:
  // As UiSystem's frames: the requests are taken, then changes are sent.
  void frame(std::uint64_t activation) {
    (void)adapter->takeActions();
    adapter->pushed.reset();
    adapter->update({.nodes = {{.id = kAccessWindowNode, .role = AccessRole::Window, .children = {7}},
                               {.id = 7, .role = AccessRole::Button, .name = "Save"}},
                     .focus = 7,
                     .activation = activation});
  }

  ThreadWindow window;
  std::unique_ptr<FakeAdapter> adapter = std::make_unique<FakeAdapter>(&window, "Notes");
};

TEST_F(AccessKitWindowTest, ReadersConnectFromOtherThreads) {
  EXPECT_FALSE(adapter->active());
  frame(0);
  EXPECT_FALSE(adapter->pushed) << "nobody listens";
  window.scale = 1.5F;
  frame(0);
  const std::string tree = adapter->connect();
  EXPECT_NE(tree.find("Notes"), std::string::npos) << tree;
  EXPECT_NE(tree.find("1.5"), std::string::npos) << "the scale of the last frame: " << tree;
  EXPECT_TRUE(adapter->active());
  EXPECT_EQ(adapter->activations(), 1U);
  EXPECT_EQ(window.wakes, 1) << "a frame, to send the rest";
  EXPECT_EQ(window.asked, 0) << "windows are for the UI thread only";
  frame(1);
  ASSERT_TRUE(adapter->pushed);
  EXPECT_NE(adapter->pushed->find("Save"), std::string::npos) << *adapter->pushed;
}

TEST_F(AccessKitWindowTest, ReadersGoAndComeBack) {
  adapter->connect();
  frame(1);
  adapter->disconnect();
  EXPECT_FALSE(adapter->active());
  frame(1);
  EXPECT_FALSE(adapter->pushed);
  adapter->connect();
  EXPECT_TRUE(adapter->active());
  EXPECT_EQ(adapter->activations(), 2U) << "everything has to be sent again";
}

// AccessKit aborts the process on nodes it does not know, and after a new connection it knows
// only the window.
TEST_F(AccessKitWindowTest, ChangesForAnEarlierConnectionAreLeftOut) {
  adapter->connect();
  adapter->reconnects = true;
  frame(1);
  ASSERT_TRUE(adapter->pushed);
  EXPECT_EQ(adapter->pushed->find("Save"), std::string::npos) << *adapter->pushed;
  EXPECT_EQ(adapter->activations(), 2U);
  frame(1);
  EXPECT_EQ(adapter->pushed->find("Save"), std::string::npos) << "connected before the update, but after its tree";
  frame(2);
  EXPECT_NE(adapter->pushed->find("Save"), std::string::npos) << *adapter->pushed;
}

// On Linux the adapter's thread may still call them after the adapter was freed.
TEST_F(AccessKitWindowTest, HandlersFindNothingOnceTheConnectionIsGone) {
  void* data = adapter->data();
  adapter.reset();
  EXPECT_EQ(FakeAdapter::connect(data), "(none)");
  EXPECT_EQ(window.wakes, 0);
}

// Readers scroll to a line of a text field by naming the node of its run.
TEST(AccessKitNodes, ALineToScrollToIsARunOfItsField) {
  constexpr std::uint64_t kField = 42;
  constexpr std::uint64_t kThirdRun = (std::uint64_t{1} << 63U) | (std::uint64_t{3} << 48U) | kField;
  accesskit_action_request request{};
  request.action = ACCESSKIT_ACTION_SCROLL_INTO_VIEW;
  request.target_node = kThirdRun;
  const std::optional<AccessActionRequest> line = detail::readRequest(request);
  ASSERT_TRUE(line);
  EXPECT_EQ(line->action, AccessAction::ScrollIntoView);
  EXPECT_EQ(line->target, kField);
  EXPECT_EQ(line->run, 2U);
  request.target_node = kField;
  const std::optional<AccessActionRequest> whole = detail::readRequest(request);
  ASSERT_TRUE(whole);
  EXPECT_EQ(whole->target, kField);
  EXPECT_FALSE(whole->run);
}

// AccessKit's adapters take the text of a label from its value, the name of all others from
// their label.
TEST(AccessKitNodes, TheTextOfALabelIsItsValue) {
  const auto sent = [](AccessRole role) {
    detail::SentTexts texts;
    accesskit_tree_update* update = accesskit_tree_update_with_focus(1);
    detail::pushNode(update, {.id = 1, .role = role, .name = "Ready"}, "", texts);
    return take(update);
  };
  const std::string label = sent(AccessRole::Label);
  EXPECT_NE(label.find("value: \"Ready\""), std::string::npos) << label;
  const std::string button = sent(AccessRole::Button);
  EXPECT_NE(button.find("label: \"Ready\""), std::string::npos) << button;
}

}  // namespace
