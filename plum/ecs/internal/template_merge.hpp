// SPDX-License-Identifier: MPL-2.0
// Internal: a changed template written into the text of its file, so that comments and
// formatting stay (used by plum/dev's saveTemplate()).
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>

namespace plum::detail {

struct MergedText {
  std::string text;
  /// Comments inside what was removed or replaced as a whole: not in `text`.
  std::vector<std::string> lost;
  /// Comments beside something that was removed: still in `text`, perhaps about nothing now.
  std::vector<std::string> left;
};

/// `file`, the text of the file of `templ`, with only those ranges replaced that differ
/// between `before` (writeTemplate() when template and file agreed; empty: not known) and
/// `after` (writeTemplate() now). The result was read again and makes the same template as
/// `after`; nullopt when no such text was found. Not from event handlers.
[[nodiscard]] std::optional<MergedText> mergeTemplateText(flecs::entity templ, std::string_view file,
                                                          std::string_view before, std::string_view after);

/// Whether readTemplate() would take `text` as the file of `templ`. Not from event handlers.
[[nodiscard]] bool canBeRead(flecs::entity templ, std::string_view text);

}  // namespace plum::detail
