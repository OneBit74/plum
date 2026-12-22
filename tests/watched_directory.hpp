// SPDX-License-Identifier: MPL-2.0
#pragma once

// A folder of template files for a test, deleted at its end.

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include <gtest/gtest.h>

#include "plum/core/file.hpp"

namespace plum::testing_support {

// The files' folder. The first base of the fixture, so it goes after the world, whose end
// stops the thread looking at the files: Windows deletes nothing that is open.
struct WatchedDirectory {
  WatchedDirectory() {
    const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
    directory = std::filesystem::path{::testing::TempDir()} /
                ("plum_templates_" + std::string{test->name()} +
                 std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())) /
                u8"Vorlagen \u00FC \u65E5";  // names beyond Windows' code page
    std::filesystem::create_directories(directory);
    path = pathText(directory);
  }
  ~WatchedDirectory() { std::filesystem::remove_all(directory.parent_path()); }
  WatchedDirectory(const WatchedDirectory&) = delete;
  WatchedDirectory& operator=(const WatchedDirectory&) = delete;

  void write(const std::string& file, const std::string& text) const {
    std::filesystem::create_directories((directory / file).parent_path());
    std::ofstream{directory / file, std::ios::binary} << text;
  }
  [[nodiscard]] std::string content(const std::string& file) const {
    std::ifstream in{directory / file, std::ios::binary};
    return {std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
  }

  std::filesystem::path directory;
  std::string path;
};

}  // namespace plum::testing_support
