#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <bgfx/bgfx.h>
#include <cstdarg>
#include <cstring>
#include <functional>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "bgfx_image_atlas.hpp"
#include "bgfx_quad_pipelines.hpp"
#include "engine/render/affine2d.hpp"
#include "engine/core/profiling.hpp"
#include "engine/core/slot_map.hpp"
#include "engine/render/damage.hpp"
#include "engine/render/draw_list.hpp"
#include "engine/render/renderer_component.hpp"
#include "engine/text/text_layout.hpp"
#include "engine/text/utf8.hpp"

namespace engine {
namespace {

// bgfx's callbacks: screenshots go to the renderer's pending requests; fatal errors behave
// like bgfx's default (report, then abort unless it is a debug check).
class Callbacks final : public bgfx::CallbackI {
 public:
  std::vector<std::function<void(const Screenshot&)>> waiting;  // requested, frame not done yet

  void fatal(const char* filePath, std::uint16_t line, bgfx::Fatal::Enum code, const char* message) override {
    std::fprintf(stderr, "bgfx fatal %d at %s:%u: %s\n", static_cast<int>(code), filePath, line, message);
    if (code != bgfx::Fatal::DebugCheck) {
      std::abort();
    }
  }
  void traceVargs(const char* /*filePath*/, std::uint16_t /*line*/, const char* /*format*/,
                  std::va_list /*args*/) override {}

  void screenShot(const char* /*filePath*/, std::uint32_t width, std::uint32_t height, std::uint32_t pitch,
                  bgfx::TextureFormat::Enum format, const void* data, std::uint32_t /*size*/, bool yflip) override {
    if (waiting.empty()) {
      return;
    }
    Screenshot shot{.width = width, .height = height, .rgba = std::vector<std::uint8_t>(std::size_t{width} * height * 4)};
    const auto* source = static_cast<const std::uint8_t*>(data);
    const bool bgra = format == bgfx::TextureFormat::BGRA8;
    for (std::uint32_t y = 0; y < height; ++y) {
      const std::uint8_t* row = source + (std::size_t{yflip ? height - 1 - y : y} * pitch);
      std::uint8_t* out = &shot.rgba[std::size_t{y} * width * 4];
      for (std::uint32_t x = 0; x < width; ++x) {
        out[(x * 4) + 0] = row[(x * 4) + (bgra ? 2 : 0)];
        out[(x * 4) + 1] = row[(x * 4) + 1];
        out[(x * 4) + 2] = row[(x * 4) + (bgra ? 0 : 2)];
        out[(x * 4) + 3] = 255;  // the window is opaque
      }
    }
    const auto done = std::move(waiting.front());
    waiting.erase(waiting.begin());
    done(shot);
  }
};

// View 0 only clears; layer N draws into view kFirstLayerView + N.
constexpr bgfx::ViewId kClearView = 0;
constexpr bgfx::ViewId kFirstLayerView = 1;
// Partial redraws: the offscreen frame is copied to the window in the last view.
constexpr bgfx::ViewId kPresentView = 255;
constexpr std::uint32_t kResetFlags = BGFX_RESET_VSYNC;
constexpr std::uint32_t kClearColor = 0x1e1e2eff;  // RGBA

// Material 0 is the solid-color box; font N draws with material kFirstFontMaterial + N and
// image texture N (an atlas page or a large image's own texture) with kFirstImageMaterial + N.
constexpr MaterialId kFirstFontMaterial = 1;
constexpr MaterialId kFirstImageMaterial = 0x8000;
constexpr std::size_t kMaxImageTextures = 0x10000 - kFirstImageMaterial;
constexpr std::size_t kMaxFonts = kFirstImageMaterial - kFirstFontMaterial;

// ENGINE_BGFX_RENDERER=vulkan|opengl|gles|metal picks a backend (handy for testing them; gles
// needs the bgfx-gles build, see the "gles" CMake preset).
bgfx::RendererType::Enum rendererFromEnvironment() {
  const char* value = std::getenv("ENGINE_BGFX_RENDERER");
  const std::string_view name = value != nullptr ? value : "";
  if (name == "vulkan") {
    return bgfx::RendererType::Vulkan;
  }
  if (name == "opengl") {
    return bgfx::RendererType::OpenGL;
  }
  if (name == "gles") {
    return bgfx::RendererType::OpenGLES;
  }
  if (name == "metal") {
    return bgfx::RendererType::Metal;
  }
  return bgfx::RendererType::Count;  // pick the best backend for this platform
}

struct Font {
  std::shared_ptr<SlugFont> font;  // null once removed
  FontTextures textures;
  std::uint64_t uploadedVersion{0};
};

// A texture images draw from; images on one texture batch together.
struct ImageTexture {
  bgfx::TextureHandle handle;
  bool owned;  // a large image's own texture (atlas pages belong to the atlas)
};

// Where an ImageId lives: which texture, and the image's rectangle in it.
struct ImageSlot {
  std::size_t texture;
  glm::vec4 uv;  // (left, top, right, bottom)
  std::optional<ImageAtlas::Placement> placement;  // set for atlased images
};

class BgfxRenderer final : public IRenderer {
 public:
  INJECT(BgfxRenderer(IWindow* window)) : window_(window) {
    // Calling renderFrame() before init() keeps bgfx single-threaded (no render thread).
    bgfx::renderFrame();

    size_ = clamp(window->framebufferSize());
    const NativeWindowHandle handle = window->nativeHandle();

    bgfx::Init init;
    init.callback = &callbacks_;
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
      atlas_.emplace();
    } catch (...) {
      bgfx::shutdown();
      throw;
    }
    partial_ = !envIs("ENGINE_PARTIAL_REDRAW", "0");
    ENGINE_PLOT_NUMBER("Draw calls");
    ENGINE_PLOT_NUMBER("Quads");
    ENGINE_PLOT_PERCENT("Redrawn %");
    ENGINE_PLOT_NUMBER("GPU ms");
    ENGINE_PLOT_MEMORY("Font upload bytes");
    ENGINE_PLOT_NUMBER("Atlas pages");
    debugDamage_ = envIs("ENGINE_DEBUG_DAMAGE", "1");
  }

