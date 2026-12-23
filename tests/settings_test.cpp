// SPDX-License-Identifier: MPL-2.0
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "plum/assets/program_directory.hpp"
#include "plum/settings/settings_store.hpp"

namespace plum {
namespace {

// A backend that keeps what was saved, and counts the saves.
class RecordingBackend final : public ISettingsBackend {
 public:
  explicit RecordingBackend(SettingsValues* saved, int* saves, double delay = 1.0)
      : saved_(saved), saves_(saves), delay_(delay) {}
  std::optional<SettingsValues> load() override { return *saved_; }
  bool update(const std::function<void(SettingsValues&)>& change) override {
    change(*saved_);
    ++*saves_;
    return true;
  }
  [[nodiscard]] double flushDelay() const override { return delay_; }
  [[nodiscard]] std::string location() const override { return "recorded"; }

 private:
  SettingsValues* saved_;
  int* saves_;
  double delay_;
};

// A backend whose disk fails: what is saved cannot be read, or writing does not work.
class FailingBackend final : public ISettingsBackend {
 public:
  FailingBackend(std::optional<SettingsValues> saved, const bool* writable, std::vector<SettingsValues>* tries)
      : saved_(std::move(saved)), writable_(writable), tries_(tries) {}
  std::optional<SettingsValues> load() override { return saved_; }
  bool update(const std::function<void(SettingsValues&)>& change) override {
    SettingsValues values = saved_.value_or(SettingsValues{});
    change(values);
    tries_->push_back(values);
    if (*writable_) {
      saved_ = std::move(values);
    }
    return *writable_;
  }
  [[nodiscard]] double flushDelay() const override { return 1.0; }
  [[nodiscard]] std::string location() const override { return "failing"; }

