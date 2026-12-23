// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <functional>
#include <string>

namespace plum::testing_support {

/// Drags `uriList` (text/uri-list) onto an X11 window as another program would (XDND, over a
/// connection of its own) and drops it at `x`, `y` of the screen. `poll` runs the window's
/// event loop once; returns whether the window said it was done within two seconds. In a file
/// of its own, as Xlib's macros break other headers.
bool dropThroughX11(void* window, int x, int y, const std::string& uriList, const std::function<void()>& poll);

}  // namespace plum::testing_support
