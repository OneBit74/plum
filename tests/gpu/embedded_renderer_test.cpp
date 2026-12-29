// SPDX-License-Identifier: MPL-2.0
// The renderer inside a program that runs bgfx itself: the test is that program, with a window,
// views, frame buffers and frames of its own.

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <string_view>
#include <vector>

#include <bgfx/bgfx.h>
#include <fruit/fruit.h>
#include <gtest/gtest.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "bgfx_quad_pipelines.hpp"
#include "plum/platform/window_component.hpp"
#include "draw_list.hpp"
#include "plum/render/embedded_renderer.hpp"
#include "test_materials.hpp"

namespace {

using namespace plum;

constexpr int kWidth = 200;
constexpr int kHeight = 120;
constexpr glm::vec4 kRed{1, 0, 0, 1};
constexpr glm::vec4 kGreen{0, 1, 0, 1};
constexpr glm::vec4 kBlue{0, 0, 1, 1};
constexpr std::uint32_t kGreenClear = 0x00ff00ff;

// The host's callbacks: keeps the last screenshot.
class HostCallbacks final : public bgfx::CallbackI {
 public:
  struct Picture {
    std::uint32_t width{}, height{};
    std::vector<std::uint8_t> rgb;
  };
  std::optional<Picture> picture;

  void fatal(const char* file, std::uint16_t line, bgfx::Fatal::Enum /*code*/, const char* message) override {
    std::fprintf(stderr, "bgfx fatal at %s:%u: %s\n", file, line, message);
    std::abort();
  }
  void traceVargs(const char* /*file*/, std::uint16_t /*line*/, const char* /*format*/, std::va_list /*args*/) override {}
  void screenShot(const char* /*name*/, std::uint32_t width, std::uint32_t height, std::uint32_t pitch,
                  bgfx::TextureFormat::Enum format, const void* data, std::uint32_t /*size*/, bool yflip) override {
    Picture shot{.width = width, .height = height, .rgb = {}};
    const bool bgra = format == bgfx::TextureFormat::BGRA8;
    for (std::uint32_t y = 0; y < height; ++y) {
      const auto* row = static_cast<const std::uint8_t*>(data) + (std::size_t{yflip ? height - 1 - y : y} * pitch);
      for (std::uint32_t x = 0; x < width; ++x) {
        const std::uint8_t* p = row + (std::size_t{x} * 4);
        shot.rgb.insert(shot.rgb.end(), {p[bgra ? 2 : 0], p[1], p[bgra ? 0 : 2]});
      }
    }
    picture = std::move(shot);
  }
};

bgfx::RendererType::Enum backend() {
  const char* value = std::getenv("PLUM_BGFX_RENDERER");
  const std::string_view name = value != nullptr ? value : "";
  return name == "vulkan"       ? bgfx::RendererType::Vulkan
         : name == "opengl"     ? bgfx::RendererType::OpenGL
         : name == "gles"       ? bgfx::RendererType::OpenGLES
         : name == "metal"      ? bgfx::RendererType::Metal
         : name == "direct3d11" ? bgfx::RendererType::Direct3D11
                                : bgfx::RendererType::Count;
}

class EmbeddedRendererTest : public ::testing::Test {
 protected:
  using Windows = fruit::Injector<IWindow>;
  using Engine = fruit::Injector<IRenderer, IEmbeddedRenderer>;
  using Draws = std::function<void()>;

  static fruit::Component<IWindow> getWindow() {
    return fruit::createComponent()
        .registerProvider([] { return WindowConfig{.title = "host", .width = kWidth, .height = kHeight, .visible = false}; })
        .install(getWindowComponent);
  }
  static fruit::Component<IRenderer, IEmbeddedRenderer> getEngine(EmbeddedRendererConfig* given) {
    return fruit::createComponent().bindInstance(*given).install(getEmbeddedRendererComponent);
  }

