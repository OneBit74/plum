// Renders glyphs with the real bgfx text pipeline into an offscreen target, reads the
// pixels back and compares them with the CPU port of the Slug shader. Needs a GPU and a
// display (for a hidden GLFW window), so it is opt-in: ENGINE_BUILD_GPU_TESTS.
// ENGINE_BGFX_RENDERER=vulkan|opengl selects the backend.

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <vector>

#include <GLFW/glfw3.h>
#include <bgfx/bgfx.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "bgfx_quad_pipelines.hpp"
#include "engine/render/draw_list.hpp"
#include "engine/text/text_layout.hpp"
#include "glfw_native.hpp"
#include "slug_reference.hpp"

namespace {

constexpr std::uint16_t kWidth = 512;
constexpr std::uint16_t kHeight = 160;
constexpr bgfx::ViewId kView = 0;

const std::filesystem::path kFonts = ENGINE_TEST_ASSETS_DIR "/fonts";

bgfx::RendererType::Enum rendererFromEnvironment() {
  const char* value = std::getenv("ENGINE_BGFX_RENDERER");
  const std::string_view name = value != nullptr ? value : "";
  if (name == "opengl") {
    return bgfx::RendererType::OpenGL;
  }
  return bgfx::RendererType::Vulkan;
}

// bgfx with a hidden window (OpenGL needs one for its context), an RGBA8 render target
// and a CPU-readable copy of it.
class GpuFixture : public ::testing::Test {
 protected:
  void SetUp() override {
    glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_X11);
    if (glfwInit() != GLFW_TRUE) {
      GTEST_SKIP() << "no display for GLFW";
    }
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    window_ = glfwCreateWindow(kWidth, kHeight, "gpu test", nullptr, nullptr);
    ASSERT_NE(window_, nullptr);

    const engine::NativeWindowHandle handle = engine::detail::glfwNativeHandle(window_);
    bgfx::renderFrame();  // single-threaded bgfx
    bgfx::Init init;
    init.type = rendererFromEnvironment();
    init.swapChain.nwh = handle.window;
    init.swapChain.ndt = handle.display;
    init.swapChain.width = kWidth;
    init.swapChain.height = kHeight;
    ASSERT_TRUE(bgfx::init(init));
    initialized_ = true;
    std::printf("[ gpu      ] backend %s\n", bgfx::getRendererName(bgfx::getRendererType()));

    originBottomLeft_ = bgfx::getCaps()->originBottomLeft;

    target_ = bgfx::createTexture2D(kWidth, kHeight, false, 1, bgfx::TextureFormat::RGBA8,
                                    BGFX_TEXTURE_RT);
    readback_ = bgfx::createTexture2D(kWidth, kHeight, false, 1, bgfx::TextureFormat::RGBA8,
                                      BGFX_TEXTURE_BLIT_DST | BGFX_TEXTURE_READ_BACK);
    framebuffer_ = bgfx::createFrameBuffer(1, &target_, false);
    pipelines_.emplace();
  }

  void TearDown() override {
    if (initialized_) {
      pipelines_.reset();
      if (bgfx::isValid(framebuffer_)) {
        bgfx::destroy(framebuffer_);
        bgfx::destroy(target_);
        bgfx::destroy(readback_);
      }
      bgfx::shutdown();
    }
    if (window_ != nullptr) {
      glfwDestroyWindow(window_);
    }
    glfwTerminate();
  }

  // Draws the quads in white on black and returns the red channel, row 0 at the top.
  std::vector<std::uint8_t> render(const engine::SlugFontData& font,
                                   std::span<const engine::GlyphQuad> quads) {
    const engine::FontTextures textures = pipelines_->createFontTextures(font);
    engine::DrawList list;
    list.addGlyphs(quads, {1.0F, 1.0F, 1.0F, 1.0F}, 0, 0.0F, 1);
    list.build();

    const glm::mat4 projection =
        glm::ortho(0.0F, static_cast<float>(kWidth), static_cast<float>(kHeight), 0.0F, -1.0F, 1.0F);
    bgfx::setViewFrameBuffer(kView, framebuffer_);
    bgfx::setViewRect(kView, 0, 0, kWidth, kHeight);
    bgfx::setViewClear(kView, BGFX_CLEAR_COLOR, 0x000000ff, 1.0F, 0);
    bgfx::setViewTransform(kView, nullptr, glm::value_ptr(projection));
    bgfx::setViewMode(kView, bgfx::ViewMode::Sequential);
    bgfx::touch(kView);
    EXPECT_TRUE(pipelines_->submitGlyphs(kView, list.glyphVertices(), textures));

    // The blit runs in a later view so it sees the finished target.
    bgfx::TextureRegion source;
    source.init(target_);
    bgfx::TextureRegion destination;
    destination.init(readback_);
    bgfx::blit(kView + 1, destination, source);
    std::vector<std::uint8_t> rgba(std::size_t{kWidth} * kHeight * 4);
    const std::uint32_t ready = bgfx::read(destination, rgba.data());
    std::uint32_t frame = bgfx::frame();
    while (frame < ready) {
      frame = bgfx::frame();
    }
    engine::QuadPipelines::destroy(textures);

    std::vector<std::uint8_t> red(std::size_t{kWidth} * kHeight);
    for (std::uint32_t y = 0; y < kHeight; ++y) {
      const std::uint32_t row = originBottomLeft_ ? kHeight - 1 - y : y;
      for (std::uint32_t x = 0; x < kWidth; ++x) {
        red[(std::size_t{y} * kWidth) + x] = rgba[((std::size_t{row} * kWidth) + x) * 4];
      }
    }
    return red;
  }

