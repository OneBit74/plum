// SPDX-License-Identifier: MIT-0
// The clip of the Inspector in README.md: a music library runs, one of its cards is changed in
// the Inspector, the change is given to the template and saved to its file. Everything on
// screen is the real UI, driven by the pointer and keys as a person would; every step checks
// what came of it, and the program fails if it is not what the caption says.
//
// Writes the frames, raw RGB one after the other, to the file it is given. Run it through
// tools/inspector-clip.sh, where that is a pipe to ffmpeg, which makes the films. Needs a
// GPU and a build with dev tools. Time is counted in frames, so every run is the same.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <flecs.h>
#include <fruit/fruit.h>
#include <glm/glm.hpp>

#include "plum/assets/font_cache.hpp"
#include "plum/assets/image_cache.hpp"
#include "plum/dev/dev_mode.hpp"
#include "plum/dev/inspector_parts.hpp"
#include "plum/dev/template_files.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/table_view.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/platform/window_component.hpp"
#include "plum/render/renderer_component.hpp"
#include "plum/render/stroke.hpp"

#include "guide_examples.hpp"

namespace {

using namespace plum;

constexpr int kFramesPerSecond = 30;
constexpr glm::ivec2 kFilm{1920, 1080};    // pixels written
constexpr glm::vec2 kPage{1600, 900};      // the program's window, logical pixels
constexpr float kDensity = 2.0F;           // physical pixels per logical one, on every screen
constexpr glm::vec2 kView{1280, 720};      // what captions and the pointer are measured in
constexpr float kLibraryLeft = 824.0F;     // beside the Inspector, which opens at (40, 40)
constexpr glm::vec4 kInk{0.96F, 0.96F, 0.98F, 1.0F};

fruit::Component<IRenderer, IWindow, IImageCache, IFontCache> getComponent() {
  return fruit::createComponent()
      .registerProvider([] { return WindowConfig{.title = "Inspector clip", .width = 1600, .height = 900, .visible = false}; })
      .registerProvider([] { return AssetConfig{.root = PLUM_GUIDE_ASSETS_DIR}; })
      .install(getWindowComponent)
      .install(getRendererComponent)
      .install(getImageCacheComponent)
      .install(getFontCacheComponent);
}

void check(bool ok, const std::string& what) {
  if (!ok) {
    throw std::runtime_error("this did not happen: " + what);
  }
}

std::string readText(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>{in}, {}};
}

std::vector<std::string> linesOf(const std::string& text) {
  std::vector<std::string> lines;
  std::istringstream in{text};
  for (std::string line; std::getline(in, line);) {
    lines.push_back(line);
  }
  return lines;
}

float eased(float t) { return t * t * (3.0F - (2.0F * t)); }

// The part of the page the film shows.
struct Camera {
  glm::vec2 center{kPage * 0.5F};
  float width{kPage.x};
};

// A folder that goes with the program: the clip saves here, never into the source tree.
class TemporaryFolder {
 public:
  TemporaryFolder() : path_{std::filesystem::temp_directory_path() / ("plum-clip-" + std::to_string(std::random_device{}()))} {
    std::filesystem::create_directories(path_);
  }
  ~TemporaryFolder() {
    std::error_code ignored;
    std::filesystem::remove_all(path_, ignored);
  }
  TemporaryFolder(const TemporaryFolder&) = delete;
  TemporaryFolder& operator=(const TemporaryFolder&) = delete;
  TemporaryFolder(TemporaryFolder&&) = delete;
  TemporaryFolder& operator=(TemporaryFolder&&) = delete;
  [[nodiscard]] const std::filesystem::path& path() const { return path_; }

 private:
  std::filesystem::path path_;
};

// Runs the program frame by frame, films it and moves its pointer.
class Film {
 public:
  Film(std::FILE* out, IWindow& window, IRenderer& renderer, UiSystem& ui, flecs::entity root, FontHandle text, FontHandle code)
      : out_{out}, window_{&window}, renderer_{&renderer}, ui_{&ui}, root_{root}, text_{std::move(text)}, code_{std::move(code)} {}

