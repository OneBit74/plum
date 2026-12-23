// SPDX-License-Identifier: MIT-0
#include "game.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>
#include <utility>

#include <GLFW/glfw3.h>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "plum/platform/key_layout.hpp"

// Only the shaders compiled in CMakeLists.txt.
#define BGFX_PLATFORM_SUPPORTS_DXBC 0
#define BGFX_PLATFORM_SUPPORTS_DXIL 0
#define BGFX_PLATFORM_SUPPORTS_WGSL 0
#include <bgfx/embedded_shader.h>

#include "essl/fs_cube.sc.bin.h"
#include "essl/vs_cube.sc.bin.h"
#include "glsl/fs_cube.sc.bin.h"
#include "glsl/vs_cube.sc.bin.h"
#include "spirv/fs_cube.sc.bin.h"
#include "spirv/vs_cube.sc.bin.h"
#if defined(__APPLE__)
#include "metal/fs_cube.sc.bin.h"
#include "metal/vs_cube.sc.bin.h"
#endif

namespace game {
namespace {

const std::array<bgfx::EmbeddedShader, 3> kShaders{{BGFX_EMBEDDED_SHADER(vs_cube), BGFX_EMBEDDED_SHADER(fs_cube), BGFX_EMBEDDED_SHADER_END()}};

constexpr std::uint32_t kReset = BGFX_RESET_VSYNC | BGFX_RESET_MSAA_X4;

// A side of the cube from -1 to 1: where it faces, and the directions in which the texture's
// u and v grow on it.
struct Side {
  glm::vec3 normal, right, down;
  float light;
};
constexpr std::array<Side, 6> kSides{{{{0, 0, 1}, {1, 0, 0}, {0, -1, 0}, 1.0F},
                                      {{1, 0, 0}, {0, 0, -1}, {0, -1, 0}, 0.85F},
                                      {{0, 0, -1}, {-1, 0, 0}, {0, -1, 0}, 1.0F},
                                      {{-1, 0, 0}, {0, 0, 1}, {0, -1, 0}, 0.85F},
                                      {{0, 1, 0}, {1, 0, 0}, {0, 0, 1}, 0.7F},
                                      {{0, -1, 0}, {1, 0, 0}, {0, 0, -1}, 0.5F}}};

struct Vertex {
  glm::vec3 position;
  glm::vec3 texture;  // u, v, light
};

plum::Key keyOf(int key) {
  using plum::Key;
  if (key >= GLFW_KEY_A && key <= GLFW_KEY_Z) {
    return static_cast<Key>(static_cast<int>(Key::A) + (key - GLFW_KEY_A));
  }
  constexpr std::array<std::pair<int, Key>, 12> kKeys{{{GLFW_KEY_SPACE, Key::Space}, {GLFW_KEY_ENTER, Key::Enter}, {GLFW_KEY_TAB, Key::Tab}, {GLFW_KEY_BACKSPACE, Key::Backspace}, {GLFW_KEY_DELETE, Key::Delete}, {GLFW_KEY_ESCAPE, Key::Escape}, {GLFW_KEY_LEFT, Key::Left}, {GLFW_KEY_RIGHT, Key::Right}, {GLFW_KEY_UP, Key::Up}, {GLFW_KEY_DOWN, Key::Down}, {GLFW_KEY_HOME, Key::Home}, {GLFW_KEY_END, Key::End}}};
  const auto* found = std::ranges::find(kKeys, key, &std::pair<int, Key>::first);
  return found != kKeys.end() ? found->second : Key::Unknown;
}

// The key by what it types, for shortcuts (Ctrl+Z where the keyboard shows a Z); the other
// keys are what their place says.
plum::Key typedKeyOf(int key, int scancode) {
  const char* name = plum::isCharacterKey(keyOf(key)) ? glfwGetKeyName(key, scancode) : nullptr;
  const plum::Key typed = name != nullptr && std::strlen(name) == 1 ? plum::keyOfCharacter(static_cast<unsigned char>(name[0]))
                                                                    : plum::Key::Unknown;
  return typed != plum::Key::Unknown ? typed : keyOf(key);
}

plum::KeyModifiers modifiersOf(int mods) {
  return {.shift = (mods & GLFW_MOD_SHIFT) != 0, .control = (mods & GLFW_MOD_CONTROL) != 0, .alt = (mods & GLFW_MOD_ALT) != 0, .super = (mods & GLFW_MOD_SUPER) != 0};
}

plum::HostInput& inputOf(GLFWwindow* window) { return static_cast<Game*>(glfwGetWindowUserPointer(window))->input(); }

}  // namespace

Game::Game() {
#if defined(__linux__)
  glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_X11);
#endif
  if (glfwInit() != GLFW_TRUE) {
    throw std::runtime_error("GLFW does not start");
  }
  glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);  // the graphics are bgfx's
  glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_TRUE);
  window_ = glfwCreateWindow(960, 600, "A game with PLUM in it", nullptr, nullptr);
  if (window_ == nullptr) {
    glfwTerminate();
    throw std::runtime_error("no window");
  }
  glfwSetWindowUserPointer(window_, this);
  measure();
  listen();
  try {
    startGraphics();
  } catch (...) {
    glfwDestroyWindow(window_);
    glfwTerminate();
    throw;
  }
}

