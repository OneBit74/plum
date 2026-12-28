// SPDX-License-Identifier: MPL-2.0
#include "test_paths.hpp"

namespace plum::testing_support {
namespace {

const std::filesystem::path& root() {
  static const std::filesystem::path path{PLUM_TEST_SOURCE_DIR};
  return path;
}

}  // namespace

std::filesystem::path testAssets() { return root() / "assets"; }
std::filesystem::path testUnicode() { return root() / "tests/unicode"; }
std::filesystem::path testWords() { return root() / "plum/text/words"; }
std::filesystem::path testTemplates() { return root() / "tests/template_files"; }
std::filesystem::path starterProject() { return root() / "template"; }
std::filesystem::path tutorialLessons() { return root() / "tutorial/lessons"; }
std::filesystem::path guideFile() { return root() / "docs/GUIDE.md"; }
std::filesystem::path guideExamplesFile() { return root() / "docs/examples/guide_examples.cpp"; }

}  // namespace plum::testing_support
