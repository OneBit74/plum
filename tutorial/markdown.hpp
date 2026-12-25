// SPDX-License-Identifier: MIT-0
#pragma once

// Reads the lessons. They are Markdown, so GitHub shows them too; this knows the part of it
// they use, and reports the rest as a problem (tests/tutorial_test.cpp wants none):
//
//   # ## ###           headings
//   text               paragraphs with `code`, **strong** and [links](address)
//   - item, 1. item    lists of one level; following lines are indented
//   > text             a note
//   ```sh ... ```      a block of text to copy
//   <details>          what the reader opens to see it, such as an answer: the next line is
//   </details>         <summary>its name</summary>, then an empty one; not one in another
//
// C++ comes from files that are compiled, by the guide's markers (docs/examples/guide_snippets.hpp):
//
//   <!-- guide-example: name -->   the code and what it makes: running in the tutorial, a picture
//   <!-- /guide-example -->        on GitHub
//   <!-- demo: name -->            only what it makes
//   <!-- /demo -->
//   <!-- code: name -->            only the code
//   <!-- /code -->
//
// What stands between them is written by tutorial_images.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace tutorial {

enum class InlineKind : std::uint8_t { Code,
                                       Strong,
                                       Link };

/// A part of a text: its bytes [begin, end).
struct InlineSpan {
  InlineKind kind{};
  std::uint32_t begin{0};
  std::uint32_t end{0};
  std::string url{};  // links

  friend bool operator==(const InlineSpan&, const InlineSpan&) = default;
};

/// A text without its markup, and what the markup said.
struct InlineText {
  std::string text{};
  std::vector<InlineSpan> spans{};
};

enum class BlockKind : std::uint8_t { Heading,
                                      Paragraph,
                                      Bullet,
                                      Numbered,
                                      Note,
                                      Code,
                                      Example,
                                      Fold,
                                      FoldEnd };

struct Block {
  BlockKind kind{};
  int level{0};             // Heading: 1 to 3; Numbered: its number
  InlineText text{};        // all but Code, Example and FoldEnd; Fold: its name
  std::string code{};       // Code, Example (empty: only what it makes)
  std::string language{};   // Code: "cpp", "sh", "text"
  std::string name{};       // Example, and Code from a compiled file
};

struct Problem {
  int line{0};
  std::string message{};
};

struct Document {
  std::vector<Block> blocks{};
  std::vector<Problem> problems{};

  /// The text of the first heading.
  [[nodiscard]] std::string title() const;
};

[[nodiscard]] Document parseLesson(std::string_view markdown);

}  // namespace tutorial
