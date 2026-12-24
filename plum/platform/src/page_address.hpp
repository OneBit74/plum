// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <functional>
#include <memory>

#include "plum/platform/page_address.hpp"

namespace plum::detail {

/// The page's address, or one kept in memory where there is no page. `wake`: asks for a frame.
[[nodiscard]] std::unique_ptr<IPageAddress> makePageAddress(std::function<void()> wake);

}  // namespace plum::detail
