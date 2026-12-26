// SPDX-License-Identifier: MIT-0
#pragma once

// The examples shown with pictures in docs/GUIDE.md. Each one builds a small scene under
// `root` (the code may use `world` and `root`); the code between "guide:begin <name>" and
// "guide:end" in guide_examples.cpp is what the guide shows next to the picture. The
// recipes' behavior is tested in tests/docs_examples_test.cpp. tools: guide_images renders the pictures and
// copies that code into the guide; tests/guide_examples_test.cpp checks that they agree.

#include <functional>
#include <span>
#include <string>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/platform/file_dialog.hpp"
#include "plum/render/material.hpp"

namespace plum::guide {

struct Example {
  std::string name;    // file name of the picture and the marker in the guide
  std::string title;   // alt text of the picture
  // Builds the scene; returns the layout root (updateLayout runs on it every frame).
  std::function<flecs::entity(flecs::entity root)> build;
  // Its picture is not made yet (guide_images needs a GPU). Take this out with the picture.
  bool pictureToCome{false};
};

/// What an application gets from getWindowComponent(), for the recipe with file dialogs. Null
/// for the pictures, where nobody clicks.
extern IFileDialogs* dialogs;

/// The shaders the examples' materials name (shaders/*.sc), for registerMaterials().
[[nodiscard]] std::span<const MaterialShader> shaders();

[[nodiscard]] const std::vector<Example>& examples();
/// The example called `name` (throws std::out_of_range for an unknown name).
[[nodiscard]] const Example& example(const std::string& name);

struct MusicLibrary {
  glm::vec2 size{890, 410};
  bool details{true};                                     // the panel with the cover on the right
  std::function<void(flecs::entity main)> aboveSongs{};  // adds something above the table
};
/// The screen of showcase(), and of the Inspector's clip (inspector_clip.cpp).
flecs::entity musicLibrary(flecs::entity root, const MusicLibrary& options = {});
/// The picture at the top of README.md (showcase.cpp).
[[nodiscard]] Example showcase();

}  // namespace plum::guide
