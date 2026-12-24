// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <string>

namespace plum::detail {

/// Opens `url`, which isOpenableUrl() accepts, with the system's program for it. False: could not.
bool openWithSystem(const std::string& url);

}  // namespace plum::detail