Game::~Game() {
  bgfx::destroy(vertices_);
  bgfx::destroy(indices_);
  bgfx::destroy(program_);
  bgfx::destroy(screen_);
  bgfx::shutdown();
  glfwDestroyWindow(window_);
  glfwTerminate();
}

void Game::startGraphics() {
  bgfx::Init init;
  init.reset = kReset;
  init.swapChain.width = static_cast<std::uint32_t>(pixels_.x);
  init.swapChain.height = static_cast<std::uint32_t>(pixels_.y);
  setNativeWindow(window_, init.swapChain);
#if defined(_WIN32)
  // bgfx would take Direct3D first, and there are no shaders for it here.
  init.fallback = false;
  constexpr std::array kBackends{bgfx::RendererType::Vulkan, bgfx::RendererType::OpenGL};
#else
  constexpr std::array kBackends{bgfx::RendererType::Count};  // bgfx's choice
#endif
  const bool started = std::ranges::any_of(kBackends, [&init](bgfx::RendererType::Enum backend) {
    init.type = backend;
    bgfx::renderFrame();  // no render thread
    return bgfx::init(init);
  });
  if (!started) {
    throw std::runtime_error("bgfx does not start");
  }
  // A render target's bottom row comes first on OpenGL.
  const bool bottomUp = bgfx::getCaps()->originBottomLeft;
  std::array<Vertex, 24> vertices{};
  std::array<std::uint16_t, 36> indices{};
  for (std::size_t s = 0; s < kSides.size(); ++s) {
    const Side& side = kSides[s];
    for (std::size_t corner = 0; corner < 4; ++corner) {
      const auto u = static_cast<float>(corner % 2);
      const float v = corner < 2 ? 0.0F : 1.0F;
      vertices[(s * 4) + corner] = {side.normal + (side.right * ((2.0F * u) - 1.0F)) + (side.down * ((2.0F * v) - 1.0F)),
                                    {u, bottomUp ? 1.0F - v : v, side.light}};
    }
    constexpr std::array<std::size_t, 6> kCorners{0, 1, 2, 2, 1, 3};
    for (std::size_t i = 0; i < kCorners.size(); ++i) {
      indices[(s * 6) + i] = static_cast<std::uint16_t>((s * 4) + kCorners[i]);
    }
  }
  bgfx::VertexLayout layout;
  layout.begin()
      .add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
      .add(bgfx::Attrib::TexCoord0, 3, bgfx::AttribType::Float)
      .end();
  vertices_ = bgfx::createVertexBuffer(bgfx::copy(vertices.data(), sizeof vertices), layout);
  indices_ = bgfx::createIndexBuffer(bgfx::copy(indices.data(), sizeof indices));
  const bgfx::RendererType::Enum type = bgfx::getRendererType();
  program_ = bgfx::createProgram(bgfx::createEmbeddedShader(kShaders.data(), type, "vs_cube"),
                                 bgfx::createEmbeddedShader(kShaders.data(), type, "fs_cube"), true);
  screen_ = bgfx::createUniform("s_screen", bgfx::UniformType::Sampler);
}

// GLFW's events, as they come, into the UI's input. A game with events of its own does this
// where it handles them.
void Game::listen() {
  glfwSetCursorPosCallback(window_, [](GLFWwindow* window, double x, double y) {
    int width = 1;
    int height = 1;
    glfwGetWindowSize(window, &width, &height);
    const auto* game = static_cast<const Game*>(glfwGetWindowUserPointer(window));
    // Window units are pixels on some systems and logical pixels on others.
    const float unit = static_cast<float>(game->pixels_.x) / static_cast<float>(std::max(width, 1)) / game->scale_;
    inputOf(window).movePointer(glm::vec2{static_cast<float>(x), static_cast<float>(y)} * unit);
  });
  glfwSetCursorEnterCallback(window_, [](GLFWwindow* window, int entered) {
    if (entered == GLFW_FALSE) {
      inputOf(window).leavePointer();
    }
  });
  glfwSetMouseButtonCallback(window_, [](GLFWwindow* window, int button, int action, int mods) {
    plum::HostInput& input = inputOf(window);
    input.setModifiers(modifiersOf(mods));
    if (button == GLFW_MOUSE_BUTTON_LEFT) {
      input.primaryButton(action == GLFW_PRESS);
    } else if (button == GLFW_MOUSE_BUTTON_RIGHT && action == GLFW_PRESS) {
      input.secondaryPress();
    }
  });
  glfwSetScrollCallback(window_, [](GLFWwindow* window, double x, double y) {
    inputOf(window).wheel({static_cast<float>(x), static_cast<float>(y)});
  });
  glfwSetKeyCallback(window_, [](GLFWwindow* window, int key, int scancode, int action, int mods) {
    using enum plum::KeyAction;
    inputOf(window).setModifiers(modifiersOf(mods));
    const plum::KeyAction what = action == GLFW_PRESS ? Press : action == GLFW_REPEAT ? Repeat
                                                                                      : Release;
    inputOf(window).key(typedKeyOf(key, scancode), what, keyOf(key));
  });
  glfwSetCharCallback(window_, [](GLFWwindow* window, unsigned int codepoint) {
    inputOf(window).text(static_cast<char32_t>(codepoint));
  });
  glfwSetWindowFocusCallback(window_, [](GLFWwindow* window, int focused) {
    if (focused == GLFW_FALSE) {
      inputOf(window).releaseAll();
    }
  });
}

