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
[[nodiscard]] std::vector<Example> entitiesAndComponents();

}  // namespace tutorial