  BgfxRenderer(const BgfxRenderer&) = delete;
  BgfxRenderer& operator=(const BgfxRenderer&) = delete;

  ~BgfxRenderer() override {
    if (bgfx::isValid(canvas_)) {
      bgfx::destroy(canvas_);
    }
    for (const Font& font : fonts_) {
      if (font.font != nullptr) {
        QuadPipelines::destroy(font.textures);
      }
    }
    for (const FontTextures& textures : pendingFontReleases_) {
      QuadPipelines::destroy(textures);
    }
    for (const ImageTexture& texture : imageTextures_) {
      if (texture.owned && bgfx::isValid(texture.handle)) {
        bgfx::destroy(texture.handle);
      }
    }
    atlas_.reset();
    pipelines_.reset();
    bgfx::shutdown();
  }

  FontId addFont(std::shared_ptr<SlugFont> font) override {
    if (font == nullptr) {
      throw std::invalid_argument("addFont: null font");
    }
    if (fonts_.size() == kMaxFonts) {
      throw std::length_error("addFont: too many fonts");
    }
    const FontTextures textures = pipelines_->createFontTextures(font->data());
    gpuWorkQueued_ = true;
    const std::uint64_t version = font->version();
    fonts_.push_back({std::move(font), textures, version});
    return static_cast<FontId>(fonts_.size() - 1);
  }

  [[nodiscard]] std::shared_ptr<SlugFont> font(FontId font) const override {
    return font < fonts_.size() ? fonts_[font].font : nullptr;
  }

  bool removeFont(FontId font) override {
    if (font >= fonts_.size() || fonts_[font].font == nullptr) {
      return false;
    }
    // Text already queued this frame still draws; the textures go after the frame.
    pendingFontReleases_.push_back(fonts_[font].textures);
    gpuWorkQueued_ = true;
    fonts_[font].font = nullptr;
    return true;
  }

