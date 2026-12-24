// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstddef>
#include <type_traits>
#include <utility>

namespace plum {

/// Ids are enums without named values (`enum class ImageId : std::uint32_t {}`): one cannot be
/// taken for another or for a number, and they compare and hash as they are. This is the
/// number in one, for what keeps its things in a vector.
template <typename Id>
  requires std::is_enum_v<Id>
[[nodiscard]] constexpr std::size_t indexOf(Id id) {
  return static_cast<std::size_t>(std::to_underlying(id));
}

}  // namespace plum