void Game::measure() {
  int width = 0;
  int height = 0;
  glfwGetFramebufferSize(window_, &width, &height);
  pixels_ = {std::max(width, 1), std::max(height, 1)};
  float scaleY = 1.0F;
  glfwGetWindowContentScale(window_, &scale_, &scaleY);
}

bool Game::poll() {
  glfwPollEvents();
  const glm::ivec2 before = pixels_;
  measure();
  if (pixels_ != before) {
    bgfx::SwapChain swapChain;
    swapChain.width = static_cast<std::uint32_t>(pixels_.x);
    swapChain.height = static_cast<std::uint32_t>(pixels_.y);
    bgfx::reset(kReset, &swapChain);
  }
  return glfwWindowShouldClose(window_) == GLFW_FALSE;
}

glm::mat4 Game::cube() const {
  return glm::rotate(glm::rotate(glm::mat4{1.0F}, 0.35F, {1, 0, 0}), angle_, {0, 1, 0});
}

glm::mat4 Game::camera() const {
  const float aspect = static_cast<float>(pixels_.x) / static_cast<float>(pixels_.y);
  const glm::mat4 view = glm::translate(glm::mat4{1.0F}, {0, 0, -5});
  return (bgfx::getCaps()->homogeneousDepth ? glm::perspectiveRH_NO(0.8F, aspect, 0.1F, 100.0F)
                                            : glm::perspectiveRH_ZO(0.8F, aspect, 0.1F, 100.0F)) *
         view;
}

std::optional<glm::vec2> Game::cubeAt(glm::vec2 point) const {
  // The ray under the point, in the cube's own coordinates, where its sides are at -1 and 1.
  const glm::vec2 onScreen = point * scale_ / glm::vec2{pixels_};
  const glm::vec2 clip{(onScreen.x * 2.0F) - 1.0F, 1.0F - (onScreen.y * 2.0F)};
  const glm::mat4 back = glm::inverse(camera() * cube());
  const glm::vec4 nearer = back * glm::vec4{clip, 0.5F, 1.0F};
  const glm::vec4 farther = back * glm::vec4{clip, 1.0F, 1.0F};
  const glm::vec3 from = glm::vec3{nearer} / nearer.w;
  const glm::vec3 direction = (glm::vec3{farther} / farther.w) - from;
  for (const Side& side : kSides) {
    const float towards = glm::dot(direction, side.normal);
    if (towards >= 0.0F) {
      continue;  // it faces away
    }
    const glm::vec3 hit = from + (direction * ((1.0F - glm::dot(from, side.normal)) / towards));
    const glm::vec2 at = (glm::vec2{glm::dot(hit, side.right), glm::dot(hit, side.down)} + 1.0F) * 0.5F;
    if (at.x >= 0.0F && at.y >= 0.0F && at.x <= 1.0F && at.y <= 1.0F) {
      return at;
    }
  }
  return std::nullopt;
}

void Game::drawScene(bgfx::TextureHandle screen) {
  const glm::mat4 projection = camera();
  const glm::mat4 model = cube();
  bgfx::setViewRect(kSceneView, 0, 0, static_cast<std::uint16_t>(pixels_.x), static_cast<std::uint16_t>(pixels_.y));
  bgfx::setViewClear(kSceneView, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, 0x20303cff, 1.0F, 0);
  bgfx::setViewTransform(kSceneView, nullptr, glm::value_ptr(projection));
  bgfx::touch(kSceneView);
  if (!bgfx::isValid(screen)) {
    return;
  }
  bgfx::setTransform(glm::value_ptr(model));
  bgfx::setVertexBuffer(0, vertices_);
  bgfx::setIndexBuffer(indices_);
  bgfx::setTexture(0, screen_, screen);
  bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS |
                 BGFX_STATE_MSAA);
  bgfx::submit(kSceneView, program_);
}

}  // namespace game
