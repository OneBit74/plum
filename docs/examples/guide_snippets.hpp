// SPDX-License-Identifier: MIT-0
#pragma once

// Moves example code from guide_examples.cpp into docs/GUIDE.md and checks it there.
//
// In the source, a snippet is the lines between "// guide:begin <name>" and "// guide:end"
// (their common indentation removed). In the guide, an example block is
//
//   <!-- guide-example: <name> -->
//   ```cpp
//   <the snippet>
//   ```
//
//   <img src="images/<name>.png" width="<logical width>" alt="<title>">
//   <!-- /guide-example -->

#include <algorithm>
#include <cstddef>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace plum::guide {

inline std::vector<std::string> splitLines(std::string_view text) {
  std::vector<std::string> lines;
  std::size_t start = 0;
  while (start <= text.size()) {
    const std::size_t end = text.find('\n', start);
    if (end == std::string_view::npos) {
      if (start < text.size()) {
        lines.emplace_back(text.substr(start));
      }
      break;
    }
    lines.emplace_back(text.substr(start, end - start));
    start = end + 1;
  }
  return lines;
}

inline std::string trimmed(std::string_view line) {
  const std::size_t first = line.find_first_not_of(" \t");
  if (first == std::string_view::npos) {
    return {};
  }
  return std::string{line.substr(first, line.find_last_not_of(" \t\r") - first + 1)};
}

/// name -> snippet code (no trailing newline).
inline std::map<std::string, std::string> extractSnippets(std::string_view source) {
  std::map<std::string, std::string> snippets;
  const std::vector<std::string> lines = splitLines(source);
  for (std::size_t i = 0; i < lines.size(); ++i) {
    const std::string line = trimmed(lines[i]);
    if (!line.starts_with("// guide:begin ")) {
      continue;
    }
    const std::string name = line.substr(std::string_view{"// guide:begin "}.size());
    std::vector<std::string> body;
    for (++i; i < lines.size() && trimmed(lines[i]) != "// guide:end"; ++i) {
      body.push_back(lines[i]);
    }
    std::size_t indent = std::string::npos;
    for (const std::string& b : body) {
      if (!trimmed(b).empty()) {
        indent = std::min(indent, b.find_first_not_of(' '));
      }
    }
    std::string code;
    for (const std::string& b : body) {
      code += (trimmed(b).empty() ? std::string{} : b.substr(indent)) + "\n";
    }
    if (!code.empty()) {
      code.pop_back();
    }
    snippets[name] = code;
  }
  return snippets;
}

/// name -> the code in the guide's block (no trailing newline).
inline std::map<std::string, std::string> guideBlocks(std::string_view guide) {
  std::map<std::string, std::string> blocks;
  const std::vector<std::string> lines = splitLines(guide);
  for (std::size_t i = 0; i < lines.size(); ++i) {
    const std::string line = trimmed(lines[i]);
    if (!line.starts_with("<!-- guide-example: ")) {
      continue;
    }
    const std::string name = line.substr(20, line.size() - 20 - 4);  // up to " -->"
    std::string code;
    std::size_t j = i + 1;
    for (; j < lines.size() && trimmed(lines[j]) != "```cpp"; ++j) {
    }
    for (++j; j < lines.size() && trimmed(lines[j]) != "```"; ++j) {
      code += lines[j] + "\n";
    }
    if (!code.empty()) {
      code.pop_back();
    }
    blocks[name] = code;
  }
  return blocks;
}

struct BlockContent {
  std::string code;
  std::string title;
  int width{0};  // logical pixels the picture is shown at
};

/// The guide with every example block that `content` has rewritten from it.
inline std::string updateGuide(std::string_view guide, const std::map<std::string, BlockContent>& content) {
  std::ostringstream out;
  const std::vector<std::string> lines = splitLines(guide);
  for (std::size_t i = 0; i < lines.size(); ++i) {
    out << lines[i] << "\n";
    const std::string line = trimmed(lines[i]);
    if (!line.starts_with("<!-- guide-example: ")) {
      continue;
    }
    const std::string name = line.substr(20, line.size() - 20 - 4);
    const auto it = content.find(name);
    std::size_t end = i + 1;
    while (end < lines.size() && trimmed(lines[end]) != "<!-- /guide-example -->") {
      ++end;
    }
    if (it == content.end() || end == lines.size()) {
      continue;  // unknown example or no end marker: left as it is
    }
    out << "```cpp\n" << it->second.code << "\n```\n\n"
        << "<img src=\"images/" << name << ".png\" width=\"" << it->second.width << "\" alt=\""
        << it->second.title << "\">\n";
    i = end - 1;  // the end marker is written by the next iteration
  }
  std::string text = out.str();
  if (!guide.empty() && guide.back() != '\n') {
    text.pop_back();
  }
  return text;
}

}  // namespace plum::guide
