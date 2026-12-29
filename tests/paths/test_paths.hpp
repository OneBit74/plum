// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <filesystem>

// Where the tests find their files. Functions of a library of their own, not compile
// definitions: with the checkout's path in its command, no test compiled in one worktree could
// come from the compiler cache in another (docs/NOTES.md, "CI and browser tests").
namespace plum::testing_support {

[[nodiscard]] std::filesystem::path testAssets();     // assets/
[[nodiscard]] std::filesystem::path testUnicode();    // tests/unicode/
[[nodiscard]] std::filesystem::path testWords();      // plum/text/words/
[[nodiscard]] std::filesystem::path testTemplates();  // tests/template_files/
[[nodiscard]] std::filesystem::path starterProject();  // template/
[[nodiscard]] std::filesystem::path tutorialLessons();  // tutorial/lessons/
[[nodiscard]] std::filesystem::path guideFile();            // docs/GUIDE.md
[[nodiscard]] std::filesystem::path guideExamplesFile();    // docs/examples/guide_examples.cpp

}  // namespace plum::testing_support
