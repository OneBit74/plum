#pragma once

// Dev mode: the Inspector, a window of its own that looks into the application's UI
// (design: docs/design/dev-mode-and-templates.md).
//
//     plum::dev::install(ui, {.clipboard = clipboard});  // F12 toggles dev mode
//     plum::dev::setEnabled(ui, true);                   // or from code: opens the Inspector
//
// Dev tools exist in builds with the CMake option PLUM_DEV_TOOLS (on in the debug, gles and
// web presets). Without it every function here is an empty inline function and UiSystem has
// no dev hook, so the same application code builds and costs nothing.

#include <cstdint>

#include <flecs.h>

#include "plum/ecs/ui.hpp"
#include "plum/platform/clipboard.hpp"
#include "plum/platform/input.hpp"

namespace plum::dev {

/// Whether this build has dev tools (PLUM_DEV_TOOLS).
inline constexpr bool kAvailable = PLUM_DEV_TOOLS != 0;

/// The draw layer dev tools draw on when they draw into the application's window (the
/// Inspector as a window inside the page on the web; later the selection overlay). Above
/// everything the application draws, as long as the application keeps its own layers
/// below it.
inline constexpr std::uint8_t kDevLayer = 255;

struct DevToolsConfig {
  /// Turns dev mode on and off when pressed in the main window or the Inspector (the
  /// application sees the key too). Key::Unknown: no key.
  Key toggleKey{Key::F12};
  /// For copy and paste in the Inspector's text fields (null: none).
  IClipboard* clipboard{nullptr};
};

#if PLUM_DEV_TOOLS

/// Connects dev tools to `ui`, with dev mode off: from now on the toggle key works. The
/// Inspector shares `ui`'s window system, main window, settings store (its keys start with
/// "plum-dev/") and screen-reader connection; call this after setting those up. A second
/// call changes the configuration only.
void install(UiSystem& ui, const DevToolsConfig& config = {});
/// Turns dev mode on (the Inspector opens in the next update) or off (it closes). Installs
/// dev tools with the default configuration if install() was not called.
void setEnabled(UiSystem& ui, bool enabled);
[[nodiscard]] bool isEnabled(const UiSystem& ui);
/// The Inspector's window: an entity in the Inspector's own world (not the application's),
/// or an invalid entity while dev mode is off or before the update that opens it.
[[nodiscard]] flecs::entity inspectorWindow(const UiSystem& ui);

#else

inline void install(UiSystem& /*ui*/, const DevToolsConfig& /*config*/ = {}) {}
inline void setEnabled(UiSystem& /*ui*/, bool /*enabled*/) {}
[[nodiscard]] inline bool isEnabled(const UiSystem& /*ui*/) { return false; }
[[nodiscard]] inline flecs::entity inspectorWindow(const UiSystem& /*ui*/) { return {}; }

#endif

}  // namespace plum::dev