  void SetUp() override {
    try {
      windows = std::make_unique<Windows>(getWindow);
    } catch (const std::exception& error) {
      GTEST_SKIP() << "no display: " << error.what();
    }
    window = windows->get<IWindow*>();
    size = window->framebufferSize();
    scale = window->contentScale();
    const NativeWindowHandle handle = window->nativeHandle();
    bgfx::renderFrame();  // single-threaded
    bgfx::Init init;
    init.type = backend();
    init.callback = &callbacks;
    init.reset = BGFX_RESET_NONE;
    init.swapChain.nwh = handle.window;
    init.swapChain.ndt = handle.display;
    init.swapChain.width = static_cast<std::uint32_t>(size.width);
    init.swapChain.height = static_cast<std::uint32_t>(size.height);
    if (!bgfx::init(init)) {
      GTEST_SKIP() << "no GPU";
    }
    running = true;
    hostDraws = std::make_unique<QuadPipelines>();
  }
  void TearDown() override {
    engine.reset();
    hostDraws.reset();
    if (running) {
      bgfx::shutdown();
    }
  }

  void embed(const EmbeddedRendererConfig& with) {
    config = with;
    engine = std::make_unique<Engine>(getEngine, &config);
    renderer = engine->get<IRenderer*>();
    embedded = engine->get<IEmbeddedRenderer*>();
    renderer->setPartialRedraw(true);
  }

  // A view of the host's over the whole of `target`, in pixels.
  void hostView(bgfx::ViewId view, bgfx::FrameBufferHandle target = BGFX_INVALID_HANDLE) const {
    const glm::mat4 projection =
        glm::ortho(0.0F, static_cast<float>(size.width), static_cast<float>(size.height), 0.0F, -1.0F, 1.0F);
    bgfx::setViewFrameBuffer(view, target);
    bgfx::setViewRect(view, 0, 0, static_cast<std::uint16_t>(size.width), static_cast<std::uint16_t>(size.height));
    bgfx::setViewTransform(view, nullptr, glm::value_ptr(projection));
    bgfx::setViewMode(view, bgfx::ViewMode::Sequential);
  }
  // A box of the host's, in logical pixels.
  void hostBox(bgfx::ViewId view, glm::vec2 topLeft, glm::vec2 boxSize, glm::vec4 color) const {
    DrawList list;
    list.addBox({.center = (topLeft + (boxSize * 0.5F)) * scale, .size = boxSize * scale, .color = color});
    list.build();
    hostDraws->submitBoxes(view, list.boxVertices());
  }

  // The engine's part of a frame.
  void draw(const Draws& draws) const {
    renderer->beginFrame(size, scale);
    draws();
    renderer->endFrame();
  }
  void box(glm::vec2 topLeft, glm::vec2 boxSize, glm::vec4 color, std::uint8_t layer = 0) const {
    renderer->drawBox({.center = topLeft + (boxSize * 0.5F), .size = boxSize, .color = color, .layer = layer});
  }

  static constexpr bgfx::ViewId kLastView = 250;
  // Host frames with `frame` until the picture of the first one is there.
  HostCallbacks::Picture capture(const Draws& frame) {
    callbacks.picture.reset();
    for (int i = 0; i < 30 && !callbacks.picture; ++i) {
      window->pollEvents();
      frame();
      // bgfx reads OpenGL's screenshot from the frame buffer bound last. The engine may only
      // have cleared its canvas in this frame, so the host ends with a view of the window.
      hostView(kLastView);
      bgfx::touch(kLastView);
      if (i == 0) {
        bgfx::requestScreenShot(BGFX_INVALID_HANDLE, "host");
      }
      bgfx::frame();
    }
    if (!callbacks.picture) {
      throw std::runtime_error("no screenshot arrived");
    }
    return *callbacks.picture;
  }
  // The color at a point (logical pixels) is `color`, within `off` of 255.
  void expectPixel(const HostCallbacks::Picture& shot, glm::vec2 at, glm::vec3 color, int off = 1) const {
    const auto x = static_cast<std::size_t>(at.x * scale);
    const auto y = static_cast<std::size_t>(at.y * scale);
    const std::uint8_t* p = &shot.rgb[((y * shot.width) + x) * 3];
    for (int c = 0; c < 3; ++c) {
      EXPECT_NEAR(static_cast<int>(p[c]), static_cast<int>(std::lround(color[c] * 255.0F)), off)
          << "channel " << c << " at " << at.x << ", " << at.y;
    }
  }

