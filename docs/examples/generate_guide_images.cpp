// Renders every example of guide_examples.cpp in a hidden window, writes docs/images/<name>.png
// (cropped to what the example drew) and copies each example's code into its block in
// docs/GUIDE.md. Needs a GPU, like the sandbox; run it by hand:
//
//   ./build/debug/docs/examples/guide_images [path/to/GUIDE.md]
//
// The pictures are in physical pixels (2x on a Retina screen); the guide shows them at their
// logical size.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <optional>
#include <sstream>
#include <string>

#include <flecs.h>
#include <fruit/fruit.h>
#include <zlib.h>

#include "engine/assets/font_cache.hpp"
#include "engine/assets/image_cache.hpp"
#include "engine/ecs/animation.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/text_field.hpp"
#include "engine/ecs/theme.hpp"
#include "engine/ecs/widgets.hpp"
#include "engine/platform/window_component.hpp"
#include "engine/render/image_data.hpp"
#include "engine/render/renderer_component.hpp"
#include "guide_examples.hpp"
#include "guide_snippets.hpp"

namespace {

using namespace engine;

constexpr float kMargin = 32.0F;  // around what an example drew: room for shadows

fruit::Component<IRenderer, IWindow, IImageCache, IFontCache> getComponent() {
  return fruit::createComponent()
      .registerProvider([] { return WindowConfig{.title = "guide images", .width = 960, .height = 640, .visible = false}; })
      .registerProvider([] { return AssetConfig{.root = ENGINE_GUIDE_ASSETS_DIR}; })
      .install(getWindowComponent)
      .install(getRendererComponent)
      .install(getImageCacheComponent)
      .install(getFontCacheComponent);
}

std::string readFile(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream text;
  text << in.rdbuf();
  return text.str();
}

// The logical rectangle (min, max) the root's children cover: the example's window (or
// row) and anything attached to the root, like a dropdown's popup. Content scrolled out of
// a list does not count.
std::pair<glm::vec2, glm::vec2> drawnBounds(flecs::entity root) {
  glm::vec2 lo{std::numeric_limits<float>::max()};
  glm::vec2 hi{std::numeric_limits<float>::lowest()};
  root.children([&](flecs::entity top) {
    const LayoutRect* rect = top.try_get<LayoutRect>();
    const WorldTransform2D* placement = top.try_get<WorldTransform2D>();
    if (rect == nullptr || placement == nullptr || top.has<Hidden>()) {
      return;
    }
    for (const glm::vec2 corner : {glm::vec2{0.0F}, glm::vec2{rect->size.x, 0.0F}, rect->size, glm::vec2{0.0F, rect->size.y}}) {
      const glm::vec2 p{placement->matrix * glm::vec3{corner, 1.0F}};
      lo = glm::min(lo, p);
      hi = glm::max(hi, p);
    }
  });
  return {lo, hi};
}

// A compressed PNG (RGB, the screenshot is opaque): each row with the PNG filter that
// gives the smallest sum of bytes (a common heuristic), then zlib at its best level.
bool writePng(const std::filesystem::path& path, std::uint32_t width, std::uint32_t height,
              const std::vector<std::uint8_t>& rgba) {
  const std::size_t stride = std::size_t{width} * 3;
  std::vector<std::uint8_t> rgb(stride * height);
  for (std::size_t i = 0, n = std::size_t{width} * height; i < n; ++i) {
    std::copy_n(&rgba[i * 4], 3, &rgb[i * 3]);
  }
  std::vector<std::uint8_t> filtered;
  filtered.reserve((stride + 1) * height);
  std::vector<std::uint8_t> candidate(stride);
  std::vector<std::uint8_t> best(stride);
  for (std::uint32_t y = 0; y < height; ++y) {
    const std::uint8_t* row = &rgb[y * stride];
    const std::uint8_t* above = y > 0 ? &rgb[(y - 1) * stride] : nullptr;
    long bestScore = -1;
    std::uint8_t bestFilter = 0;
    for (std::uint8_t filter = 0; filter < 5; ++filter) {
      long score = 0;
      for (std::size_t x = 0; x < stride; ++x) {
        const int a = x >= 3 ? row[x - 3] : 0;                        // left
        const int b = above != nullptr ? above[x] : 0;                // up
        const int c = x >= 3 && above != nullptr ? above[x - 3] : 0;  // up-left
        int predicted = 0;
        switch (filter) {
          case 1: predicted = a; break;
          case 2: predicted = b; break;
          case 3: predicted = (a + b) / 2; break;
          case 4: {
            const int p = a + b - c;
            const int pa = std::abs(p - a);
            const int pb = std::abs(p - b);
            const int pc = std::abs(p - c);
            predicted = pa <= pb && pa <= pc ? a : (pb <= pc ? b : c);
            break;
          }
          default: break;
        }
        candidate[x] = static_cast<std::uint8_t>(row[x] - predicted);
        score += candidate[x] < 128 ? candidate[x] : 256 - candidate[x];
      }
      if (bestScore < 0 || score < bestScore) {
        bestScore = score;
        bestFilter = filter;
        best.swap(candidate);
      }
    }
    filtered.push_back(bestFilter);
    filtered.insert(filtered.end(), best.begin(), best.end());
  }
  uLongf compressedSize = compressBound(static_cast<uLong>(filtered.size()));
  std::vector<std::uint8_t> compressed(compressedSize);
  if (compress2(compressed.data(), &compressedSize, filtered.data(), static_cast<uLong>(filtered.size()), 9) != Z_OK) {
    return false;
  }
  compressed.resize(compressedSize);

  std::ofstream out(path, std::ios::binary);
  const auto u32 = [&](std::uint32_t v) {
    const char bytes[4] = {static_cast<char>(v >> 24), static_cast<char>(v >> 16), static_cast<char>(v >> 8),
                           static_cast<char>(v)};
    out.write(bytes, 4);
  };
  const auto chunk = [&](const char* type, const std::vector<std::uint8_t>& data) {
    u32(static_cast<std::uint32_t>(data.size()));
    out.write(type, 4);
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    uLong crc = crc32(0, reinterpret_cast<const Bytef*>(type), 4);
    crc = crc32(crc, data.data(), static_cast<uInt>(data.size()));
    u32(static_cast<std::uint32_t>(crc));
  };
  out.write("\x89PNG\r\n\x1a\n", 8);
  std::vector<std::uint8_t> header(13);
  for (int i = 0; i < 4; ++i) {
    header[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(width >> (24 - (8 * i)));
    header[static_cast<std::size_t>(4 + i)] = static_cast<std::uint8_t>(height >> (24 - (8 * i)));
  }
  header[8] = 8;  // bits per channel
  header[9] = 2;  // RGB
  chunk("IHDR", header);
  chunk("IDAT", compressed);
  chunk("IEND", {});
  return static_cast<bool>(out);
}

// Renders one example; returns its picture's logical width (0 on failure).
int render(const guide::Example& example, IWindow& window, IRenderer& renderer, IImageCache& images,
           IFontCache& fonts, const std::filesystem::path& file) {
  flecs::world world;
  registerSceneComponents(world);
  registerImageAssets(world, images);
  registerFontAssets(world, fonts, "fonts/Inter-Regular.ttf");
  registerInteractionComponents(world);
  registerLayoutComponents(world);
  registerFocusComponents(world);
  registerTextFieldComponents(world, nullptr);
  registerScrollComponents(world);
  registerWidgetComponents(world);
  registerAnimationComponents(world);
  const flecs::entity root = world.entity().set<Transform2D>({.position = {kMargin, kMargin}});
  const flecs::entity layoutRoot = example.build(root);

  PointerInteraction pointer;
  std::optional<Screenshot> shot;
  // A few frames for widgets to set up and lay out their parts, then the capture, which
  // arrives a frame or two later.
  for (int frame = 0; frame < 30 && !shot; ++frame) {
    window.pollEvents();
    renderer.beginFrame(window.framebufferSize(), window.contentScale());
    updateAnimations(world, 42.0F);  // a fixed time: live labels show "42 s" in every run
    updateLayout(layoutRoot, glm::vec2{0.0F}, renderer);
    updateWidgets(world, renderer);
    updateWorldTransforms(root);
    pointer.update(root, PointerState{});
    updateTextFields(world, pointer, PointerState{}, 0.0F, renderer);
    submitDrawables(root, renderer);
    if (frame == 4) {
      renderer.requestScreenshot([&shot](const Screenshot& s) { shot = s; });
    }
    renderer.endFrame();
  }
  if (!shot) {
    std::fprintf(stderr, "guide_images: %s: no screenshot arrived\n", example.name.c_str());
    return 0;
  }

  const auto [lo, hi] = drawnBounds(root);
  const float scale = renderer.contentScale() > 0.0F ? renderer.contentScale() : 1.0F;
  const auto clampX = [&](float v) { return static_cast<std::uint32_t>(std::clamp(v, 0.0F, static_cast<float>(shot->width))); };
  const auto clampY = [&](float v) { return static_cast<std::uint32_t>(std::clamp(v, 0.0F, static_cast<float>(shot->height))); };
  const std::uint32_t x0 = clampX(std::floor((lo.x - kMargin) * scale));
  const std::uint32_t y0 = clampY(std::floor((lo.y - kMargin) * scale));
  const std::uint32_t x1 = clampX(std::ceil((hi.x + kMargin) * scale));
  const std::uint32_t y1 = clampY(std::ceil((hi.y + kMargin) * scale));
  if (x1 <= x0 || y1 <= y0) {
    std::fprintf(stderr, "guide_images: %s: nothing drawn\n", example.name.c_str());
    return 0;
  }
  std::vector<std::uint8_t> cropped;
  cropped.reserve(std::size_t{x1 - x0} * (y1 - y0) * 4);
  for (std::uint32_t y = y0; y < y1; ++y) {
    const auto row = shot->rgba.begin() + static_cast<std::ptrdiff_t>((std::size_t{y} * shot->width + x0) * 4);
    cropped.insert(cropped.end(), row, row + static_cast<std::ptrdiff_t>(std::size_t{x1 - x0} * 4));
  }
  if (!writePng(file, x1 - x0, y1 - y0, cropped)) {
    std::fprintf(stderr, "guide_images: cannot write %s\n", file.string().c_str());
    return 0;
  }
  const int width = static_cast<int>(std::lround(static_cast<float>(x1 - x0) / scale));
  std::printf("guide_images: %s (%u x %u px, shown %d px wide)\n", file.string().c_str(), x1 - x0, y1 - y0, width);
  return width;
}

}  // namespace

int main(int argc, char** argv) {
  try {
    const std::filesystem::path guidePath = argc > 1 ? argv[1] : ENGINE_GUIDE_PATH;
    const std::filesystem::path imagesDir = guidePath.parent_path() / "images";
    std::filesystem::create_directories(imagesDir);
    const std::map<std::string, std::string> snippets = guide::extractSnippets(readFile(ENGINE_GUIDE_EXAMPLES_SOURCE));

    fruit::Injector<IRenderer, IWindow, IImageCache, IFontCache> injector(getComponent);
    std::map<std::string, guide::BlockContent> content;
    bool ok = true;
    for (const guide::Example& example : guide::examples()) {
      const auto snippet = snippets.find(example.name);
      if (snippet == snippets.end()) {
        std::fprintf(stderr, "guide_images: %s has no guide:begin marker\n", example.name.c_str());
        ok = false;
        continue;
      }
      const int width = render(example, *injector.get<IWindow*>(), *injector.get<IRenderer*>(),
                               *injector.get<IImageCache*>(), *injector.get<IFontCache*>(),
                               imagesDir / (example.name + ".png"));
      ok = ok && width > 0;
      content[example.name] = {.code = snippet->second, .title = example.title, .width = width};
    }
    const std::string guide = readFile(guidePath);
    const std::string updated = guide::updateGuide(guide, content);
    if (updated != guide) {
      std::ofstream(guidePath, std::ios::binary) << updated;
      std::printf("guide_images: updated %s\n", guidePath.string().c_str());
    }
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
  } catch (const std::exception& error) {
    std::fprintf(stderr, "guide_images: %s\n", error.what());
    return EXIT_FAILURE;
  }
}
