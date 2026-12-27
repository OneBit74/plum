// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <functional>
#include <optional>

#include "plum/platform/window.hpp"

struct GLFWmonitor;
struct GLFWwindow;

namespace plum::detail {

/// Whether GLFW runs on Wayland, which does not tell where windows, the pointer and the
/// buttons are: GLFW reports an error for each question.
bool glfwOnWayland();

/// Shows the window; on Wayland once this returns it can be drawn into, not before.
void glfwShow(GLFWwindow* window);

/// Wayland: the monitor the window is on; else null (its place tells).
GLFWmonitor* glfwWaylandMonitor(GLFWwindow* window);

/// Wayland: whether the compositor says that nobody sees the window (minimized, covered, on
/// another workspace). Some say so seconds late, some never. False elsewhere.
bool glfwWaylandSuspended(GLFWwindow* window);

/// Wayland: asks for an event when it is time for another picture after the one presented next,
/// and whether that is still to come: for a window nobody sees it does not. Elsewhere nothing,
/// and false: presenting waits for the screen there.
void glfwAskForNextFrame(GLFWwindow* window);
bool glfwNextFramePending(GLFWwindow* window);

/// Lives in its own translation unit: glfw3native.h pulls in Xlib.h, whose macros
/// (None, Bool, Status, ...) break Fruit's headers.
NativeWindowHandle glfwNativeHandle(GLFWwindow* window);

/// Makes `window` belong to `owner` (it stays above it, follows it to the background and
/// minimizes with it): a child window on macOS, the owner window on Windows, WM_TRANSIENT_FOR
/// on X11, a parent on Wayland; nothing in a browser. An empty handle: to none any more, which it must be before
/// its owner is destroyed (Windows destroys owned windows with their owner).
void glfwSetOwner(GLFWwindow* window, const NativeWindowHandle& owner);

/// What the system tells about a window that GLFW leaves out: call connect after making the
/// window and disconnect before destroying it. `released` is called when the user has let go
/// of the window after moving or resizing it (Windows; elsewhere nothing reports it).
/// On Windows it also keeps the logical size exact on the way to a monitor with another
/// scale, and runs the tracking timer.
void connectWindow(GLFWwindow* window, std::function<void()> released);
void disconnectWindow(GLFWwindow* window);

/// See IWindow::isHeldByUser().
bool glfwHeldByUser(GLFWwindow* window);

/// The scale the window has its size for, where that can differ from what GLFW tells (the
/// scale of the monitor showing most of the window: on Windows a window takes on a
/// monitor's scale at a moment of the system's choosing). Unset: GLFW's.
std::optional<float> glfwWindowScale(GLFWwindow* window);

/// Whether nothing of the window is on screen as far as the window system knows (macOS
/// occlusion state: hidden, fully covered, on another Space, or just opened and not
/// composited yet; Wayland: suspended). bgfx's Metal backend draws such frames into a texture
/// that is never presented. False where the platform does not tell.
bool glfwOccluded(GLFWwindow* window);

/// The OS's own full screen for a window where there is one (macOS: a Space of its own,
/// what the green title-bar button does): whether the platform has it, whether `window` is
/// in it, and entering or leaving it (animated: the state changes when that ends).
bool glfwHasNativeFullscreen();
bool glfwInNativeFullscreen(GLFWwindow* window);
void glfwToggleNativeFullscreen(GLFWwindow* window);

/// Calls `tick` every `interval` seconds while the main thread runs an event loop of the
/// OS's own instead of ours (macOS: the run loop in NSEventTrackingRunLoopMode, during a
/// press held on a title-bar button, live resize, menu tracking; Windows: moving, resizing
/// and the menus of connected windows). Returns a handle for glfwRemoveTrackingTimer(); null
/// where there is no such loop. One at a time.
void* glfwAddTrackingTimer(double interval, std::function<void()> tick);
void glfwRemoveTrackingTimer(void* timer);

}  // namespace plum::detail