  std::optional<engine::QuadPipelines> pipelines_;

 private:
  GLFWwindow* window_{nullptr};
  bool initialized_{false};
  bool originBottomLeft_{false};
  bgfx::TextureHandle target_{BGFX_INVALID_HANDLE};
  bgfx::TextureHandle readback_{BGFX_INVALID_HANDLE};
  bgfx::FrameBufferHandle framebuffer_{BGFX_INVALID_HANDLE};
};

// Expected coverage of a pixel from the CPU reference, using the same em coordinate the
// GPU interpolates at the pixel center.
float expectedCoverage(const engine::SlugFontData& font,
                       std::span<const engine::GlyphQuad> quads, glm::vec2 pixelCenter,
                       float size) {
  float sum = 0.0F;
  for (const engine::GlyphQuad& q : quads) {
    if (pixelCenter.x < q.screenMin.x || pixelCenter.x >= q.screenMax.x ||
        pixelCenter.y < q.screenMin.y || pixelCenter.y >= q.screenMax.y) {
      continue;
    }
    const glm::vec2 t = (pixelCenter - q.screenMin) / (q.screenMax - q.screenMin);
    const glm::vec2 em{q.emMin.x + (t.x * (q.emMax.x - q.emMin.x)),
                       q.emMax.y - (t.y * (q.emMax.y - q.emMin.y))};
    // Coverage of overlapping quads composites like premultiplied white over white.
    const float c = engine::slug_reference::render(font, *q.glyph, em, {size, size});
    sum = sum + c - (sum * c);
  }
  return sum;
}

class TextRenderTest : public GpuFixture, public ::testing::WithParamInterface<const char*> {};

TEST_P(TextRenderTest, GpuCoverageMatchesCpuReference) {
  const engine::FontFace face{kFonts / GetParam()};
  constexpr std::u32string_view kText = U"Slug Ag@&8%";
  const engine::SlugFontData font = engine::buildSlugFontData(face, kText);

  for (const float size : {14.0F, 40.0F, 96.0F}) {
    SCOPED_TRACE(size);
    const glm::vec2 origin{8.0F, std::round(size * 1.1F)};
    const std::vector<engine::GlyphQuad> quads = engine::layoutText(font, kText, origin, size);
    const std::vector<std::uint8_t> gpu = render(font, quads);

    int inked = 0;
    int largeErrors = 0;
    int maxError = 0;
    for (std::uint32_t y = 0; y < kHeight; ++y) {
      for (std::uint32_t x = 0; x < kWidth; ++x) {
        const glm::vec2 center{static_cast<float>(x) + 0.5F, static_cast<float>(y) + 0.5F};
        const int expected = static_cast<int>(
            std::lround(expectedCoverage(font, quads, center, size) * 255.0F));
        const int actual = gpu[(std::size_t{y} * kWidth) + x];
        const int error = std::abs(actual - expected);
        inked += expected > 128 ? 1 : 0;
        largeErrors += error > 8 ? 1 : 0;
        maxError = std::max(maxError, error);
      }
    }
    std::printf("[ gpu      ] %s %4.0f px: inked %d, |error| > 8: %d, max error %d\n", GetParam(),
                size, inked, largeErrors, maxError);
    EXPECT_GT(inked, 100);
    // Float evaluation order differs a little between GPU and CPU; only isolated pixels
    // may differ by more than a few levels.
    EXPECT_LE(largeErrors, inked / 200 + 2);
  }
}

INSTANTIATE_TEST_SUITE_P(Inter, TextRenderTest,
                         ::testing::Values("Inter-Regular.ttf", "Inter-Regular.otf"));

}  // namespace