  ImageId addImage(const ImageData& image) override {
    const std::uint32_t maxSize = bgfx::getCaps()->limits.maxTextureSize;
    if (image.width == 0 || image.height == 0 || image.width > maxSize || image.height > maxSize) {
      throw std::invalid_argument("addImage: " + std::to_string(image.width) + "x" +
                                  std::to_string(image.height) +
                                  " is empty or larger than the GPU's texture limit of " +
                                  std::to_string(maxSize) + " px");
    }
    gpuWorkQueued_ = true;  // an upload (atlas or texture) waits for the next GPU frame
    ImageSlot slot;
    if (const auto placement = atlas_->insert(image)) {
      while (atlasTextures_.size() < atlas_->pageCount()) {
        atlasTextures_.push_back(addImageTexture({atlas_->page(atlasTextures_.size()), false}));
      }
      slot = {atlasTextures_[placement->page], placement->uv, placement};
    } else {
      slot = {addImageTexture({QuadPipelines::createImageTexture(image), true}),
              {0.0F, 0.0F, 1.0F, 1.0F}, std::nullopt};
    }
    const std::optional<ImageId> id = images_.insert(slot);
    if (!id) {
      releaseImage(slot);
      throw std::length_error("addImage: too many images");
    }
    return *id;
  }

  bool removeImage(ImageId image) override {
    std::optional<ImageSlot> slot = images_.remove(image);
    if (!slot) {
      return false;
    }
    // Draws of this image may already be queued for this frame, so the slot or texture is
    // released only after the frame is submitted (see endFrame()).
    pendingReleases_.push_back(*slot);
    gpuWorkQueued_ = true;
    return true;
  }

  void beginFrame(FramebufferSize size, float contentScale) override {
    ENGINE_ZONE_SCOPED_N("Renderer::beginFrame");
    contentScale_ = contentScale > 0.0F ? contentScale : 1.0F;
    size = clamp(size);
    if (size != size_) {
      // Fields left at their defaults keep their current value, so this only resizes.
      bgfx::SwapChain swapChain;
      swapChain.width = static_cast<std::uint32_t>(size.width);
      swapChain.height = static_cast<std::uint32_t>(size.height);
      bgfx::reset(kResetFlags, &swapChain);
      size_ = size;
      ENGINE_MESSAGE_L("renderer: resized");
    }
    drawList_.clear();
    ++frameNumber_;
  }

  void setPartialRedraw(bool enabled) override {
    partial_ = enabled;
    previous_.clear();  // the next frame is drawn whole
  }

  void drawBox(const Box& box) override { drawList_.addBox(box); }
  ClipId addClip(const Clip& clip) override { return drawList_.addClip(clip); }

  void drawText(const Text& text) override {
    ENGINE_ZONE_SCOPED_N("Renderer::drawText");
    if (text.font >= fonts_.size() || fonts_[text.font].font == nullptr) {
      warnOnce("text with unknown or removed font skipped");
      return;
    }
    SlugFont& font = *fonts_[text.font].font;
    // Shapes the text and builds missing glyphs (re-uploaded in endFrame() if any).
    const std::vector<GlyphQuad> glyphs = layoutText(font, text.utf8, text.position,
                                                     text.size,
                                                     minScale(text.transform) * contentScale_,
                                                     text.features);
    if (font.fallbacks().empty()) {
      drawList_.addGlyphs(glyphs, text.color, text.layer, text.z,
                          static_cast<MaterialId>(kFirstFontMaterial + text.font), text.transform,
                          text.clip, text.stack, text.clipId);
      return;
    }
    // Fallback glyphs live in their own font's textures: one submission per font.
    std::vector<GlyphQuad> group;
    for (std::uint8_t index = 0; index <= font.fallbacks().size(); ++index) {
      group.clear();
      for (const GlyphQuad& quad : glyphs) {
        if (quad.font == index) {
          group.push_back(quad);
        }
      }
      if (group.empty()) {
        continue;
      }
      const std::optional<FontId> id = index == 0 ? std::optional<FontId>{text.font} : idOf(font.chainFont(index));
      if (!id) {
        warnOnce("fallback font not added to the renderer; its glyphs are skipped");
        continue;
      }
      drawList_.addGlyphs(group, text.color, text.layer, text.z,
                          static_cast<MaterialId>(kFirstFontMaterial + *id), text.transform, text.clip,
                          text.stack, text.clipId);
    }
  }