  // Frames that are not filmed: widgets make and place their parts.
  void prepare(int frames) {
    filming_ = false;
    for (int i = 0; i < frames; ++i) {
      frame();
    }
    filming_ = true;
  }
  void wait(float seconds) {
    for (int i = framesIn(seconds); i > 0; --i) {
      frame();
    }
  }
  // Ends the shot at this second of the film.
  void until(float second) {
    if (shown_ > framesIn(second)) {
      std::fprintf(stderr, "inspector_clip: at %.1f s, %.1f planned\n", static_cast<double>(shown_) / kFramesPerSecond, static_cast<double>(second));
    }
    while (shown_ < framesIn(second)) {
      frame();
    }
  }
  void caption(std::string text) {
    caption_ = std::move(text);
    captionSince_ = shown_;
  }
  void look(Camera at, float seconds) {
    from_ = camera_;
    to_ = at;
    lookFrames_ = framesIn(seconds);
    looked_ = 0;
  }
  void startAt(Camera at) { camera_ = at; }
  // Moves the pointer, to where the target is by then.
  void moveTo(const std::function<glm::vec2()>& target, float seconds) {
    const glm::vec2 start = pointer_;
    const int count = std::max(framesIn(seconds), 1);
    for (int i = 1; i <= count; ++i) {
      pointer_ = glm::mix(start, target(), eased(static_cast<float>(i) / static_cast<float>(count)));
      frame();
    }
  }
  void moveTo(glm::vec2 target, float seconds) {
    moveTo([target] { return target; }, seconds);
  }
  void moveTo(flecs::entity target, float seconds) {
    moveTo([target] { return middle(target); }, seconds);
  }
  void press() {
    down_ = true;
    frame();
    frame();
  }
  void release() {
    down_ = false;
    frame();
  }
  void click(flecs::entity target, float seconds = 0.6F) {
    check(target.is_valid() && target.is_alive(), "something to click is there");
    moveTo(target, seconds);
    wait(0.1F);
    press();
    wait(0.07F);
    release();
  }
  void drag(glm::vec2 to, float seconds) {
    press();
    moveTo(to, seconds);
    wait(0.15F);
    release();
  }
  void key(Key key) {
    events_ = {KeyEvent{.key = key, .action = KeyAction::Press}, KeyEvent{.key = key, .action = KeyAction::Release}};
    frame();
  }
  void wheel(float steps) {
    wheel_ = steps;
    frame();
  }
  void showPointer(bool shown) { pointerShown_ = shown; }
  // Something drawn over the page, in the view's coordinates.
  void overlay(std::function<void(Film&)> draw) {
    overlay_ = std::move(draw);
    overlaySince_ = shown_;
  }

  [[nodiscard]] static glm::vec2 middle(flecs::entity entity) {
    const LayoutRect* rect = entity.try_get<LayoutRect>();
    const glm::vec2 inside = rect != nullptr ? rect->size * 0.5F : glm::vec2{0.0F};
    return glm::vec2{entity.get<WorldTransform2D>().matrix * glm::vec3{inside, 1.0F}};
  }

  void box(glm::vec2 min, glm::vec2 size, glm::vec4 color, float radius, float blur = 0.0F) {
    color.a *= opacity_;
    renderer_->drawBox({.center = min + (size * 0.5F), .size = size, .color = color, .layer = kTop, .z = z_++, .stack = kStack, .transform = toPage_, .cornerRadii = CornerRadii{radius}, .blur = blur});
  }
  void write(std::string_view text, glm::vec2 baseline, float size, glm::vec4 color, bool code = false) {
    color.a *= opacity_;
    renderer_->drawText({.font = (code ? code_ : text_).id(), .utf8 = text, .position = baseline, .size = size, .color = color, .layer = kTop, .z = z_++, .stack = kStack, .transform = toPage_});
  }
  [[nodiscard]] float widthOf(std::string_view text, float size) const { return text_.font()->shape(text)->width * size; }

  // Until the GPU has delivered every frame.
  void finish() {
    filming_ = false;
    for (int i = 0; i < 20 && written_ < shown_; ++i) {
      frame();
    }
    check(written_ == shown_, "every frame arrived");
  }

 private:
  static constexpr std::uint8_t kTop = 255;       // the Inspector's layer too, and
  static constexpr std::uint16_t kStack = 0xFFFF;  // over everything in it

  static int framesIn(float seconds) { return static_cast<int>(std::lround(seconds * kFramesPerSecond)); }

