// SPDX-License-Identifier: MPL-2.0
// What file dialogs have in common on every system (plum/platform/src/file_dialogs.cpp): one
// at a time, one result each, on the UI thread, and an end with their owner.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

#include "fake_windows.hpp"
#include "file_dialogs.hpp"
#include "ui_fixture.hpp"
#include "window_system_choice.hpp"

namespace {

using namespace plum;
using namespace plum::testing_support;
using Outcomes = std::vector<FileDialogOutcome>;

// A system that notes what it is asked to show.
class FakeSystem final : public detail::ISystemDialogs {
 public:
  struct Log {
    std::vector<detail::DialogRequest> requests;
    std::vector<Done> answers;  // one per request, usable after the dialog went
    std::vector<FileDialogKind> delivered;
    int closed{0};
  };
  class Shown final : public detail::SystemDialog {
   public:
    explicit Shown(Log& log) : log_(&log) {}
    ~Shown() override { ++log_->closed; }

   private:
    Log* log_;
  };

  explicit FakeSystem(Log& log) : log_(&log) {}
  [[nodiscard]] bool supports(FileDialogKind kind) const override { return kind != FileDialogKind::Folder; }
  [[nodiscard]] std::unique_ptr<detail::SystemDialog> open(const detail::DialogRequest& request, Done done) override {
    log_->requests.push_back(request);
    log_->answers.push_back(std::move(done));
    return std::make_unique<Shown>(*log_);
  }
  void delivered(FileDialogKind kind, const FileDialogResult& /*result*/) override { log_->delivered.push_back(kind); }

 private:
  Log* log_;
};

class FileDialogTest : public UiFixture {
 protected:
  FileDialogTest() {
    dialogs.emplace(std::make_unique<FakeSystem>(shown));
    ui.setFileDialogs(&*dialogs);
  }
  FileDialogCallback note() {
    return [this](const FileDialogResult& result) {
      outcomes.push_back(result.outcome);
      last = result;
    };
  }