  // The id under which a font was added, if it still is.
  [[nodiscard]] std::optional<FontId> idOf(const SlugFont* font) const {
    for (std::size_t i = 0; i < fonts_.size(); ++i) {
      if (font != nullptr && fonts_[i].font.get() == font) {
        return static_cast<FontId>(i);
      }
    }
    return std::nullopt;
  }

  void drawImage(const Image& image) override {
    const ImageSlot* found = images_.find(image.image);
    if (found == nullptr) {
      warnOnce("image with unknown or removed id skipped");
      return;
    }
    // Map the image-relative source rect into its texture (an atlas page or its own).
    const ImageSlot& slot = *found;
    const glm::vec2 origin{slot.uv.x, slot.uv.y};
    const glm::vec2 extent = glm::vec2{slot.uv.z, slot.uv.w} - origin;
    Image placed = image;
    placed.uv = {origin + (glm::vec2{image.uv.x, image.uv.y} * extent),
                 origin + (glm::vec2{image.uv.z, image.uv.w} * extent)};
    drawList_.addImage(placed, static_cast<MaterialId>(kFirstImageMaterial + slot.texture));
  }

  void endFrame() override {
    ENGINE_ZONE_SCOPED_N("Renderer::endFrame");
    const std::uint32_t fontUploads = uploadChangedFonts();
    {
      ENGINE_ZONE_SCOPED_N("DrawList::build");
      drawList_.build();
      ENGINE_ZONE_VALUE(drawList_.footprints().size());  // quads
    }
    stats_.fontUploadBytes = fontUploads;
    planFrame();
    // The window still shows the last presented frame. When it would show the same again
    // and nothing waits for a GPU frame, the frame is skipped: no copy, no bgfx::frame().
    const bool contentLost = window_->takeContentLost();
    if (redraw_.empty() && !contentLost && !gpuWorkQueued_ && !outlinesShown_ &&
        screenshotRequests_.empty() && callbacks_.waiting.empty()) {
      stats_.presented = false;
      stats_.gpuMilliseconds = 0.0F;
      ++stats_.keptFrames;
      plotStats();
      return;
    }
    gpuWorkQueued_ = false;
    stats_.presented = true;
    pipelines_->updateClips(drawList_.clipTexels());
    submitFrame();
    if (const bgfx::Stats* gpu = bgfx::getStats(); gpu != nullptr && gpu->gpuTimerFreq > 0) {
      stats_.gpuMilliseconds = static_cast<float>(gpu->gpuTimeEnd - gpu->gpuTimeBegin) * 1000.0F /
                               static_cast<float>(gpu->gpuTimerFreq);
    }
    for (auto& request : screenshotRequests_) {
      bgfx::requestScreenShot(BGFX_INVALID_HANDLE, "screenshot");  // the back buffer of this frame
      callbacks_.waiting.push_back(std::move(request));
    }
    screenshotRequests_.clear();
    {
      // Single-threaded bgfx renders here; it includes waiting for vsync.
      ENGINE_ZONE_SCOPED_N("bgfx::frame");
      bgfx::frame();
    }
    plotStats();
    for (const FontTextures& textures : pendingFontReleases_) {
      QuadPipelines::destroy(textures);
    }
    pendingFontReleases_.clear();
    for (const ImageSlot& slot : pendingReleases_) {
      releaseImage(slot);
      gpuWorkQueued_ = true;  // the slot is cleared (or the texture destroyed) next frame
    }
    pendingReleases_.clear();
  }

