// SPDX-License-Identifier: MPL-2.0
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <bgfx/bgfx.h>
#include <cstdarg>
#include <cstring>
#include <functional>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "bgfx_image_atlas.hpp"
#include "bgfx_quad_pipelines.hpp"
#include "plum/core/ids.hpp"
#include "plum/core/message.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/core/profiling.hpp"
#include "plum/core/slot_map.hpp"
#include "damage.hpp"
#include "draw_list.hpp"
#include "plum/render/embedded_renderer.hpp"
#include "plum/render/path_fill.hpp"
#include "plum/render/renderer_component.hpp"
#include "plum/text/text_layout.hpp"
#include "plum_render_materials.hpp"

namespace plum {
namespace {

// bgfx's callbacks: screenshots go to the renderer's pending requests; fatal errors behave
// like bgfx's default (report, then abort unless it is a debug check).
class Callbacks final : public bgfx::CallbackI {
 public:
  // Requested, frame not done yet; by the name given to bgfx (several windows' screenshots
  // arrive in bgfx's window order, not in the order they were requested).
  std::map<std::string, std::function<void(const Screenshot&)>> waiting;

  void fatal(const char* filePath, std::uint16_t line, bgfx::Fatal::Enum code, const char* message) override {
    detail::say(MessageLevel::Error, "renderer", "bgfx fatal %d at %s:%u: %s", static_cast<int>(code), filePath, line, message);
    if (code != bgfx::Fatal::DebugCheck) {
      std::abort();
    }
  }
  void traceVargs(const char* /*filePath*/, std::uint16_t /*line*/, const char* /*format*/,
                  std::va_list /*args*/) override {}

  void screenShot(const char* filePath, std::uint32_t width, std::uint32_t height, std::uint32_t pitch,
                  bgfx::TextureFormat::Enum format, const void* data, std::uint32_t /*size*/, bool yflip) override {
    const auto found = waiting.find(filePath != nullptr ? filePath : "");
    if (found == waiting.end()) {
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
    const auto done = std::move(found->second);
    waiting.erase(found);
    done(shot);
  }
};

// Views are handed out per frame, in order, for each window drawn: one that clears, one per
// layer used, and (partial redraws) one that copies the canvas to the window. bgfx runs
// views in id order, so each window's views run in that order, and a frame can use up to
// bgfx's view limit (256) over all windows.
// FLIP_AFTER_RENDER: bgfx otherwise presents a frame at the start of the next bgfx::frame(),
// so with kept frames (no bgfx::frame() while nothing changes) the last changed frame was
// never shown: an on-demand window stayed empty after opening and each click showed the
// previous click's result until something else drew.
// No VSYNC on Wayland: a window nobody sees (minimized, covered, on another workspace) gets no
// more frames from the compositor, and presenting into it would wait for one for ever. The
// Application waits for the screen instead (IWindow::readyForFrame).
constexpr std::uint32_t resetFlags(NativeWindowKind kind) {
  return BGFX_RESET_FLIP_AFTER_RENDER | (kind == NativeWindowKind::Wayland ? BGFX_RESET_NONE : BGFX_RESET_VSYNC);
}
constexpr std::uint32_t kClearColor = 0x1e1e2eff;  // RGBA

// Material 0 is the solid-color box (and stroke pieces); font N draws with material
// kFirstFontMaterial + N, path fills with kFillMaterial and image texture N (an atlas page
// or a large image's own texture) with kFirstImageMaterial + N.
constexpr MaterialId kFirstFontMaterial = 1;
constexpr MaterialId kFirstImageMaterial = 0x8000;
constexpr MaterialId kFillMaterial = kFirstImageMaterial - 1;
constexpr std::size_t kMaxImageTextures = 0x10000 - kFirstImageMaterial;
constexpr std::size_t kMaxFonts = kFillMaterial - kFirstFontMaterial;

// PLUM_BGFX_RENDERER=vulkan|opengl|gles|metal|direct3d11 picks a backend (handy for testing them; gles
// needs the bgfx-gles build, see the "gles" CMake preset). Count: bgfx picks the best one.
bgfx::RendererType::Enum rendererFromEnvironment() {
  const char* value = std::getenv("PLUM_BGFX_RENDERER");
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
  if (name == "direct3d11") {
    return bgfx::RendererType::Direct3D11;
  }
  if (!name.empty()) {
    throw std::runtime_error("PLUM_BGFX_RENDERER=" + std::string{name} +
                             ": not one of vulkan, opengl, gles, metal, direct3d11");
  }
  return bgfx::RendererType::Count;
}

// What to try first when no backend is named. bgfx tries the others it was built with after it:
// on Windows Direct3D 11, then OpenGL.
constexpr bgfx::RendererType::Enum kPreferredRenderer =
#if defined(_WIN32)
    bgfx::RendererType::Vulkan;  // bgfx would take Direct3D, which was not tried on a real PC yet
#else
    bgfx::RendererType::Count;  // bgfx's choice
#endif

// PLUM_COLOR_BLENDING=srgb|linear wins over what the program asks for.
ColorBlending blendingFromEnvironment(ColorBlending asked) {
  const char* value = std::getenv("PLUM_COLOR_BLENDING");
  const std::string_view name = value != nullptr ? value : "";
  if (name == "linear") {
    return ColorBlending::Linear;
  }
  if (name == "srgb") {
    return ColorBlending::Srgb;
  }
  if (!name.empty()) {
    throw std::runtime_error("PLUM_COLOR_BLENDING=" + std::string{name} + ": not one of srgb, linear");
  }
  return asked;
}

// Linear blending needs textures that turn sRGB values into light when they are read, and
// render targets that do so when they are blended into. Every backend has both for RGBA8
// (OpenGL 3.0, OpenGL ES 3.0 and WebGL 2 as well).
bool canBlendLinear() {
  constexpr std::uint32_t kNeeds = BGFX_CAPS_FORMAT_TEXTURE_2D_SRGB | BGFX_CAPS_FORMAT_TEXTURE_FRAMEBUFFER;
  return (bgfx::getCaps()->formats[bgfx::TextureFormat::RGBA8] & kNeeds) == kNeeds;
}

// Whether a canvas in an sRGB format can also be read as plain bytes, so that copying it to a
// window converts nothing. OpenGL has it as extensions only (bgfx does not say whether they
// are there), WebGL not at all: the present shader encodes there.
bool canReadCanvasRaw() {
  const bgfx::RendererType::Enum type = bgfx::getRendererType();
  return type != bgfx::RendererType::OpenGL && type != bgfx::RendererType::OpenGLES;
}

struct Material {
  bgfx::ProgramHandle program = BGFX_INVALID_HANDLE;
  bool usesTime{false};
};

struct Font {
  std::shared_ptr<SlugFont> font;  // null once removed
  FontTextures textures;
  std::uint64_t uploadedVersion{0};
};

// A texture images draw from; images on one texture batch together.
struct ImageTexture {
  bgfx::TextureHandle handle;
  bool owned;  // a large image's own texture (atlas pages belong to the atlas, others to a canvas or the program)
};

// Where an ImageId lives: which texture, and the image's rectangle in it.
struct ImageSlot {
  std::size_t texture;
  glm::vec4 uv;  // (left, top, right, bottom)
  glm::vec2 size;  // pixels
  std::optional<ImageAtlas::Placement> placement;  // set for atlased images
  // A texture surface's image: the surface, whose canvas is the texture. When the surface is
  // removed its canvas stays here until the frame was submitted.
  std::optional<SurfaceId> surface{};
  bgfx::FrameBufferHandle canvas = BGFX_INVALID_HANDLE;
  bool external{false};  // the texture is the program's
};

enum class SurfaceKind : std::uint8_t { None,  // removed: the id is free
                                        Window,
                                        Host,  // the frame buffer an embedded renderer draws over
                                        Texture };

// What the renderer draws into, with everything that is per window or texture.
struct Surface {
  SurfaceKind kind{SurfaceKind::None};
  IWindow* window{nullptr};  // Window only
  // The window's (invalid: the main one, bgfx's own), or the host's frame buffer.
  bgfx::FrameBufferHandle swapChain = BGFX_INVALID_HANDLE;
  FramebufferSize size{};
  float contentScale{1.0F};  // physical pixels per logical pixel
  DrawList drawList;
  ClipTable clips;
  bool begun{false};  // drawn into in this frame
  bool draws{false};  // this frame reaches the window, or changes the texture
  // Texture surfaces.
  std::optional<ImageId> image{};  // Texture: what shows it
  bool drawn{false};              // Texture: its canvas holds something
  std::vector<SurfaceId> shows{};  // the texture surfaces this frame's draws show
  bool ordered{false};            // has its place in this frame's order
  // Partial redraws.
  bgfx::FrameBufferHandle canvas = BGFX_INVALID_HANDLE;
  FramebufferSize canvasSize{};
  bool canvasRaw{false};  // linear blending: reading the canvas gives its bytes, not light
  std::vector<QuadFootprint> previous;  // the last frame's quads (empty: draw all next)
  bgfx::FrameBufferHandle target = BGFX_INVALID_HANDLE;
  std::vector<ClipRect> redraw;  // this frame's redrawn areas (logical pixels, disjoint)
  bool toCanvas{false};          // this frame draws into the canvas
  bool outlinesShown{false};     // the window shows damage outlines (PLUM_DEBUG_DAMAGE)
  float redrawnFraction{1.0F};
};

// A minimized window reports 0x0, which bgfx cannot resize to.
FramebufferSize clamp(FramebufferSize size) { return {std::max(size.width, 1), std::max(size.height, 1)}; }

// Views handed out within a frame, in the order of their ids.
struct ViewPool {
  ViewRange range{};
  std::uint32_t used{0};
};

void resetViews(ViewRange range) {
  const std::uint32_t end = std::min(std::uint32_t{range.first} + range.count, bgfx::getCaps()->limits.maxViews);
  for (std::uint32_t view = range.first; view < end; ++view) {
    bgfx::resetView(static_cast<bgfx::ViewId>(view));
  }
}

// Everything but who runs bgfx: a renderer with a window (WindowRenderer) does, an embedded
// one draws within its host's frames.
class BgfxRenderer : public IRenderer {
 public:
  BgfxRenderer(const BgfxRenderer&) = delete;
  BgfxRenderer& operator=(const BgfxRenderer&) = delete;

