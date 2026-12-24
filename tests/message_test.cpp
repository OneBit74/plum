// SPDX-License-Identifier: MPL-2.0
// setMessageHandler(): where the engine's messages go; and the version macros.
#include "plum/plum.hpp"  // alone and first: it needs nothing before it

#include <gtest/gtest.h>

#include <atomic>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace plum;

class MessageTest : public ::testing::Test {
 protected:
  void TearDown() override { setMessageHandler({}); }
};

TEST_F(MessageTest, GoToStderrUntilTheProgramTakesThem) {
  testing::internal::CaptureStderr();
  sendMessage({.source = "engine", .text = "to stderr"});
  std::vector<std::string> taken;
  setMessageHandler([&](const Message& message) {
    taken.push_back(std::to_string(static_cast<int>(message.level)) + std::string{message.source} + "|" + std::string{message.text});
  });
  sendMessage({.level = MessageLevel::Error, .source = "engine", .text = "to the program"});
  detail::say(MessageLevel::Warning, "engine", "%s is %d", "answer", 42);
  setMessageHandler({});
  sendMessage({.source = "engine", .text = "again"});
  EXPECT_EQ(testing::internal::GetCapturedStderr(), "engine: to stderr\nengine: again\n");
  EXPECT_EQ(taken, (std::vector<std::string>{"2engine|to the program", "1engine|answer is 42"}));
}

TEST_F(MessageTest, TheEnginesOwnArriveThere) {
  std::vector<std::string> sources;
  setMessageHandler([&](const Message& message) { sources.emplace_back(message.source); });
  const flecs::world world;
  EXPECT_FALSE(detail::addBehavior(world, {}));  // without a name
  EXPECT_EQ(sources, std::vector<std::string>{"plum"});
}

TEST_F(MessageTest, AHandlerCanBeReplacedWhileOthersSend) {
  std::atomic<int> count{0};
  setMessageHandler([&](const Message&) { ++count; });
  std::thread sender{[] {
    for (int i = 0; i < 1000; ++i) {
      sendMessage({.source = "thread", .text = "x"});
    }
  }};
  for (int i = 0; i < 1000; ++i) {
    setMessageHandler([&](const Message&) { ++count; });
  }
  sender.join();
  EXPECT_EQ(count, 1000);
}

TEST(VersionTest, IsTheOneOfTheCMakePackage) {
  EXPECT_STREQ(PLUM_VERSION_STRING, PLUM_TEST_PROJECT_VERSION);
  static_assert(PLUM_VERSION >= PLUM_MAKE_VERSION(0, 2, 0));
  static_assert(PLUM_MAKE_VERSION(1, 0, 0) > PLUM_MAKE_VERSION(0, 99, 99));
}

}  // namespace
