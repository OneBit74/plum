// SPDX-License-Identifier: MIT-0
// Renders every example of guide_examples.cpp to docs/images/<name>.png and copies each
// example's code into its block in docs/GUIDE.md. Needs a GPU; run it by hand:
//
//   ./build/debug/docs/examples/guide_images [path/to/GUIDE.md]

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>

#include "example_pictures.hpp"
#include "guide_snippets.hpp"

int main(int argc, char** argv) try {
  namespace guide = plum::guide;
  const std::filesystem::path guidePath = argc > 1 ? argv[1] : PLUM_GUIDE_PATH;
  const std::map<std::string, std::string> snippets = guide::extractSnippets(guide::readFile(PLUM_GUIDE_EXAMPLES_SOURCE));
  const std::map<std::string, int> widths = guide::renderExamples(guide::examples(), guidePath.parent_path() / "images");
  std::map<std::string, guide::BlockContent> content;
  bool ok = true;
  for (const guide::Example& example : guide::examples()) {
    const auto snippet = snippets.find(example.name);
    if (snippet == snippets.end()) {
      std::fprintf(stderr, "guide_images: %s has no guide:begin marker\n", example.name.c_str());
      ok = false;
      continue;
    }
    ok = ok && widths.at(example.name) > 0;
    content[example.name] = {.code = snippet->second, .title = example.title, .width = widths.at(example.name)};
  }
  // Shown in README.md only.
  ok = guide::renderExamples({guide::showcase()}, guidePath.parent_path() / "images").at("showcase") > 0 && ok;
  const std::string text = guide::readFile(guidePath);
  const std::string updated = guide::updateGuide(text, content);
  if (updated != text) {
    std::ofstream(guidePath, std::ios::binary) << updated;
    std::printf("guide_images: updated %s\n", guidePath.string().c_str());
  }
  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
} catch (const std::exception& error) {
  std::fprintf(stderr, "guide_images: %s\n", error.what());
  return EXIT_FAILURE;
}
