// SPDX-License-Identifier: MPL-2.0
#include "window_pixels_wayland.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace plum::testing_support {

std::optional<Screenshot> waylandPixels(glm::ivec2 place, FramebufferSize size) {
  const char* grim = std::getenv("PLUM_TEST_GRIM");
  if (grim == nullptr || size.width <= 0 || size.height <= 0) {
    return std::nullopt;
  }
  const std::string call = std::string{grim} + " -s 1 -t ppm -g '" + std::to_string(place.x) + "," + std::to_string(place.y) +
                           " " + std::to_string(size.width) + "x" + std::to_string(size.height) + "' -";
  // NOLINTNEXTLINE(cert-env33-c): the script's own program
  FILE* pipe = popen(call.c_str(), "r");
  if (pipe == nullptr) {
    return std::nullopt;
  }
  std::string ppm;
  std::array<char, 4096> part{};
  while (const std::size_t count = std::fread(part.data(), 1, part.size(), pipe)) {
    ppm.append(part.data(), count);
  }
  pclose(pipe);
  int width = 0;
  int height = 0;
  int most = 0;
  int header = 0;
  // NOLINTNEXTLINE(cert-err34-c): checked below against what was asked for
  if (std::sscanf(ppm.c_str(), "P6 %d %d %d%n", &width, &height, &most, &header) != 3 || width != size.width ||
      height != size.height || most != 255) {
    return std::nullopt;
  }
  const std::size_t first = static_cast<std::size_t>(header) + 1;  // one space or new line follows
  const std::size_t count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
  if (ppm.size() < first + (count * 3)) {
    return std::nullopt;
  }
  Screenshot shot{.width = static_cast<std::uint32_t>(width), .height = static_cast<std::uint32_t>(height), .rgba = {}};
  shot.rgba.reserve(count * 4);
  for (std::size_t i = 0; i < count; ++i) {
    for (std::size_t channel = 0; channel < 3; ++channel) {
      shot.rgba.push_back(static_cast<std::uint8_t>(ppm[first + (i * 3) + channel]));
    }
    shot.rgba.push_back(255);
  }
  return shot;
}

}  // namespace plum::testing_support