 private:
  std::optional<SettingsValues> saved_;
  const bool* writable_;
  std::vector<SettingsValues>* tries_;
};

enum class Mode : std::uint8_t { Light, Dark, System };

TEST(SettingsFormat, RoundTripsKeysAndValuesWithSpecialCharacters) {
  const SettingsValues values{{"plain", "value"},
                              {"a=b", "x=y"},
                              {"lines", "one\ntwo\r\nthree"},
                              {"back\\slash", "c:\\dir\\"},
                              {"empty", ""},
                              {"unicode/\xC3\xA4", "\xE2\x82\xAC 5"}};
  EXPECT_EQ(parseSettings(formatSettings(values)), values);
}

TEST(SettingsFormat, SkipsCommentsEmptyAndBrokenLinesAndReadsWindowsLineEnds) {
  const SettingsValues values = parseSettings("# comment\r\n\r\nno separator\r\nkey=value\r\nother = spaced \n");
  EXPECT_EQ(values, (SettingsValues{{"key", "value"}, {"other ", " spaced "}}));
}

TEST(SettingCodecs, EncodeAndDecodeBuiltInTypes) {
  EXPECT_EQ(SettingCodec<bool>::encode(true), "true");
  EXPECT_EQ(SettingCodec<bool>::decode("false"), false);
  EXPECT_EQ(SettingCodec<bool>::decode("yes"), std::nullopt);
  EXPECT_EQ(SettingCodec<int>::decode(SettingCodec<int>::encode(-42)), -42);
  EXPECT_EQ(SettingCodec<int>::decode("12px"), std::nullopt);
  EXPECT_EQ(SettingCodec<float>::decode(SettingCodec<float>::encode(0.1F)), 0.1F);
  EXPECT_EQ(SettingCodec<double>::decode("2.5"), 2.5);
  EXPECT_EQ(SettingCodec<Mode>::decode(SettingCodec<Mode>::encode(Mode::System)), Mode::System);
  EXPECT_EQ(SettingCodec<glm::vec2>::encode({120.0F, 80.5F}), "120 80.5");
  EXPECT_EQ(SettingCodec<glm::vec2>::decode("120 80.5"), (glm::vec2{120.0F, 80.5F}));
  EXPECT_EQ(SettingCodec<glm::vec2>::decode("120"), std::nullopt);
  EXPECT_EQ(SettingCodec<glm::vec2>::decode("1 2 3"), std::nullopt);
  EXPECT_EQ(SettingCodec<glm::ivec3>::decode("1 2 3"), (glm::ivec3{1, 2, 3}));
  EXPECT_EQ(SettingCodec<glm::vec4>::decode(SettingCodec<glm::vec4>::encode({1.0F, -2.0F, 0.25F, 4.0F})),
            (glm::vec4{1.0F, -2.0F, 0.25F, 4.0F}));
}

TEST(SettingCodecs, StringListsKeepEmptyItemsAndSeparators) {
  using List = std::vector<std::string>;
  using Codec = SettingCodec<List>;
  for (const List& list : {List{}, List{""}, List{"", ""}, List{"General", "Paths"}, List{"a,b", "c\\d", ","}}) {
    EXPECT_EQ(Codec::decode(Codec::encode(list)), list);
  }
  EXPECT_EQ(Codec::encode({"General", "Paths"}), "General,Paths,");
  EXPECT_EQ(Codec::decode("unterminated"), std::nullopt);
}

TEST(SettingsStore, StartsWithSavedValuesAndOnlyChangesMakeItDirty) {
  SettingsValues saved{{"volume", "0.5"}};
  int saves = 0;
  SettingsStore store(std::make_unique<RecordingBackend>(&saved, &saves));
  EXPECT_EQ(store.get<float>("volume"), 0.5F);
  EXPECT_FALSE(store.set("volume", 0.5F));
  EXPECT_FALSE(store.dirty());
  EXPECT_TRUE(store.set("volume", 0.75F));
  EXPECT_TRUE(store.dirty());
  store.flush();
  EXPECT_EQ(saves, 1);
  EXPECT_EQ(saved.at("volume"), "0.75");
  store.flush();  // nothing new
  EXPECT_EQ(saves, 1);
}

TEST(SettingsStore, WritesOnlyKeysUsedInThisRun) {
  SettingsValues saved{{"kept", "1"}, {"read", "2"}, {"stale", "3"}};
  int saves = 0;
  SettingsStore store(std::make_unique<RecordingBackend>(&saved, &saves));
  EXPECT_EQ(store.keys().size(), 3U);  // listing is no use
  EXPECT_EQ(store.value("read"), "2");
  store.setValue("kept", "4");
  EXPECT_TRUE(store.used("read"));
  EXPECT_FALSE(store.used("stale"));
  store.flush();
  EXPECT_EQ(saved, (SettingsValues{{"kept", "4"}, {"read", "2"}}));
}

// Two stores on the same saved values: two running copies of a program.
class SharedSettings : public ::testing::Test {
 protected:
  std::unique_ptr<SettingsStore> copy() {
    return std::make_unique<SettingsStore>(std::make_unique<RecordingBackend>(&saved, &saves));
  }