  [[nodiscard]] RenderStats stats() const override { return stats_; }
  [[nodiscard]] float contentScale() const override { return contentScale_; }
  [[nodiscard]] glm::vec2 viewportSize() const override {
    return glm::vec2{static_cast<float>(size_.width), static_cast<float>(size_.height)} / contentScale_;
  }

  void requestScreenshot(std::function<void(const Screenshot&)> done) override {
    screenshotRequests_.push_back(std::move(done));
  }

  void debugDrawAtlasPage(std::uint32_t page, glm::vec2 topLeft, float size,
                          std::uint8_t layer) override {
    if (page >= atlasTextures_.size()) {
      return;
    }
    // The page changes under the same quad: a new id each frame, so partial redraws see it.
    const Image whole{.image = static_cast<ImageId>(frameNumber_), .center = topLeft + glm::vec2{size * 0.5F},
                      .size = glm::vec2{size}, .layer = layer, .z = 1.0F};
    drawList_.addImage(whole, static_cast<MaterialId>(kFirstImageMaterial + atlasTextures_[page]));
  }

 private:
  // Before everything bgfx uses: bgfx::shutdown() (in the destructor) still calls it.
  Callbacks callbacks_;
  std::vector<std::function<void(const Screenshot&)>> screenshotRequests_;  // for this frame
  // Fonts that grew this frame upload their new rows; a font that outgrew its textures
  // gets bigger ones, and the old ones are released after the frame (bgfx may still
  // reference them for queued work).
  std::uint32_t uploadChangedFonts() {
    ENGINE_ZONE_SCOPED_N("Renderer::uploadChangedFonts");
    std::uint32_t uploaded = 0;
    for (Font& font : fonts_) {
      if (font.font == nullptr || font.font->version() == font.uploadedVersion) {
        continue;
      }
      gpuWorkQueued_ = true;
      if (const auto old = pipelines_->updateFontTextures(font.textures, font.font->data(), &uploaded)) {
        ENGINE_MESSAGE_L("renderer: font textures recreated larger");
        pendingFontReleases_.push_back(*old);
      }
      font.uploadedVersion = font.font->version();
    }
    return uploaded;
  }

  std::size_t addImageTexture(ImageTexture texture) {
    if (!freeImageTextures_.empty()) {
      const std::size_t index = freeImageTextures_.back();
      freeImageTextures_.pop_back();
      imageTextures_[index] = texture;
      return index;
    }
    if (imageTextures_.size() == kMaxImageTextures) {
      if (texture.owned) {
        bgfx::destroy(texture.handle);
      }
      throw std::length_error("addImage: too many image textures");
    }
    imageTextures_.push_back(texture);
    return imageTextures_.size() - 1;
  }

  // Frees an atlas slot (the page stays) or destroys a large image's texture.
  void releaseImage(const ImageSlot& slot) {
    if (slot.placement) {
      atlas_->remove(*slot.placement);
      return;
    }
    ImageTexture& texture = imageTextures_[slot.texture];
    bgfx::destroy(texture.handle);
    texture.handle = BGFX_INVALID_HANDLE;
    freeImageTextures_.push_back(slot.texture);
  }

  // Sets the scissor for the next submit; false if nothing of the window remains.
  bool applyScissor(const ClipRect& clip) const {
    const std::optional<PhysicalScissor> scissor = physicalScissor(
        clip, contentScale_, {static_cast<float>(size_.width), static_cast<float>(size_.height)});
    if (!scissor) {
      return false;
    }
    bgfx::setScissor(scissor->x, scissor->y, scissor->width, scissor->height);
    return true;
  }

  // A minimized window reports 0x0, which bgfx cannot resize to.
  static FramebufferSize clamp(FramebufferSize size) {
    return {std::max(size.width, 1), std::max(size.height, 1)};
  }

