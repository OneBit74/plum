// SPDX-License-Identifier: MPL-2.0
#pragma once

// The engine's nodes and requests as AccessKit's, the same for the adapters of every system.

#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <unordered_map>

#include <accesskit.h>

#include "plum/accessibility/accessibility.hpp"

namespace plum::detail {

/// By text field: the text whose runs AccessKit has.
using SentTexts = std::unordered_map<std::uint64_t, std::shared_ptr<const AccessText>>;

/// The tree AccessKit starts with: the window's node, called `title`. The next frame sends
/// the rest (see UiSystem).
accesskit_tree_update* windowAlone(std::string_view title, float scale);

/// Adds `node` to `update`, for a text field with the nodes of its text; of its runs only
/// those AccessKit does not have yet.
void pushNode(accesskit_tree_update* update, const AccessNode& node, std::string_view title, SentTexts& sentTexts);

/// None for what the engine has no action for.
std::optional<AccessActionRequest> readRequest(const accesskit_action_request& request);

}  // namespace plum::detail
