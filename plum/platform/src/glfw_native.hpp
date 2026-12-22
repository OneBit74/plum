// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <functional>

#include "plum/platform/window.hpp"

struct GLFWwindow;

namespace plum::detail {

/// Lives in its own translation unit: glfw3native.h pulls in Xlib.h, whose macros
/// (None, Bool, Status, ...) break Fruit's headers.
NativeWindowHandle glfwNativeHandle(GLFWwindow* window);

/// Makes `window` belong to `owner` (it stays above it, follows it to the background and
/// minimizes with it): a child window on macOS, WM_TRANSIENT_FOR on X11; nothing elsewhere.
void glfwSetOwner(GLFWwindow* window, const NativeWindowHandle& owner);

/// Whether nothing of the window is on screen as far as the window system knows (macOS
/// occlusion state: hidden, fully covered, on another Space, or just opened and not
/// composited yet). bgfx's Metal backend draws such frames into a texture that is never
/// presented. False where the platform does not tell.
bool glfwOccluded(GLFWwindow* window);

/// The OS's own full screen for a window where there is one (macOS: a Space of its own,
/// what the green title-bar button does): whether the platform has it, whether `window` is
/// in it, and entering or leaving it (animated: the state changes when that ends).
bool glfwHasNativeFullscreen();
bool glfwInNativeFullscreen(GLFWwindow* window);
void glfwToggleNativeFullscreen(GLFWwindow* window);

/// Calls `tick` every `interval` seconds while the main thread runs an event loop of the
/// OS's own instead of ours (macOS: the run loop in NSEventTrackingRunLoopMode, during a
/// press held on a title-bar button, live resize, menu tracking). Returns a handle for
/// glfwRemoveTrackingTimer(); null where there is no such loop.
void* glfwAddTrackingTimer(double interval, std::function<void()> tick);
void glfwRemoveTrackingTimer(void* timer);

}  // namespace plum::detail