  void frame() {
    if (looked_ < lookFrames_) {
      const float t = eased(static_cast<float>(++looked_) / static_cast<float>(lookFrames_));
      camera_ = {.center = glm::mix(from_.center, to_.center, t), .width = glm::mix(from_.width, to_.width, t)};
    }
    window_->pollEvents();
    PointerState pointer{.position = pointer_, .primaryDown = down_, .inside = true};
    pointer.wheel.y = std::exchange(wheel_, 0.0F);
    const std::vector<InputEvent> events = std::exchange(events_, {});
    const glm::ivec2 pixels{kPage * kDensity};
    renderer_->beginFrame({.width = pixels.x, .height = pixels.y}, kDensity);
    renderer_->drawBox({.center = kPage * 0.5F, .size = kPage, .cornerColors = std::array<glm::vec4, 4>{kDesk, kDesk, kDeskBelow, kDeskBelow}});
    ui_->update(root_, {.pointer = pointer, .events = events, .seconds = static_cast<double>(++frames_) / kFramesPerSecond}, *renderer_);
    ui_->draw(root_, *renderer_);
    drawOver();
    if (filming_) {
      ++shown_;
      renderer_->requestScreenshot([this, camera = camera_](const Screenshot& shot) { writeFrame(shot, camera); });
    }
    renderer_->endFrame();
  }

  void drawOver() {
    const float scale = camera_.width / kView.x;
    const glm::vec2 corner = camera_.center - (glm::vec2{camera_.width, camera_.width * kView.y / kView.x} * 0.5F);
    toPage_ = glm::mat3{scale, 0, 0, 0, scale, 0, corner.x, corner.y, 1};
    z_ = 1.0F;
    const auto fadedIn = [this](int since) { return std::clamp(static_cast<float>(shown_ - since) / 8.0F, 0.0F, 1.0F); };
    if (overlay_) {
      opacity_ = fadedIn(overlaySince_);
      overlay_(*this);
    }
    opacity_ = fadedIn(captionSince_);
    if (!caption_.empty()) {
      constexpr float kSize = 26.0F;
      const float width = widthOf(caption_, kSize) + 48.0F;
      const glm::vec2 min{(kView.x - width) * 0.5F, kView.y - 78.0F};
      box(min, {width, 50.0F}, {0.04F, 0.03F, 0.08F, 0.92F}, 25.0F);
      write(caption_, min + glm::vec2{24.0F, 34.0F}, kSize, kInk);
    }
    opacity_ = 1.0F;
    if (pointerShown_) {
      drawPointer(scale);
    }
  }

  void drawPointer(float scale) {
    arrow_ = {};
    arrow_.moveTo({0, 0}).lineTo({0, 17}).lineTo({4, 13.4F}).lineTo({6.7F, 19.4F}).lineTo({9.4F, 18.2F}).lineTo({6.8F, 12.4F}).lineTo({12, 12}).close();
    const float size = scale * (down_ ? 1.25F : 1.4F);
    const glm::mat3 place{size, 0, 0, 0, size, 0, pointer_.x, pointer_.y, 1};
    if (down_) {
      const float radius = 13.0F * scale;
      renderer_->drawBox({.center = pointer_, .size = glm::vec2{radius * 2.0F}, .color = {1, 1, 1, 0.35F}, .layer = kTop, .z = z_++, .stack = kStack, .cornerRadii = CornerRadii{radius}});
    }
    renderer_->drawPath({.path = &arrow_, .fill = glm::vec4{0.05F, 0.05F, 0.07F, 1}, .stroke = Stroke{.width = 2.4F, .color = {1, 1, 1, 1}}, .transform = place, .layer = kTop, .z = z_++, .stack = kStack});
    renderer_->drawPath({.path = &arrow_, .fill = glm::vec4{0.05F, 0.05F, 0.07F, 1}, .transform = place, .layer = kTop, .z = z_++, .stack = kStack});
  }

