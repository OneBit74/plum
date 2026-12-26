// SPDX-License-Identifier: MIT-0
// Fills in the lessons (lessons/*.md): between their markers (see markdown.hpp) goes the code from
// lessons/*.cpp, examples/todo and examples/tasks and, for GitHub, a picture of what it makes (lessons/images/<name>.png). Needs a
// GPU; run it by hand after changing an example or how things look:
//
//   ./build/debug/tutorial/tutorial_images

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"

#include "example_pictures.hpp"
#include "guide_snippets.hpp"
#include "lessons.hpp"

namespace {

namespace guide = plum::guide;

// The lines before and after stay; those between the markers are written anew.
std::string filledIn(std::string_view lesson, const std::map<std::string, std::string>& code, const std::map<std::string, std::string>& pictures) {
  std::string out;
  std::string end;  // the end marker looked for
  for (const std::string& line : guide::splitLines(lesson)) {
    if (!end.empty() && line != end) {
      continue;
    }
    end.clear();
    out += line + "\n";
    for (const std::string kind : {"guide-example", "code", "demo"}) {
      const std::string begin = "<!-- " + kind + ": ";
      if (!line.starts_with(begin) || !line.ends_with(" -->")) {
        continue;
      }
      const std::string name = line.substr(begin.size(), line.size() - begin.size() - 4);
      end = "<!-- /" + kind + " -->";
      if (kind != "demo") {
        out += "```cpp\n" + code.at(name) + "\n```\n";
      }
      if (kind == "guide-example") {
        out += "\n";
      }
      if (kind != "code") {
        out += pictures.at(name) + "\n";
      }
    }
  }
  return out;
}

}  // namespace

int main() try {
  const std::filesystem::path directory = PLUM_LESSONS_DIR;
  std::map<std::string, std::string> code;
  for (const std::filesystem::path& folder : {directory, directory / "first_templates", std::filesystem::path{PLUM_TODO_DIR}, std::filesystem::path{PLUM_TASKS_DIR}, std::filesystem::path{PLUM_TASKS_DIR} / "templates"}) {
    for (const auto& file : std::filesystem::directory_iterator(folder)) {
      if (file.path().extension() == ".cpp" || file.path().extension() == ".hpp") {
        code.merge(guide::extractSnippets(guide::readFile(file.path())));
      } else if (file.path().extension() == ".plum") {  // whole
        std::string text = guide::readFile(file.path());
        text.pop_back();
        code[file.path().stem().string()] = std::move(text);
      }
    }
  }
  // The examples on a page, as in the tutorial, here as large as the example.
  std::vector<guide::Example> examples;
  for (const tutorial::Lesson& lesson : tutorial::lessons()) {
    for (const tutorial::Example& example : lesson.examples) {
      examples.push_back({example.name, example.title, [&example](flecs::entity root) {
                            const flecs::entity page = plum::spawn(root, plum::LayoutContainer{.padding = glm::vec4{16}, .gap = 12}, plum::LayoutItem{},
                                                                   plum::surface(plum::ThemeColor::Window));
                            example.build(page);
                            return page;
                          }});
    }
  }
  const std::map<std::string, int> widths = guide::renderExamples(examples, directory / "images");
  std::map<std::string, std::string> pictures;
  bool ok = true;
  for (const guide::Example& example : examples) {
    ok = ok && widths.at(example.name) > 0;
    pictures[example.name] =
        "<img src=\"images/" + example.name + ".png\" width=\"" + std::to_string(widths.at(example.name)) + "\" alt=\"" + example.title + "\">";
  }
  for (const tutorial::Lesson& lesson : tutorial::lessons()) {
    const std::filesystem::path path = directory / (std::string{lesson.id} + ".md");
    const std::string text = guide::readFile(path);
    if (const std::string updated = filledIn(text, code, pictures); updated != text) {
      std::ofstream(path, std::ios::binary) << updated;
      std::printf("tutorial_images: updated %s\n", path.string().c_str());
    }
  }
  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
} catch (const std::exception& error) {
  std::fprintf(stderr, "tutorial_images: %s\n", error.what());
  return EXIT_FAILURE;
}
