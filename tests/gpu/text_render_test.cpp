// SPDX-License-Identifier: MPL-2.0
// Renders glyphs with the real bgfx text pipeline into an offscreen target, reads the
// pixels back and compares them with the CPU port of the Slug shader. Needs a GPU and a
// display (for a hidden GLFW window), so it is opt-in: PLUM_BUILD_GPU_TESTS.
// PLUM_BGFX_RENDERER=vulkan|opengl|gles|metal|direct3d11 selects the backend.

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <numbers>
#include <optional>
#include <string_view>
#include <vector>

#include <GLFW/glfw3.h>
#include <bgfx/bgfx.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "bgfx_image_atlas.hpp"
#include "bgfx_quad_pipelines.hpp"
#include "plum/render/affine2d.hpp"
#include "draw_list.hpp"
#include "plum/render/image_data.hpp"
#include "plum/text/text_layout.hpp"
#include "glfw_native.hpp"
#include "slug_reference.hpp"
#include "test_paths.hpp"

namespace {

constexpr std::uint16_t kWidth = 512;
constexpr std::uint16_t kHeight = 160;
constexpr bgfx::ViewId kView = 0;

const std::filesystem::path kFonts = plum::testing_support::testAssets() / "fonts";

bgfx::RendererType::Enum rendererFromEnvironment() {
  const char* value = std::getenv("PLUM_BGFX_RENDERER");
  const std::string_view name = value != nullptr ? value : "";
  if (name == "opengl") {
    return bgfx::RendererType::OpenGL;
  }
  if (name == "gles") {
    return bgfx::RendererType::OpenGLES;
  }
  if (name == "metal") {
    return bgfx::RendererType::Metal;
  }
  if (name == "direct3d11") {
    return bgfx::RendererType::Direct3D11;
  }
  return bgfx::RendererType::Vulkan;
}

// bgfx with a hidden window (OpenGL needs one for its context), an RGBA8 render target
// and a CPU-readable copy of it.
class GpuFixture : public ::testing::Test {
 protected:
  void SetUp() override {
#if defined(__linux__)
    glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_X11);
#endif
    if (glfwInit() != GLFW_TRUE) {
      GTEST_SKIP() << "no display for GLFW";
    }
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    window_ = glfwCreateWindow(kWidth, kHeight, "gpu test", nullptr, nullptr);
    ASSERT_NE(window_, nullptr);

    const plum::NativeWindowHandle handle = plum::detail::glfwNativeHandle(window_);
    bgfx::renderFrame();  // single-threaded bgfx
    bgfx::Init init;
    init.type = rendererFromEnvironment();
    init.fallback = false;
    init.swapChain.nwh = handle.window;
    init.swapChain.ndt = handle.display;  // X11's (GLFW_PLATFORM above)
    init.swapChain.width = kWidth;
    init.swapChain.height = kHeight;
    ASSERT_TRUE(bgfx::init(init)) << "bgfx cannot start " << bgfx::getRendererName(init.type);
    initialized_ = true;
    ASSERT_EQ(bgfx::getRendererType(), init.type) << "bgfx was built without " << bgfx::getRendererName(init.type);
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

  // Clears the target to black, lets `submit` draw into kView, and returns the pixels as
  // RGBA8, row 0 at the top.
  std::vector<std::uint8_t> renderRgba(const std::function<void(bgfx::ViewId)>& submit) {
    const glm::mat4 projection =
        glm::ortho(0.0F, static_cast<float>(kWidth), static_cast<float>(kHeight), 0.0F, -1.0F, 1.0F);
    bgfx::setViewFrameBuffer(kView, framebuffer_);
    bgfx::setViewRect(kView, 0, 0, kWidth, kHeight);
    bgfx::setViewClear(kView, BGFX_CLEAR_COLOR, 0x000000ff, 1.0F, 0);
    bgfx::setViewTransform(kView, nullptr, glm::value_ptr(projection));
    bgfx::setViewMode(kView, bgfx::ViewMode::Sequential);
    bgfx::touch(kView);
    submit(kView);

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

    if (originBottomLeft_) {
      std::vector<std::uint8_t> flipped(rgba.size());
      const std::size_t rowBytes = std::size_t{kWidth} * 4;
      for (std::uint32_t y = 0; y < kHeight; ++y) {
        std::memcpy(&flipped[y * rowBytes], &rgba[(kHeight - 1 - y) * rowBytes], rowBytes);
      }
      return flipped;
    }
    return rgba;
  }

  // Draws the quads in white on black and returns the red channel, row 0 at the top.
  std::vector<std::uint8_t> render(const plum::SlugFontData& font,
                                   std::span<const plum::GlyphQuad> quads,
                                   const glm::mat3& transform) {
    const plum::FontTextures textures = pipelines_->createFontTextures(font);
    std::vector<std::uint8_t> red = renderWith(textures, quads, transform);
    plum::QuadPipelines::destroy(textures);
    return red;
  }