  ~BgfxRenderer() override {
    for (Surface& surface : surfaces_) {
      release(surface);
    }
    for (const Font& font : fonts_) {
      if (font.font != nullptr) {
        QuadPipelines::destroy(font.textures);
      }
    }
    for (const FontTextures& textures : pendingFontReleases_) {
      QuadPipelines::destroy(textures);
    }
    materials_.forEach([](const Material& material) { bgfx::destroy(material.program); });
    for (const auto& [handle, program] : pendingMaterialReleases_) {
      bgfx::destroy(program);
    }
    if (bgfx::isValid(fillTextures_.curves)) {
      QuadPipelines::destroy(fillTextures_);
    }
    for (const ImageSlot& slot : pendingReleases_) {
      if (bgfx::isValid(slot.canvas)) {
        bgfx::destroy(slot.canvas);
      }
    }
    for (const ImageTexture& texture : imageTextures_) {
      if (texture.owned && bgfx::isValid(texture.handle)) {
        bgfx::destroy(texture.handle);
      }
    }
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
    return indexOf(font) < fonts_.size() ? fonts_[indexOf(font)].font : nullptr;
  }

  bool removeFont(FontId font) override {
    if (indexOf(font) >= fonts_.size() || fonts_[indexOf(font)].font == nullptr) {
      return false;
    }
    // Text already queued this frame still draws; the textures go after the frame.
    pendingFontReleases_.push_back(fonts_[indexOf(font)].textures);
    gpuWorkQueued_ = true;
    fonts_[indexOf(font)].font = nullptr;
    return true;
  }

  [[nodiscard]] ColorBlending colorBlending() const override { return blending_; }

  ImageId addImage(const ImageData& given) override {
    const std::uint32_t maxSize = bgfx::getCaps()->limits.maxTextureSize;
    if (given.width == 0 || given.height == 0 || given.width > maxSize || given.height > maxSize) {
      throw std::invalid_argument("addImage: " + std::to_string(given.width) + "x" +
                                  std::to_string(given.height) +
                                  " is empty or larger than the GPU's texture limit of " +
                                  std::to_string(maxSize) + " px");
    }
    std::optional<ImageData> converted;
    if (blending_ == ColorBlending::Linear && given.blending != ColorBlending::Linear) {
      converted = forLinearBlending(given);
    }
    const ImageData& image = converted ? *converted : given;
    gpuWorkQueued_ = true;  // an upload (atlas or texture) waits for the next GPU frame
    ImageSlot slot;
    if (const auto placement = atlas_->insert(image)) {
      while (atlasTextures_.size() < atlas_->pageCount()) {
        atlasTextures_.push_back(addImageTexture({atlas_->page(atlasTextures_.size()), false}));
      }
      slot = {atlasTextures_[placement->page], placement->uv, {}, placement};
    } else {
      slot = {addImageTexture({QuadPipelines::createImageTexture(image), true}),
              {0.0F, 0.0F, 1.0F, 1.0F}, {}, std::nullopt};
    }
    slot.size = {static_cast<float>(image.width), static_cast<float>(image.height)};
    return insertImage(slot);
  }

  bool removeImage(ImageId image) override {
    if (const ImageSlot* found = images_.find(image); found == nullptr || found->surface) {
      return false;
    }
    const std::optional<ImageSlot> slot = images_.remove(image);
    contentVersions_.erase(image);
    // Draws of this image may already be queued for this frame, so the slot or texture is
    // released only after the frame is submitted (see endFrame()).
    pendingReleases_.push_back(*slot);
    gpuWorkQueued_ = true;
    return true;
  }

  ImageId addExternalImage(const ExternalTexture& texture) override {
    const auto maxSize = static_cast<int>(bgfx::getCaps()->limits.maxTextureSize);
    if (texture.texture == kNoHandle) {
      throw std::invalid_argument("addExternalImage: no texture");
    }
    if (texture.size.width <= 0 || texture.size.height <= 0 || texture.size.width > maxSize || texture.size.height > maxSize) {
      throw std::invalid_argument("addExternalImage: " + std::to_string(texture.size.width) + "x" +
                                  std::to_string(texture.size.height) + " is empty or larger than the GPU's texture limit of " +
                                  std::to_string(maxSize) + " px");
    }
    return insertImage({.texture = addImageTexture({bgfx::TextureHandle{texture.texture}, false}),
                        .uv = texture.renderTarget ? QuadPipelines::renderTargetUv() : glm::vec4{0.0F, 0.0F, 1.0F, 1.0F},
                        .size = sizeOf(texture.size),
                        .placement = std::nullopt,
                        .external = true});
  }

  bool imageChanged(ImageId image) override {
    if (const ImageSlot* found = images_.find(image); found == nullptr || !found->external) {
      return false;
    }
    ++contentVersions_[image];
    // The program's uploads and draws wait for a GPU frame, also when nothing shows the image.
    gpuWorkQueued_ = true;
    return true;
  }

  ViewRange reserveViews(std::uint16_t count) override {
    if (host_) {
      throw std::runtime_error("reserveViews: the program of an embedded renderer divides the views itself");
    }
    const std::uint32_t views = bgfx::getCaps()->limits.maxViews;
    if (count > views / 2) {
      throw std::invalid_argument("reserveViews: " + std::to_string(count) + " are more than half of bgfx's " + std::to_string(views) + " views");
    }
    if (count > views_.range.first) {  // those the program did not have: as if never used
      resetViews({.first = views_.range.first, .count = static_cast<std::uint16_t>(count - views_.range.first)});
    }
    views_.range = {.first = count, .count = static_cast<std::uint16_t>(views - count)};
    return {.first = 0, .count = count};
  }

  MaterialHandle addMaterial(const MaterialShader& shader) override {
    const Material material{.program = QuadPipelines::createMaterialProgram(shader), .usesTime = shader.usesTime};
    const std::optional<std::uint32_t> id = materials_.insert(material);
    if (!id) {
      bgfx::destroy(material.program);
      throw std::length_error("addMaterial: too many materials");
    }
    gpuWorkQueued_ = true;
    return {.id = *id + 1};  // 0 is the empty handle
  }

  bool removeMaterial(MaterialHandle material) override {
    const std::optional<Material> removed = material ? materials_.remove(material.id - 1) : std::nullopt;
    if (!removed) {
      return false;
    }
    // Elements already queued this frame still draw.
    pendingMaterialReleases_.emplace_back(material, removed->program);
    gpuWorkQueued_ = true;
    return true;
  }

  void beginFrame(FramebufferSize size, float contentScale) override {
    PLUM_ZONE_SCOPED_N("Renderer::beginFrame");
    ++frameNumber_;
    fills_.beginFrame();
    if (host_) {
      releasePending();  // the last frame's: the host has called bgfx::frame() since
    }
    beginSurface(kMainSurface, size, contentScale);
  }

