// SPDX-License-Identifier: MIT-0
#include "markdown.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <optional>
#include <utility>

namespace tutorial {
namespace {

std::vector<std::string_view> linesOf(std::string_view text) {
  std::vector<std::string_view> lines;
  while (!text.empty()) {
    const std::size_t end = text.find('\n');
    lines.push_back(text.substr(0, end));
    text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
  }
  return lines;
}

std::string_view trimmed(std::string_view text) {
  const std::size_t first = text.find_first_not_of(' ');
  return first == std::string_view::npos ? std::string_view{} : text.substr(first, text.find_last_not_of(' ') - first + 1);
}

// What stands between `before` and `after`, when `line` is that.
std::optional<std::string_view> between(std::string_view line, std::string_view before, std::string_view after) {
  if (line.size() < before.size() + after.size() || !line.starts_with(before) || !line.ends_with(after)) {
    return std::nullopt;
  }
  return line.substr(before.size(), line.size() - before.size() - after.size());
}

// "12. text": the number and where the text starts.
std::optional<std::pair<int, std::size_t>> numbered(std::string_view line) {
  int number = 0;
  std::size_t at = 0;
  while (at < line.size() && at < 3 && std::isdigit(static_cast<unsigned char>(line[at])) != 0) {
    number = (number * 10) + (line[at++] - '0');
  }
  return at > 0 && line.substr(at).starts_with(". ") ? std::optional{std::pair{number, at + 2}} : std::nullopt;
}

class Reader {
 public:
  explicit Reader(std::string_view markdown) : lines_(linesOf(markdown)) {}

  Document read() {
    while (at_ < lines_.size()) {
      readBlock();
    }
    if (inFold_) {
      problem("no </details>");
    }
    return std::move(document_);
  }

 private:
  void problem(std::string message) { document_.problems.push_back({static_cast<int>(at_) + 1, std::move(message)}); }

  void readBlock() {
    const std::string_view line = lines_[at_];
    if (line.empty()) {
      ++at_;
    } else if (line.starts_with("<!--")) {
      readMarker(line);
    } else if (line == "<details>" || line == "</details>") {
      readFold(line == "<details>");
    } else if (line.starts_with("```")) {
      readCode({});
    } else if (line.starts_with("#")) {
      const std::size_t level = line.find_first_not_of('#');
      if (level == std::string_view::npos || level > 3 || line[level] != ' ') {
        problem("a heading is #, ## or ### and a space");
      } else {
        add({.kind = BlockKind::Heading, .level = static_cast<int>(level), .text = inlineText(line.substr(level + 1))});
      }
      ++at_;
    } else if (line.starts_with("- ")) {
      readText({.kind = BlockKind::Bullet}, line.substr(2), "  ");
    } else if (const auto item = numbered(line)) {
      readText({.kind = BlockKind::Numbered, .level = item->first}, line.substr(item->second), std::string(item->second, ' '));
    } else if (line.starts_with("> ")) {
      readText({.kind = BlockKind::Note}, line.substr(2), "> ");
    } else if (line.starts_with(" ") || line.starts_with("|") || line.starts_with("<") || line.starts_with("* ") || line.starts_with("---")) {
      problem("not known: \"" + std::string{line.substr(0, 40)} + "\"");
      ++at_;
    } else {
      readText({.kind = BlockKind::Paragraph}, line, "");
    }
  }

  // The first line of a text and those after it, which start with `indent`.
  void readText(Block block, std::string_view first, std::string_view indent) {
    std::string text{trimmed(first)};
    const auto start = static_cast<int>(at_);
    for (++at_; at_ < lines_.size() && !lines_[at_].empty(); ++at_) {
      const std::string_view next = lines_[at_];
      const bool another = next.starts_with("- ") || next.starts_with("#") || next.starts_with("```") || next.starts_with("<!--") || next == "</details>" ||
                           numbered(next).has_value() || (indent != "> " && next.starts_with("> "));
      if (another) {
        break;
      }
      if (!next.starts_with(indent)) {
        problem("a line of the text above has to start with \"" + std::string{indent} + "\"");
      }
      const std::string_view more = trimmed(next.substr(std::min(indent.size(), next.size())));
      if (more.starts_with("- ")) {
        problem("lists have one level");
      }
      text += ' ';
      text += more;
    }
    const auto resume = std::exchange(at_, static_cast<std::size_t>(start));  // problems name the text's first line
    block.text = inlineText(text);
    at_ = resume;
    add(std::move(block));
  }

  void readFold(bool begins) {
    if (begins == inFold_) {
      problem(begins ? "<details> in another one" : "</details> without its beginning");
    }
    inFold_ = begins;
    ++at_;
    if (!begins) {
      add({.kind = BlockKind::FoldEnd});
      return;
    }
    const auto name = at_ < lines_.size() ? between(lines_[at_], "<summary>", "</summary>") : std::nullopt;
    if (!name || name->empty()) {
      problem("after <details> comes <summary>its name</summary>");
    } else if (at_ + 1 < lines_.size() && !lines_[at_ + 1].empty()) {
      problem("without an empty line after it, GitHub shows the rest as it is written");
    }
    add({.kind = BlockKind::Fold, .text = {.text = std::string{name.value_or("")}}});
    at_ += name ? 1 : 0;
  }

