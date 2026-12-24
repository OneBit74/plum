// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <type_traits>
#include <utility>

namespace plum::testing_support {

/// Counts an id up, for the mocks that give out ids: the new one ...
template <typename Id>
Id next(Id& id) {
  id = static_cast<Id>(static_cast<std::underlying_type_t<Id>>(std::to_underlying(id) + 1));
  return id;
}
/// ... or the one before.
template <typename Id>
Id take(Id& id) {
  const Id before = id;
  next(id);
  return before;
}

}  // namespace plum::testing_support
