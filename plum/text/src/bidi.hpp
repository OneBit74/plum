// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "plum/text/shaped_run.hpp"

namespace plum {

/// Embedding levels of one paragraph by the Unicode Bidirectional Algorithm (UAX #9, up to rule
/// L1): even ones are left to right, odd ones right to left. The controls and other characters the
/// algorithm leaves out (X9) take the level of the character before them. `rtlParagraph` receives
/// the paragraph's direction. Text without anything that runs right to left is found out in one
/// pass and gets zeros.
[[nodiscard]] std::vector<std::uint8_t> bidiLevels(std::u32string_view text, TextDirection direction,
                                                   bool& rtlParagraph);

/// Gives the spaces at the end of a line the paragraph's level (L1), so that they stand at its end.
void resetTrailingSpaces(std::u32string_view line, bool rtlParagraph, std::span<std::uint8_t> levels);

}  // namespace plum