  // The same with textures the caller keeps (and destroys).
  std::vector<std::uint8_t> renderWith(const plum::FontTextures& textures,
                                       std::span<const plum::GlyphQuad> quads, const glm::mat3& transform) {
    plum::DrawList list;
    list.addGlyphs(quads, {1.0F, 1.0F, 1.0F, 1.0F}, 0, 0.0F, 1, transform);
    list.build();
    const std::vector<std::uint8_t> rgba = renderRgba([&](bgfx::ViewId view) {
      EXPECT_TRUE(pipelines_->submitGlyphs(view, list.glyphVertices(), textures));
    });

    std::vector<std::uint8_t> red(std::size_t{kWidth} * kHeight);
    for (std::size_t i = 0; i < red.size(); ++i) {
      red[i] = rgba[i * 4];
    }
    return red;
  }

  std::optional<plum::QuadPipelines> pipelines_;

 private:
  GLFWwindow* window_{nullptr};
  bool initialized_{false};
  bool originBottomLeft_{false};
  bgfx::TextureHandle target_ = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle readback_ = BGFX_INVALID_HANDLE;
  bgfx::FrameBufferHandle framebuffer_ = BGFX_INVALID_HANDLE;
};

// Expected coverage of a pixel from the CPU reference, using the same em coordinate the
// GPU interpolates at the pixel center and the pixel size fwidth() would report there.
float expectedCoverage(const plum::SlugFontData& font,
                       std::span<const plum::GlyphQuad> quads, glm::vec2 screenCenter,
                       float size, const glm::mat3& transform) {
  const glm::mat3 inverse = glm::inverse(transform);
  const glm::vec2 pixelCenter = plum::transformPoint(inverse, screenCenter);
  // d(em)/d(screen) = d(em)/d(layout) * d(layout)/d(screen), with em y pointing up.
  const glm::mat2 layoutPerScreen{inverse};
  const glm::mat2 emPerLayout{glm::vec2{1.0F / size, 0.0F}, glm::vec2{0.0F, -1.0F / size}};
  const glm::mat2 emPerScreen = emPerLayout * layoutPerScreen;
  // fwidth(v) = |dv/dx| + |dv/dy|; column j of emPerScreen is d(em)/d(screen_j).
  const glm::vec2 fwidth = glm::abs(emPerScreen[0]) + glm::abs(emPerScreen[1]);
  const glm::vec2 pixelsPerEm = 1.0F / fwidth;

  float sum = 0.0F;
  for (const plum::GlyphQuad& q : quads) {
    if (pixelCenter.x < q.screenMin.x || pixelCenter.x >= q.screenMax.x ||
        pixelCenter.y < q.screenMin.y || pixelCenter.y >= q.screenMax.y) {
      continue;
    }
    const glm::vec2 t = (pixelCenter - q.screenMin) / (q.screenMax - q.screenMin);
    const glm::vec2 em{q.emMin.x + (t.x * (q.emMax.x - q.emMin.x)),
                       q.emMax.y - (t.y * (q.emMax.y - q.emMin.y))};
    // Coverage of overlapping quads composites like premultiplied white over white.
    const float c = plum::slug_reference::darken(plum::slug_reference::render(font, *q.glyph, em, pixelsPerEm), q.darkening);
    sum = sum + c - (sum * c);
  }
  return sum;
}

class TextRenderTest : public GpuFixture, public ::testing::WithParamInterface<const char*> {};

TEST_P(TextRenderTest, GpuCoverageMatchesCpuReference) {
  constexpr std::string_view kText = "Slug Ag@&8%";
  plum::SlugFont slugFont{plum::FontFace{kFonts / GetParam()}};
  // Shaping builds the glyphs; the reference renderer and upload read the plain data.
  const std::vector<plum::GlyphQuad> warmUp = plum::layoutText(slugFont, kText, {0, 0}, 16.0F);
  const plum::SlugFontData& font = slugFont.data();

  struct Case {
    float size;
    glm::mat3 transform;
    const char* name;
    float darkening{0.0F};
  };
  // Rotated text: layout at (0, 0), turned 12 degrees and moved into view. Scaled text:
  // laid out at 2x and drawn at 0.6x and 0.8x (non-uniform), which grows the dilation.
  const Case cases[] = {
      {14.0F, glm::mat3{1.0F}, "upright"},
      {14.0F, glm::mat3{1.0F}, "darkened", plum::kMaxDarkening},
      {40.0F, glm::mat3{1.0F}, "upright"},
      {96.0F, glm::mat3{1.0F}, "upright"},
      {40.0F, plum::affine2D({40.0F, 50.0F}, 0.21F), "rotated"},
      {80.0F, plum::affine2D({8.0F, 80.0F}, -0.1F, {0.6F, 0.8F}), "scaled"},
  };
  for (const Case& c : cases) {
    const float size = c.size;
    SCOPED_TRACE(c.name);
    SCOPED_TRACE(size);
    const bool upright = c.transform == glm::mat3{1.0F};
    const glm::vec2 origin = upright ? glm::vec2{8.0F, std::round(size * 1.1F)} : glm::vec2{0.0F};
    std::vector<plum::GlyphQuad> quads =
        plum::layoutText(slugFont, kText, origin, size, plum::minScale(c.transform));
    for (plum::GlyphQuad& quad : quads) {
      quad.darkening = c.darkening;
    }
    const std::vector<std::uint8_t> gpu = render(font, quads, c.transform);

    int inked = 0;
    int largeErrors = 0;
    int maxError = 0;
    for (std::uint32_t y = 0; y < kHeight; ++y) {
      for (std::uint32_t x = 0; x < kWidth; ++x) {
        const glm::vec2 center{static_cast<float>(x) + 0.5F, static_cast<float>(y) + 0.5F};
        const int expected = static_cast<int>(
            std::lround(expectedCoverage(font, quads, center, size, c.transform) * 255.0F));
        const int actual = gpu[(std::size_t{y} * kWidth) + x];
        const int error = std::abs(actual - expected);
        inked += expected > 128 ? 1 : 0;
        largeErrors += error > 8 ? 1 : 0;
        maxError = std::max(maxError, error);
      }
    }
    std::printf("[ gpu      ] %s %-8s %4.0f px: inked %d, |error| > 8: %d, max error %d\n",
                GetParam(), c.name, size, inked, largeErrors, maxError);
    EXPECT_GT(inked, 100);
    // Float evaluation order differs a little between GPU and CPU; only isolated pixels
    // may differ by more than a few levels.
    EXPECT_LE(largeErrors, inked / 200 + 2);
  }
}

// An image drawn 1:1 and pixel-aligned samples texel centers exactly (mip level 0), so the
// result must equal the premultiplied pixels, times the tint.
TEST_F(GpuFixture, ImagesRenderTheirPremultipliedPixels) {
  constexpr std::uint32_t kSize = 16;
  std::vector<std::uint8_t> straight(std::size_t{kSize} * kSize * 4);
  for (std::uint32_t y = 0; y < kSize; ++y) {
    for (std::uint32_t x = 0; x < kSize; ++x) {
      std::uint8_t* p = &straight[(std::size_t{y} * kSize + x) * 4];
      p[0] = static_cast<std::uint8_t>(x * 16);
      p[1] = static_cast<std::uint8_t>(y * 16);
      p[2] = static_cast<std::uint8_t>(((x + y) % 2) * 255);
      p[3] = static_cast<std::uint8_t>(255 - (x * 8));
    }
  }
  const plum::ImageData image = plum::makeImage(kSize, kSize, straight);
  const bgfx::TextureHandle texture = plum::QuadPipelines::createImageTexture(image);

  constexpr glm::vec2 kTopLeft{40.0F, 30.0F};
  constexpr glm::vec2 kTintedTopLeft{120.0F, 30.0F};
  plum::DrawList list;
  list.addImage({.center = kTopLeft + glm::vec2{kSize / 2.0F}, .size = glm::vec2{kSize}}, 1);
  list.addImage({.center = kTintedTopLeft + glm::vec2{kSize / 2.0F}, .size = glm::vec2{kSize},
                 .tint = {1.0F, 1.0F, 1.0F, 0.5F}},
                1);
  list.build();
  const std::vector<std::uint8_t> rgba = renderRgba([&](bgfx::ViewId view) {
    EXPECT_TRUE(pipelines_->submitImages(view, list.imageVertices(), texture));
  });
  bgfx::destroy(texture);

  int maxError = 0;
  for (std::uint32_t y = 0; y < kSize; ++y) {
    for (std::uint32_t x = 0; x < kSize; ++x) {
      for (std::uint32_t c = 0; c < 4; ++c) {
        const int texel = image.pixels[(std::size_t{y} * kSize + x) * 4 + c];
        const auto plain = static_cast<std::uint32_t>(kTopLeft.y) + y;
        const auto tinted = static_cast<std::uint32_t>(kTintedTopLeft.y) + y;
        // Over black, a premultiplied pixel lands as is; alpha too, since dst alpha is 1.
        const int expectedPlain = c == 3 ? 255 : texel;
        const int expectedTinted = c == 3 ? 255 : (texel + 1) / 2;
        const int gotPlain =
            rgba[(std::size_t{plain} * kWidth + static_cast<std::uint32_t>(kTopLeft.x) + x) * 4 + c];
        const int gotTinted =
            rgba[(std::size_t{tinted} * kWidth + static_cast<std::uint32_t>(kTintedTopLeft.x) + x) * 4 + c];
        maxError = std::max({maxError, std::abs(gotPlain - expectedPlain),
                             std::abs(gotTinted - expectedTinted)});
      }
    }
  }
  std::printf("[ gpu      ] image 1:1 max error %d\n", maxError);
  EXPECT_LE(maxError, 1);
}

// Coverage the box shader should produce at a window pixel center, from the CPU distance
// function (fill coverage, or the border's when `borderOnly`).
float expectedBoxCoverage(const plum::Box& box, glm::vec2 pixelCenter) {
  const glm::mat3 placement = box.transform * plum::affine2D(box.center, box.rotation);
  const glm::vec2 p = plum::transformPoint(glm::inverse(placement), pixelCenter);
  const float unitsPerPixel = 1.0F / std::sqrt(std::abs(glm::determinant(glm::mat2{placement})));
  const glm::vec2 half = glm::abs(box.size) * 0.5F;
  const glm::vec4 radii = plum::fitCornerRadii(box.size, box.cornerRadii);
  const auto coverage = [&](float distance) { return std::clamp(0.5F - (distance / unitsPerPixel), 0.0F, 1.0F); };
  if (box.blur > 0.0F) {
    return box.color.a *
           plum::blurredCoverage(plum::roundedBoxDistance(p, half, radii), std::max(box.blur, unitsPerPixel));
  }
  const float outer = coverage(plum::roundedBoxDistance(p, half, radii));
  if (box.borderWidth <= 0.0F) {
    return outer * box.color.a;
  }
  const float inner = coverage(plum::roundedBoxDistance(p, half - box.borderWidth,
                                                          glm::max(radii - box.borderWidth, glm::vec4{0.0F})));
  return outer * glm::mix(box.borderColor.a, box.color.a, inner);
}

// Boxes in white (alpha = coverage) on black: square, rounded, rotated + scaled, border,
// fractional position. Pixel-aligned square boxes keep hard edges.
TEST_F(GpuFixture, RoundedBoxesMatchTheCpuDistance) {
  const glm::vec4 white{1.0F};
  const std::vector<plum::Box> boxes{
      {.center = {30, 35}, .size = {40, 30}, .color = white},
      {.center = {110, 40}, .size = {60, 40}, .color = white, .cornerRadii = glm::vec4{12}},
      {.center = {0, 0}, .size = {50, 30}, .rotation = 0.5F, .color = white,
       .transform = plum::affine2D({200, 60}, 0.0F, {1.5F, 1.2F}), .cornerRadii = {8, 0, 14, 4}},
      {.center = {300, 50}, .size = {70, 50}, .color = glm::vec4{0.0F}, .cornerRadii = glm::vec4{10},
       .borderWidth = 3.0F, .borderColor = white},
      {.center = {380.3F, 40.6F}, .size = {20.5F, 10.25F}, .color = white, .cornerRadii = glm::vec4{3}},
      {.center = {460, 60}, .size = {60, 60}, .color = white, .cornerRadii = glm::vec4{30}},  // a circle
  };
  plum::DrawList list;
  for (const plum::Box& box : boxes) {
    list.addBox(box);
  }
  list.build();
  const std::vector<std::uint8_t> rgba =
      renderRgba([&](bgfx::ViewId view) { EXPECT_TRUE(pipelines_->submitBoxes(view, list.boxVertices())); });
  const auto red = [&](std::uint32_t x, std::uint32_t y) { return int{rgba[(std::size_t{y} * kWidth + x) * 4]}; };

  int maxError = 0;
  for (std::uint32_t y = 0; y < kHeight; ++y) {
    for (std::uint32_t x = 0; x < kWidth; ++x) {
      const glm::vec2 center{static_cast<float>(x) + 0.5F, static_cast<float>(y) + 0.5F};
      float expected = 0.0F;
      for (const plum::Box& box : boxes) {
        expected = std::max(expected, expectedBoxCoverage(box, center));  // they do not overlap
      }
      maxError = std::max(maxError, std::abs(red(x, y) - static_cast<int>(std::lround(expected * 255.0F))));
    }
  }
  std::printf("[ gpu      ] rounded boxes max error %d\n", maxError);
  EXPECT_LE(maxError, 2);

  // The square box: exactly its pixels, no soft edge.
  for (std::uint32_t y = 18; y < 52; ++y) {
    for (std::uint32_t x = 8; x < 52; ++x) {
      const bool inside = x >= 10 && x < 50 && y >= 20 && y < 50;
      ASSERT_EQ(red(x, y), inside ? 255 : 0) << x << ", " << y;
    }
  }
  // The rounded box covers its exact area: w * h - (4 - pi) r^2.
  float area = 0.0F;
  for (std::uint32_t y = 15; y < 65; ++y) {
    for (std::uint32_t x = 75; x < 145; ++x) {
      area += static_cast<float>(red(x, y)) / 255.0F;
    }
  }
  const float exact = (60.0F * 40.0F) - ((4.0F - std::numbers::pi_v<float>) * 144.0F);
  EXPECT_NEAR(area, exact, exact * 0.002F);
  // The circle is round: its pixel area is pi r^2 within a fraction of a pixel per row.
  float circle = 0.0F;
  for (std::uint32_t y = 25; y < 95; ++y) {
    for (std::uint32_t x = 425; x < 495; ++x) {
      circle += static_cast<float>(red(x, y)) / 255.0F;
    }
  }
  EXPECT_NEAR(circle, std::numbers::pi_v<float> * 900.0F, 3.0F);
}

// Clips are cut per pixel by the shaders from the clip table: a pixel-aligned rect exactly
// (like a scissor), a fractional edge antialiased, a rotated rounded shape as the CPU
// distance says, and a three-level chain (rotated, rounded, rect) as the product of its
// levels. All boxes have different clips and still draw in one batch.
TEST_F(GpuFixture, ClipsMatchTheCpuShape) {
  const glm::vec4 white{1.0F};
  plum::DrawList list;
  const auto shapeAt = [](glm::vec2 center, float angle, glm::vec2 half, float radius) {
    const glm::mat3 world = plum::affine2D(center, angle, glm::vec2{1.0F});
    return std::pair{plum::ClipShape{.toLocal = glm::inverse(world), .halfSize = half, .radii = glm::vec4{radius}},
                     plum::transformedBounds(world, -half, half)};
  };
  const auto [shape, shapeBounds] = shapeAt({200.0F, 70.0F}, 0.5F, {40.0F, 25.0F}, 10.0F);
  const plum::ClipId single = list.addClip({.rect = shapeBounds, .shape = shape});
  // The chain: a turned card, a rounded list inside it (reaching past it), a plain rect.
  const auto [card, cardBounds] = shapeAt({420.0F, 80.0F}, -0.35F, {60.0F, 45.0F}, 6.0F);
  const auto [listShape, listBounds] = shapeAt({450.0F, 70.0F}, 0.0F, {45.0F, 40.0F}, 16.0F);
  const plum::ClipRect rows{{380.0F, 40.0F}, {520.0F, 95.0F}};
  const plum::ClipId level1 = list.addClip({.rect = cardBounds, .shape = card});
  const plum::ClipId level2 = list.addClip({.rect = listBounds, .shape = listShape, .parent = level1});
  const plum::ClipId level3 = list.addClip({.rect = rows, .parent = level2});
  const plum::ClipRect aligned{{20.0F, 30.0F}, {70.0F, 60.0F}};
  const plum::ClipRect fractional{{280.25F, 35.0F}, {330.5F, 70.0F}};
  list.addBox({.center = {60, 50}, .size = {100, 60}, .color = white, .clip = aligned});
  list.addBox({.center = {200, 70}, .size = {130, 130}, .color = white, .clipId = single});
  list.addBox({.center = {300, 50}, .size = {80, 60}, .color = white, .clip = fractional});
  list.addBox({.center = {450, 80}, .size = {150, 150}, .color = white, .clipId = level3});
  list.build();
  ASSERT_EQ(list.batches().size(), 1U);
  pipelines_->updateClips(list.clipTexels());
  const std::vector<std::uint8_t> rgba =
      renderRgba([&](bgfx::ViewId view) { EXPECT_TRUE(pipelines_->submitBoxes(view, list.boxVertices())); });
  pipelines_->updateClips(std::vector<glm::vec4>(plum::kClipTexels, glm::vec4{0.0F}));  // back to no clips
  const auto red = [&](std::uint32_t x, std::uint32_t y) { return int{rgba[(std::size_t{y} * kWidth + x) * 4]}; };
  const auto center = [](std::uint32_t x, std::uint32_t y) {
    return glm::vec2{static_cast<float>(x) + 0.5F, static_cast<float>(y) + 0.5F};
  };
  // Coverage of one level: rect edges and shape distance, one unit per pixel (unscaled).
  const auto rectCoverage = [](const plum::ClipRect& r, glm::vec2 p) {
    const glm::vec2 outside = glm::max(r.min - p, p - r.max);
    return std::clamp(0.5F - std::max(outside.x, outside.y), 0.0F, 1.0F);
  };
  const auto shapeCoverage = [](const plum::ClipShape& c, glm::vec2 p) {
    const glm::vec3 local = c.toLocal * glm::vec3{p, 1.0F};
    return std::clamp(0.5F - plum::roundedBoxDistance({local.x, local.y}, c.halfSize, c.radii), 0.0F, 1.0F);
  };

  // The aligned rect: exactly its pixels.
  for (std::uint32_t y = 0; y < 120; ++y) {
    for (std::uint32_t x = 0; x < 120; ++x) {
      const bool inside = x >= 20 && x < 70 && y >= 30 && y < 60;
      ASSERT_EQ(red(x, y), inside ? 255 : 0) << x << ", " << y;
    }
  }
  int maxError = 0;
  for (std::uint32_t y = 0; y < 140; ++y) {
    for (std::uint32_t x = 130; x < 270; ++x) {
      const float expected = shapeCoverage(shape, center(x, y));
      maxError = std::max(maxError, std::abs(red(x, y) - static_cast<int>(std::lround(expected * 255.0F))));
    }
  }
  std::printf("[ gpu      ] clip shape max error %d\n", maxError);
  EXPECT_LE(maxError, 2);
  // The fractional rect: a quarter cut off the left column, half the right one.
  for (std::uint32_t y = 35; y < 70; ++y) {
    ASSERT_NEAR(red(279, y), 0, 1);
    ASSERT_NEAR(red(280, y), 191, 2) << y;
    ASSERT_EQ(red(300, y), 255);
    ASSERT_NEAR(red(330, y), 128, 2) << y;
    ASSERT_NEAR(red(331, y), 0, 1);
  }
  // The chain: the product of all three levels (rects included, as the shader does).
  int chainError = 0;
  int inked = 0;
  for (std::uint32_t y = 0; y < kHeight; ++y) {
    for (std::uint32_t x = 345; x < kWidth; ++x) {
      const glm::vec2 p = center(x, y);
      const float expected = rectCoverage(list.clipBounds(level1).value(), p) * shapeCoverage(card, p) *
                             rectCoverage(list.clipBounds(level2).value(), p) * shapeCoverage(listShape, p) *
                             rectCoverage(list.clipBounds(level3).value(), p);
      chainError = std::max(chainError, std::abs(red(x, y) - static_cast<int>(std::lround(expected * 255.0F))));
      inked += red(x, y) > 0 ? 1 : 0;
    }
  }
  std::printf("[ gpu      ] nested clips max error %d (%d pixels drawn)\n", chainError, inked);
  EXPECT_LE(chainError, 2);
  EXPECT_GT(inked, 2000);
}

// Shadows: blurred rounded boxes match the CPU formula, the erf approximation is close to
// std::erf, and the fade across a straight edge is the exact Gaussian.
TEST_F(GpuFixture, BlurredBoxesMatchTheCpuFormula) {
  for (float x = -3.0F; x <= 3.0F; x += 0.05F) {
    const float exact = 0.5F - (0.5F * std::erf(x / 1.41421356F));  // blur 2: sigma 1
    ASSERT_NEAR(plum::blurredCoverage(x, 2.0F), exact, 2e-4F) << x;
  }
  const glm::vec4 white{1.0F};
  const std::vector<plum::Box> boxes{
      {.center = {80, 80}, .size = {80, 60}, .color = white, .blur = 16.0F},
      {.center = {230, 80}, .size = {90, 60}, .color = white, .cornerRadii = glm::vec4{14}, .blur = 8.0F},
      {.center = {0, 0}, .size = {70, 50}, .rotation = 0.4F, .color = white,
       .transform = plum::affine2D({380, 80}, 0.0F, {1.3F, 1.3F}), .cornerRadii = glm::vec4{6}, .blur = 6.0F},
  };
  plum::DrawList list;
  for (const plum::Box& box : boxes) {
    list.addBox(box);
  }
  list.build();
  const std::vector<std::uint8_t> rgba =
      renderRgba([&](bgfx::ViewId view) { EXPECT_TRUE(pipelines_->submitBoxes(view, list.boxVertices())); });
  const auto red = [&](std::uint32_t x, std::uint32_t y) { return int{rgba[(std::size_t{y} * kWidth + x) * 4]}; };
  int maxError = 0;
  for (std::uint32_t y = 0; y < kHeight; ++y) {
    for (std::uint32_t x = 0; x < kWidth; ++x) {
      const glm::vec2 center{static_cast<float>(x) + 0.5F, static_cast<float>(y) + 0.5F};
      float expected = 0.0F;
      for (const plum::Box& box : boxes) {
        const float c = expectedBoxCoverage(box, center);
        expected = expected + c - (expected * c);  // their fades overlap: composite like the GPU
      }
      maxError = std::max(maxError, std::abs(red(x, y) - static_cast<int>(std::lround(expected * 255.0F))));
    }
  }
  std::printf("[ gpu      ] blurred boxes max error %d\n", maxError);
  EXPECT_LE(maxError, 2);
  // Across a straight edge the fade is an exact Gaussian (sigma = blur / 2): the first box's
  // left edge (x = 40) on its middle row, against std::erf. (Corners are an approximation:
  // the distance to a rounded shape is blurred, which covers a little more outside them
  // than a true Gaussian blur of the shape.)
  int profileError = 0;
  for (std::uint32_t x = 10; x < 70; ++x) {
    const float d = 40.0F - (static_cast<float>(x) + 0.5F);  // positive outside
    const float exact = 0.5F - (0.5F * std::erf(d / (8.0F * 1.41421356F)));
    profileError = std::max(profileError, std::abs(red(x, 80) - static_cast<int>(std::lround(exact * 255.0F))));
  }
  EXPECT_LE(profileError, 2);
}

// Two images in one atlas page draw in one batch, pixel-exact at 1:1. A white image packed
// next to a black one and drawn 8x enlarged filters halfway into the next texel at its
// edges; thanks to the gutter that texel is white too, so nothing darkens (no bleeding).
TEST_F(GpuFixture, AtlasImagesBatchAndDoNotBleed) {
  auto solid = [](std::uint32_t size, std::uint8_t value) {
    const std::vector<std::uint8_t> pixels(std::size_t{size} * size * 4, value);
    std::vector<std::uint8_t> opaque = pixels;
    for (std::size_t i = 3; i < opaque.size(); i += 4) {
      opaque[i] = 255;
    }
    return plum::makeImage(size, size, opaque);
  };
  std::vector<std::uint8_t> gradient(std::size_t{16} * 16 * 4);
  for (std::size_t i = 0; i < std::size_t{16} * 16; ++i) {
    gradient[i * 4] = static_cast<std::uint8_t>(i);
    gradient[(i * 4) + 1] = static_cast<std::uint8_t>(255 - i);
    gradient[(i * 4) + 2] = 77;
    gradient[(i * 4) + 3] = 255;
  }

  plum::ImageAtlas atlas;
  const plum::ImageData detailed = plum::makeImage(16, 16, gradient);
  const auto a = atlas.insert(detailed);
  const auto white = atlas.insert(solid(13, 255));
  const auto black = atlas.insert(solid(13, 0));
  ASSERT_TRUE(a && white && black);
  ASSERT_EQ(atlas.pageCount(), 1U);

  plum::DrawList list;
  list.addImage({.center = {48.0F, 48.0F}, .size = {16.0F, 16.0F}, .uv = a->uv}, 1);
  list.addImage({.center = {200.0F, 80.0F}, .size = {104.0F, 104.0F}, .uv = white->uv}, 1);
  list.build();
  ASSERT_EQ(list.batches().size(), 1U);
  const std::vector<std::uint8_t> rgba = renderRgba([&](bgfx::ViewId view) {
    EXPECT_TRUE(pipelines_->submitImages(view, list.imageVertices(), atlas.page(0)));
  });

  int maxError = 0;
  for (std::uint32_t y = 0; y < 16; ++y) {
    for (std::uint32_t x = 0; x < 16; ++x) {
      for (std::uint32_t c = 0; c < 3; ++c) {
        const int expected = detailed.pixels[(std::size_t{y} * 16 + x) * 4 + c];
        const int got = rgba[(std::size_t{40 + y} * kWidth + 40 + x) * 4 + c];
        maxError = std::max(maxError, std::abs(got - expected));
      }
    }
  }
  // Inner pixels only: the outermost ones are cut by the quad edge itself.
  int darkest = 255;
  for (std::uint32_t y = 29; y < 131; ++y) {
    for (std::uint32_t x = 149; x < 251; ++x) {
      darkest = std::min<int>(darkest, rgba[(std::size_t{y} * kWidth + x) * 4]);
    }
  }
  std::printf("[ gpu      ] atlas 1:1 max error %d, enlarged darkest %d\n", maxError, darkest);
  EXPECT_LE(maxError, 1);
  EXPECT_GE(darkest, 250);
}

// Removing an image frees its slot for the next image of the same size, which then
// renders its own pixels there (and nothing of the old one).
TEST_F(GpuFixture, AtlasReusesRemovedSlots) {
  auto solid = [](glm::u8vec4 color) {
    std::vector<std::uint8_t> pixels(std::size_t{24} * 24 * 4);
    for (std::size_t i = 0; i < pixels.size(); i += 4) {
      pixels[i] = color.r;
      pixels[i + 1] = color.g;
      pixels[i + 2] = color.b;
      pixels[i + 3] = color.a;
    }
    return plum::makeImage(24, 24, pixels);
  };
  plum::ImageAtlas atlas;
  const auto red = atlas.insert(solid({255, 0, 0, 255}));
  ASSERT_TRUE(red && atlas.remove(*red));
  ASSERT_FALSE(atlas.remove(*red));
  const auto blue = atlas.insert(solid({0, 0, 255, 255}));
  ASSERT_TRUE(blue);
  EXPECT_EQ(blue->slot, red->slot);
  EXPECT_DOUBLE_EQ(atlas.occupancy(0), static_cast<double>(blue->slot.width * blue->slot.height) /
                                           (2048.0 * 2048.0));

  plum::DrawList list;
  list.addImage({.center = {60.0F, 60.0F}, .size = {24.0F, 24.0F}, .uv = blue->uv}, 1);
  list.build();
  const std::vector<std::uint8_t> rgba = renderRgba([&](bgfx::ViewId view) {
    EXPECT_TRUE(pipelines_->submitImages(view, list.imageVertices(), atlas.page(0)));
  });
  int maxRed = 0;
  int minBlue = 255;
  for (std::uint32_t y = 48; y < 72; ++y) {
    for (std::uint32_t x = 48; x < 72; ++x) {
      maxRed = std::max<int>(maxRed, rgba[(std::size_t{y} * kWidth + x) * 4]);
      minBlue = std::min<int>(minBlue, rgba[(std::size_t{y} * kWidth + x) * 4 + 2]);
    }
  }
  EXPECT_EQ(maxRed, 0);
  EXPECT_EQ(minBlue, 255);
}

// A font that grows keeps its textures: new rows are uploaded into the spare capacity,
// and only when that runs out are bigger textures made. Either way the GPU must draw old
// and new glyphs exactly like the CPU reference.
TEST_P(TextRenderTest, GrowingFontsUpdateTheirTexturesInPlace) {
  plum::SlugFont slugFont{plum::FontFace{kFonts / GetParam()}, U"A"};
  plum::FontTextures textures = pipelines_->createFontTextures(slugFont.data());
  const std::uint32_t initialCapacity = textures.curveCapacity;
  constexpr float kSize = 36.0F;

  // Lays out `text` (building its glyphs), brings the textures up to date, draws and
  // compares. Returns whether the textures had to be recreated.
  const auto drawAndCompare = [&](std::string_view text, std::uint32_t& uploaded) {
    const std::vector<plum::GlyphQuad> quads = plum::layoutText(slugFont, text, {8.0F, 60.0F}, kSize);
    uploaded = 0;
    const std::optional<plum::FontTextures> old =
        pipelines_->updateFontTextures(textures, slugFont.data(), &uploaded);
    const std::vector<std::uint8_t> gpu = renderWith(textures, quads, glm::mat3{1.0F});
    if (old) {
      plum::QuadPipelines::destroy(*old);  // the frame that might use them is done
    }
    int inked = 0;
    int largeErrors = 0;
    for (std::uint32_t y = 0; y < kHeight; ++y) {
      for (std::uint32_t x = 0; x < kWidth; ++x) {
        const glm::vec2 center{static_cast<float>(x) + 0.5F, static_cast<float>(y) + 0.5F};
        const int expected = static_cast<int>(
            std::lround(expectedCoverage(slugFont.data(), quads, center, kSize, glm::mat3{1.0F}) * 255.0F));
        const int error = std::abs(gpu[(std::size_t{y} * kWidth) + x] - expected);
        inked += expected > 128 ? 1 : 0;
        largeErrors += error > 8 ? 1 : 0;
      }
    }
    EXPECT_GT(inked, 100) << text;
    EXPECT_LE(largeErrors, inked / 200 + 2) << text;
    return old.has_value();
  };

  std::uint32_t uploaded = 0;
  // A new glyph that fits the partly filled last row: only that row is sent.
  EXPECT_FALSE(drawAndCompare("AB", uploaded));
  const std::uint32_t oneRowBoth = plum::SlugFontData::kTextureWidth * ((4 + 2) * 2);
  EXPECT_EQ(uploaded, oneRowBoth);
  // More glyphs, still within the capacity: updated in place.
  EXPECT_FALSE(drawAndCompare("Slug Ag@&8% AB", uploaded));
  EXPECT_EQ(textures.curveCapacity, initialCapacity);
  // Far more glyphs than the capacity holds: new, bigger textures.
  std::u32string many;
  for (char32_t c = 0x20; c < 0x500; ++c) {
    many += c;
  }
  slugFont.ensureGlyphs(many);
  ASSERT_GT(slugFont.data().curveRows, initialCapacity);
  EXPECT_TRUE(drawAndCompare("Slug \xCE\xA9\xD0\x96 Ag AB", uploaded));  // with Omega and Zhe
  EXPECT_GE(textures.curveCapacity, slugFont.data().curveRows);
  plum::QuadPipelines::destroy(textures);
}

INSTANTIATE_TEST_SUITE_P(Inter, TextRenderTest,
                         ::testing::Values("Inter-Regular.ttf", "Inter-Regular.otf"));

}  // namespace