  // Draws are in logical pixels: the projection spans the framebuffer's logical size.
  void setUpLayerView(bgfx::ViewId view) const {
    const float width = static_cast<float>(size_.width) / contentScale_;
    const float height = static_cast<float>(size_.height) / contentScale_;
    const glm::mat4 projection = glm::ortho(0.0F, width, height, 0.0F, -1.0F, 1.0F);
    bgfx::setViewRect(view, 0, 0, static_cast<std::uint16_t>(size_.width),
                      static_cast<std::uint16_t>(size_.height));
    bgfx::setViewTransform(view, nullptr, glm::value_ptr(projection));
    // Sequential keeps submission order, which blending needs; bgfx would sort otherwise.
    bgfx::setViewMode(view, bgfx::ViewMode::Sequential);
    bgfx::setViewFrameBuffer(view, target_);  // the window, or the canvas (partial redraws)
  }

  static bool envIs(const char* name, std::string_view value) {
    const char* set = std::getenv(name);
    return set != nullptr && std::string_view{set} == value;
  }

  // The offscreen frame for partial redraws, as large as the window.
  void ensureCanvas() {
    if (bgfx::isValid(canvas_) && canvasSize_ == size_) {
      return;
    }
    if (bgfx::isValid(canvas_)) {
      bgfx::destroy(canvas_);
    }
    canvas_ = bgfx::createFrameBuffer(static_cast<std::uint16_t>(size_.width), static_cast<std::uint16_t>(size_.height),
                                      bgfx::TextureFormat::RGBA8, BGFX_TEXTURE_RT | BGFX_SAMPLER_UVW_CLAMP);
    canvasSize_ = size_;
    previous_.clear();  // a new canvas holds nothing yet
    ENGINE_MESSAGE_L("renderer: canvas created");
  }

  // Decides what to draw: the whole window, or (partial redraws) only what changed since the
  // last frame (nothing when nothing did).
  void planFrame() {
    ENGINE_ZONE_SCOPED_N("Renderer::planFrame");
    const glm::vec2 viewport = viewportSize();
    const ClipRect whole{glm::vec2{0.0F}, viewport};
    std::vector<ClipRect> redraw{whole};  // logical pixels, disjoint; empty: nothing changed
    if (partial_) {
      ensureCanvas();
      const std::span<const QuadFootprint> footprints = drawList_.footprints();
      if (!previous_.empty() && bgfx::isValid(canvas_)) {
        const Damage damage = computeDamage(previous_, footprints, viewport, 1.0F / contentScale_ + 1.0F);
        redraw = damage.full ? std::vector<ClipRect>{whole} : damage.rects;
      }
      previous_.assign(footprints.begin(), footprints.end());
      if (footprints.empty()) {
        previous_.push_back({});  // an empty frame is a frame too: compare against it
      }
    }
    toCanvas_ = partial_ && bgfx::isValid(canvas_);
    target_ = toCanvas_ ? canvas_ : bgfx::FrameBufferHandle BGFX_INVALID_HANDLE;
    redraw_ = std::move(redraw);
    float area = 0.0F;
    for (const ClipRect& r : redraw_) {
      area += (r.max.x - r.min.x) * (r.max.y - r.min.y);
    }
    stats_.redrawnFraction = area / std::max(viewport.x * viewport.y, 1.0F);
    stats_.drawCalls = 0;
    stats_.quads = 0;
  }

  // Draws the planned frame: into the window, or (partial redraws) into the canvas, which
  // is then copied to the window.
  void submitFrame() {
    ENGINE_ZONE_SCOPED_N("Renderer::submitFrame");
    const bool toCanvas = toCanvas_;
    const glm::vec2 viewport = viewportSize();
    if (!redraw_.empty()) {
      submitClear(toCanvas, viewport);
      submitDrawList();
    }
    if (toCanvas) {
      present();
    }
  }

  // The frame's figures as Tracy plots (nothing without profiling).
  void plotStats() const {
    ENGINE_PLOT("Draw calls", static_cast<std::int64_t>(stats_.drawCalls));
    ENGINE_PLOT("Quads", static_cast<std::int64_t>(stats_.quads));
    ENGINE_PLOT("Redrawn %", static_cast<double>(stats_.redrawnFraction) * 100.0);
    ENGINE_PLOT("GPU ms", static_cast<double>(stats_.gpuMilliseconds));
    ENGINE_PLOT("Font upload bytes", static_cast<std::int64_t>(stats_.fontUploadBytes));
    ENGINE_PLOT("Atlas pages", static_cast<std::int64_t>(stats_.imagePages));
  }