  // The camera's part of the page, scaled to the film: four samples for each of its pixels.
  void writeFrame(const Screenshot& shot, const Camera& camera) {
    const glm::vec2 source{static_cast<float>(shot.width), static_cast<float>(shot.height)};
    const float perPixel = camera.width / static_cast<float>(kFilm.x) * source.x / kPage.x;
    const glm::vec2 corner = (camera.center * source / kPage) - (glm::vec2{kFilm} * perPixel * 0.5F);
    std::vector<std::uint8_t> film(static_cast<std::size_t>(kFilm.x) * static_cast<std::size_t>(kFilm.y) * 3);
    struct Sample {
      std::size_t at[2];
      float weight;
    };
    const auto samples = [&](int count, float start, std::uint32_t size) {
      std::vector<Sample> made;
      made.reserve(static_cast<std::size_t>(count) * 2);
      for (int i = 0; i < count * 2; ++i) {
        const float at = std::clamp(start + ((static_cast<float>(i) + 0.5F) * 0.5F * perPixel) - 0.5F, 0.0F, static_cast<float>(size - 1));
        const auto low = static_cast<std::size_t>(at);
        made.push_back({.at = {low, std::min<std::size_t>(low + 1, size - 1)}, .weight = at - static_cast<float>(low)});
      }
      return made;
    };
    const std::vector<Sample> across = samples(kFilm.x, corner.x, shot.width);
    const std::vector<Sample> down = samples(kFilm.y, corner.y, shot.height);
    const std::uint8_t* rgba = shot.rgba.data();
    const std::size_t stride = std::size_t{shot.width} * 4;
    std::uint8_t* out = film.data();
    for (std::size_t y = 0; y < down.size(); y += 2) {
      for (std::size_t x = 0; x < across.size(); x += 2) {
        float sum[3] = {0, 0, 0};
        for (std::size_t sy = y; sy < y + 2; ++sy) {
          const std::uint8_t* rows[2] = {rgba + (down[sy].at[0] * stride), rgba + (down[sy].at[1] * stride)};
          const float v = down[sy].weight;
          for (std::size_t sx = x; sx < x + 2; ++sx) {
            const std::size_t left = across[sx].at[0] * 4;
            const std::size_t right = across[sx].at[1] * 4;
            const float u = across[sx].weight;
            for (std::size_t c = 0; c < 3; ++c) {
              const float above = (static_cast<float>(rows[0][left + c]) * (1 - u)) + (static_cast<float>(rows[0][right + c]) * u);
              const float below = (static_cast<float>(rows[1][left + c]) * (1 - u)) + (static_cast<float>(rows[1][right + c]) * u);
              sum[c] += (above * (1 - v)) + (below * v);
            }
          }
        }
        for (const float c : sum) {
          *out++ = static_cast<std::uint8_t>(std::lround(c * 0.25F));
        }
      }
    }
    check(std::fwrite(film.data(), 1, film.size(), out_) == film.size(), "the frame was written");
    ++written_;
  }

  static constexpr glm::vec4 kDesk{0.23F, 0.13F, 0.33F, 1.0F};
  static constexpr glm::vec4 kDeskBelow{0.09F, 0.06F, 0.15F, 1.0F};

  std::FILE* out_;
  IWindow* window_;
  IRenderer* renderer_;
  UiSystem* ui_;
  flecs::entity root_;
  FontHandle text_;
  FontHandle code_;
  bool filming_{false};
  int frames_{0};   // of the program
  int shown_{0};    // of the film
  int written_{0};  // ... delivered by the GPU
  Camera camera_{}, from_{}, to_{};
  int lookFrames_{0};
  int looked_{0};
  glm::vec2 pointer_{1240.0F, 640.0F};
  bool down_{false};
  bool pointerShown_{true};
  float wheel_{0.0F};
  std::vector<InputEvent> events_;
  std::string caption_;
  int captionSince_{0};
  std::function<void(Film&)> overlay_;
  int overlaySince_{0};
  glm::mat3 toPage_{1.0F};
  float z_{1.0F};
  float opacity_{1.0F};
  Path arrow_;
};

// The Inspector's button with this text; invalid when it shows none.
flecs::entity inspectorButton(const UiSystem& ui, std::string_view label) {
  const flecs::entity window = dev::inspectorWindow(ui);
  flecs::entity found;
  window.world().each([&](flecs::entity entity, const TextVisual& text) {
    if (text.text != label || found.is_valid()) {
      return;
    }
    flecs::entity button;
    for (flecs::entity e = entity; e.is_valid() && e.id() != 0; e = e.parent()) {
      if (e.has<Hidden>()) {
        return;
      }
      if (!button.is_valid() && e.has<Button>()) {
        button = e;
      }
      if (e == window) {
        found = button;
        return;
      }
    }
  });
  check(found.is_valid(), "the Inspector shows a button " + std::string{label});
  return found;
}