  // What tutorial_images fills in, up to the end marker. The picture in it is for GitHub.
  void readMarker(std::string_view line) {
    struct Marker {
      std::string_view begin;
      std::string_view end;
      BlockKind kind;
    };
    constexpr Marker kMarkers[] = {{"<!-- guide-example: ", "<!-- /guide-example -->", BlockKind::Example},
                                   {"<!-- demo: ", "<!-- /demo -->", BlockKind::Example},
                                   {"<!-- code: ", "<!-- /code -->", BlockKind::Code}};
    for (const Marker& marker : kMarkers) {
      const auto name = between(line, marker.begin, " -->");
      if (!name) {
        continue;
      }
      const auto end = std::ranges::find(lines_.begin() + static_cast<std::ptrdiff_t>(at_), lines_.end(), marker.end);
      if (end == lines_.end()) {
        problem("no " + std::string{marker.end});
        break;
      }
      ++at_;
      if (lines_[at_].starts_with("```")) {
        readCode(std::string{*name});
      } else {
        add({.name = std::string{*name}});
      }
      document_.blocks.back().kind = marker.kind;
      at_ = static_cast<std::size_t>(end - lines_.begin()) + 1;
      return;
    }
    if (std::ranges::none_of(kMarkers, [line](const Marker& marker) { return line.starts_with(marker.begin); })) {
      problem("unknown marker");
    }
    ++at_;
  }

  void readCode(std::string name) {
    Block block{.kind = BlockKind::Code, .name = std::move(name)};
    if (at_ >= lines_.size() || !lines_[at_].starts_with("```") || lines_[at_].size() == 3) {
      problem("here code starts with ``` and its language");
      add(std::move(block));
      ++at_;
      return;
    }
    block.language = lines_[at_].substr(3);
    if (block.language == "cpp" && block.name.empty()) {
      problem("C++ without a marker is never compiled");
    }
    for (++at_; at_ < lines_.size() && lines_[at_] != "```"; ++at_) {
      block.code += lines_[at_];
      block.code += '\n';
    }
    if (at_ == lines_.size()) {
      problem("no ``` at the end of the code");
    }
    ++at_;
    if (!block.code.empty()) {
      block.code.pop_back();
    }
    add(std::move(block));
  }

  void add(Block block) { document_.blocks.push_back(std::move(block)); }

  InlineText inlineText(std::string_view source) {
    InlineText out;
    const auto span = [&out](InlineKind kind, std::string_view text, std::string url = {}) {
      const auto begin = static_cast<std::uint32_t>(out.text.size());
      out.text += text;
      out.spans.push_back({kind, begin, static_cast<std::uint32_t>(out.text.size()), std::move(url)});
    };
    while (!source.empty()) {
      const std::size_t mark = source.find_first_of("`*[_~");
      out.text += source.substr(0, mark);
      if (mark == std::string_view::npos) {
        break;
      }
      source.remove_prefix(mark);
      if (source.starts_with("`")) {
        const std::size_t end = source.find('`', 1);
        if (end == std::string_view::npos) {
          problem("` without its end");
          break;
        }
        span(InlineKind::Code, source.substr(1, end - 1));
        source.remove_prefix(end + 1);
      } else if (source.starts_with("**")) {
        const std::size_t end = source.find("**", 2);
        if (end == std::string_view::npos) {
          problem("** without its end");
          break;
        }
        // Code in it is code, the words around it are strong.
        std::string_view strong = source.substr(2, end - 2);
        if (strong.contains("](")) {
          problem("a link inside ** is not supported");
        }
        while (!strong.empty()) {
          const bool code = strong.starts_with("`");
          const std::size_t stop = std::min(strong.find('`', code ? 1 : 0), strong.size());
          span(code ? InlineKind::Code : InlineKind::Strong, strong.substr(code ? 1 : 0, code ? stop - 1 : stop));
          strong.remove_prefix(std::min(stop + (code ? 1 : 0), strong.size()));
        }
        source.remove_prefix(end + 2);
      } else if (source.starts_with("[")) {
        const std::size_t middle = source.find("](");
        const std::size_t end = middle == std::string_view::npos ? middle : source.find(')', middle);
        if (end == std::string_view::npos) {
          problem("a link is [text](address)");
          break;
        }
        span(InlineKind::Link, source.substr(1, middle - 1), std::string{source.substr(middle + 2, end - middle - 2)});
        source.remove_prefix(end + 1);
      } else {
        if (source.front() != '_') {  // names such as plum_program are no emphasis
          problem("not known: " + std::string{source.substr(0, 1)});
        }
        out.text += source.front();
        source.remove_prefix(1);
      }
    }
    return out;
  }

  std::vector<std::string_view> lines_;
  std::size_t at_{0};
  bool inFold_{false};
  Document document_;
};

}  // namespace

std::string Document::title() const {
  const auto heading = std::ranges::find(blocks, BlockKind::Heading, &Block::kind);
  return heading != blocks.end() ? heading->text.text : std::string{};
}

Document parseLesson(std::string_view markdown) { return Reader{markdown}.read(); }

}  // namespace tutorial
