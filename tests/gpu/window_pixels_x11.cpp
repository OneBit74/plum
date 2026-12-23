// SPDX-License-Identifier: MPL-2.0
// Its own file: Xlib's macros (None, Bool, Status) break Fruit's headers.
#include "window_pixels.hpp"

#include <bit>
#include <cstdint>

#include "window_pixels_wayland.hpp"

#include <X11/Xlib.h>
#include <X11/Xutil.h>

namespace plum::testing_support {

std::optional<Screenshot> windowPixels(const IWindow& window, glm::ivec2 place) {
  const NativeWindowHandle handle = window.nativeHandle();
  if (handle.kind == NativeWindowKind::Wayland) {
    return waylandPixels(place, window.framebufferSize());
  }
  auto* display = static_cast<Display*>(handle.display);
  const auto id = static_cast<::Window>(reinterpret_cast<std::uintptr_t>(handle.window));
  XWindowAttributes attributes{};
  if (XGetWindowAttributes(display, id, &attributes) == 0 || attributes.map_state != IsViewable) {
    return std::nullopt;
  }
  XImage* image = XGetImage(display, id, 0, 0, static_cast<unsigned int>(attributes.width),
                            static_cast<unsigned int>(attributes.height), AllPlanes, ZPixmap);
  if (image == nullptr) {
    return std::nullopt;
  }
  Screenshot shot{.width = static_cast<std::uint32_t>(image->width),
                  .height = static_cast<std::uint32_t>(image->height),
                  .rgba = {}};
  shot.rgba.reserve(std::size_t{shot.width} * shot.height * 4);
  const auto channel = [](unsigned long pixel, unsigned long mask) {
    return static_cast<std::uint8_t>((pixel & mask) >> static_cast<unsigned int>(std::countr_zero(mask)));
  };
  for (int y = 0; y < image->height; ++y) {
    for (int x = 0; x < image->width; ++x) {
      const unsigned long pixel = XGetPixel(image, x, y);
      shot.rgba.push_back(channel(pixel, attributes.visual->red_mask));
      shot.rgba.push_back(channel(pixel, attributes.visual->green_mask));
      shot.rgba.push_back(channel(pixel, attributes.visual->blue_mask));
      shot.rgba.push_back(255);
    }
  }
  XDestroyImage(image);
  return shot;
}

}  // namespace plum::testing_support