// The colored square that opens a color's picker in the detail panel.
flecs::entity swatchOf(flecs::entity picker) {
  flecs::entity found;
  picker.parent().world().each([&](flecs::entity entity, const Tooltip& tip) {
    if (tip.text == "Pick a color" && entity.has<LayoutRect>()) {
      found = entity;
    }
  });
  check(found.is_valid(), "the color has a swatch");
  return found;
}

// Scrolls the detail panel until `target` is in sight.
void reveal(Film& film, flecs::entity target) {
  flecs::entity panel = target;
  while (panel.is_valid() && panel.id() != 0 && !panel.has<ScrollContainer>()) {
    panel = panel.parent();
  }
  check(panel.is_valid() && panel.id() != 0, "the detail panel scrolls");
  // How far it is above (negative) or below what the panel shows.
  const auto outside = [&] {
    const float from = Film::middle(target).y - Film::middle(panel).y;
    const float room = (panel.get<LayoutRect>().size.y * 0.5F) - 30.0F;
    return from - std::clamp(from, -room, room);
  };
  if (outside() != 0.0F) {
    film.moveTo(panel, 0.4F);
  }
  for (int i = 0; i < 90 && outside() != 0.0F; ++i) {
    film.wheel(outside() > 0.0F ? -0.5F : 0.5F);
  }
  film.wait(0.2F);
  check(outside() == 0.0F, "it scrolled into sight");
}

// The template's file as it is on the disk, the changed lines marked.
void showFile(Film& film, const std::vector<std::string>& lines, const std::vector<std::string>& before) {
  constexpr glm::vec2 kMin{330, 90};
  constexpr float kLine = 25.0F;
  constexpr std::size_t kShown = 16;
  const std::size_t count = std::min(lines.size(), kShown);
  const glm::vec2 size{900, (static_cast<float>(count) * kLine) + 70.0F};
  film.box(kMin + glm::vec2{0, 8}, size, {0, 0, 0, 0.6F}, 12.0F, 30.0F);
  film.box(kMin, size, {0.09F, 0.09F, 0.12F, 1.0F}, 12.0F);
  film.write("album_card.plum", kMin + glm::vec2{22, 32}, 18.0F, kInk);
  for (std::size_t i = 0; i < count; ++i) {
    const glm::vec2 at = kMin + glm::vec2{22, 66.0F + (static_cast<float>(i) * kLine)};
    const bool changed = std::ranges::find(before, lines[i]) == before.end();
    if (changed) {
      film.box(at - glm::vec2{12, 18}, {size.x - 20, kLine}, {0.16F, 0.42F, 0.27F, 1.0F}, 4.0F);
    }
    film.write(lines[i], at, 16.0F, changed ? kInk : glm::vec4{0.66F, 0.67F, 0.73F, 1.0F}, true);
  }
}

// "Apply" in the row of the list of changes that starts with `change`.
flecs::entity applyButton(const UiSystem& ui, std::string_view change) {
  flecs::entity found;
  const flecs::world world = dev::inspectorWindow(ui).world();
  world.each([&](flecs::entity entity, const TextVisual& text) {
    if (!text.text.starts_with(change)) {
      return;
    }
    entity.parent().children([&](flecs::entity beside) {
      beside.children([&](flecs::entity label) {
        if (const TextVisual* said = label.try_get<TextVisual>(); said != nullptr && said->text == "Apply") {
          found = beside;
        }
      });
    });
  });
  check(found.is_valid(), "the list of changes has " + std::string{change});
  return found;
}

struct Album {
  const char* title;
  const char* artist;
  glm::vec4 from;
  glm::vec4 to;
};

void addAlbums(flecs::entity main, std::vector<flecs::entity>& cards) {
  static const Album albums[] = {
      {"Nocturnes", "Fr\u00e9d\u00e9ric Chopin", {0.44F, 0.17F, 0.69F, 1}, {0.95F, 0.55F, 0.45F, 1}},
      {"La mer", "Claude Debussy", {0.05F, 0.35F, 0.60F, 1}, {0.35F, 0.85F, 0.80F, 1}},
      {"Gymnop\u00e9dies", "Erik Satie", {0.80F, 0.35F, 0.15F, 1}, {0.98F, 0.82F, 0.40F, 1}},
  };
  const flecs::entity row = spawn(main, LayoutContainer{.direction = LayoutDirection::Row, .gap = 12});
  const flecs::entity card = findTemplate(main.world(), "AlbumCard");
  check(card.is_valid(), "album_card.plum made a template");
  for (const Album& album : albums) {
    const flecs::entity made = instantiate(row, card);
    GradientVisual& cover = part(made, "cover").ensure<GradientVisual>();
    cover.from = album.from;
    cover.to = album.to;
    part(made, "cover").modified<GradientVisual>();
    part(made, "title").ensure<TextVisual>().text = album.title;
    part(made, "title").modified<TextVisual>();
    part(made, "artist").ensure<TextVisual>().text = album.artist;
    part(made, "artist").modified<TextVisual>();
    cards.push_back(made);
  }
}