  // Clears what is drawn again: the whole view, or (partial redraws) each redrawn area, with
  // an opaque quad in the clear color cut to it (a view clear covers the whole view on some
  // backends).
  void submitClear(bool toCanvas, glm::vec2 viewport) {
    ENGINE_ZONE_SCOPED_N("Renderer::submitClear");
    bgfx::setViewFrameBuffer(kClearView, target_);
    bgfx::setViewRect(kClearView, 0, 0, static_cast<std::uint16_t>(size_.width),
                      static_cast<std::uint16_t>(size_.height));
    if (!toCanvas) {
      bgfx::setViewClear(kClearView, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, kClearColor, 1.0F, 0);
      bgfx::touch(kClearView);
      return;
    }
    bgfx::setViewClear(kClearView, BGFX_CLEAR_NONE);
    const glm::mat4 projection = glm::ortho(0.0F, viewport.x, viewport.y, 0.0F, -1.0F, 1.0F);
    bgfx::setViewTransform(kClearView, nullptr, glm::value_ptr(projection));
    bgfx::setViewMode(kClearView, bgfx::ViewMode::Sequential);
    const glm::vec4 color{static_cast<float>((kClearColor >> 24U) & 0xffU) / 255.0F,
                          static_cast<float>((kClearColor >> 16U) & 0xffU) / 255.0F,
                          static_cast<float>((kClearColor >> 8U) & 0xffU) / 255.0F, 1.0F};
    DrawList clear;
    clear.addBox({.center = viewport * 0.5F, .size = viewport + glm::vec2{8.0F}, .color = color});
    clear.build();
    for (const ClipRect& area : redraw_) {
      if (applyScissor(area)) {
        pipelines_->submitBoxes(kClearView, clear.boxVertices());
      }
    }
  }

  // Copies the canvas to the window (and outlines the redrawn areas when debugging).
  void present() {
    ENGINE_ZONE_SCOPED_N("Renderer::present");
    const float width = static_cast<float>(size_.width);
    const float height = static_cast<float>(size_.height);
    const glm::mat4 projection = glm::ortho(0.0F, width, height, 0.0F, -1.0F, 1.0F);
    bgfx::setViewFrameBuffer(kPresentView, BGFX_INVALID_HANDLE);
    bgfx::setViewRect(kPresentView, 0, 0, static_cast<std::uint16_t>(size_.width),
                      static_cast<std::uint16_t>(size_.height));
    bgfx::setViewClear(kPresentView, BGFX_CLEAR_NONE);
    bgfx::setViewTransform(kPresentView, nullptr, glm::value_ptr(projection));
    bgfx::setViewMode(kPresentView, bgfx::ViewMode::Sequential);
    pipelines_->submitBlit(kPresentView, bgfx::getTexture(canvas_), width, height);
    outlinesShown_ = debugDamage_ && !redraw_.empty();
    if (outlinesShown_) {
      DrawList outline;
      for (const ClipRect& area : redraw_) {
        outline.addBox({.center = (area.min + area.max) * 0.5F * contentScale_,
                        .size = (area.max - area.min) * contentScale_,
                        .color = {1.0F, 0.2F, 0.2F, 0.08F},
                        .borderWidth = 2.0F,
                        .borderColor = {1.0F, 0.2F, 0.2F, 0.9F}});
      }
      outline.build();
      pipelines_->submitBoxes(kPresentView, outline.boxVertices());
    }
  }

