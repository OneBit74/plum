#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <vector>

#include <bgfx/bgfx.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "bgfx_quad_pipelines.hpp"
#include "engine/render/affine2d.hpp"
#include "engine/core/profiling.hpp"
#include "engine/render/draw_list.hpp"
#include "engine/render/renderer_component.hpp"
#include "engine/text/text_layout.hpp"
#include "engine/text/utf8.hpp"

namespace engine {
namespace {

// View 0 only clears; layer N draws into view kFirstLayerView + N.
constexpr bgfx::ViewId kClearView = 0;
constexpr bgfx::ViewId kFirstLayerView = 1;
constexpr std::uint32_t kResetFlags = BGFX_RESET_VSYNC;
constexpr std::uint32_t kClearColor = 0x1e1e2eff;  // RGBA

// Material 0 is the solid-color box; font N draws with material kFirstFontMaterial + N.
constexpr MaterialId kFirstFontMaterial = 1;

// ENGINE_BGFX_RENDERER=vulkan|opengl picks a backend (handy for testing both).
bgfx::RendererType::Enum rendererFromEnvironment() {
  const char* value = std::getenv("ENGINE_BGFX_RENDERER");
  const std::string_view name = value != nullptr ? value : "";
  if (name == "vulkan") {
    return bgfx::RendererType::Vulkan;
  }
  if (name == "opengl") {
    return bgfx::RendererType::OpenGL;
  }
  return bgfx::RendererType::Count;  // pick the best backend for this platform
}

struct Font {
  std::shared_ptr<const SlugFontData> data;
  FontTextures textures;
};

class BgfxRenderer final : public IRenderer {
 public:
  INJECT(BgfxRenderer(IWindow* window)) {
    // Calling renderFrame() before init() keeps bgfx single-threaded (no render thread).
    bgfx::renderFrame();

    size_ = clamp(window->framebufferSize());
    const NativeWindowHandle handle = window->nativeHandle();

    bgfx::Init init;
    init.type = rendererFromEnvironment();
    init.reset = kResetFlags;
    init.swapChain.nwh = handle.window;
    init.swapChain.ndt = handle.display;
    init.swapChain.width = static_cast<std::uint32_t>(size_.width);
    init.swapChain.height = static_cast<std::uint32_t>(size_.height);

    if (!bgfx::init(init)) {
      throw std::runtime_error("bgfx::init failed");
    }
    std::fprintf(stderr, "renderer: bgfx backend %s\n",
                 bgfx::getRendererName(bgfx::getRendererType()));
    bgfx::setViewClear(kClearView, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, kClearColor, 1.0F, 0);

    try {
      pipelines_.emplace();
    } catch (...) {
      bgfx::shutdown();
      throw;
    }
  }

  BgfxRenderer(const BgfxRenderer&) = delete;
  BgfxRenderer& operator=(const BgfxRenderer&) = delete;

  ~BgfxRenderer() override {
    for (const Font& font : fonts_) {
      QuadPipelines::destroy(font.textures);
    }
    pipelines_.reset();
    bgfx::shutdown();
  }

  FontId addFont(std::shared_ptr<const SlugFontData> font) override {
    if (font == nullptr) {
      throw std::invalid_argument("addFont: null font");
    }
    const FontTextures textures = pipelines_->createFontTextures(*font);
    fonts_.push_back({std::move(font), textures});
    return static_cast<FontId>(fonts_.size() - 1);
  }

  void beginFrame(FramebufferSize size) override {
    ENGINE_ZONE_SCOPED;
    size = clamp(size);
    if (size != size_) {
      // Fields left at their defaults keep their current value, so this only resizes.
      bgfx::SwapChain swapChain;
      swapChain.width = static_cast<std::uint32_t>(size.width);
      swapChain.height = static_cast<std::uint32_t>(size.height);
      bgfx::reset(kResetFlags, &swapChain);
      size_ = size;
    }
    bgfx::setViewRect(kClearView, 0, 0, static_cast<std::uint16_t>(size_.width),
                      static_cast<std::uint16_t>(size_.height));
    bgfx::touch(kClearView);  // makes sure the view is cleared even with no draw calls
    drawList_.clear();
  }

  void drawBox(const Box& box) override { drawList_.addBox(box); }

  void drawText(const Text& text) override {
    ENGINE_ZONE_SCOPED;
    if (text.font >= fonts_.size()) {
      warnOnce("text with unknown font skipped");
      return;
    }
    const std::vector<GlyphQuad> glyphs = layoutText(
        *fonts_[text.font].data, decodeUtf8(text.utf8), text.position, text.size,
        minScale(text.transform));
    drawList_.addGlyphs(glyphs, text.color, text.layer, text.z,
                        static_cast<MaterialId>(kFirstFontMaterial + text.font), text.transform);
  }

  void endFrame() override {
    ENGINE_ZONE_SCOPED;
    submitDrawList();
    bgfx::frame();
  }

 private:
  // A minimized window reports 0x0, which bgfx cannot resize to.
  static FramebufferSize clamp(FramebufferSize size) {
    return {std::max(size.width, 1), std::max(size.height, 1)};
  }

  void setUpLayerView(bgfx::ViewId view) const {
    const auto width = static_cast<float>(size_.width);
    const auto height = static_cast<float>(size_.height);
    const glm::mat4 projection = glm::ortho(0.0F, width, height, 0.0F, -1.0F, 1.0F);
    bgfx::setViewRect(view, 0, 0, static_cast<std::uint16_t>(size_.width),
                      static_cast<std::uint16_t>(size_.height));
    bgfx::setViewTransform(view, nullptr, glm::value_ptr(projection));
    // Sequential keeps submission order, which blending needs; bgfx would sort otherwise.
    bgfx::setViewMode(view, bgfx::ViewMode::Sequential);
  }

  void submitDrawList() {
    ENGINE_ZONE_SCOPED;
    drawList_.build();
    const std::span<const BoxVertex> boxes = drawList_.boxVertices();
    const std::span<const GlyphVertex> glyphs = drawList_.glyphVertices();

    int lastLayer = -1;
    for (const DrawBatch& batch : drawList_.batches()) {
      const auto view = static_cast<bgfx::ViewId>(kFirstLayerView + batch.layer);
      if (batch.layer != lastLayer) {
        setUpLayerView(view);
        lastLayer = batch.layer;
      }

      bool submitted = false;
      if (batch.kind == QuadKind::Box) {
        if (batch.material != kSolidColorMaterial) {
          warnOnce("box with unknown material skipped");
          continue;
        }
        submitted = pipelines_->submitBoxes(view, boxes.subspan(batch.firstQuad * 4,
                                                                batch.quadCount * 4));
      } else {
        const std::size_t font = batch.material - kFirstFontMaterial;
        submitted = pipelines_->submitGlyphs(
            view, glyphs.subspan(batch.firstQuad * 4, batch.quadCount * 4), fonts_[font].textures);
      }
      if (!submitted) {
        warnOnce("out of transient buffer space, quads skipped");
      }
    }
  }

  void warnOnce(const char* message) {
    if (!warned_) {
      std::fprintf(stderr, "renderer: %s\n", message);
      warned_ = true;
    }
  }

  FramebufferSize size_{};
  std::optional<QuadPipelines> pipelines_;
  std::vector<Font> fonts_;  // indexed by FontId
  DrawList drawList_;
  bool warned_{false};
};

}  // namespace

fruit::Component<fruit::Required<IWindow>, IRenderer> getRendererComponent() {
  return fruit::createComponent().bind<IRenderer, BgfxRenderer>();
}

}  // namespace engine
