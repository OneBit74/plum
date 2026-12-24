// SPDX-License-Identifier: MPL-2.0
#pragma once

// Images and fonts edited while the application runs: a file saved in the asset folder
// replaces what the caches hold, and everything that shows it is laid out and drawn again.
//
//     plum::registerImageAssets(world, images);
//     plum::registerFontAssets(world, fonts, "fonts/Inter-Regular.ttf");
//     plum::dev::watchAssets(world);
//
// Only in builds with dev tools (PLUM_DEV_TOOLS), and not on the web, where a page has no
// folder to watch; elsewhere the function does nothing.

#include <chrono>
#include <functional>
#include <string>

#include <flecs.h>

namespace plum::dev {

/// An image or font file taken into the running application, or why it was not.
struct AssetReload {
  std::string file;   // relative to the asset root, with '/'
  std::string error;  // empty: what shows the file shows what it says now
};

struct AssetWatchConfig {
  /// How often the files' times are looked at (by a thread of its own; the application may
  /// sleep). A change is taken once the file stayed the same for one interval.
  std::chrono::milliseconds interval{300};
  /// Called on the UI thread for every changed file that was in use; empty: a line on stderr.
  std::function<void(const AssetReload&)> reloaded{};
};

#if PLUM_DEV_TOOLS

/// Follows the images (PNG, JPEG, TGA, BMP) and fonts (TTF, OTF) below the asset root of the
/// caches registered in `world`, name@2x.png files included. Files that nothing holds are
/// ignored: they are read when something asks for them. A file that is broken, half written
/// or deleted leaves what was loaded and is reported once; it is read again when it changes.
/// An ImageVisual::size that was the image's own size follows the new file's. Changes are
/// taken at the start of UiSystem::update and wake a sleeping loop (setUiWakeup()). Call it
/// after registering the caches, outside event handlers; again: a new configuration. Ends
/// with the world, which must go before the caches.
void watchAssets(const flecs::world& world, AssetWatchConfig config = {});

#else

inline void watchAssets(const flecs::world& /*world*/, const AssetWatchConfig& /*config*/ = {}) {}

#endif

}  // namespace plum::dev
