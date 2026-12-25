// SPDX-License-Identifier: MIT-0
#pragma once

// The lessons: a text in lessons/NN-name.md and the code it shows in lessons/NN_name.cpp, between
// "guide:begin <name>" and "guide:end" as for the guide (docs/examples/guide_snippets.hpp). After
// changing code run tutorial_images: it copies the code into the texts and draws the pictures that
// GitHub shows in place of the running examples. tests/tutorial_test.cpp checks that all agree.

#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>

namespace tutorial {

/// What a lesson shows running.
struct Example {
  std::string name;
  std::string title;  // what its picture shows, for those who cannot see it
  std::function<void(flecs::entity page)> build;  // puts it into `page`, a column
};

struct Lesson {
  std::string_view id;        // "01-what-a-ui-is": its file, and its place in the page's address
  std::string_view markdown;
  std::vector<Example> examples;
};

/// In the order they are read.
[[nodiscard]] const std::vector<Lesson>& lessons();
/// The index of the lesson `id`, or -1.
[[nodiscard]] int lessonIndex(std::string_view id);

// lessons/*.cpp
[[nodiscard]] std::vector<Example> whatAUiIs();
[[nodiscard]] std::vector<Example> firstWindow();
[[nodiscard]] std::vector<Example> entitiesAndComponents();
[[nodiscard]] std::vector<Example> boxesTextColors();
[[nodiscard]] std::vector<Example> layout();
[[nodiscard]] std::vector<Example> clicksAndEvents();
[[nodiscard]] std::vector<Example> stateAndBindings();
[[nodiscard]] std::vector<Example> textFieldsAndKeyboard();
[[nodiscard]] std::vector<Example> listsAndScrolling();
[[nodiscard]] std::vector<Example> themes();
[[nodiscard]] std::vector<Example> finishedApp();
[[nodiscard]] std::vector<Example> keepingData();
[[nodiscard]] std::vector<Example> undoAndRedo();
[[nodiscard]] std::vector<Example> images();
[[nodiscard]] std::vector<Example> buildingBlocks();
[[nodiscard]] std::vector<Example> templates();
[[nodiscard]] std::vector<Example> behaviors();
[[nodiscard]] std::vector<Example> templateFiles();
[[nodiscard]] std::vector<Example> animation();
[[nodiscard]] std::vector<Example> forEveryone();

}  // namespace tutorial