void play(Film& film, flecs::world& world, UiSystem& ui, const std::vector<flecs::entity>& cards, const std::filesystem::path& file) {
  const std::string before = readText(file);
  film.startAt({.center = {1199, 292}, .width = 900});
  film.prepare(10);
  const flecs::entity card = cards[1];
  const auto width = [](flecs::entity e) { return e.get<LayoutRect>().size.x; };
  const auto color = [](flecs::entity e) { return e.get<BoxVisual>().color; };
  const float oldWidth = width(card);
  const glm::vec4 oldColor = color(card);
  const auto editor = [&](flecs::entity component, const char* field) {
    const flecs::entity found = dev::detailEditor(ui, component, field);
    check(found.is_valid(), std::string{"the detail panel shows "} + field);
    return found;
  };

  // 0 to 4 s: the program.
  film.caption("A music library, running");
  film.wait(1.0F);
  film.moveTo({1250, 430}, 0.8F);  // a song
  film.press();
  film.release();
  film.wait(0.1F);
  bool picked = false;
  world.each([&](const TableView& table) { picked = table.selection.keys == std::vector{itemKey(5)}; });
  check(picked, "another song is selected");
  film.until(3.2F);

  // The Inspector.
  film.caption("Press F12: the Inspector opens");
  film.look({}, 1.0F);
  film.key(Key::F12);
  film.wait(0.2F);
  check(dev::isEnabled(ui) && dev::selectMode(ui), "the Inspector opened");
  film.wait(1.4F);
  film.caption("Pick any element");
  film.moveTo(part(cards[0], "cover"), 0.8F);
  film.wait(0.2F);
  film.moveTo(part(cards[1], "title"), 0.5F);
  film.wait(0.2F);
  film.moveTo([&] { return Film::middle(card) + glm::vec2{0, (card.get<LayoutRect>().size.y * 0.5F) - 6.0F}; }, 0.4F);
  check(dev::hovered(ui) == card, "the card is outlined");
  film.wait(0.2F);
  film.press();
  film.release();
  film.wait(0.1F);
  check(dev::selected(ui) == card, "the card is selected");
  film.look({.center = {910, 380}, .width = 1130}, 1.0F);
  film.wait(0.9F);

  // Changing it.
  film.caption("Change it while the program runs");
  const auto handle = [&] { return dev::handlePosition(ui, dev::Handle::Right).value_or(glm::vec2{0}); };
  film.moveTo(handle, 0.6F);
  film.drag(handle() + glm::vec2{24, 0}, 0.8F);
  check(width(card) > oldWidth + 10 && width(cards[0]) == oldWidth, "the card got wider, and only this one");
  film.wait(0.3F);
  const flecs::entity colorPicker = editor(world.component<BoxVisual>(), "color");
  const flecs::entity swatch = swatchOf(colorPicker);
  reveal(film, swatch);
  film.click(swatch, 0.7F);
  film.wait(0.3F);
  const ColorPickerState picker = colorPicker.get<ColorPickerState>();
  reveal(film, picker.hueBar);
  const auto within = [](flecs::entity bar, glm::vec2 share) {
    return glm::vec2{bar.get<WorldTransform2D>().matrix * glm::vec3{bar.get<LayoutRect>().size * share, 1.0F}};
  };
  film.moveTo(within(picker.hueBar, {0.6F, 0.5F}), 0.5F);
  film.drag(within(picker.hueBar, {0.78F, 0.5F}), 0.5F);
  film.moveTo(picker.fieldMarker, 0.4F);
  film.drag(within(picker.field, {0.6F, 0.58F}), 0.8F);
  const float newWidth = width(card);
  const glm::vec4 newColor = color(card);
  check(newColor != oldColor && color(cards[0]) == oldColor, "the card changed its color, and only this one");
  film.wait(0.4F);

  // Undo and redo.
  film.caption("Undo and redo every step");
  const auto times = [&](const char* button, int count) {
    film.click(inspectorButton(ui, button), 0.5F);
    for (int i = 1; i < count; ++i) {
      film.wait(0.13F);
      film.press();
      film.release();
    }
    film.wait(0.3F);
  };
  times("Undo", 3);
  check(width(card) == oldWidth && color(card) == oldColor, "undo brought the old card back");
  times("Redo", 3);
  check(width(card) == newWidth && color(card) == newColor, "redo brought the new card back");

  // The template.
  film.caption("Apply it to the template: every card follows");
  const flecs::entity applyColor = applyButton(ui, "BoxVisual.color");
  reveal(film, applyColor);
  film.click(applyColor, 0.5F);
  film.wait(0.6F);
  const flecs::entity applyWidth = applyButton(ui, "LayoutItem.width");
  reveal(film, applyWidth);
  film.click(applyWidth, 0.5F);
  film.wait(0.1F);
  for (const flecs::entity each : cards) {
    check(width(each) == newWidth && color(each) == newColor, "every card follows");
  }
  film.wait(1.2F);

  film.caption("Save: the change is in your source file");
  film.look({.center = {590, 380}, .width = 1130}, 1.0F);
  film.click(inspectorButton(ui, "Edit template"), 0.7F);
  film.wait(0.4F);
  film.click(inspectorButton(ui, "Save"), 0.7F);
  film.wait(0.2F);
  const std::vector<std::string> lines = linesOf(readText(file));
  check(lines != linesOf(before) && !dev::hasUnsavedChanges(findTemplate(world, "AlbumCard")), "the file has the change");
  film.overlay([&lines, old = linesOf(before)](Film& f) { showFile(f, lines, old); });
  film.wait(3.2F);

  // The end.
  film.overlay({});
  film.caption("PLUM: a C++ UI library   github.com/OneBit74/plum");
  film.look({.center = {1199, 292}, .width = 900}, 1.0F);
  film.key(Key::F12);
  film.moveTo({1250, 640}, 1.0F);
  check(!dev::isEnabled(ui), "the Inspector closed");
  film.wait(1.2F);
}

}  // namespace