  // Submits the batches; with partial redraws once per redrawn area they reach, cut to it.
  void submitDrawList() {
    ENGINE_ZONE_SCOPED_N("Renderer::submitDrawList");
    const std::span<const BoxVertex> boxes = drawList_.boxVertices();
    const std::span<const GlyphVertex> glyphs = drawList_.glyphVertices();
    const std::span<const ImageVertex> images = drawList_.imageVertices();
    stats_.quads = static_cast<std::uint32_t>((boxes.size() + glyphs.size() + images.size()) / 4);
    stats_.imagePages = static_cast<std::uint32_t>(atlas_->pageCount());
    int lastLayer = -1;
    for (const DrawBatch& batch : drawList_.batches()) {
      const auto view = static_cast<bgfx::ViewId>(kFirstLayerView + batch.layer);
      if (batch.layer != lastLayer) {
        setUpLayerView(view);
        lastLayer = batch.layer;
      }
      for (const ClipRect& area : redraw_) {
        // Clips are cut per pixel by the shaders; the scissor only limits the batch to the
        // redrawn area (its bounds already lie within the quads' clips).
        const ClipRect scissor = intersect(area, batch.bounds);
        if (scissor.empty() || !applyScissor(scissor)) {
          continue;  // the batch does not reach this area
        }
        bool submitted = false;
        const std::size_t first = std::size_t{batch.firstQuad} * 4;
        const std::size_t count = std::size_t{batch.quadCount} * 4;
        switch (batch.kind) {
          case QuadKind::Box:
            if (batch.material != kSolidColorMaterial) {
              warnOnce("box with unknown material skipped");
              continue;
            }
            submitted = pipelines_->submitBoxes(view, boxes.subspan(first, count));
            break;
          case QuadKind::Glyph:
            submitted = pipelines_->submitGlyphs(view, glyphs.subspan(first, count),
                                                 fonts_[batch.material - kFirstFontMaterial].textures);
            break;
          case QuadKind::Image:
            submitted = pipelines_->submitImages(view, images.subspan(first, count),
                                                 imageTextures_[batch.material - kFirstImageMaterial].handle);
            break;
        }
        if (submitted) {
          ++stats_.drawCalls;
        } else {
          warnOnce("out of transient buffer space, quads skipped");
        }
      }
    }
  }

  void warnOnce(const char* message) {
    if (!warned_) {
      std::fprintf(stderr, "renderer: %s\n", message);
      warned_ = true;
    }
  }

  IWindow* window_;
  FramebufferSize size_{};
  float contentScale_{1.0F};  // physical pixels per logical pixel
  std::optional<QuadPipelines> pipelines_;
  std::vector<Font> fonts_;                    // indexed by FontId
  std::vector<FontTextures> pendingFontReleases_;
  std::optional<ImageAtlas> atlas_;
  std::vector<ImageTexture> imageTextures_;  // indexed by material - kFirstImageMaterial
  std::vector<std::size_t> freeImageTextures_;
  std::vector<std::size_t> atlasTextures_;   // atlas page -> imageTextures_ index
  SlotMap<ImageSlot> images_;                // by ImageId
  std::vector<ImageSlot> pendingReleases_;   // removed this frame, released after submit
  DrawList drawList_;
  RenderStats stats_;
  // Partial redraws.
  bool partial_{true};
  bool debugDamage_{false};
  bgfx::FrameBufferHandle canvas_ = BGFX_INVALID_HANDLE;
  FramebufferSize canvasSize_{};
  std::vector<QuadFootprint> previous_;  // the last frame's quads (empty: draw all next)
  bgfx::FrameBufferHandle target_ = BGFX_INVALID_HANDLE;
  std::vector<ClipRect> redraw_;  // this frame's redrawn areas (logical pixels, disjoint)
  bool toCanvas_{false};          // this frame draws into the canvas
  bool outlinesShown_{false};     // the window shows damage outlines (ENGINE_DEBUG_DAMAGE)
  // Resource work (uploads, releases) queued for the next bgfx::frame(): such a frame is
  // not skipped, so bgfx's command buffer does not fill up.
  bool gpuWorkQueued_{true};
  std::uint64_t frameNumber_{0};
  bool warned_{false};
};

}  // namespace

fruit::Component<fruit::Required<IWindow>, IRenderer> getRendererComponent() {
  return fruit::createComponent().bind<IRenderer, BgfxRenderer>();
}

}  // namespace engine
