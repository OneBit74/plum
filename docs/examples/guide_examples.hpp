#pragma once

// The examples shown with pictures in docs/GUIDE.md. Each one builds a small scene under
// `root`; the code between "guide:begin <name>" and "guide:end" in guide_examples.cpp is
// what the guide shows next to the picture. tools: guide_images renders the pictures and
// copies that code into the guide; tests/guide_examples_test.cpp checks that they agree.

#include <functional>
#include <string>
#include <vector>

#include <flecs.h>

namespace engine::guide {

struct Example {
  std::string name;    // file name of the picture and the marker in the guide
  std::string title;   // alt text of the picture
  // Builds the scene; returns the layout root (updateLayout runs on it every frame).
  std::function<flecs::entity(flecs::entity root)> build;
};

[[nodiscard]] std::vector<Example> examples();

}  // namespace engine::guide