  HostCallbacks callbacks;
  std::unique_ptr<Windows> windows;
  IWindow* window{nullptr};
  FramebufferSize size{};
  float scale{1.0F};
  bool running{false};
  std::unique_ptr<QuadPipelines> hostDraws;
  EmbeddedRendererConfig config;
  std::unique_ptr<Engine> engine;
  IRenderer* renderer{nullptr};
  IEmbeddedRenderer* embedded{nullptr};
};

TEST_F(EmbeddedRendererTest, LiesBetweenTheHostsViewsAndLeavesItsFramesAlone) {
  embed({.views = {.first = 5, .count = 10}});
  std::uint32_t before = bgfx::frame();
  const Draws frame = [&] {
    hostView(4);
    bgfx::setViewClear(4, BGFX_CLEAR_COLOR, kGreenClear);
    bgfx::touch(4);
    hostView(15);
    hostBox(15, {0, 0}, {20, 20}, kBlue);  // submitted first, drawn last
    draw([&] {
      box({0, 0}, {100, 60}, kRed);
      box({100, 60}, {100, 60}, {1, 0, 0, 0.5F}, 3);
    });
  };
  for (const bool partial : {true, false}) {
    renderer->setPartialRedraw(partial);
    const HostCallbacks::Picture shot = capture(frame);
    expectPixel(shot, {10, 10}, kBlue);  // the host's, over it
    expectPixel(shot, {50, 30}, kRed);   // top left: it stands the right way up
    expectPixel(shot, {150, 30}, kGreen);
    expectPixel(shot, {50, 90}, kGreen);
    expectPixel(shot, {150, 90}, {0.5F, 0.5F, 0}, 2);
  }
  // No bgfx::frame() of the engine's: the host's own numbers follow each other.
  before = bgfx::frame();
  frame();
  EXPECT_EQ(bgfx::frame(), before + 1);
  EXPECT_THROW(renderer->addSurface(*window), std::runtime_error);
}

TEST_F(EmbeddedRendererTest, IsThereInEveryFrameAndDrawsOnlyWhatChanged) {
  embed({.views = {.first = 1, .count = 10}});
  glm::vec4 color = kRed;
  bool drawn = true;
  const Draws frame = [&] {
    hostView(0);
    bgfx::setViewClear(0, BGFX_CLEAR_COLOR, kGreenClear);
    bgfx::touch(0);
    draw([&] {
      if (drawn) {
        box({10, 10}, {40, 40}, color);
        box({100, 10}, {40, 40}, kBlue);
      }
    });
  };
  for (int i = 0; i < 5; ++i) {
    frame();
    bgfx::frame();
  }
  const HostCallbacks::Picture kept = capture(frame);
  EXPECT_EQ(renderer->stats().drawCalls, 0U);  // only laid over
  expectPixel(kept, {30, 30}, kRed);
  expectPixel(kept, {120, 30}, kBlue);
  color = {1, 1, 0, 1};
  frame();
  EXPECT_LT(renderer->stats().redrawnFraction, 0.2F);
  bgfx::frame();
  const HostCallbacks::Picture changed = capture(frame);
  expectPixel(changed, {30, 30}, {1, 1, 0});
  expectPixel(changed, {120, 30}, kBlue);
  // Nothing drawn for a while; then nothing old comes back.
  drawn = false;
  const HostCallbacks::Picture empty = capture(frame);
  expectPixel(empty, {30, 30}, kGreen);
  drawn = true;
  color = {1, 0, 0, 0.5F};
  expectPixel(capture(frame), {30, 30}, {0.5F, 0.5F, 0}, 2);
}

// The host shows a texture surface in its scene, below the main surface, through its bgfx
// handle, and has the UI drawn into a frame buffer of its own.
TEST_F(EmbeddedRendererTest, TexturesAreForTheHostsSceneAndItsFrameBuffersForTheUi) {
  embed({.views = {.first = 20, .count = 10}, .textureViews = {.first = 0, .count = 5}});
  EXPECT_EQ(embedded->textureHandle(ImageId{12345}), kNoHandle);
  TextureSurface texture = renderer->addTextureSurface({size.width, size.height});
  const bgfx::FrameBufferHandle ownBuffer =
      bgfx::createFrameBuffer(static_cast<std::uint16_t>(size.width), static_cast<std::uint16_t>(size.height),
                              bgfx::TextureFormat::RGBA8, BGFX_TEXTURE_RT | BGFX_SAMPLER_UVW_CLAMP);
  embedded->setFrameBuffer(ownBuffer.idx);
  const auto width = static_cast<float>(size.width);
  const auto height = static_cast<float>(size.height);
  const Draws frame = [&] {
    draw([&] {
      box({100, 0}, {100, 60}, kBlue);  // the UI, in the host's buffer
      renderer->beginSurface(texture.surface, size, scale);
      box({0, 0}, {100, 60}, kRed);
    });
    // The host's scene in its buffer: the texture on green.
    hostView(10, ownBuffer);
    bgfx::setViewClear(10, BGFX_CLEAR_COLOR, kGreenClear);
    hostDraws->submitBlit(10, {embedded->textureHandle(texture.image)}, width, height, true);
    // And its buffer in the window.
    hostView(40);
    hostDraws->submitBlit(40, bgfx::getTexture(ownBuffer), width, height);
  };
  for (int i = 0; i < 2; ++i) {
    const HostCallbacks::Picture shot = capture(frame);
    expectPixel(shot, {50, 30}, kRed);
    expectPixel(shot, {150, 30}, kBlue);
    expectPixel(shot, {50, 90}, kGreen);
    expectPixel(shot, {150, 90}, kGreen);
  }
  renderer->removeSurface(texture.surface);
  EXPECT_EQ(embedded->textureHandle(texture.image), kNoHandle);
  embedded->setFrameBuffer(kNoHandle);
  bgfx::destroy(ownBuffer);
}

// A frame buffer the host draws into, as an image of the UI; the views are the host's to divide.
TEST_F(EmbeddedRendererTest, TheUiShowsTheHostsFrameBuffer) {
  embed({.views = {.first = 5, .count = 10}});
  EXPECT_THROW((void)renderer->reserveViews(1), std::runtime_error);
  const bgfx::FrameBufferHandle scene = bgfx::createFrameBuffer(32, 32, bgfx::TextureFormat::RGBA8, BGFX_TEXTURE_RT | BGFX_SAMPLER_UVW_CLAMP);
  const ImageId image = renderer->addExternalImage({.texture = bgfx::getTexture(scene).idx, .size = {32, 32}, .renderTarget = true});
  for (const auto& [clear, color] : {std::pair{0xff0000ffU, kRed}, std::pair{0x0000ffffU, kBlue}}) {
    bgfx::setViewFrameBuffer(1, scene);
    bgfx::setViewRect(1, 0, 0, 32, 32);
    bgfx::setViewClear(1, BGFX_CLEAR_COLOR, clear);
    bgfx::touch(1);
    EXPECT_TRUE(renderer->imageChanged(image));
    const HostCallbacks::Picture shot = capture([&] {
      hostView(4);
      bgfx::setViewClear(4, BGFX_CLEAR_COLOR, kGreenClear);
      bgfx::touch(4);
      draw([&] { renderer->drawImage({.image = image, .center = {50, 30}, .size = {60, 40}}); });
    });
    expectPixel(shot, {50, 30}, color);
    expectPixel(shot, {150, 90}, kGreen);
  }
  EXPECT_TRUE(renderer->removeImage(image));
  engine.reset();
  bgfx::destroy(scene);
}

// Colors mix within the UI as its blending says and with the host's picture as the host's frame
// buffer blends; opaque ones are the same everywhere.
TEST_F(EmbeddedRendererTest, FitsTheFrameBuffersFormatWithEitherBlending) {
  if (std::getenv("PLUM_COLOR_BLENDING") != nullptr) {
    GTEST_SKIP() << "PLUM_COLOR_BLENDING decides, not the test";
  }
  constexpr glm::vec4 kBrown{0.8F, 0.3F, 0.1F, 1};
  const float halfLight = linearToSrgb(0.5F);
  for (const bool srgbBuffer : {false, true}) {
    for (const ColorBlending blending : {ColorBlending::Srgb, ColorBlending::Linear}) {
      SCOPED_TRACE(std::string{srgbBuffer ? "sRGB" : "plain"} + " frame buffer, " + (blending == ColorBlending::Linear ? "linear" : "sRGB") + " blending");
      const bgfx::FrameBufferHandle buffer = bgfx::createFrameBuffer(
          static_cast<std::uint16_t>(size.width), static_cast<std::uint16_t>(size.height), bgfx::TextureFormat::RGBA8,
          BGFX_TEXTURE_RT | BGFX_SAMPLER_UVW_CLAMP | (srgbBuffer ? BGFX_TEXTURE_SRGB : BGFX_TEXTURE_NONE));
      engine.reset();
      embed({.views = {.first = 5, .count = 10}, .frameBuffer = buffer.idx, .srgbFrameBuffer = srgbBuffer, .blending = blending});
      EXPECT_EQ(renderer->stats().blending, blending);
      const MaterialHandle tint = renderer->addMaterial(*std::ranges::find(test_materials(), std::string_view{"tint"}, &MaterialShader::name));
      const auto width = static_cast<float>(size.width);
      const auto height = static_cast<float>(size.height);
      const HostCallbacks::Picture shot = capture([&] {
        hostView(4, buffer);
        bgfx::setViewClear(4, BGFX_CLEAR_COLOR, kGreenClear);
        bgfx::touch(4);
        draw([&] {
          box({0, 0}, {60, 60}, kBrown);
          box({100, 0}, {100, 60}, {0, 0, 0, 1});
          box({100, 0}, {50, 60}, {1, 1, 1, 0.5F}, 1);
          renderer->drawMaterial({.material = tint, .center = {160, 30}, .size = {20, 60}, .color = {1, 1, 1, 0.5F}, .z = 1});
          box({0, 60}, {200, 60}, {1, 0, 0, 0.5F});
        });
        hostView(40);
        bgfx::setViewClear(40, BGFX_CLEAR_NONE);
        if (srgbBuffer) {
          hostDraws->submitConverted(40, bgfx::getTexture(buffer), width, height, true, false);
        } else {
          hostDraws->submitBlit(40, bgfx::getTexture(buffer), width, height);
        }
      });
      expectPixel(shot, {30, 30}, kBrown);
      expectPixel(shot, {80, 30}, kGreen);
      const float mixed = srgbBuffer ? halfLight : 0.5F;
      expectPixel(shot, {100, 90}, {mixed, mixed, 0}, 2);
      expectPixel(shot, {125, 30}, glm::vec3{blending == ColorBlending::Linear ? halfLight : 0.5F}, 2);
      expectPixel(shot, {160, 30}, glm::vec3{blending == ColorBlending::Linear ? halfLight : 0.5F}, 2);  // a shader's
      expectPixel(shot, {175, 30}, {0, 0, 0});
      engine.reset();
      bgfx::destroy(buffer);
    }
  }
}

TEST_F(EmbeddedRendererTest, StaysWithinItsViewsAndGivesThemBack) {
  embed({.views = {.first = 5, .count = 2}});  // too few: a clear, a layer, no room to show it
  const Draws host = [&] {
    hostView(4);
    bgfx::setViewClear(4, BGFX_CLEAR_COLOR, kGreenClear);
    bgfx::touch(4);
    hostView(7);
    hostBox(7, {0, 0}, {20, 20}, kBlue);
  };
  const Draws frame = [&] {
    host();
    draw([&] { box({0, 0}, {200, 120}, kRed); });
  };
  const HostCallbacks::Picture tooFew = capture(frame);
  expectPixel(tooFew, {10, 10}, kBlue);
  expectPixel(tooFew, {100, 60}, kGreen);
  // Others: all of it is seen.
  embedded->setViews({.first = 8, .count = 3}, {});
  const HostCallbacks::Picture others = capture(frame);
  expectPixel(others, {10, 10}, kRed);
  // The engine goes, the host goes on, with the views it had.
  engine.reset();
  const HostCallbacks::Picture after = capture([&] {
    host();
    hostView(8);
    hostBox(8, {100, 60}, {20, 20}, kBlue);
  });
  expectPixel(after, {10, 10}, kBlue);
  expectPixel(after, {110, 70}, kBlue);
  expectPixel(after, {50, 90}, kGreen);
}

TEST(EmbeddedRendererWithoutBgfx, SaysThatTheHostHasToStartIt) {
  EmbeddedRendererConfig config{.views = {.first = 0, .count = 10}};
  const auto getEngine = +[](EmbeddedRendererConfig* c) -> fruit::Component<IRenderer> {
    return fruit::createComponent().bindInstance(*c).install(getEmbeddedRendererComponent);
  };
  fruit::Injector<IRenderer> injector(getEngine, &config);
  EXPECT_THROW(injector.get<IRenderer*>(), std::runtime_error);
}

}  // namespace
