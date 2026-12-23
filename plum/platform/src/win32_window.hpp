// SPDX-License-Identifier: MPL-2.0
#pragma once

// Windows only: a window's messages before GLFW gets them, for what GLFW leaves out.

#include <cstdint>
#include <functional>
#include <optional>

#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>

namespace plum::detail {

/// Sees every message of a window before GLFW: a result ends its handling (neither the hooks
/// added earlier nor GLFW see it), none passes it on, with `lParam` as the hook left it.
using MessageHook = std::function<std::optional<LRESULT>(HWND window, UINT message, WPARAM wParam, LPARAM& lParam)>;
using MessageHookId = std::uint64_t;

/// Any number per window, called newest first. All of them share one wrapper around the
/// window's procedure, so they can be removed in any order, also while a message is being
/// handled, and also after others wrapped the procedure once more (then the wrapper stays and
/// only passes on). UI thread only.
MessageHookId addMessageHook(HWND window, MessageHook hook);
void removeMessageHook(HWND window, MessageHookId id);

}  // namespace plum::detail