  SettingsValues saved;
  int saves{0};
};

TEST_F(SharedSettings, AWriteKeepsWhatAnotherCopyChanged) {
  saved = {{"sound", "on"}, {"volume", "1"}, {"theme", "light"}};
  const auto a = copy();
  const auto b = copy();
  for (SettingsStore* store : {a.get(), b.get()}) {
    for (const char* key : {"sound", "volume", "theme"}) {
      EXPECT_TRUE(store->value(key));
    }
  }
  a->setValue("sound", "off");
  a->flush();
  b->setValue("volume", "2");
  b->setValue("new", "x");
  b->flush();
  EXPECT_EQ(saved, (SettingsValues{{"new", "x"}, {"sound", "off"}, {"theme", "light"}, {"volume", "2"}}));
  a->setValue("theme", "dark");
  a->flush();
  EXPECT_EQ(saved, (SettingsValues{{"new", "x"}, {"sound", "off"}, {"theme", "dark"}, {"volume", "2"}}));
}

TEST_F(SharedSettings, TheLastChangeOfAKeyWins) {
  const auto a = copy();
  const auto b = copy();
  a->setValue("volume", "1");
  a->flush();
  b->setValue("volume", "2");
  b->flush();
  EXPECT_EQ(saved.at("volume"), "2");
  a->setValue("sound", "on");  // not the volume again, which it wrote before
  a->flush();
  EXPECT_EQ(saved.at("volume"), "2");
  a->setValue("volume", "3");
  a->flush();
  EXPECT_EQ(saved.at("volume"), "3");
}

TEST_F(SharedSettings, RemovedKeysStayRemoved) {
  saved = {{"a", "1"}, {"b", "1"}};
  const auto a = copy();
  const auto b = copy();
  EXPECT_TRUE(b->value("a"));
  EXPECT_TRUE(b->value("b"));
  EXPECT_TRUE(a->value("b"));
  a->remove("a");
  a->flush();
  b->setValue("b", "2");
  b->flush();
  EXPECT_EQ(saved, (SettingsValues{{"b", "2"}}));
}

TEST_F(SharedSettings, UnusedValuesAreDroppedUnlessAnotherCopyChangedThem) {
  saved = {{"dialog", "10 10"}, {"stale", "1"}, {"used", "1"}};
  const auto a = copy();
  const auto b = copy();
  b->setValue("dialog", "20 20");
  b->flush();
  EXPECT_EQ(saved, (SettingsValues{{"dialog", "20 20"}})) << "b used nothing else";
  a->setValue("used", "2");
  a->flush();
  EXPECT_EQ(saved, (SettingsValues{{"dialog", "20 20"}, {"used", "2"}}));
  // Dropped once: what comes back later is another copy's.
  b->setValue("stale", "1");
  b->flush();
  a->setValue("used", "3");
  a->flush();
  EXPECT_EQ(saved, (SettingsValues{{"dialog", "20 20"}, {"stale", "1"}, {"used", "3"}}));
}

TEST_F(SharedSettings, AValueUsedAfterItWasDroppedIsWrittenAgain) {
  saved = {{"dialog", "10 10"}, {"used", "1"}};
  const auto store = copy();
  store->setValue("used", "2");
  store->flush();
  EXPECT_EQ(saved, (SettingsValues{{"used", "2"}}));
  EXPECT_EQ(store->value("dialog"), "10 10");  // the dialog opens
  store->setValue("used", "3");
  store->flush();
  EXPECT_EQ(saved, (SettingsValues{{"dialog", "10 10"}, {"used", "3"}}));
}

TEST_F(SharedSettings, ForgettingForgetsTheOtherCopysValuesToo) {
  const auto a = copy();
  const auto b = copy();
  b->setValue("b", "1");
  b->flush();
  a->setValue("a", "1");
  a->forget();
  EXPECT_TRUE(saved.empty());
  b->setValue("c", "1");  // b still runs and saves what changes
  b->flush();
  EXPECT_EQ(saved, (SettingsValues{{"c", "1"}}));
  b->clear();
  b->setValue("d", "1");
  b->flush();
  EXPECT_EQ(saved, (SettingsValues{{"d", "1"}}));
}

TEST(SettingsStore, AFailedWriteLosesNoChange) {
  bool writable = false;
  std::vector<SettingsValues> tries;
  const SettingsValues saved{{"kept", "1"}, {"removed", "1"}, {"stale", "1"}};
  SettingsStore store(std::make_unique<FailingBackend>(saved, &writable, &tries));
  EXPECT_TRUE(store.value("kept"));
  store.remove("removed");
  store.setValue("a", "1");
  store.flush();
  writable = true;
  store.setValue("b", "1");
  store.flush();
  ASSERT_EQ(tries.size(), 2U);
  EXPECT_EQ(tries.back(), (SettingsValues{{"a", "1"}, {"b", "1"}, {"kept", "1"}}));
}

TEST(SettingsStore, KeysByPrefixAndRemoving) {
  SettingsStore store;
  store.setValue("window/a/size", "1 2");
  store.setValue("window/a/position", "3 4");
  store.setValue("window/b/size", "5 6");
  store.setValue("windows", "x");
  EXPECT_EQ(store.keys("window/a/"), (std::vector<std::string>{"window/a/position", "window/a/size"}));
  store.removePrefix("window/");
  EXPECT_EQ(store.keys(), (std::vector<std::string>{"windows"}));
  store.remove("windows");
  EXPECT_TRUE(store.values().empty());
}

TEST(SettingsStore, FlushIfDueWaitsForTheBackendsDelayAfterTheFirstChange) {
  SettingsValues saved;
  int saves = 0;
  SettingsStore store(std::make_unique<RecordingBackend>(&saved, &saves, 1.0));
  EXPECT_EQ(store.flushIfDue(0.0), std::numeric_limits<double>::infinity());
  store.setValue("a", "1");
  EXPECT_DOUBLE_EQ(store.flushIfDue(10.0), 1.0);
  store.setValue("a", "2");  // a later change does not push the write back
  EXPECT_DOUBLE_EQ(store.flushIfDue(10.5), 0.5);
  EXPECT_EQ(saves, 0);
  EXPECT_EQ(store.flushIfDue(11.0), std::numeric_limits<double>::infinity());
  EXPECT_EQ(saves, 1);
  EXPECT_EQ(saved.at("a"), "2");
}

TEST(SettingsStore, WritesWhatIsLeftWhenDestroyed) {
  SettingsValues saved;
  int saves = 0;
  {
    SettingsStore store(std::make_unique<RecordingBackend>(&saved, &saves));
    State<int> count = persistent(store, "count", 1);
    count.set(5);  // not synced yet: the destructor syncs too
  }
  EXPECT_EQ(saves, 1);
  EXPECT_EQ(saved.at("count"), "5");
}

TEST(PersistentState, StartsWithTheSavedValueAndSavesChanges) {
  SettingsValues saved{{"theme", "1"}};
  int saves = 0;
  SettingsStore store(std::make_unique<RecordingBackend>(&saved, &saves));
  State<Mode> theme = persistent(store, "theme", Mode::Light);
  EXPECT_EQ(theme.get(), Mode::Dark);
  State<bool> sound = persistent(store, "sound", true);  // nothing saved: the fallback
  EXPECT_TRUE(sound.get());
  store.sync();
  EXPECT_FALSE(store.dirty());  // nothing changed yet; the fallback is not written
  theme.set(Mode::System);
  store.sync();
  EXPECT_EQ(store.value("theme"), "2");
  // The same key and type: the same State.
  EXPECT_TRUE(persistent(store, "theme", Mode::Light).sameAs(theme));
}

TEST(PersistentState, AnUnreadableSavedValueGivesTheFallback) {
  SettingsStore store;
  store.setValue("size", "large");
  EXPECT_EQ(persistent(store, "size", 12).get(), 12);
}

TEST(PersistentState, ClearForgetsValuesButStatesWriteAgainWhenChanged) {
  SettingsStore store;
  State<int> a = persistent(store, "a", 0);
  a.set(1);
  store.sync();
  store.clear();
  EXPECT_FALSE(store.value("a"));
  a.set(2);
  store.sync();
  EXPECT_EQ(store.value("a"), "2");
}

TEST(SettingsStore, ForgetWritesNothingMoreInThisRun) {
  SettingsValues saved{{"a", "1"}};
  int saves = 0;
  SettingsStore store(std::make_unique<RecordingBackend>(&saved, &saves));
  State<int> b = persistent(store, "b", 0);
  store.forget();
  EXPECT_TRUE(saved.empty());
  EXPECT_EQ(saves, 1);
  EXPECT_FALSE(store.setValue("a", "2"));
  b.set(3);
  store.sync();
  store.flush();
  EXPECT_EQ(saves, 1);
  EXPECT_TRUE(saved.empty());
}

TEST(SettingsStore, AFailedWriteIsTriedAgain) {
  bool writable = false;
  std::vector<SettingsValues> tries;
  SettingsStore store(std::make_unique<FailingBackend>(SettingsValues{}, &writable, &tries));
  store.setValue("a", "1");
  EXPECT_EQ(store.flushIfDue(100.0), 1.0);
  EXPECT_EQ(store.flushIfDue(101.0), SettingsStore::kRetrySeconds) << "failed: the time of the next try";
  EXPECT_TRUE(store.dirty());
  EXPECT_EQ(store.flushIfDue(105.0), SettingsStore::kRetrySeconds - 4.0) << "not at every frame";
  EXPECT_EQ(tries.size(), 1U);
  writable = true;
  EXPECT_EQ(store.flushIfDue(111.0), std::numeric_limits<double>::infinity());
  EXPECT_FALSE(store.dirty());
  ASSERT_EQ(tries.size(), 2U);
  EXPECT_EQ(tries.back(), (SettingsValues{{"a", "1"}}));
  store.setValue("a", "2");
  EXPECT_EQ(store.flushIfDue(120.0), 1.0) << "the usual delay again";
}

TEST(SettingsStore, AFailedForgetIsTriedAgain) {
  bool writable = false;
  std::vector<SettingsValues> tries;
  SettingsStore store(std::make_unique<FailingBackend>(SettingsValues{{"a", "1"}}, &writable, &tries));
  store.forget();
  store.setValue("a", "2");
  writable = true;
  store.flush();
  ASSERT_EQ(tries.size(), 2U);
  EXPECT_TRUE(tries.back().empty());
  EXPECT_FALSE(store.dirty());
}

TEST(SettingsStore, WhatCannotBeReadIsNotReplaced) {
  const bool writable = true;
  std::vector<SettingsValues> tries;
  {
    SettingsStore store(std::make_unique<FailingBackend>(std::nullopt, &writable, &tries));
    store.setValue("a", "1");
    store.flush();
    EXPECT_EQ(store.value("a"), "1") << "kept in memory";
    EXPECT_EQ(store.location(), "") << "memory only";
  }
  EXPECT_TRUE(tries.empty());
}

class SettingsFile : public ::testing::Test {
 protected:
  void SetUp() override {
    // One for every test and run: they run side by side, in processes of their own.
    directory_ = std::filesystem::temp_directory_path() /
                 ("plum-settings-test-" + std::to_string(std::random_device{}()));
    std::filesystem::remove_all(directory_);
  }
  void TearDown() override { std::filesystem::remove_all(directory_); }
  std::filesystem::path directory_;
};

TEST_F(SettingsFile, WritesIntoNewDirectoriesAndReadsBack) {
  const std::filesystem::path path = directory_ / "app" / "settings.txt";
  {
    SettingsStore store(fileSettingsBackend(path));
    EXPECT_TRUE(store.values().empty());
    store.set("window/main/size", glm::vec2{800.0F, 600.0F});
    store.setValue("note", "two\nlines");
  }
  EXPECT_TRUE(std::filesystem::exists(path));
  std::set<std::string> files;
  for (const auto& entry : std::filesystem::directory_iterator{path.parent_path()}) {
    files.insert(entry.path().filename().string());
  }
  EXPECT_EQ(files, (std::set<std::string>{"settings.txt", "settings.txt.lock"})) << "no temporary file is left";
  SettingsStore again(fileSettingsBackend(path));
  EXPECT_EQ(again.get<glm::vec2>("window/main/size"), (glm::vec2{800.0F, 600.0F}));
  EXPECT_EQ(again.value("note"), "two\nlines");
}

TEST_F(SettingsFile, AMissingFileIsEmptyAndAnUnreadableOneIsNot) {
  std::filesystem::create_directories(directory_);
  EXPECT_EQ(fileSettingsBackend(directory_ / "none.txt")->load(), SettingsValues{});
  // A directory in its place: there, but no program can read it as a file (file permissions
  // would not stop root).
  EXPECT_EQ(fileSettingsBackend(directory_)->load(), std::nullopt);
}

TEST_F(SettingsFile, IsWrittenOnceItsPlaceIsWritable) {
  {
    std::ofstream{directory_} << "a file where the directory should be";
  }
  const std::filesystem::path path = directory_ / "settings.txt";
  SettingsStore store(fileSettingsBackend(path));
  store.setValue("a", "1");
  store.flush();
  EXPECT_TRUE(store.dirty());
  std::filesystem::remove(directory_);
  store.flush();
  EXPECT_FALSE(store.dirty());
  EXPECT_EQ(SettingsStore{fileSettingsBackend(path)}.value("a"), "1");
}

TEST_F(SettingsFile, AFileThatBecomesUnreadableIsLeftAlone) {
  const std::filesystem::path path = directory_ / "settings.txt";
  SettingsStore store(fileSettingsBackend(path));
  store.setValue("a", "1");
  store.flush();
  std::filesystem::remove(path);
  std::filesystem::create_directory(path);  // there, but not to be read as a file
  store.setValue("a", "2");
  store.flush();
  EXPECT_TRUE(store.dirty());
  EXPECT_TRUE(std::filesystem::is_directory(path));
  std::filesystem::remove(path);
  store.flush();
  EXPECT_FALSE(store.dirty());
  EXPECT_EQ(SettingsStore{fileSettingsBackend(path)}.value("a"), "2");
}

TEST_F(SettingsFile, WithoutALockItIsWrittenAsIfAlone) {
  const std::filesystem::path path = directory_ / "settings.txt";
  std::filesystem::create_directories(directory_ / "settings.txt.lock" / "in the way");
  SettingsStore store(fileSettingsBackend(path));
  store.setValue("a", "1");
  store.flush();
  EXPECT_FALSE(store.dirty());
  EXPECT_EQ(SettingsStore{fileSettingsBackend(path)}.value("a"), "1");
}

// An empty value removes the variable.
void setVariable(const char* name, const char* value) {
#if defined(_WIN32)
  _putenv_s(name, value);
#else
  if (*value == '\0') {
    ::unsetenv(name);
  } else {
    ::setenv(name, value, 1);
  }
#endif
}

// Run by the next test in processes of their own: writes many keys, each in a write of its own.
TEST(SettingsProcesses, DISABLED_Writer) {
  const char* path = std::getenv("PLUM_TEST_SETTINGS_FILE");
  if (path == nullptr) {
    GTEST_SKIP() << "only for the test TwoProcessesLoseNothing";
  }
  std::string name;
  std::getline(std::cin, name);
  SettingsStore store(fileSettingsBackend(path));
  // Both read the file before either writes: a copy that starts later drops what it finds and
  // does not use.
  const std::filesystem::path directory = std::filesystem::path{path}.parent_path();
  std::filesystem::create_directories(directory);
  {
    std::ofstream{directory / ("ready-" + name)} << "ready";
  }
  for (int i = 0; i < 3000 && !(std::filesystem::exists(directory / "ready-first") &&
                                std::filesystem::exists(directory / "ready-second"));
       ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  for (int i = 0; i < 40; ++i) {
    store.set(name + "/" + std::to_string(i), i);
    for (int tries = 0; store.dirty() && tries < 100; ++tries) {  // the other one had the lock too long
      store.flush();
    }
  }
}

TEST_F(SettingsFile, TwoProcessesLoseNothing) {
#if defined(_WIN32)
  const std::filesystem::path program = programDirectory() / "plum_tests.exe";
  const auto start = [](const std::string& command) { return _popen(command.c_str(), "w"); };
  const auto finish = [](std::FILE* process) { return _pclose(process); };
#else
  const std::filesystem::path program = programDirectory() / "plum_tests";
  const auto start = [](const std::string& command) { return ::popen(command.c_str(), "w"); };
  const auto finish = [](std::FILE* process) { return ::pclose(process); };
#endif
  const std::filesystem::path path = directory_ / "settings.txt";
  setVariable("PLUM_TEST_SETTINGS_FILE", path.string().c_str());
  // The processes run one test whatever part of the tests this one runs.
  std::map<const char*, std::string> shards{{"GTEST_TOTAL_SHARDS", ""}, {"GTEST_SHARD_INDEX", ""}};
  for (auto& [name, saved] : shards) {
    const char* value = std::getenv(name);
    saved = value != nullptr ? value : "";
    setVariable(name, "");
  }
  const std::string command = "\"" + program.string() +
                              "\" --gtest_also_run_disabled_tests --gtest_brief=1 --gtest_filter=SettingsProcesses.*";
  std::FILE* first = start(command);
  std::FILE* second = start(command);
  ASSERT_NE(first, nullptr);
  ASSERT_NE(second, nullptr);
  std::fputs("first\n", first);
  std::fputs("second\n", second);
  std::fflush(first);
  std::fflush(second);
  EXPECT_EQ(finish(first), 0);
  EXPECT_EQ(finish(second), 0);
  setVariable("PLUM_TEST_SETTINGS_FILE", "");
  for (const auto& [name, saved] : shards) {
    setVariable(name, saved.c_str());
  }
  SettingsStore store(fileSettingsBackend(path));
  EXPECT_EQ(store.keys("first/").size(), 40U);
  EXPECT_EQ(store.keys("second/").size(), 40U);
}

TEST(SettingsPaths, FilesMayHaveAnyCharactersInTheirPath) {
  const std::filesystem::path directory =
      std::filesystem::path{::testing::TempDir()} / std::filesystem::path{u8"plum \u65E5\u672C \u00FC"};
  std::filesystem::remove_all(directory);
  const std::filesystem::path path = directory / "settings.txt";
  {
    SettingsStore store(fileSettingsBackend(path));
    store.setValue("note", "kept");
  }
  EXPECT_TRUE(std::filesystem::exists(path));
  SettingsStore again(fileSettingsBackend(path));
  EXPECT_EQ(again.value("note"), "kept");
  EXPECT_NE(again.location().find("\u65E5\u672C"), std::string::npos);  // UTF-8
  std::filesystem::remove_all(directory);
}

TEST(SettingsPaths, DefaultPathIsPerApplicationAndSafeAsAFileName) {
  const std::filesystem::path path = defaultSettingsPath("My App: v2/beta");
  EXPECT_EQ(path.filename(), "settings.txt");
  EXPECT_EQ(path.parent_path().filename(), "My App_ v2_beta");
}

TEST(SettingsPaths, NothingIsSavedUnlessTheProgramOptsIn) {
  setVariable("PLUM_SETTINGS_PATH", "");
  EXPECT_EQ(settingsBackend({.application = "Test"}), nullptr);
  const auto backend = settingsBackend({.saveBetweenRuns = true, .application = "Test"});
  ASSERT_NE(backend, nullptr);
  EXPECT_EQ(std::filesystem::path{backend->location()}, defaultSettingsPath("Test"));
}

TEST(SettingsPaths, EnvironmentCanTurnFilesOff) {
  setVariable("PLUM_SETTINGS_PATH", "none");
  EXPECT_EQ(settingsBackend({.saveBetweenRuns = true, .application = "Test"}), nullptr);
  setVariable("PLUM_SETTINGS_PATH", "");
}

}  // namespace
}  // namespace plum
