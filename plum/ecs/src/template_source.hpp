// SPDX-License-Identifier: MPL-2.0
// Internal: where in a template file's text each thing it says stands, for changing only
// parts of the text (template_file.cpp records it, template_merge.cpp uses it).
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>

namespace plum::detail {

/// A node, component, field or value in the text, and what is between its brackets.
struct SourceNode {
  enum class Role : std::uint8_t {
    Fixed,      // node("title"...: the arguments every call of its kind starts with
    Field,      // .gap = 4: one part, the value
    Attribute,  // of an entity, in no particular order: components, with, link, at, without
    Child,      // of an entity, in order: node, use, before, move, and what changes a part's name
    Element,    // of a list, in order; the value of a field
  };
  Role role{Role::Element};
  std::string key;   // what makes a Fixed, Field or Attribute the same one in another text
  std::string head;  // the kind of thing: one with another head cannot be turned into it
  std::string name;  // of a Child: its part name
  std::string says;  // equal texts: they say the same, however they are written
  std::string body;  // of a Child: `says` without the name
  std::size_t begin{0};
  std::size_t end{0};
  std::size_t open{0};  // after the opening bracket; 0: nothing to go into
  bool braces{false};   // {...}: a comma may follow the last part
  bool fixedCount{false};  // the parts are told apart by their places (vectors, arrays)
  bool isDefault{false};   // a field written although it has the default
  std::size_t order{0};    // of a Field: its place in the struct
  std::vector<SourceNode> parts;

  /// The closing bracket.
  [[nodiscard]] std::size_t close() const { return end - 1; }
};

/// The file `text` as such a tree, its root the node() or variant(); nullopt when it does
/// not parse.
[[nodiscard]] std::optional<SourceNode> parseSource(const flecs::world& world, std::string_view text);

/// `value` (a `type`) as a template file spells it, all fields that are not the default's.
[[nodiscard]] std::string spelledValue(const flecs::world& world, flecs::entity type, const void* value);

/// The text writeTemplate() would give if `templ` were made from the file `text`; nullopt
/// when it cannot be. Makes and drops a template: not from event handlers.
[[nodiscard]] std::optional<std::string> textOfFile(flecs::entity templ, std::string_view text);

/// Where the line that holds `at` starts, and its white space.
[[nodiscard]] inline std::string_view indentAt(std::string_view text, std::size_t at) {
  const std::size_t newline = at == 0 ? std::string_view::npos : text.rfind('\n', at - 1);
  const std::string_view line = text.substr(newline == std::string_view::npos ? 0 : newline + 1);
  return line.substr(0, std::min(line.find_first_not_of(" \t"), line.size()));
}

}  // namespace plum::detail