  SurfaceId addSurface(IWindow& window) override {
    if (host_) {
      throw std::runtime_error("addSurface: a renderer embedded in a program has no windows of its own");
    }
    if ((bgfx::getCaps()->supported & BGFX_CAPS_SWAP_CHAIN) == 0) {
      throw std::runtime_error("addSurface: this backend draws into one window only");
    }
    Surface surface;
    surface.drawList = DrawList{blending_};
    surface.kind = SurfaceKind::Window;
    surface.window = &window;
    surface.size = clamp(window.framebufferSize());
    surface.swapChain = bgfx::createFrameBuffer(swapChainOf(window, surface.size));
    if (!bgfx::isValid(surface.swapChain)) {
      throw std::runtime_error("addSurface: no swap chain for the window");
    }
    const SurfaceId id = freeSurface();
    surfaces_[indexOf(id)] = std::move(surface);
    return id;
  }

  TextureSurface addTextureSurface(FramebufferSize size) override {
    const auto maxSize = static_cast<int>(bgfx::getCaps()->limits.maxTextureSize);
    if (size.width <= 0 || size.height <= 0 || size.width > maxSize || size.height > maxSize) {
      throw std::invalid_argument("addTextureSurface: " + std::to_string(size.width) + "x" + std::to_string(size.height) +
                                  " is empty or larger than the GPU's texture limit of " + std::to_string(maxSize) + " px");
    }
    Surface surface;
    surface.drawList = DrawList{blending_};
    surface.kind = SurfaceKind::Texture;
    surface.size = size;
    ensureCanvas(surface);
    if (!bgfx::isValid(surface.canvas)) {
      throw std::runtime_error("addTextureSurface: no frame buffer for the texture");
    }
    std::size_t texture = 0;
    try {
      texture = addImageTexture({bgfx::getTexture(surface.canvas), false});
    } catch (...) {
      bgfx::destroy(surface.canvas);
      throw;
    }
    const SurfaceId id = freeSurface();
    // Frees the canvas if there is no id left.
    surface.image = insertImage({.texture = texture,
                                 .uv = QuadPipelines::renderTargetUv(),
                                 .size = sizeOf(size),
                                 .placement = std::nullopt,
                                 .surface = id,
                                 .canvas = surface.canvas});
    images_.find(*surface.image)->canvas = BGFX_INVALID_HANDLE;  // the surface's from here on
    surfaces_[indexOf(id)] = std::move(surface);
    return {.surface = id, .image = *surfaces_[indexOf(id)].image};
  }

  void removeSurface(SurfaceId id) override {
    if (id == kMainSurface || !known(id)) {
      return;
    }
    if (surfaces_[indexOf(id)].kind == SurfaceKind::Texture) {
      // Draws of its image may be queued for this frame: the canvas goes after it.
      if (std::optional<ImageSlot> slot = images_.remove(*surfaces_[indexOf(id)].image)) {
        slot->canvas = std::exchange(surfaces_[indexOf(id)].canvas, bgfx::FrameBufferHandle(BGFX_INVALID_HANDLE));
        pendingReleases_.push_back(*slot);
        gpuWorkQueued_ = true;
      }
      contentVersions_.erase(*surfaces_[indexOf(id)].image);
    }
    const bool window = surfaces_[indexOf(id)].kind == SurfaceKind::Window;
    release(surfaces_[indexOf(id)]);
    surfaces_[indexOf(id)] = Surface{};
    if (window) {
      // At once, presenting nothing: bgfx would release the swap chain at the end of its next
      // frame, when the window is gone, and after it made that of a new window. On Wayland that
      // one can have the old one's address; bgfx crashed there on Vulkan (docs/NOTES.md).
      bgfx::frame(BGFX_FRAME_FLUSH);
    }
    if (current_ == id) {
      current_ = kMainSurface;
    }
  }

  void beginSurface(SurfaceId id, FramebufferSize size, float contentScale) override {
    if (!known(id)) {
      warnOnce("beginSurface: unknown surface, drawing into the main window");
      id = kMainSurface;
    }
    current_ = id;
    Surface& surface = surfaces_[indexOf(id)];
    contentScale = contentScale > 0.0F ? contentScale : 1.0F;
    if (contentScale != surface.contentScale) {
      surface.previous.clear();  // the same quads (in logical pixels) are elsewhere on the canvas now
      surface.contentScale = contentScale;
    }
    size = clamp(size);
    if (const auto most = static_cast<int>(bgfx::getCaps()->limits.maxTextureSize);
        surface.kind == SurfaceKind::Texture && std::max(size.width, size.height) > most) {
      warnOnce("beginSurface: a texture larger than the GPU's limit is cut to it");
      size = {std::min(size.width, most), std::min(size.height, most)};
    }
    if (size != surface.size) {
      if (surface.kind == SurfaceKind::Window && id == kMainSurface) {
        // Fields left at their defaults keep their current value, so this only resizes.
        bgfx::SwapChain swapChain;
        swapChain.width = static_cast<std::uint32_t>(size.width);
        swapChain.height = static_cast<std::uint32_t>(size.height);
        bgfx::reset(resetFlags(surface.window->nativeHandle().kind), &swapChain);
      } else if (surface.kind == SurfaceKind::Window) {
        bgfx::updateSwapChain(surface.swapChain, swapChainOf(*surface.window, size));
      }
      surface.size = size;
      PLUM_MESSAGE_L("renderer: resized");
    }
    begin(surface);
  }

  [[nodiscard]] SurfaceId currentSurface() const override { return current_; }

  void setPartialRedraw(bool enabled) override {
    partial_ = enabled;
    for (Surface& surface : surfaces_) {
      surface.previous.clear();  // the next frame is drawn whole
    }
  }

  void drawBox(const Box& box) override { list().addBox(box); }
  ClipId addClip(const Clip& clip) override { return list().addClip(clip); }

  void drawText(const Text& text) override {
    PLUM_ZONE_SCOPED_N("Renderer::drawText");
    if (indexOf(text.font) >= fonts_.size() || fonts_[indexOf(text.font)].font == nullptr) {
      warnOnce("text with unknown or removed font skipped");
      return;
    }
    SlugFont& font = *fonts_[indexOf(text.font)].font;
    // Shapes the text and builds missing glyphs (re-uploaded in endFrame() if any).
    const float scale = minScale(text.transform) * current().contentScale;
    // Text that is only moved is fitted to the pixel rows. Zoomed and turned text stays
    // exact: fitted, it would wobble while the zoom or the angle changes.
    std::vector<FontRange> ranges;
    for (const TextFontRange& range : text.fonts) {
      if (indexOf(range.font) < fonts_.size() && fonts_[indexOf(range.font)].font != nullptr) {
        ranges.push_back({range.begin, range.end, fonts_[indexOf(range.font)].font.get()});
      } else {
        warnOnce("part of a text with an unknown or removed font drawn in the text's font");
      }
    }
    const VerticalFit fit = isTranslation(text.transform)
                                ? fitVertically(font.metrics(), text.size, current().contentScale, text.transform[2][1])
                                : VerticalFit{};
    std::vector<GlyphQuad> glyphs = layoutText(font, text.utf8, text.position, text.size, scale, text.features, fit, ranges, {text.direction, text.levels});
    if (text.colors.empty()) {
      addColored(font, glyphs, ranges, text, text.color, scale);
      return;
    }
    // One submission per stretch of glyphs of one color; equal materials join again in the batch.
    std::size_t first = 0;
    while (first < glyphs.size()) {
      const glm::vec4 color = colorAt(text, glyphs[first].cluster);
      std::size_t end = first + 1;
      while (end < glyphs.size() && colorAt(text, glyphs[end].cluster) == color) {
        ++end;
      }
      addColored(font, std::span{glyphs}.subspan(first, end - first), ranges, text, color, scale);
      first = end;
    }
  }

  static glm::vec4 colorAt(const Text& text, std::uint32_t byte) {
    glm::vec4 color = text.color;
    for (const TextColorRange& range : text.colors) {
      if (byte >= range.begin && byte < range.end) {
        color = range.color;
      }
    }
    return color;
  }

