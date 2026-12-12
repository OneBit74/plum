#include <algorithm>
#include <cstdint>
#include <stdexcept>

#include <bgfx/bgfx.h>

#include "engine/core/profiling.hpp"
#include "engine/render/renderer_component.hpp"

namespace engine {
namespace {

constexpr bgfx::ViewId kMainView = 0;
constexpr std::uint32_t kResetFlags = BGFX_RESET_VSYNC;
constexpr std::uint32_t kClearColor = 0x1e1e2eff;  // RGBA

class BgfxRenderer final : public IRenderer {
 public:
  INJECT(BgfxRenderer(IWindow* window)) {
    // Calling renderFrame() before init() keeps bgfx single-threaded (no render thread).
    bgfx::renderFrame();

    size_ = clamp(window->framebufferSize());
    const NativeWindowHandle handle = window->nativeHandle();

    bgfx::Init init;
    init.type = bgfx::RendererType::Count;  // pick the best backend for this platform
    init.reset = kResetFlags;
    init.swapChain.nwh = handle.window;
    init.swapChain.ndt = handle.display;
    init.swapChain.width = static_cast<std::uint32_t>(size_.width);
    init.swapChain.height = static_cast<std::uint32_t>(size_.height);

    if (!bgfx::init(init)) {
      throw std::runtime_error("bgfx::init failed");
    }
    bgfx::setViewClear(kMainView, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, kClearColor, 1.0F, 0);
  }

  BgfxRenderer(const BgfxRenderer&) = delete;
  BgfxRenderer& operator=(const BgfxRenderer&) = delete;

  ~BgfxRenderer() override { bgfx::shutdown(); }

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
    bgfx::setViewRect(kMainView, 0, 0, static_cast<std::uint16_t>(size_.width),
                      static_cast<std::uint16_t>(size_.height));
    bgfx::touch(kMainView);  // makes sure the view is cleared even with no draw calls
  }

  void endFrame() override {
    ENGINE_ZONE_SCOPED;
    bgfx::frame();
  }

 private:
  // A minimized window reports 0x0, which bgfx cannot resize to.
  static FramebufferSize clamp(FramebufferSize size) {
    return {std::max(size.width, 1), std::max(size.height, 1)};
  }

  FramebufferSize size_{};
};

}  // namespace

fruit::Component<fruit::Required<IWindow>, IRenderer> getRendererComponent() {
  return fruit::createComponent().bind<IRenderer, BgfxRenderer>();
}

}  // namespace engine
