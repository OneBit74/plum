// SPDX-License-Identifier: MIT-0
// A stand-in for a game that exists already: its own window (GLFW), its own bgfx, a 3D scene
// and frames of its own. All it knows about the UI is where to put its input.
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>

#include "plum/platform/host_input.hpp"

struct GLFWwindow;

namespace game {

// bgfx draws views in the order of their ids. The UI gets two ranges: one before the scene,
// which shows a texture drawn there, and one on top.
constexpr std::uint16_t kTextureViews = 0;
constexpr std::uint16_t kTextureViewCount = 10;
constexpr bgfx::ViewId kSceneView = 10;
constexpr std::uint16_t kOverlayViews = 11;
constexpr std::uint16_t kOverlayViewCount = 40;

// native_window.cpp
void setNativeWindow(GLFWwindow* window, bgfx::SwapChain& swapChain);

class Game {
 public:
  Game();  // throws std::runtime_error
  ~Game();
  Game(const Game&) = delete;
  Game& operator=(const Game&) = delete;

  // The input since the last frame; false when the window is closed.
  bool poll();
  plum::HostInput& input() { return input_; }
  [[nodiscard]] glm::ivec2 pixels() const { return pixels_; }
  [[nodiscard]] float contentScale() const { return scale_; }

  // Turns the cube, by radians.
  void turn(float by) { angle_ += by; }
  // Where the cube's surface is under a point of the window (logical pixels), in texture
  // coordinates of the side hit, each of which shows the whole texture.
  [[nodiscard]] std::optional<glm::vec2> cubeAt(glm::vec2 point) const;

  // The scene into its view: the cube with `screen` on its sides.
  void drawScene(bgfx::TextureHandle screen);

 private:
  void startGraphics();
  void listen();
  void measure();
  [[nodiscard]] glm::mat4 cube() const;
  [[nodiscard]] glm::mat4 camera() const;

  GLFWwindow* window_{nullptr};
  plum::HostInput input_;
  glm::ivec2 pixels_{0};
  float scale_{1.0F};
  float angle_{0.4F};
  bgfx::VertexBufferHandle vertices_ = BGFX_INVALID_HANDLE;
  bgfx::IndexBufferHandle indices_ = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle program_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle screen_ = BGFX_INVALID_HANDLE;
};

}  // namespace game