  // Glyphs of `text`, laid out with `font`, in one color.
  void addColored(SlugFont& font, std::span<GlyphQuad> glyphs, std::span<const FontRange> ranges, const Text& text, const glm::vec4& color, float scale) {
    // Darkening fades with the size on screen, so it applies while zooming as well.
    const float darkening = std::clamp(
        stemDarkening(text.size * scale) + (blending_ == ColorBlending::Linear ? linearBlendingWeight(color) : 0.0F), -1.0F, 1.0F);
    for (GlyphQuad& quad : glyphs) {
      quad.darkening = darkening;
    }
    if (font.fallbacks().empty() && ranges.empty()) {
      list().addGlyphs(glyphs, color, text.layer, text.z,
                       static_cast<MaterialId>(kFirstFontMaterial + indexOf(text.font)), text.transform,
                       text.clip, text.stack, text.clipId);
      return;
    }
    // Glyphs of fallbacks and ranges live in their own font's textures: one submission per font.
    std::vector<GlyphQuad> group;
    const std::size_t last = std::min<std::size_t>(font.fallbacks().size() + ranges.size(), 255);  // as shaping uses them
    for (std::size_t i = 0; i <= last; ++i) {
      const auto index = static_cast<std::uint8_t>(i);
      group.clear();
      for (const GlyphQuad& quad : glyphs) {
        if (quad.font == index) {
          group.push_back(quad);
        }
      }
      if (group.empty()) {
        continue;
      }
      const std::optional<FontId> id = index == 0 ? std::optional<FontId>{text.font} : idOf(font.glyphFont(index, ranges));
      if (!id) {
        warnOnce("fallback font not added to the renderer; its glyphs are skipped");
        continue;
      }
      list().addGlyphs(group, color, text.layer, text.z,
                       static_cast<MaterialId>(kFirstFontMaterial + indexOf(*id)), text.transform, text.clip,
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
    if (image.image == kNoImage) {
      return;  // it is loading (ImageHandle::id())
    }
    const ImageSlot* found = images_.find(image.image);
    if (found == nullptr) {
      warnOnce("image with unknown or removed id skipped");
      return;
    }
    Image placed = image;
    if (placed.sourceSize == glm::vec2{0.0F}) {
      placed.sourceSize = found->size;
    }
    if (!shows(*found)) {
      return;
    }
    // Its place in its texture: in an atlas page or all of it.
    list().addImage(placed, static_cast<MaterialId>(kFirstImageMaterial + found->texture), found->uv,
                    {.size = found->size, .scale = current().contentScale});
  }

  void drawMaterial(const MaterialBox& box) override {
    MaterialBox placed = box;
    const Material* material = box.material ? materials_.find(box.material.id - 1) : nullptr;
    if (material == nullptr) {
      if (box.material && !std::exchange(unknownMaterialReported_, true)) {
        detail::say(MessageLevel::Warning, "renderer", "unknown or removed material; a checkerboard is drawn instead");
      }
      placed.material = missingMaterial();
      placed.image.reset();
    }
    // The same vertices whatever the time, so that nothing is drawn again for it.
    placed.time = material != nullptr && material->usesTime ? box.time : 0.0F;
    const ImageSlot* image = placed.image ? images_.find(*placed.image) : nullptr;
    if (placed.image && image == nullptr) {
      warnOnce("image of a material with unknown or removed id skipped");
    }
    if (image == nullptr || !shows(*image)) {
      placed.image.reset();
      list().addMaterial(placed);
      return;
    }
    list().addMaterial(placed, static_cast<MaterialId>(kFirstImageMaterial + image->texture), image->uv);
  }

  void drawPath(const PathDraw& path) override {
    PLUM_ZONE_SCOPED_N("Renderer::drawPath");
    if (path.path == nullptr) {
      return;
    }
    if (path.fill) {
      if (const std::optional<GlyphQuad> quad = fills_.quadFor(*path.path, path.transform)) {
        list().addGlyphs({&*quad, 1}, *path.fill, path.layer, path.z, kFillMaterial, path.transform, path.clip,
                         path.stack, path.clipId);
      }
    }
    if (path.stroke) {
      PathDraw stroke = path;
      if (path.fill) {
        // Just above the fill: the stroke draws over it, and nothing else fits between.
        stroke.z = std::nextafter(path.z, std::numeric_limits<float>::infinity());
      }
      list().addStroke(stroke);
    }
  }

  void drawPathImage(const PathImage& image) override {
    PLUM_ZONE_SCOPED_N("Renderer::drawPathImage");
    if (image.image == kNoImage) {
      return;  // it is loading
    }
    const ImageSlot* found = images_.find(image.image);
    if (found == nullptr || image.path == nullptr) {
      if (found == nullptr) {
        warnOnce("path image with unknown or removed id skipped");
      }
      return;
    }
    if (!shows(*found)) {
      return;
    }
    // Repeat 0: one copy as long as the image is wide at this width.
    const float repeat = image.repeat == 0.0F && found->size.y > 0.0F ? image.width * found->size.x / found->size.y
                                                                       : image.repeat;
    const float step = 8.0F / std::max(minScale(image.transform), 1e-3F);
    const std::vector<StripQuad> quads = imageStripQuads(*image.path, image.width, repeat, image.offset, step);
    list().addImageStrip(quads, image, found->uv, static_cast<MaterialId>(kFirstImageMaterial + found->texture));
  }

  void endFrame() override {
    PLUM_ZONE_SCOPED_N("Renderer::endFrame");
    const std::uint32_t fontUploads = uploadChangedFonts();
    stats_.fontUploadBytes = fontUploads;
    stats_.drawCalls = 0;
    stats_.quads = 0;
    const bool capturing = !screenshotRequests_.empty() || !bgfx_.callbacks.waiting.empty();
    bool anyDraws = false;
    orderSurfaces();
    for (const SurfaceId id : order_) {
      Surface& surface = surfaces_[indexOf(id)];
      {
        PLUM_ZONE_SCOPED_N("DrawList::build");
        surface.drawList.build(contentVersions_);
        PLUM_ZONE_VALUE(surface.drawList.footprints().size());  // quads
      }
      planFrame(surface);
      if (surface.kind == SurfaceKind::Texture) {
        surface.draws = !surface.redraw.empty() && surface.toCanvas;
        if (surface.draws) {
          ++contentVersions_[*surface.image];  // seen by the surfaces after it, which may show it
        }
        anyDraws = anyDraws || surface.draws;
        continue;
      }
      if (surface.kind == SurfaceKind::Host) {
        // The host draws its frame anew, so the picture is laid over it each time. Without
        // draws there is nothing to lay, but what the canvas held is cleared.
        surface.draws = !surface.redraw.empty() || !surface.drawList.batches().empty();
        anyDraws = anyDraws || surface.draws;
        continue;
      }
      // The window still shows the last presented frame. When it would show the same again
      // it is not drawn into (it keeps its content); when no window is drawn and nothing
      // waits for a GPU frame, the frame is skipped: no copy, no bgfx::frame().
      const bool contentLost = surface.window->takeContentLost();
      const bool captured = std::ranges::any_of(screenshotRequests_, [id](const auto& r) { return r.first == id; });
      surface.draws = !surface.redraw.empty() || contentLost || surface.outlinesShown || captured ||
                      (id == kMainSurface && (capturing || gpuWorkQueued_));
      anyDraws = anyDraws || surface.draws;
    }
    stats_.redrawnFraction = surfaces_[indexOf(kMainSurface)].redrawnFraction;
    if (!anyDraws && !gpuWorkQueued_ && !capturing) {
      finishSurfaces();
      stats_.presented = false;
      stats_.gpuMilliseconds = 0.0F;
      ++stats_.keptFrames;
      plotStats();
      return;
    }
    gpuWorkQueued_ = false;
    stats_.presented = true;
    stats_.imagePages = static_cast<std::uint32_t>(atlas_->pageCount());
    views_.used = 0;
    textureViews_.used = 0;
    for (const SurfaceId id : order_) {
      if (Surface& surface = surfaces_[indexOf(id)]; surface.draws) {
        pipelines_->updateClips(surface.clips, surface.drawList.clipTexels());
        pipelines_->useClips(&surface.clips);
        submitFrame(surface);
        if (surface.window != nullptr) {
          surface.window->beforePresent();
        }
      }
    }
    pipelines_->useClips(nullptr);
    if (host_) {
      finishSurfaces();
      plotStats();
      return;  // the host ends bgfx's frame
    }
    if (const bgfx::Stats* gpu = bgfx::getStats(); gpu != nullptr && gpu->gpuTimerFreq > 0) {
      stats_.gpuMilliseconds = static_cast<float>(gpu->gpuTimeEnd - gpu->gpuTimeBegin) * 1000.0F /
                               static_cast<float>(gpu->gpuTimerFreq);
    }
    for (auto& [id, done] : screenshotRequests_) {
      if (!known(id) || surfaces_[indexOf(id)].kind == SurfaceKind::Texture || !surfaces_[indexOf(id)].draws) {
        continue;  // the surface is gone, a texture, or was not drawn in this frame
      }
      const std::string name = "screenshot " + std::to_string(++screenshotCount_);
      bgfx::requestScreenShot(surfaces_[indexOf(id)].swapChain, name.c_str());  // the window's back buffer
      bgfx_.callbacks.waiting.emplace(name, std::move(done));
    }
    screenshotRequests_.clear();
    finishSurfaces();
    {
      // Single-threaded bgfx renders here; it includes waiting for vsync (not on Wayland).
      PLUM_ZONE_SCOPED_N("bgfx::frame");
      bgfx::frame();
    }
    plotStats();
    releasePending();
  }

  [[nodiscard]] RenderStats stats() const override { return stats_; }
  [[nodiscard]] float contentScale() const override { return current().contentScale; }
  [[nodiscard]] glm::vec2 viewportSize() const override { return viewportOf(current()); }

  void requestScreenshot(std::function<void(const Screenshot&)> done, SurfaceId surface) override {
    if (host_) {
      warnOnce("requestScreenshot: not for an embedded renderer, its program has the pixels");
      return;
    }
    screenshotRequests_.emplace_back(surface, std::move(done));
  }

  void debugDrawAtlasPage(std::uint32_t page, glm::vec2 topLeft, float size,
                          std::uint8_t layer) override {
    if (page >= atlasTextures_.size()) {
      return;
    }
    // The page changes under the same quad: a new id each frame, so partial redraws see it.
    const Image whole{.image = static_cast<ImageId>(frameNumber_), .center = topLeft + glm::vec2{size * 0.5F},
                      .size = glm::vec2{size}, .layer = layer, .z = 1.0F};
    list().addImage(whole, static_cast<MaterialId>(kFirstImageMaterial + atlasTextures_[page]));
  }

 protected:
  // `main`: the first surface. bgfx runs from here on, or runs already.
  BgfxRenderer(bool host, ColorBlending blending) : host_(host), blending_(blending) {}
  void start(Surface main, ViewRange views, ViewRange textureViews) {
    surfaces_.push_back(std::move(main));
    views_.range = views;
    textureViews_.range = textureViews;
    blending_ = blendingFromEnvironment(blending_);
    pipelines_.emplace();
    if (blending_ == ColorBlending::Linear && !canBlendLinear()) {
      warnOnce("no sRGB textures or render targets on this GPU; colors are blended as sRGB values");
      blending_ = ColorBlending::Srgb;
    }
    pipelines_->useBlending(blending_);
    stats_.blending = blending_;
    surfaces_[indexOf(kMainSurface)].drawList = DrawList{blending_};
    atlas_.emplace(blending_);
    partial_ = !envIs("PLUM_PARTIAL_REDRAW", "0");
    PLUM_PLOT_NUMBER("Draw calls");
    PLUM_PLOT_NUMBER("Quads");
    PLUM_PLOT_PERCENT("Redrawn %");
    PLUM_PLOT_NUMBER("GPU ms");
    PLUM_PLOT_MEMORY("Font upload bytes");
    PLUM_PLOT_NUMBER("Atlas pages");
    debugDamage_ = envIs("PLUM_DEBUG_DAMAGE", "1");
  }

  // bgfx, if it is the renderer's. The first member: it goes after everything that uses it.
  struct OwnBgfx {
    Callbacks callbacks;  // bgfx::shutdown() still calls them
    bool running{false};
    OwnBgfx() = default;
    OwnBgfx(const OwnBgfx&) = delete;
    OwnBgfx& operator=(const OwnBgfx&) = delete;
    ~OwnBgfx() {
      if (running) {
        bgfx::shutdown();
      }
    }
  };
  OwnBgfx bgfx_;
  const bool host_;  // embedded: bgfx and its frames are the host's
  bool hostSrgb_{false};  // and its frame buffer is in an sRGB format: it takes light
  ViewPool views_;
  ViewPool textureViews_;  // of an embedded renderer's textures; empty: they use views_
  std::vector<Surface> surfaces_;  // by SurfaceId; the main window first
  [[nodiscard]] const SlotMap<ImageSlot, ImageId>& images() const { return images_; }
  [[nodiscard]] bgfx::TextureHandle textureOf(const ImageSlot& slot) const { return imageTextures_[slot.texture].handle; }

 private:
  // What was removed while draws of it were queued: after bgfx::frame().
  void releasePending() {
    for (const FontTextures& textures : pendingFontReleases_) {
      QuadPipelines::destroy(textures);
    }
    pendingFontReleases_.clear();
    for (const auto& [handle, program] : pendingMaterialReleases_) {
      bgfx::destroy(program);
      gpuWorkQueued_ = true;
    }
    pendingMaterialReleases_.clear();
    for (const ImageSlot& slot : pendingReleases_) {
      releaseImage(slot);
      gpuWorkQueued_ = true;  // the slot is cleared (or the texture destroyed) next frame
    }
    pendingReleases_.clear();
  }
  [[nodiscard]] Surface& current() { return surfaces_[indexOf(current_)]; }
  [[nodiscard]] const Surface& current() const { return surfaces_[indexOf(current_)]; }
  [[nodiscard]] DrawList& list() { return current().drawList; }
  [[nodiscard]] static glm::vec2 sizeOf(FramebufferSize size) {
    return {static_cast<float>(size.width), static_cast<float>(size.height)};
  }
  [[nodiscard]] static glm::vec2 viewportOf(const Surface& surface) { return sizeOf(surface.size) / surface.contentScale; }
  [[nodiscard]] bool known(SurfaceId id) const {
    return indexOf(id) < surfaces_.size() && surfaces_[indexOf(id)].kind != SurfaceKind::None;
  }
  // A removed surface's id, else a new one.
  SurfaceId freeSurface() {
    for (std::size_t i = 1; i < surfaces_.size(); ++i) {
      if (surfaces_[i].kind == SurfaceKind::None) {
        return static_cast<SurfaceId>(i);
      }
    }
    surfaces_.emplace_back();
    return static_cast<SurfaceId>(surfaces_.size() - 1);
  }
  static void begin(Surface& surface) {
    if (!surface.begun) {
      surface.drawList.clear();
      surface.shows.clear();
      surface.begun = true;
    }
  }
  // Notes that the current surface shows this image, if it is another surface; false when it
  // cannot: a texture does not show itself.
  bool shows(const ImageSlot& image) {
    if (image.surface) {
      if (*image.surface == current_) {
        warnOnce("a texture surface cannot show itself; its image is skipped");
        return false;
      }
      current().shows.push_back(*image.surface);
    }
    return true;
  }

  // The surfaces begun in this frame, each after the textures it shows: those are drawn and
  // have their new content version by then. Textures nothing shows come first as well.
  void orderSurfaces() {
    order_.clear();
    for (Surface& surface : surfaces_) {
      surface.ordered = false;
      if (surface.kind == SurfaceKind::Texture && !surface.drawn) {
        begin(surface);  // never drawn into: it starts transparent
        surface.drawn = true;
      }
    }
    for (const bool textures : {true, false}) {
      for (std::size_t id = 0; id < surfaces_.size(); ++id) {
        if ((surfaces_[id].kind == SurfaceKind::Texture) == textures) {
          placeInOrder(static_cast<SurfaceId>(id));
        }
      }
    }
    // bgfx's OpenGL backend reads a screenshot of the main window from the frame buffer it
    // bound last in that window's context, which another window's canvas shares: with the
    // main window drawn last, that is the window itself.
    if (std::ranges::any_of(screenshotRequests_, [](const auto& r) { return r.first == kMainSurface; })) {
      if (const auto main = std::ranges::find(order_, kMainSurface); main != order_.end()) {
        std::rotate(main, main + 1, order_.end());
      }
    }
  }
  void placeInOrder(SurfaceId id) {
    if (!known(id) || surfaces_[indexOf(id)].ordered || !surfaces_[indexOf(id)].begun) {
      return;
    }
    surfaces_[indexOf(id)].ordered = true;  // before what it shows: two textures may show each other
    for (const SurfaceId shown : surfaces_[indexOf(id)].shows) {
      placeInOrder(shown);
    }
    order_.push_back(id);
  }

  ImageId insertImage(const ImageSlot& slot) {
    const std::optional<ImageId> id = images_.insert(slot);
    if (!id) {
      releaseImage(slot);
      throw std::length_error("addImage: too many images");
    }
    return *id;
  }
  static bgfx::SwapChain swapChainOf(const IWindow& window, FramebufferSize size) {
    const NativeWindowHandle handle = window.nativeHandle();
    bgfx::SwapChain swapChain;
    swapChain.nwh = handle.window;
    swapChain.ndt = handle.display;
    swapChain.width = static_cast<std::uint32_t>(size.width);
    swapChain.height = static_cast<std::uint32_t>(size.height);
    return swapChain;
  }
  static void release(Surface& surface) {
    if (bgfx::isValid(surface.canvas)) {
      bgfx::destroy(surface.canvas);
    }
    if (surface.kind == SurfaceKind::Window && bgfx::isValid(surface.swapChain)) {
      bgfx::destroy(surface.swapChain);
    }
    QuadPipelines::destroy(surface.clips);
  }
  // The next view of this frame for `surface`, in order; nullopt past the last one.
  std::optional<bgfx::ViewId> takeView(const Surface& surface) {
    ViewPool& pool = surface.kind == SurfaceKind::Texture && textureViews_.range.count > 0 ? textureViews_ : views_;
    const std::uint32_t view = pool.range.first + pool.used;
    if (pool.used >= pool.range.count || view >= bgfx::getCaps()->limits.maxViews) {
      warnOnce(host_ ? "more layers than the views given to the embedded renderer; some are not drawn"
                     : "more layers in all windows together than bgfx has views; some are not drawn");
      return std::nullopt;
    }
    ++pool.used;
    return static_cast<bgfx::ViewId>(view);
  }
  // Ends the frame for every surface: the next frame starts again in the main window.
  void finishSurfaces() {
    for (Surface& surface : surfaces_) {
      surface.begun = false;
      surface.draws = false;
    }
    current_ = kMainSurface;
  }

  std::vector<std::pair<SurfaceId, std::function<void(const Screenshot&)>>> screenshotRequests_;  // this frame
  std::uint64_t screenshotCount_{0};
  // Fonts that grew this frame upload their new rows; a font that outgrew its textures
  // gets bigger ones, and the old ones are released after the frame (bgfx may still
  // reference them for queued work).
  std::uint32_t uploadChangedFonts() {
    PLUM_ZONE_SCOPED_N("Renderer::uploadChangedFonts");
    std::uint32_t uploaded = 0;
    for (Font& font : fonts_) {
      if (font.font == nullptr || font.font->version() == font.uploadedVersion) {
        continue;
      }
      gpuWorkQueued_ = true;
      if (const auto old = pipelines_->updateFontTextures(font.textures, font.font->data(), &uploaded)) {
        PLUM_MESSAGE_L("renderer: font textures recreated larger");
        pendingFontReleases_.push_back(*old);
      }
      font.uploadedVersion = font.font->version();
    }
    if (fills_.version() != fillVersion_ && fills_.data().curveRows > 0) {
      gpuWorkQueued_ = true;
      if (!bgfx::isValid(fillTextures_.curves)) {
        fillTextures_ = pipelines_->createFontTextures(fills_.data(), &uploaded);
      } else {
        if (fills_.generation() != fillGeneration_) {
          fillTextures_.curveRows = 0;  // rebuilt: upload every row again
          fillTextures_.bandRows = 0;
        }
        if (const auto old = pipelines_->updateFontTextures(fillTextures_, fills_.data(), &uploaded)) {
          pendingFontReleases_.push_back(*old);
        }
      }
      fillVersion_ = fills_.version();
      fillGeneration_ = fills_.generation();
    }
    return uploaded;
  }

  // What stands in for materials that are not there.
  MaterialHandle missingMaterial() {
    if (!missingMaterial_) {
      missingMaterial_ = addMaterial(plum_render_materials().front());
    }
    return missingMaterial_;
  }

  // The program of a batch, also of a material removed since it was queued.
  [[nodiscard]] bgfx::ProgramHandle programOf(MaterialHandle handle) const {
    if (const Material* material = materials_.find(handle.id - 1)) {
      return material->program;
    }
    const auto removed = std::ranges::find(pendingMaterialReleases_, handle, &std::pair<MaterialHandle, bgfx::ProgramHandle>::first);
    return removed != pendingMaterialReleases_.end() ? removed->second : bgfx::ProgramHandle(BGFX_INVALID_HANDLE);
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
    if (texture.owned) {
      bgfx::destroy(texture.handle);
    } else if (bgfx::isValid(slot.canvas)) {
      bgfx::destroy(slot.canvas);  // its texture goes with it
    }
    texture.handle = BGFX_INVALID_HANDLE;
    freeImageTextures_.push_back(slot.texture);
  }

  // Sets the scissor for the next submit; false if nothing of the window remains.
  static bool applyScissor(const Surface& surface, const ClipRect& clip) {
    const std::optional<PhysicalScissor> scissor = physicalScissor(
        clip, surface.contentScale,
        {static_cast<float>(surface.size.width), static_cast<float>(surface.size.height)});
    if (!scissor) {
      return false;
    }
    bgfx::setScissor(scissor->x, scissor->y, scissor->width, scissor->height);
    return true;
  }

  // Draws are in logical pixels: the projection spans the framebuffer's logical size.
  static void setUpLayerView(const Surface& surface, bgfx::ViewId view) {
    const glm::vec2 viewport = viewportOf(surface);
    const glm::mat4 projection = glm::ortho(0.0F, viewport.x, viewport.y, 0.0F, -1.0F, 1.0F);
    bgfx::setViewRect(view, 0, 0, static_cast<std::uint16_t>(surface.size.width),
                      static_cast<std::uint16_t>(surface.size.height));
    bgfx::setViewTransform(view, nullptr, glm::value_ptr(projection));
    // Sequential keeps submission order, which blending needs; bgfx would sort otherwise.
    bgfx::setViewMode(view, bgfx::ViewMode::Sequential);
    bgfx::setViewClear(view, BGFX_CLEAR_NONE);  // views change roles between frames
    bgfx::setViewFrameBuffer(view, surface.target);  // the window, or the canvas (partial redraws)
  }

  static bool envIs(const char* name, std::string_view value) {
    const char* set = std::getenv(name);
    return set != nullptr && std::string_view{set} == value;
  }

  // The offscreen frame for partial redraws, as large as the window; a texture surface's
  // picture.
  void ensureCanvas(Surface& surface) {
    if (bgfx::isValid(surface.canvas) && surface.canvasSize == surface.size) {
      return;
    }
    if (bgfx::isValid(surface.canvas)) {
      bgfx::destroy(surface.canvas);
    }
    const auto width = static_cast<std::uint16_t>(surface.size.width);
    const auto height = static_cast<std::uint16_t>(surface.size.height);
    constexpr std::uint64_t kFlags = BGFX_TEXTURE_RT | BGFX_SAMPLER_UVW_CLAMP;
    surface.canvasRaw = blending_ == ColorBlending::Linear && surface.kind == SurfaceKind::Window && canReadCanvasRaw();
    if (surface.canvasRaw) {
      bgfx::Attachment attachment;
      attachment.init(bgfx::createTexture2D(width, height, false, 1, bgfx::TextureFormat::RGBA8,
                                            kFlags | BGFX_TEXTURE_SRGB | BGFX_TEXTURE_SRGB_MUTABLE),
                      bgfx::Access::Write, 0, 1, 0, BGFX_ATTACHMENT_SRGB);
      surface.canvas = bgfx::createFrameBuffer(1, &attachment, true);
    } else {
      surface.canvas = bgfx::createFrameBuffer(
          width, height, bgfx::TextureFormat::RGBA8,
          kFlags | (blending_ == ColorBlending::Linear ? BGFX_TEXTURE_SRGB : BGFX_TEXTURE_NONE));
    }
    surface.canvasSize = surface.size;
    surface.previous.clear();  // a new canvas holds nothing yet
    if (ImageSlot* image = surface.image ? images_.find(*surface.image) : nullptr; image != nullptr) {
      imageTextures_[image->texture].handle = bgfx::getTexture(surface.canvas);
      image->size = sizeOf(surface.size);
    }
    PLUM_MESSAGE_L("renderer: canvas created");
  }

  // Decides what to draw: the whole window, or (partial redraws) only what changed since the
  // last frame (nothing when nothing did).
  void planFrame(Surface& surface) {
    PLUM_ZONE_SCOPED_N("Renderer::planFrame");
    const glm::vec2 viewport = viewportOf(surface);
    const ClipRect whole{glm::vec2{0.0F}, viewport};
    std::vector<ClipRect> redraw{whole};  // logical pixels, disjoint; empty: nothing changed
    const bool texture = surface.kind == SurfaceKind::Texture;
    // Windows are in a plain format, which cannot blend light: that needs the canvas.
    const bool canvas = partial_ || texture || blending_ == ColorBlending::Linear;
    if (canvas) {
      ensureCanvas(surface);
    }
    if (partial_) {
      const std::span<const QuadFootprint> footprints = surface.drawList.footprints();
      if (!surface.previous.empty() && bgfx::isValid(surface.canvas)) {
        const Damage damage = computeDamage(surface.previous, footprints, viewport, 1.0F / surface.contentScale + 1.0F);
        redraw = damage.full ? std::vector<ClipRect>{whole} : damage.rects;
      }
      surface.previous.assign(footprints.begin(), footprints.end());
      if (footprints.empty()) {
        surface.previous.push_back({});  // an empty frame is a frame too: compare against it
      }
    }
    surface.toCanvas = canvas && bgfx::isValid(surface.canvas);
    surface.target = surface.toCanvas ? surface.canvas : surface.swapChain;
    surface.redraw = std::move(redraw);
    float area = 0.0F;
    for (const ClipRect& r : surface.redraw) {
      area += (r.max.x - r.min.x) * (r.max.y - r.min.y);
    }
    surface.redrawnFraction = area / std::max(viewport.x * viewport.y, 1.0F);
  }

  // Draws the planned frame: into the window, or (partial redraws) into the canvas, which
  // is then copied to the window.
  void submitFrame(Surface& surface) {
    PLUM_ZONE_SCOPED_N("Renderer::submitFrame");
    pipelines_->useBlending(blending_);
    if (!surface.redraw.empty()) {
      submitClear(surface);
      submitDrawList(surface);
    }
    if (surface.toCanvas && (surface.kind == SurfaceKind::Window ||
                             (surface.kind == SurfaceKind::Host && !surface.drawList.batches().empty()))) {
      present(surface);
    }
  }

  // The frame's figures as Tracy plots (nothing without profiling).
  void plotStats() const {
    PLUM_PLOT("Draw calls", static_cast<std::int64_t>(stats_.drawCalls));
    PLUM_PLOT("Quads", static_cast<std::int64_t>(stats_.quads));
    PLUM_PLOT("Redrawn %", static_cast<double>(stats_.redrawnFraction) * 100.0);
    PLUM_PLOT("GPU ms", static_cast<double>(stats_.gpuMilliseconds));
    PLUM_PLOT("Font upload bytes", static_cast<std::int64_t>(stats_.fontUploadBytes));
    PLUM_PLOT("Atlas pages", static_cast<std::int64_t>(stats_.imagePages));
  }

  // Clears what is drawn again: a window's whole view (a host's picture stays), or in a canvas
  // each redrawn area, with a quad cut to it (a view clear covers the whole view on some
  // backends): a window's in the clear color, others transparent.
  void submitClear(const Surface& surface) {
    PLUM_ZONE_SCOPED_N("Renderer::submitClear");
    if (surface.kind == SurfaceKind::Host && !surface.toCanvas) {
      return;
    }
    const std::optional<bgfx::ViewId> view = takeView(surface);
    if (!view) {
      return;
    }
    const glm::vec2 viewport = viewportOf(surface);
    bgfx::setViewFrameBuffer(*view, surface.target);
    bgfx::setViewRect(*view, 0, 0, static_cast<std::uint16_t>(surface.size.width),
                      static_cast<std::uint16_t>(surface.size.height));
    if (!surface.toCanvas) {
      bgfx::setViewClear(*view, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, kClearColor, 1.0F, 0);
      bgfx::touch(*view);
      return;
    }
    bgfx::setViewClear(*view, BGFX_CLEAR_NONE);
    const glm::mat4 projection = glm::ortho(0.0F, viewport.x, viewport.y, 0.0F, -1.0F, 1.0F);
    bgfx::setViewTransform(*view, nullptr, glm::value_ptr(projection));
    bgfx::setViewMode(*view, bgfx::ViewMode::Sequential);
    const glm::vec4 color = surface.kind == SurfaceKind::Window
                                ? glm::vec4{static_cast<float>((kClearColor >> 24U) & 0xffU) / 255.0F,
                                            static_cast<float>((kClearColor >> 16U) & 0xffU) / 255.0F,
                                            static_cast<float>((kClearColor >> 8U) & 0xffU) / 255.0F, 1.0F}
                                : glm::vec4{0.0F};
    DrawList clear{blending_};
    clear.addBox({.center = viewport * 0.5F, .size = viewport + glm::vec2{8.0F}, .color = color});
    clear.build();
    for (const ClipRect& area : surface.redraw) {
      if (applyScissor(surface, area)) {
        pipelines_->submitBoxes(*view, clear.boxVertices(), true);
      }
    }
  }

  // Copies the canvas to the window, or lays it over the host's picture (and outlines the
  // redrawn areas when debugging).
  void present(Surface& surface) {
    PLUM_ZONE_SCOPED_N("Renderer::present");
    const std::optional<bgfx::ViewId> view = takeView(surface);
    if (!view) {
      return;
    }
    // One projection for every size. On OpenGL each window has a context, and they share the
    // programs: bgfx leaves out a projection that the program has, but a context does not see
    // what another one set (the canvas's draws, just before). So this context's stays the same.
    setUpPresent(*view, surface, glm::vec2{1.0F});
    const bgfx::TextureHandle canvas = bgfx::getTexture(surface.canvas);
    const bool host = surface.kind == SurfaceKind::Host;
    const bool holdsLight = blending_ == ColorBlending::Linear && !surface.canvasRaw;
    const bool takesLight = host && hostSrgb_;
    if (holdsLight == takesLight) {
      pipelines_->submitBlit(*view, canvas, 1.0F, 1.0F, host);
    } else {
      pipelines_->submitConverted(*view, canvas, 1.0F, 1.0F, holdsLight, host);
    }
    surface.outlinesShown = debugDamage_ && !surface.redraw.empty();
    if (surface.outlinesShown) {
      DrawList outline;
      for (const ClipRect& area : surface.redraw) {
        outline.addBox({.center = (area.min + area.max) * 0.5F * surface.contentScale,
                        .size = (area.max - area.min) * surface.contentScale,
                        .color = {1.0F, 0.2F, 0.2F, 0.08F},
                        .borderWidth = 2.0F,
                        .borderColor = {1.0F, 0.2F, 0.2F, 0.9F}});
      }
      outline.build();
      if (const std::optional<bgfx::ViewId> over = takeView(surface)) {
        setUpPresent(*over, surface, {surface.size.width, surface.size.height});
        pipelines_->useBlending(ColorBlending::Srgb);  // not into the canvas
        pipelines_->submitBoxes(*over, outline.boxVertices());
      }
    }
  }
  // A view of the whole window (or the host's picture), which is `extent` wide and high in it.
  static void setUpPresent(bgfx::ViewId view, const Surface& surface, glm::vec2 extent) {
    const glm::mat4 projection = glm::ortho(0.0F, extent.x, extent.y, 0.0F, -1.0F, 1.0F);
    bgfx::setViewFrameBuffer(view, surface.swapChain);
    bgfx::setViewRect(view, 0, 0, static_cast<std::uint16_t>(surface.size.width),
                      static_cast<std::uint16_t>(surface.size.height));
    bgfx::setViewClear(view, BGFX_CLEAR_NONE);
    bgfx::setViewTransform(view, nullptr, glm::value_ptr(projection));
    bgfx::setViewMode(view, bgfx::ViewMode::Sequential);
  }

  // Submits the batches; with partial redraws once per redrawn area they reach, cut to it.
  void submitDrawList(const Surface& surface) {
    PLUM_ZONE_SCOPED_N("Renderer::submitDrawList");
    const DrawList& drawList = surface.drawList;
    const std::span<const BoxVertex> boxes = drawList.boxVertices();
    const std::span<const GlyphVertex> glyphs = drawList.glyphVertices();
    const std::span<const ImageVertex> images = drawList.imageVertices();
    const std::span<const CurveVertex> curves = drawList.curveVertices();
    const std::span<const MaterialVertex> materials = drawList.materialVertices();
    stats_.quads += static_cast<std::uint32_t>(
        (boxes.size() + glyphs.size() + images.size() + curves.size() + materials.size()) / 4);
    int lastLayer = -1;
    std::optional<bgfx::ViewId> view;
    for (const DrawBatch& batch : drawList.batches()) {
      if (batch.layer != lastLayer) {
        // Batches come sorted by layer: one view per layer, in order.
        view = takeView(surface);
        if (view) {
          setUpLayerView(surface, *view);
        }
        lastLayer = batch.layer;
      }
      if (!view) {
        continue;
      }
      for (const ClipRect& area : surface.redraw) {
        // Clips are cut per pixel by the shaders; the scissor only limits the batch to the
        // redrawn area (its bounds already lie within the quads' clips).
        const ClipRect scissor = intersect(area, batch.bounds);
        if (scissor.empty() || !applyScissor(surface, scissor)) {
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
            submitted = pipelines_->submitBoxes(*view, boxes.subspan(first, count));
            break;
          case QuadKind::Glyph:
            submitted = pipelines_->submitGlyphs(*view, glyphs.subspan(first, count),
                                                 batch.material == kFillMaterial
                                                     ? fillTextures_
                                                     : fonts_[batch.material - kFirstFontMaterial].textures);
            break;
          case QuadKind::Image:
            submitted = pipelines_->submitImages(*view, images.subspan(first, count),
                                                 imageTextures_[batch.material - kFirstImageMaterial].handle);
            break;
          case QuadKind::Curve:
            submitted = pipelines_->submitCurves(*view, curves.subspan(first, count));
            break;
          case QuadKind::Material:
            submitted = pipelines_->submitMaterials(
                *view, materials.subspan(first, count), programOf(batch.shader),
                batch.material == kSolidColorMaterial ? bgfx::TextureHandle(BGFX_INVALID_HANDLE)
                                                      : imageTextures_[batch.material - kFirstImageMaterial].handle);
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

  // Each message once: `message` is a literal, known by its address.
  void warnOnce(const char* message) {
    if (std::ranges::find(warned_, message) == warned_.end()) {
      detail::say(MessageLevel::Warning, "renderer", "%s", message);
      warned_.push_back(message);
    }
  }

  std::vector<SurfaceId> order_;   // those drawn into in this frame, as they are drawn
  SurfaceId current_{kMainSurface};
  std::optional<QuadPipelines> pipelines_;
  std::vector<Font> fonts_;                    // indexed by FontId
  std::vector<FontTextures> pendingFontReleases_;
  PathFills fills_;              // outlines of filled paths, drawn like glyphs
  FontTextures fillTextures_;    // their Slug textures (created with the first fill)
  std::uint64_t fillVersion_{0};
  std::uint64_t fillGeneration_{0};
  std::optional<ImageAtlas> atlas_;
  std::vector<ImageTexture> imageTextures_;  // indexed by material - kFirstImageMaterial
  std::vector<std::size_t> freeImageTextures_;
  std::vector<std::size_t> atlasTextures_;   // atlas page -> imageTextures_ index
  SlotMap<ImageSlot, ImageId> images_;
  ContentVersions contentVersions_;          // images whose pixels changed since they were added
  SlotMap<Material> materials_;              // by MaterialHandle::id - 1
  MaterialHandle missingMaterial_;           // made when it is first needed
  bool unknownMaterialReported_{false};
  std::vector<std::pair<MaterialHandle, bgfx::ProgramHandle>> pendingMaterialReleases_;  // as pendingReleases_
  std::vector<ImageSlot> pendingReleases_;   // removed this frame, released after submit
  RenderStats stats_;
  ColorBlending blending_;  // fixed at start: images and canvases are made for it
  bool partial_{true};      // partial redraws
  bool debugDamage_{false};
  // Resource work (uploads, releases) queued for the next bgfx::frame(): such a frame is
  // not skipped, so bgfx's command buffer does not fill up.
  bool gpuWorkQueued_{true};
  std::uint64_t frameNumber_{0};
  std::vector<const char*> warned_;  // what warnOnce() has said
};

struct WindowRendererConfig {
  ColorBlending blending{kDefaultColorBlending};
};

class WindowRenderer final : public BgfxRenderer {
 public:
  INJECT(WindowRenderer(IWindow* window, WindowRendererConfig* config)) : BgfxRenderer(false, config->blending) {
    const bgfx::RendererType::Enum named = rendererFromEnvironment();
    // Calling renderFrame() before init() keeps bgfx single-threaded (no render thread).
    bgfx::renderFrame();

    Surface main;
    main.kind = SurfaceKind::Window;
    main.window = window;
    main.size = clamp(window->framebufferSize());
    // Known before the first frame: images are loaded for the scale they are drawn at.
    main.contentScale = window->contentScale() > 0.0F ? window->contentScale() : 1.0F;
    const NativeWindowHandle handle = window->nativeHandle();

    bgfx::Init init;
    init.callback = &bgfx_.callbacks;
    init.type = named != bgfx::RendererType::Count ? named : kPreferredRenderer;
    init.fallback = named == bgfx::RendererType::Count;
    init.reset = resetFlags(handle.kind);
    // For all windows: a program's are of one kind.
    init.platformData.type = handle.kind == NativeWindowKind::Wayland ? bgfx::NativeWindowHandleType::Wayland
                                                                      : bgfx::NativeWindowHandleType::Default;
    init.swapChain.nwh = handle.window;
    init.swapChain.ndt = handle.display;
    init.swapChain.width = static_cast<std::uint32_t>(main.size.width);
    init.swapChain.height = static_cast<std::uint32_t>(main.size.height);

    // A backend asked for by name is that one or an error: with another one, whoever tests it
    // would not notice. bgfx also takes another one, without `fallback`, for a backend it was
    // built without.
    const bool started = bgfx::init(init);
    if (started && named != bgfx::RendererType::Count && bgfx::getRendererType() != named) {
      bgfx::shutdown();
      throw std::runtime_error(std::string{"PLUM_BGFX_RENDERER: this build of bgfx has no "} + bgfx::getRendererName(named));
    }
    if (!started) {
      throw std::runtime_error(named == bgfx::RendererType::Count
                                   ? "bgfx::init failed"
                                   : std::string{"PLUM_BGFX_RENDERER: bgfx cannot start "} + bgfx::getRendererName(named));
    }
    bgfx_.running = true;
    detail::say(MessageLevel::Info, "renderer", "bgfx backend %s",
                bgfx::getRendererName(bgfx::getRendererType()));
    start(std::move(main), {.first = 0, .count = static_cast<std::uint16_t>(bgfx::getCaps()->limits.maxViews)}, {});
  }
};

class EmbeddedRenderer final : public BgfxRenderer, public IEmbeddedRenderer {
 public:
  INJECT(EmbeddedRenderer(EmbeddedRendererConfig* config)) : BgfxRenderer(true, config->blending) {
    if (bgfx::getInternalData()->caps == nullptr) {
      throw std::runtime_error("embedded renderer: the program has to call bgfx::init first");
    }
    Surface main;
    main.kind = SurfaceKind::Host;
    main.swapChain.idx = config->frameBuffer;
    hostSrgb_ = config->srgbFrameBuffer;
    main.contentScale = config->contentScale > 0.0F ? config->contentScale : 1.0F;
    start(std::move(main), config->views, config->textureViews);
  }
  EmbeddedRenderer(const EmbeddedRenderer&) = delete;
  EmbeddedRenderer& operator=(const EmbeddedRenderer&) = delete;
  ~EmbeddedRenderer() override {
    resetViews(views_.range);
    resetViews(textureViews_.range);
  }

  void setViews(ViewRange views, ViewRange textureViews) override {
    resetViews(views_.range);  // they may become the host's
    resetViews(textureViews_.range);
    views_.range = views;
    textureViews_.range = textureViews;
  }
  void setFrameBuffer(std::uint16_t frameBuffer) override { surfaces_[indexOf(kMainSurface)].swapChain.idx = frameBuffer; }
  [[nodiscard]] std::uint16_t textureHandle(ImageId image) const override {
    const ImageSlot* slot = images().find(image);
    return slot != nullptr && slot->surface ? textureOf(*slot).idx : kNoHandle;
  }
};

}  // namespace

fruit::Component<fruit::Required<IWindow>, IRenderer> getRendererComponent() {
  return fruit::createComponent().install(getRendererComponentWith, kDefaultColorBlending);
}

fruit::Component<fruit::Required<IWindow>, IRenderer> getRendererComponentWith(ColorBlending blending) {
  if (blending == ColorBlending::Linear) {
    return fruit::createComponent()
        .registerProvider([] { return WindowRendererConfig{.blending = ColorBlending::Linear}; })
        .bind<IRenderer, WindowRenderer>();
  }
  return fruit::createComponent()
      .registerProvider([] { return WindowRendererConfig{.blending = ColorBlending::Srgb}; })
      .bind<IRenderer, WindowRenderer>();
}

fruit::Component<fruit::Required<EmbeddedRendererConfig>, IRenderer, IEmbeddedRenderer> getEmbeddedRendererComponent() {
  return fruit::createComponent().bind<IRenderer, EmbeddedRenderer>().bind<IEmbeddedRenderer, EmbeddedRenderer>();
}

}  // namespace plum