  FakeSystem::Log shown;
  std::optional<detail::FileDialogs> dialogs;
  Outcomes outcomes;
  FileDialogResult last;
};

TEST_F(FileDialogTest, TheResultArrivesOnceWithTheNextFrameFromAnyThread) {
  dialogs->open({.title = "Pick", .filters = {{"Pictures", {"png"}}}}, note());
  ASSERT_EQ(shown.requests.size(), 1U);
  EXPECT_EQ(shown.requests[0].kind, FileDialogKind::Open);
  EXPECT_EQ(shown.requests[0].options.title, "Pick");
  EXPECT_TRUE(dialogs->isOpen());
  std::thread([this] {
    shown.answers[0]({.outcome = FileDialogOutcome::Chosen, .paths = {"/x/a.png"}});
    shown.answers[0]({.outcome = FileDialogOutcome::Cancelled});  // only the first counts
  }).join();
  EXPECT_TRUE(outcomes.empty());
  frame();
  frame();
  EXPECT_EQ(outcomes, (Outcomes{FileDialogOutcome::Chosen}));
  EXPECT_TRUE(last.chosen());
  EXPECT_EQ(last.paths, (std::vector<std::filesystem::path>{"/x/a.png"}));
  EXPECT_FALSE(dialogs->isOpen());
  EXPECT_EQ(shown.closed, 1);
  EXPECT_EQ(shown.delivered, (std::vector<FileDialogKind>{FileDialogKind::Open}));
}

TEST_F(FileDialogTest, ASecondDialogIsBusyAndLeavesTheFirstAlone) {
  dialogs->open({}, note());
  dialogs->save({}, note());
  EXPECT_TRUE(outcomes.empty());  // never from within the call
  frame();
  EXPECT_EQ(outcomes, (Outcomes{FileDialogOutcome::Busy}));
  EXPECT_TRUE(dialogs->isOpen());
  EXPECT_EQ(shown.requests.size(), 1U);
  shown.answers[0]({.outcome = FileDialogOutcome::Cancelled});
  frame();
  EXPECT_EQ(outcomes, (Outcomes{FileDialogOutcome::Busy, FileDialogOutcome::Cancelled}));
}

TEST_F(FileDialogTest, TheCallbackMayOpenTheNextOne) {
  dialogs->open({}, [this](const FileDialogResult&) { dialogs->save({.suggestedName = "b.txt"}, note()); });
  shown.answers[0]({.outcome = FileDialogOutcome::Chosen, .paths = {"/x/a.txt"}});
  frame();
  ASSERT_EQ(shown.requests.size(), 2U);
  EXPECT_EQ(shown.requests[1].options.suggestedName, "b.txt");
  EXPECT_TRUE(dialogs->isOpen());
  shown.answers[1]({.outcome = FileDialogOutcome::Chosen, .paths = {"/x/b.txt"}});
  frame();
  EXPECT_EQ(outcomes, (Outcomes{FileDialogOutcome::Chosen}));
}

TEST_F(FileDialogTest, CancelClosesItAtOnceAndALateAnswerIsNoResult) {
  dialogs->cancel();  // none open
  dialogs->open({}, note());
  dialogs->cancel();
  EXPECT_FALSE(dialogs->isOpen());
  EXPECT_EQ(shown.closed, 1);
  EXPECT_TRUE(outcomes.empty());
  dialogs->open({}, note());  // before the first one's callback
  shown.answers[0]({.outcome = FileDialogOutcome::Chosen, .paths = {"/x/late"}});
  frame();
  EXPECT_EQ(outcomes, (Outcomes{FileDialogOutcome::Cancelled}));
  EXPECT_TRUE(dialogs->isOpen());
}

// The answer is on its way to the UI thread when the program cancels.
TEST_F(FileDialogTest, CancelledAfterTheAnswerButBeforeItArrivedIsCancelledOnce) {
  dialogs->open({}, note());
  shown.answers[0]({.outcome = FileDialogOutcome::Chosen, .paths = {"/x/a.png"}});
  dialogs->cancel();
  dialogs->open({}, note());
  frame();
  frame();
  EXPECT_EQ(outcomes, (Outcomes{FileDialogOutcome::Cancelled}));
  EXPECT_TRUE(shown.delivered.empty());
  EXPECT_TRUE(dialogs->isOpen()) << "the next one is not touched";
  shown.answers[1]({.outcome = FileDialogOutcome::Chosen, .paths = {"/x/b.png"}});
  frame();
  EXPECT_EQ(outcomes, (Outcomes{FileDialogOutcome::Cancelled, FileDialogOutcome::Chosen}));
}

TEST_F(FileDialogTest, TheSystemGetsOwnersOfItsOwnKindOnly) {
  int something = 0;
  FakeWindow owner{WindowConfig{}};
  owner.handle = {.window = &something};
  dialogs->open({.owner = &owner}, note());
  EXPECT_EQ(shown.requests.back().owner.window, &something);
  dialogs->windowGoes(owner);
  // A wl_surface is no X11 window.
  owner.handle = {.window = &something, .display = &something, .kind = NativeWindowKind::Wayland};
  dialogs->open({.owner = &owner}, note());
  EXPECT_EQ(shown.requests.back().owner.window, nullptr);
  dialogs->windowGoes(owner);  // still its owner
  EXPECT_FALSE(dialogs->isOpen());
}

TEST(WindowSystemChoiceTest, X11UnlessWaylandIsAskedFor) {
  using detail::WindowSystemChoice;
  EXPECT_EQ(detail::windowSystemChoice(nullptr), WindowSystemChoice::X11);
  EXPECT_EQ(detail::windowSystemChoice(""), WindowSystemChoice::X11);
  EXPECT_EQ(detail::windowSystemChoice("x11"), WindowSystemChoice::X11);
  EXPECT_EQ(detail::windowSystemChoice("wayland"), WindowSystemChoice::Wayland);
  try {
    static_cast<void>(detail::windowSystemChoice("Mir"));
    FAIL();
  } catch (const std::runtime_error& error) {
    EXPECT_STREQ(error.what(), "PLUM_WINDOW_SYSTEM: \"Mir\" is no window system (x11 or wayland)");
  }
}

TEST(WindowSystemChoiceTest, AFailureSaysWhatToDo) {
  using detail::WindowSystemChoice;
  EXPECT_EQ(detail::windowSystemFailure(WindowSystemChoice::X11, true, nullptr), "glfwInit failed");
  EXPECT_THAT(detail::windowSystemFailure(WindowSystemChoice::Wayland, false, "wayland-0"), ::testing::HasSubstr("built without Wayland"));
  EXPECT_THAT(detail::windowSystemFailure(WindowSystemChoice::Wayland, true, "wayland-7"), ::testing::HasSubstr("WAYLAND_DISPLAY is \"wayland-7\""));
  EXPECT_THAT(detail::windowSystemFailure(WindowSystemChoice::Wayland, true, nullptr), ::testing::HasSubstr("WAYLAND_DISPLAY is not set"));
}

TEST_F(FileDialogTest, ADialogEndsWithItsOwnerOnly) {
  const FakeWindow owner{WindowConfig{}};
  const FakeWindow other{WindowConfig{}};
  dialogs->open({.owner = &owner}, note());
  EXPECT_EQ(shown.requests[0].options.owner, nullptr);  // the system gets its handle only
  dialogs->windowGoes(other);
  EXPECT_TRUE(dialogs->isOpen());
  dialogs->windowGoes(owner);
  EXPECT_FALSE(dialogs->isOpen());
  EXPECT_EQ(shown.closed, 1);  // before the window is
  frame();
  EXPECT_EQ(outcomes, (Outcomes{FileDialogOutcome::Cancelled}));
}

TEST_F(FileDialogTest, WhatASystemLacksIsUnavailable) {
  EXPECT_FALSE(dialogs->supports(FileDialogKind::Folder));
  dialogs->chooseFolder({}, note());
  EXPECT_TRUE(outcomes.empty());
  frame();
  EXPECT_EQ(outcomes, (Outcomes{FileDialogOutcome::Unavailable}));
  EXPECT_FALSE(last.message.empty());
}

TEST_F(FileDialogTest, AfterTheirEndNothingIsCalled) {
  dialogs->open({}, note());
  dialogs->open({}, note());
  dialogs.reset();
  EXPECT_EQ(shown.closed, 1);
  shown.answers[0]({.outcome = FileDialogOutcome::Cancelled});
  frame();
  EXPECT_TRUE(outcomes.empty());
}

TEST_F(FileDialogTest, AStartFolderIsMadeAbsolute) {
  dialogs->open({.folder = "somewhere"}, note());
  EXPECT_EQ(shown.requests[0].options.folder, std::filesystem::absolute("somewhere"));
}

TEST(FileDialogsAloneTest, WithoutAWayToTheUiThreadTheySaySo) {
  FakeSystem::Log log;
  detail::FileDialogs dialogs{std::make_unique<FakeSystem>(log)};
  FileDialogResult last;
  dialogs.open({}, [&last](const FileDialogResult& result) { last = result; });
  EXPECT_EQ(last.outcome, FileDialogOutcome::Unavailable);
  EXPECT_NE(last.message.find("setFileDialogs"), std::string::npos);
  EXPECT_TRUE(log.requests.empty());
}

}  // namespace
