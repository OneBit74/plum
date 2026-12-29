// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <functional>
#include <optional>
#include <stdexcept>

#include "plum/render/renderer.hpp"

namespace plum::testing_support {

/// What `surface` shows in the first of the frames that `frame` draws; more of them until the
/// picture arrives. `frame` calls what it is given before the frame ends.
inline Screenshot captureFirst(IRenderer& renderer, const std::function<void(const std::function<void()>&)>& frame,
                               SurfaceId surface = kMainSurface) {
  std::optional<Screenshot> shot;
  for (int i = 0; i < 30 && !shot; ++i) {
    frame([&] {
      if (i == 0) {
        renderer.requestScreenshot([&shot](const Screenshot& s) { shot = s; }, surface);
      }
    });
  }
  if (!shot) {
    throw std::runtime_error("no screenshot arrived");
  }
  return *shot;
}

}  // namespace plum::testing_support
