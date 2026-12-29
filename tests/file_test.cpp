// SPDX-License-Identifier: MPL-2.0
// Reading whole files (plum/core/file.hpp).
#include "plum/core/file.hpp"

#include <chrono>
#include <expected>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

#include <gtest/gtest.h>

namespace plum::detail {
namespace {

namespace fs = std::filesystem;

class ReadFileTest : public ::testing::Test {
 protected:
  void SetUp() override {
    // Of its own: ctest runs the tests at the same time.
    const std::string test = ::testing::UnitTest::GetInstance()->current_test_info()->name();
    folder = fs::path{::testing::TempDir()} /
             ("plum-read-file-" + test + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(folder);
  }
  void TearDown() override { fs::remove_all(folder); }
  [[nodiscard]] fs::path put(const std::string& name, const std::string& text) const {
    std::ofstream{folder / name, std::ios::binary} << text;
    return folder / name;
  }

  fs::path folder;
};

TEST_F(ReadFileTest, GivesEveryByte) {
  std::string text;  // more than is read at once, with every byte
  for (int i = 0; i < 100'000; ++i) {
    text += static_cast<char>(i % 251);
  }
  const fs::path file = put("long", text);
  EXPECT_EQ(readFile(file), text);
  const std::expected<std::vector<unsigned char>, std::error_code> bytes = readFile<std::vector<unsigned char>>(file);
  ASSERT_TRUE(bytes);
  EXPECT_EQ(std::string(bytes->begin(), bytes->end()), text);
}

TEST_F(ReadFileTest, AnEmptyFileIsNoError) { EXPECT_EQ(readFile(put("empty", "")), std::string{}); }

TEST_F(ReadFileTest, SaysThatThereIsNoFile) {
  const std::expected<std::string, std::error_code> text = readFile(folder / "none");
  ASSERT_FALSE(text);
  EXPECT_EQ(text.error(), std::errc::no_such_file_or_directory);
}

// On macOS and Linux a folder opens like a file and fails when it is read.
TEST_F(ReadFileTest, AnErrorWhileReadingIsNoShorterFile) {
  const std::expected<std::string, std::error_code> text = readFile(folder);
  ASSERT_FALSE(text);
  EXPECT_TRUE(text.error());
}

}  // namespace
}  // namespace plum::detail