int main(int argc, char** argv) try {
  if (argc != 2) {
    std::fprintf(stderr, "usage: inspector_clip <file for the frames>\n");
    return EXIT_FAILURE;
  }
  const std::unique_ptr<std::FILE, int (*)(std::FILE*)> out{std::fopen(argv[1], "wb"), &std::fclose};
  if (out == nullptr) {
    throw std::runtime_error(std::string{"cannot write "} + argv[1]);
  }
  fruit::Injector<IRenderer, IWindow, IImageCache, IFontCache> injector(getComponent);
  IFontCache& fonts = *injector.get<IFontCache*>();
  const TemporaryFolder folder;
  const std::filesystem::path file = folder.path() / "album_card.plum";
  std::filesystem::copy_file(PLUM_CLIP_TEMPLATE, file);

  flecs::world world;
  UiSystem ui(world);
  registerImageAssets(world, *injector.get<IImageCache*>());
  registerFontAssets(world, fonts, "fonts/Inter-Regular.ttf");
  dev::install(ui);
  const std::string directory = folder.path().string();
  dev::watchTemplates(world, {.directory = directory, .files = {}});
  const flecs::entity root = world.entity().set<Transform2D>({.position = {0, 0}});
  std::vector<flecs::entity> cards;
  const flecs::entity library = guide::musicLibrary(root, {.size = {750, 680}, .details = false, .aboveSongs = [&](flecs::entity main) { addAlbums(main, cards); }});
  library.set<Transform2D>({.position = {kLibraryLeft, 40}});

  Film film{out.get(), *injector.get<IWindow*>(), *injector.get<IRenderer*>(), ui, root, fonts.load("fonts/Inter-SemiBold.ttf"), fonts.load("fonts/JetBrainsMonoNL-Regular.ttf")};
  play(film, world, ui, cards, file);
  film.finish();
  return EXIT_SUCCESS;
} catch (const std::exception& error) {
  std::fprintf(stderr, "inspector_clip: %s\n", error.what());
  return EXIT_FAILURE;
}
