// SPDX-License-Identifier: MPL-2.0
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "plum/settings/settings_store.hpp"

namespace plum {
namespace {

// A backend that keeps what was saved, and counts the saves.
class RecordingBackend final : public ISettingsBackend {
 public:
  explicit RecordingBackend(SettingsValues* saved, int* saves, double delay = 1.0)
      : saved_(saved), saves_(saves), delay_(delay) {}
  std::optional<SettingsValues> load() override { return *saved_; }
  bool save(const SettingsValues& values) override {
    *saved_ = values;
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
  bool save(const SettingsValues& values) override {
    tries_->push_back(values);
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
    directory_ = std::filesystem::temp_directory_path() /
                 ("plum-settings-test-" + std::to_string(std::rand()));  // NOLINT(cert-msc50-cpp)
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
  EXPECT_FALSE(std::filesystem::exists(path.string() + ".tmp"));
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
