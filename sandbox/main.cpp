#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>
#include <fruit/fruit.h>

#include "engine/app/application.hpp"
#include "engine/assets/font_cache.hpp"
#include "engine/assets/image_cache.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/text_field.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/render/affine2d.hpp"
#include "engine/platform/window_component.hpp"
#include "engine/render/renderer_component.hpp"
#include "engine/text/slug_font_data.hpp"
#include "engine/text/utf8.hpp"

namespace {

std::filesystem::path assetsDir() {
  const char* overridden = std::getenv("ENGINE_ASSETS_DIR");
  return overridden != nullptr ? overridden : ENGINE_SANDBOX_ASSETS_DIR;
}

// The composition root: the only place that knows which implementations are used.
fruit::Component<engine::Application, engine::IRenderer, engine::IWindow, engine::IClipboard,
                 engine::IImageCache, engine::IFontCache>
getRootComponent() {
  return fruit::createComponent()
      .registerProvider([] {
        return engine::WindowConfig{.title = "Engine sandbox", .width = 1280, .height = 720};
      })
      .registerProvider([] { return engine::AssetConfig{.root = assetsDir()}; })
      .install(engine::getWindowComponent)
      .install(engine::getRendererComponent)
      .install(engine::getImageCacheComponent)
      .install(engine::getFontCacheComponent);
}

// Overlapping translucent boxes on two layers, one of them rotating, to exercise
// premultiplied blending and (layer, z) ordering, plus text at several sizes.
// A soft disc of `size` pixels in a hue picked by `index`.
engine::ImageData makeDot(int index, std::uint32_t size) {
  const float hue = static_cast<float>(index % 64) / 64.0F * 6.2832F;
  const glm::vec3 color = 0.5F + (0.5F * glm::vec3{std::cos(hue), std::cos(hue - 2.094F),
                                                   std::cos(hue + 2.094F)});
  const float radius = static_cast<float>(size) / 2.0F;
  std::vector<std::uint8_t> pixels(std::size_t{size} * size * 4);
  for (std::uint32_t y = 0; y < size; ++y) {
    for (std::uint32_t x = 0; x < size; ++x) {
      const float d = glm::length(glm::vec2{x + 0.5F, y + 0.5F} - glm::vec2{radius});
      const float alpha = std::clamp(radius - d, 0.0F, 1.0F);
      std::uint8_t* p = &pixels[(std::size_t{y} * size + x) * 4];
      p[0] = static_cast<std::uint8_t>(color.r * 255.0F);
      p[1] = static_cast<std::uint8_t>(color.g * 255.0F);
      p[2] = static_cast<std::uint8_t>(color.b * 255.0F);
      p[3] = static_cast<std::uint8_t>(alpha * 255.0F);
    }
  }
  return engine::makeImage(size, size, pixels);
}

// 64 small generated icons (soft discs in different hues). They share one atlas page, so
// the whole grid draws in a single batch.
std::vector<engine::ImageHandle> makeDotIcons(engine::IImageCache& images) {
  std::vector<engine::ImageHandle> dots;
  for (int i = 0; i < 64; ++i) {
    dots.push_back(images.add(makeDot(i, 20)));
  }
  return dots;
}

// Every few frames one dot is removed and replaced by a new one of a random size (12 to
// 60 px), so atlas slots are freed and reused continuously (watch with ENGINE_DEBUG_ATLAS=1).
// Replacing a handle releases the old image (its atlas slot is freed after the frame).
void churnDots(engine::IImageCache& images, std::vector<engine::ImageHandle>& dots, int frame) {
  if (frame % 8 != 0) {
    return;
  }
  const auto i = static_cast<std::size_t>((frame / 8) * 37 % 64);
  const auto size = static_cast<std::uint32_t>(12 + ((frame / 8) * 13 % 49));
  dots[i] = images.add(makeDot(frame / 8, size));
}

void drawDotGrid(engine::IRenderer& renderer, const std::vector<engine::ImageHandle>& dots,
                 engine::FontId font, float seconds) {
  for (std::size_t i = 0; i < dots.size(); ++i) {
    const float column = static_cast<float>(i % 16);
    const float row = static_cast<float>(i / 16);
    const float pulse = 1.0F + (0.25F * std::sin(seconds * 2.0F + column * 0.4F + row));
    renderer.drawImage({.image = dots[i].id(),
                        .center = {660.0F + (column * 24.0F), 40.0F + (row * 24.0F)},
                        .size = glm::vec2{18.0F * pulse}, .z = 20.0F});
  }
  const engine::RenderStats stats = renderer.stats();
  const std::string line = "last frame: " + std::to_string(stats.drawCalls) + " draw calls, " +
                           std::to_string(stats.quads) + " quads, " +
                           std::to_string(stats.imagePages) + " atlas page(s)";
  // Tabular digits ("tnum"): changing numbers keep their width, so the line does not jitter.
  renderer.drawText({.font = font, .utf8 = line, .position = {660.0F, 150.0F}, .size = 15.0F,
                     .color = {0.85F, 0.85F, 0.9F, 1.0F}, .z = 20.0F, .features = "tnum"});
}

void drawDemo(engine::IRenderer& renderer, engine::FontId font, engine::ImageId icon,
              float seconds) {
  // Images along the top: the same 128 px icon drawn smaller (the small ones read from its
  // mipmaps), one spinning and one tinted.
  float x = 20.0F;
  for (const float size : {96.0F, 48.0F, 24.0F, 12.0F}) {
    renderer.drawImage({.image = icon, .center = {x + (size * 0.5F), 60.0F}, .size = glm::vec2{size}});
    x += size + 16.0F;
  }
  renderer.drawImage({.image = icon, .center = {x + 48.0F, 60.0F}, .size = glm::vec2{96.0F},
                      .rotation = seconds});
  renderer.drawImage({.image = icon, .center = {x + 160.0F, 60.0F}, .size = glm::vec2{96.0F},
                      .tint = {1.0F, 0.85F, 0.3F, 0.8F}});

  renderer.drawBox({.center = {640.0F, 360.0F}, .size = {900.0F, 500.0F},
                    .color = {0.20F, 0.22F, 0.30F, 1.0F}});
  renderer.drawBox({.center = {480.0F, 330.0F}, .size = {320.0F, 220.0F},
                    .color = {0.95F, 0.35F, 0.35F, 0.6F}, .z = 1.0F});
  renderer.drawBox({.center = {640.0F, 380.0F}, .size = {320.0F, 220.0F},
                    .color = {0.35F, 0.85F, 0.45F, 0.6F}, .z = 2.0F});
  renderer.drawBox({.center = {800.0F, 330.0F}, .size = {320.0F, 220.0F},
                    .color = {0.35F, 0.55F, 0.95F, 0.6F}, .z = 3.0F});
  // Submitted first but on layer 1, so it still draws on top of everything above.
  renderer.drawBox({.center = {640.0F, 360.0F}, .size = {180.0F, 180.0F}, .rotation = seconds,
                    .color = {1.0F, 1.0F, 1.0F, 0.35F}, .layer = 1});

  // z = 2.5 puts the heading between the green (2) and blue (3) boxes.
  renderer.drawText({.font = font, .utf8 = "Slug text on bgfx", .position = {220.0F, 190.0F},
                     .size = 56.0F, .color = {1.0F, 1.0F, 1.0F, 1.0F}, .z = 2.5F});
  float y = 470.0F;
  for (const float size : {12.0F, 16.0F, 24.0F, 36.0F}) {
    const std::string line = std::to_string(static_cast<int>(size)) +
                             " px: The quick brown fox jumps over the lazy dog. \xC3\xA4\xC3\xB6"
                             "\xC3\xBC\xC3\x9F \xE2\x82\xAC 0123456789";
    renderer.drawText({.font = font, .utf8 = line, .position = {220.0F, y}, .size = size,
                       .color = {0.92F, 0.92F, 0.95F, 1.0F}, .z = 10.0F});
    y += size * 1.4F;
  }
  // None of these characters are in the font's initial ASCII set: their glyphs are built
  // on demand the first time this line is drawn.
  renderer.drawText({.font = font,
                     .utf8 = "on demand: \xCE\x95\xCE\xBB\xCE\xBB\xCE\xB7\xCE\xBD\xCE\xB9\xCE\xBA\xCE\xAC "
                             "\xC2\xB7 \xD0\x9A\xD0\xB8\xD1\x80\xD0\xB8\xD0\xBB\xD0\xBB\xD0\xB8\xD1\x86\xD0\xB0 "
                             "\xC2\xB7 \xC3\x91" "and\xC3\xBA \xC2\xB7 \xC5\x81\xC3\xB3" "d\xC5\xBA \xC2\xB7 \xE2\x86\x92 \xE2\x9C\x93",
                     .position = {220.0F, y + 8.0F}, .size = 20.0F,
                     .color = {0.75F, 0.9F, 0.75F, 1.0F}, .z = 10.0F});
  // Shaped by HarfBuzz: kerned pairs (AV, To, Wa), Inter's arrow ligatures (->, <->) and a
  // combining accent placed on its base (e + U+0301), next to a precomposed é.
  renderer.drawText({.font = font,
                     .utf8 = "shaped: AVATAR To Wa \xC2\xB7 a->b <-> \xC2\xB7 e\xCC\x81 \xC3\xA9",
                     .position = {220.0F, y + 40.0F}, .size = 22.0F,
                     .color = {0.95F, 0.8F, 0.6F, 1.0F}, .z = 10.0F});
  // Fallback fonts: Hebrew and Arabic glyphs from Noto Sans, shaped per run (Arabic letters
  // join), each script run right to left.
  renderer.drawText({.font = font,
                     .utf8 = "fallback: \xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D \xC2\xB7 \xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7 \xC2\xB7 Latin",
                     .position = {220.0F, y + 72.0F}, .size = 22.0F,
                     .color = {0.7F, 0.85F, 1.0F, 1.0F}, .z = 10.0F});
  // Bidi: a right-to-left paragraph (it starts with Hebrew) with a number and a Latin word
  // inside; they keep their left-to-right order, placed right to left as units.
  renderer.drawText({.font = font,
                     .utf8 = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D \xD7\xA2\xD7\x95\xD7\x9C\xD7\x9D 2026 Inter \xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7 :bidi",
                     .position = {220.0F, y + 104.0F}, .size = 22.0F,
                     .color = {0.85F, 0.75F, 1.0F, 1.0F}, .z = 10.0F});

  // Rotated text: one label spinning around its pen start, and a fan of labels at fixed
  // angles to compare how edges look at different rotations.
  const glm::vec2 pivot{780.0F, 650.0F};
  renderer.drawText({.font = font, .utf8 = "spinning", .position = pivot, .size = 28.0F,
                     .color = {1.0F, 0.85F, 0.4F, 1.0F}, .z = 10.0F,
                     .transform = engine::rotationAround(pivot, seconds * 0.5F)});
  for (int i = 0; i < 5; ++i) {
    const float angle = -0.6F + (0.3F * static_cast<float>(i));
    const glm::vec2 start{60.0F, 360.0F};
    renderer.drawText({.font = font, .utf8 = "rotated 20 px", .position = start, .size = 20.0F,
                       .color = {0.92F, 0.92F, 0.95F, 1.0F}, .z = 10.0F,
                       .transform = engine::rotationAround(start, angle)});
  }
}

// Sandbox-only component: a clickable badge counts its clicks in its label.
struct ClickCounter {
  int clicks{0};
  flecs::entity label{};
  glm::vec4 baseColor{1.0F};
};

// Marks a control whose screen position the sandbox logs once after the first frame
// ("sandbox: anchor <name> <x> <y> <w> <h>", center and size in logical pixels), so
// tools/web-interaction-test.mjs can find it without hard-coded coordinates.
struct Anchor {
  std::string name;
};

void logAnchors(flecs::world& world) {
  world.each([](const Anchor& anchor, const engine::LayoutRect& rect,
                const engine::WorldTransform2D& placement) {
    const glm::vec2 center{placement.matrix * glm::vec3{rect.size * 0.5F, 1.0F}};
    std::printf("sandbox: anchor %s %.1f %.1f %.1f %.1f\n", anchor.name.c_str(), center.x, center.y,
                rect.size.x, rect.size.y);
  });
  std::fflush(stdout);
}

// A slider knob: `value` (0..1) along its parent track, whose width layout may change.
struct Slider {
  float value{0.5F};
};

// After layout: put each knob at its value along its track's current width, and limit
// its drag to the track (skipped while dragged: then the drag places it).
void placeSliderKnobs(flecs::world& world) {
  world.each([](flecs::entity knob, Slider& slider, engine::Transform2D& transform,
                engine::Draggable& draggable) {
    const engine::LayoutRect* track = knob.parent().try_get<engine::LayoutRect>();
    if (track == nullptr) {
      return;
    }
    draggable.max.x = track->size.x;
    if (!knob.has<engine::Dragging>()) {
      transform.position.x = slider.value * track->size.x;
    }
  });
}

// A 2 px accent ring just outside every focused laid-out entity, clipped like the entity
// itself (inside a scroll list it must not leave the list).
void drawFocusRings(flecs::world& world, engine::IRenderer& renderer) {
  world.each([&](flecs::entity e, const engine::LayoutRect& rect, const engine::WorldTransform2D& placement) {
    if (!e.has<engine::Focused>()) {
      return;
    }
    const engine::DrawOrder order = e.has<engine::DrawOrder>() ? e.get<engine::DrawOrder>() : engine::DrawOrder{};
    constexpr float kWidth = 2.0F;
    constexpr float kGap = 2.0F;
    const glm::vec2 lo{-kGap - kWidth};
    const glm::vec2 hi = rect.size + glm::vec2{kGap + kWidth};
    const glm::vec4 color{0.55F, 0.75F, 1.0F, 1.0F};
    const std::optional<engine::ClipRect> clip = engine::visibleClip(e);
    auto edge = [&](glm::vec2 a, glm::vec2 b) {
      renderer.drawBox({.center = (a + b) * 0.5F, .size = glm::abs(b - a), .color = color,
                        .layer = order.layer, .z = order.z + 100.0F, .transform = placement.matrix,
                        .clip = clip});
    };
    edge(lo, {hi.x, lo.y + kWidth});
    edge({lo.x, hi.y - kWidth}, hi);
    edge(lo, {lo.x + kWidth, hi.y});
    edge({hi.x - kWidth, lo.y}, hi);
  });
}

// Hover lightens a badge, pressing darkens it.
void updateBadgeColors(flecs::world& world) {
  world.each([](flecs::entity badge, const ClickCounter& counter, engine::BoxVisual& box) {
    glm::vec4 color = counter.baseColor;
    if (badge.has<engine::BeingDragged>()) {  // see-through, so the target row shows
      color = glm::vec4{glm::mix(glm::vec3{color}, glm::vec3{1.0F}, 0.2F), 0.75F};
    } else if (badge.has<engine::DropHovered>()) {  // a dragged row would land here
      color = glm::vec4{glm::mix(glm::vec3{color}, glm::vec3{0.36F, 0.42F, 0.95F}, 0.6F), color.a};
    } else if (badge.has<engine::Pressed>()) {
      color = glm::vec4{glm::vec3{color} * 0.7F, color.a};
    } else if (badge.has<engine::Hovered>()) {
      color = glm::vec4{glm::mix(glm::vec3{color}, glm::vec3{1.0F}, 0.35F), color.a};
    }
    box.color = color;
  });
}

// A small card built from entities: the card's children (header bar, title, badges and
// their labels) follow it as it sways, because their transforms are relative to it.
// The badges are Interactive: hover and click them.
flecs::entity buildCard(flecs::world& world, flecs::entity root) {
  using engine::BoxVisual;
  using engine::TextVisual;
  using engine::Transform2D;

  const flecs::entity card = world.entity("card")
                                 .child_of(root)
                                 .set<Transform2D>({.position = {1080.0F, 200.0F}})
                                 .set<BoxVisual>({.size = {300.0F, 180.0F},
                                                  .color = {0.13F, 0.14F, 0.19F, 0.95F}})
                                 .set<engine::DrawOrder>({.layer = 2});
  // The header bar drags the card (which keeps swaying while it is dragged).
  world.entity()
      .child_of(card)
      .set<Transform2D>({.position = {0.0F, -70.0F}})
      .set<BoxVisual>({.size = {300.0F, 40.0F}, .color = {0.36F, 0.42F, 0.95F, 1.0F}})
      .set<engine::DrawOrder>({.layer = 2})
      .set<engine::Draggable>({.target = card});
  // A broken asset path: shows the magenta/black missing-image placeholder (and logs an
  // error), next to a label saying so.
  world.entity()
      .child_of(card)
      .set<Transform2D>({.position = {-130.0F, 112.0F}})
      .set<engine::ImageVisual>({.path = "images/does-not-exist.png", .size = {24.0F, 24.0F}})
      .set<engine::DrawOrder>({.layer = 2});
  world.entity()
      .child_of(card)
      .set<Transform2D>({.position = {-110.0F, 118.0F}})
      .set<TextVisual>({.text = "images/does-not-exist.png", .size = 15.0F,
                        .color = {1.0F, 0.6F, 0.9F, 1.0F}})
      .set<engine::DrawOrder>({.layer = 2});
  world.entity()
      .child_of(card)
      .set<Transform2D>({.position = {125.0F, -70.0F}})
      .set<engine::ImageVisual>({.path = "images/icon-128.png", .size = {28.0F, 28.0F}})
      .set<engine::DrawOrder>({.layer = 2});
  world.entity()
      .child_of(card)
      .set<Transform2D>({.position = {-135.0F, -63.0F}})
      .set<TextVisual>({.text = "ECS card", .size = 20.0F})
      .set<engine::DrawOrder>({.layer = 2});
  for (int i = 0; i < 3; ++i) {
    const glm::vec4 color{0.25F + (0.25F * static_cast<float>(i)), 0.7F, 0.6F, 0.9F};
    const flecs::entity badge =
        world.entity()
            .child_of(card)
            .set<Transform2D>({.position = {-95.0F + (95.0F * static_cast<float>(i)), 30.0F}})
            .set<BoxVisual>({.size = {80.0F, 60.0F}, .color = color})
            .set<engine::DrawOrder>({.layer = 2})
            .add<engine::Interactive>();
    const flecs::entity label =
        world.entity()
            .child_of(badge)
            .set<Transform2D>({.position = {-32.0F, 7.0F}})
            .set<TextVisual>({.text = "child " + std::to_string(i + 1), .size = 16.0F,
                              .color = {0.05F, 0.05F, 0.08F, 1.0F}})
            .set<engine::DrawOrder>({.layer = 2});
    badge.set<ClickCounter>({.label = label, .baseColor = color});
    badge.observe<engine::Click>([badge](engine::Click&) {
      ClickCounter& counter = badge.ensure<ClickCounter>();
      ++counter.clicks;
      counter.label.ensure<TextVisual>().text = "clicks: " + std::to_string(counter.clicks);
    });
  }
  return card;
}

// A dialog-like panel built only from layout rules; no child has a hand-set position.
// Clicking OK or Cancel lengthens its label, and the footer reflows around it.
flecs::entity buildLayoutPanel(flecs::world& world, flecs::entity root) {
  using engine::LayoutAlign;
  using engine::LayoutContainer;
  using engine::LayoutDirection;
  using engine::LayoutItem;
  using engine::LayoutJustify;
  using engine::SizeRule;
  using engine::TextVisual;

  constexpr std::uint8_t kLayer = 3;
  auto node = [&](flecs::entity parent) {
    return world.entity().child_of(parent).set<engine::Transform2D>({}).set<engine::DrawOrder>(
        {.layer = kLayer});
  };
  auto label = [&](flecs::entity parent, const std::string& text, float size, glm::vec4 color) {
    return node(parent).set<LayoutItem>({}).set<TextVisual>(
        {.text = text, .size = size, .color = color});
  };
  const glm::vec4 light{0.92F, 0.92F, 0.95F, 1.0F};
  const glm::vec4 dim{0.65F, 0.67F, 0.75F, 1.0F};

  const flecs::entity panel =
      node(root)
          .set<engine::Transform2D>({.position = {930.0F, 370.0F}})
          .set<LayoutContainer>({.direction = LayoutDirection::Column, .padding = {14, 12, 14, 14},
                                 .gap = 10, .align = LayoutAlign::Stretch})
          .set<LayoutItem>({SizeRule::fixed(320), SizeRule::fit()})
          .set<engine::BoxVisual>({.color = {0.11F, 0.12F, 0.16F, 0.97F}});

  // Header: icon, title, flexible space, close button. Dragging the header moves the panel.
  const flecs::entity header = node(panel)
                                   .set<LayoutContainer>({.direction = LayoutDirection::Row,
                                                          .gap = 8, .align = LayoutAlign::Center})
                                   .set<LayoutItem>({})
                                   .set<engine::Draggable>({.target = panel})
                                   .set<Anchor>({"panelHeader"});
  header.observe<engine::DragStart>([](engine::DragStart& start) {
    std::printf("sandbox: panel from %.1f %.1f\n", start.position.x, start.position.y);
    std::fflush(stdout);
  });
  header.observe<engine::DragEnd>([](engine::DragEnd& end) {
    std::printf("sandbox: panel at %.1f %.1f\n", end.position.x, end.position.y);
    std::fflush(stdout);
  });
  node(header).set<LayoutItem>({}).set<engine::ImageVisual>(
      {.path = "images/icon-128.png", .size = {22, 22}});
  label(header, "Layout panel", 19.0F, light);
  node(header).set<LayoutItem>({SizeRule::grow(), SizeRule::fixed(1)});
  node(header)
      .set<LayoutItem>({SizeRule::fixed(22), SizeRule::fixed(22)})
      .set<engine::BoxVisual>({.color = {0.8F, 0.3F, 0.35F, 1.0F}})
      .add<engine::Interactive>()
      .add<engine::Focusable>()
      .set<ClickCounter>({.baseColor = {0.8F, 0.3F, 0.35F, 1.0F}});

  // Rows: name on the left, value pushed to the right by a growing spacer.
  for (const auto& [name, value] : {std::pair{"Sizing", "fit / fixed / grow"}}) {
    const flecs::entity row = node(panel)
                                  .set<LayoutContainer>({.direction = LayoutDirection::Row,
                                                         .padding = {8, 5, 8, 5},
                                                         .align = LayoutAlign::Center})
                                  .set<LayoutItem>({})
                                  .set<engine::BoxVisual>({.color = {0.17F, 0.18F, 0.24F, 1.0F}});
    label(row, name, 15.0F, dim);
    node(row).set<LayoutItem>({SizeRule::grow(), SizeRule::fixed(1)});
    label(row, value, 15.0F, light);
  }

  // Text fields: click or Tab into them; arrows, Ctrl+arrows, Shift to select, Home/End,
  // Ctrl+A/C/X/V, double click selects a word. Long text scrolls and is clipped. Enter
  // shows the submitted text in the status line below.
  // Created now (the fields' observers write to it), attached below them after the loop.
  const flecs::entity status = world.entity().set<LayoutItem>({}).set<TextVisual>(
      {.text = "Enter submits a field", .size = 13.0F, .color = dim});
  for (const auto& [caption, hint] : {std::pair{"Name", "your name"},
                                      std::pair{"Note", "something longer than the field"}}) {
    const flecs::entity row = node(panel)
                                  .set<LayoutContainer>({.direction = LayoutDirection::Row,
                                                         .gap = 10, .align = LayoutAlign::Center})
                                  .set<LayoutItem>({});
    label(row, caption, 15.0F, dim).set<LayoutItem>({SizeRule::fixed(40), SizeRule::fit()});
    const flecs::entity field = node(row)
                                    .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()})
                                    .set<engine::BoxVisual>({.color = {0.07F, 0.08F, 0.1F, 1.0F}})
                                    .set<engine::TextField>({.size = 15.0F,
                                                             .placeholder = hint});
    const std::string name = caption;
    field.set<Anchor>({name + "Field"});
    field.observe<engine::TextSubmitted>([field, status, name] {
      status.ensure<TextVisual>().text = name + " submitted: \"" + field.get<engine::TextField>().text() + "\"";
      std::printf("sandbox: %s submitted \"%s\"\n", name.c_str(), field.get<engine::TextField>().text().c_str());
      std::fflush(stdout);
    });
  }
  // A multi-line field: Enter starts a new line, Ctrl+Enter submits; long lines wrap and
  // the field scrolls vertically.
  const flecs::entity commentsRow = node(panel)
                                        .set<LayoutContainer>({.direction = LayoutDirection::Row,
                                                               .gap = 10, .align = LayoutAlign::Start})
                                        .set<LayoutItem>({});
  label(commentsRow, "Notes", 15.0F, dim).set<LayoutItem>({SizeRule::fixed(40), SizeRule::fit()});
  const flecs::entity comments =
      node(commentsRow)
          .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()})
          .set<engine::BoxVisual>({.color = {0.07F, 0.08F, 0.1F, 1.0F}})
          .set<engine::TextField>({.size = 15.0F,
                                   .placeholder = "several lines (Ctrl+Enter submits)",
                                   .multiline = true, .rows = 4});
  comments.observe<engine::TextSubmitted>([comments, status] {
    const std::size_t lines = comments.get<engine::TextField>().lines.size();
    status.ensure<TextVisual>().text = "Notes submitted: " + std::to_string(lines) + " line(s)";
  });

  status.child_of(panel).set<engine::Transform2D>({}).set<engine::DrawOrder>({.layer = kLayer});
  // A wrapping paragraph: its lines follow the panel's width (drag the grip to see it
  // reflow), and layout gives it the height of its lines.
  node(panel).set<LayoutItem>({}).set<TextVisual>(
      {.text = "This paragraph wraps to the panel's width and reflows when you resize the "
               "panel with the grip at its bottom right corner.",
       .size = 14.0F, .color = dim, .wrap = true});

  // Slider: a knob dragged along a track (horizontal only, limited to the track). The knob
  // is not a LayoutItem, so layout leaves its position to the drag.
  {
    constexpr float kTrack = 170.0F;
    const flecs::entity row = node(panel)
                                  .set<LayoutContainer>({.direction = LayoutDirection::Row,
                                                         .gap = 12, .align = LayoutAlign::Center})
                                  .set<LayoutItem>({});
    label(row, "Volume", 16.0F, light);
    const flecs::entity track = node(row)
                                    .set<LayoutItem>({.width = SizeRule::fixed(kTrack),
                                                      .height = SizeRule::fixed(6),
                                                      .minSize = {60.0F, -1.0F}})  // may shrink to 60
                                    .set<engine::BoxVisual>({.color = {0.25F, 0.27F, 0.34F, 1.0F}});
    const flecs::entity value = label(row, "50 %", 16.0F, dim);
    value.ensure<TextVisual>().features = "tnum";  // the row does not reflow as digits change
    const flecs::entity knob =
        node(track)
            .set<engine::Transform2D>({.position = {kTrack * 0.5F, 3.0F}})
            .set<engine::BoxVisual>({.size = {14, 14}, .color = {0.36F, 0.42F, 0.95F, 1.0F}})
            .set<engine::Draggable>({.vertical = false, .min = {0.0F, 3.0F}, .max = {kTrack, 3.0F},
                                     .threshold = 0.0F})
            .set<Slider>({});
    knob.observe<engine::DragMove>([knob, track, value](engine::DragMove& move) {
      const float width = std::max(track.get<engine::LayoutRect>().size.x, 1.0F);
      const float fraction = std::clamp(move.position.x / width, 0.0F, 1.0F);
      knob.ensure<Slider>().value = fraction;
      value.ensure<TextVisual>().text = std::to_string(static_cast<int>(std::lround(100.0F * fraction))) + " %";
    });
  }

  // Footer: buttons at the end; each counts its clicks in its label.
  const flecs::entity footer = node(panel)
                                   .set<LayoutContainer>({.direction = LayoutDirection::Row,
                                                          .gap = 8, .justify = LayoutJustify::End})
                                   .set<LayoutItem>({});
  for (const auto& [text, color] : {std::pair{"Cancel", glm::vec4{0.3F, 0.32F, 0.4F, 1.0F}},
                                    std::pair{"OK", glm::vec4{0.36F, 0.42F, 0.95F, 1.0F}}}) {
    const flecs::entity button = node(footer)
                                     .set<LayoutContainer>({.direction = LayoutDirection::Row,
                                                            .padding = {14, 6, 14, 6}})
                                     .set<LayoutItem>({})
                                     .set<engine::BoxVisual>({.color = color})
                                     .add<engine::Interactive>()
                                     .add<engine::Focusable>();
    const flecs::entity caption = label(button, text, 16.0F, light);
    button.set<ClickCounter>({.label = caption, .baseColor = color}).set<Anchor>({text});
    const std::string base = text;
    button.observe<engine::Click>([button, base](engine::Click&) {
      ClickCounter& counter = button.ensure<ClickCounter>();
      ++counter.clicks;
      counter.label.ensure<TextVisual>().text = base + " (clicked " + std::to_string(counter.clicks) + "x)";
      std::printf("sandbox: %s clicked %dx\n", base.c_str(), counter.clicks);
      std::fflush(stdout);
    });
  }
  return panel;
}

// A scrolling list of 30 rows at the bottom left: wheel over it, or Tab through its rows
// (focus scrolls them into view). Rows highlight on hover like the badges.
flecs::entity buildScrollList(flecs::world& world, flecs::entity root) {
  using engine::LayoutAlign;
  using engine::LayoutContainer;
  using engine::LayoutDirection;
  using engine::LayoutItem;
  using engine::SizeRule;
  constexpr std::uint8_t kLayer = 3;
  auto node = [&](flecs::entity parent) {
    return world.entity().child_of(parent).set<engine::Transform2D>({}).set<engine::DrawOrder>(
        {.layer = kLayer});
  };
  const flecs::entity frame =
      node(root)
          .set<engine::Transform2D>({.position = {20.0F, 575.0F}})
          .set<LayoutContainer>({.direction = LayoutDirection::Column, .padding = {8, 6, 8, 8},
                                 .gap = 6, .align = LayoutAlign::Stretch})
          .set<LayoutItem>({SizeRule::fixed(190), SizeRule::fit()})
          .set<engine::BoxVisual>({.color = {0.11F, 0.12F, 0.16F, 0.97F}})
          .set<engine::Draggable>({});  // drag it by its title or padding (rows take their presses)
  node(frame).set<LayoutItem>({}).set<engine::TextVisual>(
      {.text = "Scroll list (drag rows to reorder)", .size = 13.0F,
       .color = {0.65F, 0.67F, 0.75F, 1.0F}});
  const flecs::entity list = node(frame)
                                 .set<LayoutContainer>({.direction = LayoutDirection::Column,
                                                        .gap = 2, .align = LayoutAlign::Stretch})
                                 .set<LayoutItem>({SizeRule::grow(), SizeRule::fixed(104)})
                                 .set<engine::ScrollContainer>({});
  for (int i = 1; i <= 30; ++i) {
    const glm::vec4 color = i % 2 == 0 ? glm::vec4{0.17F, 0.18F, 0.24F, 1.0F}
                                       : glm::vec4{0.14F, 0.15F, 0.2F, 1.0F};
    const flecs::entity row = node(list)
                                  .set<LayoutContainer>({.direction = LayoutDirection::Row,
                                                         .padding = {8, 4, 8, 4},
                                                         .align = LayoutAlign::Center})
                                  .set<LayoutItem>({})
                                  .set<engine::BoxVisual>({.color = color})
                                  .add<engine::Interactive>()
                                  .add<engine::Focusable>();
    const flecs::entity text = node(row).set<LayoutItem>({}).set<engine::TextVisual>(
        {.text = "Row " + std::to_string(i), .size = 14.0F,
         .color = {0.92F, 0.92F, 0.95F, 1.0F}});
    row.set<ClickCounter>({.label = text, .baseColor = color});
    if (i == 1 || i == 3) {
      row.set<Anchor>({"row" + std::to_string(i)});
    }
    // Drag rows to reorder them: dropping on the upper half of a row puts the dragged row
    // before it, on the lower half after it. A dragged row draws above the others.
    row.set<engine::Draggable>({.dropKind = "row"}).set<engine::DropTarget>({.accepts = "row"});
    // DrawOrder applies to an entity's own visuals, so raise the label with the row.
    row.observe<engine::DragStart>([row, text](engine::DragStart&) {
      row.ensure<engine::DrawOrder>().z = 10.0F;
      text.ensure<engine::DrawOrder>().z = 10.0F;
    });
    row.observe<engine::DragEnd>([row, text](engine::DragEnd&) {
      row.ensure<engine::DrawOrder>().z = 0.0F;
      text.ensure<engine::DrawOrder>().z = 0.0F;
    });
    row.observe<engine::Drop>([row](engine::Drop& drop) {
      const float half = row.get<engine::LayoutRect>().size.y * 0.5F;
      if (drop.local.y < half) {
        engine::placeBefore(drop.dragged, row);
      } else {
        engine::placeAfter(drop.dragged, row);
      }
      // The first rows' new order, for tools/web-interaction-test.mjs.
      std::string order;
      int shown = 0;
      row.parent().children([&](flecs::entity r) {
        const ClickCounter* counter = r.try_get<ClickCounter>();
        if (counter != nullptr && shown++ < 5) {
          order += (order.empty() ? "" : ",") + counter->label.get<engine::TextVisual>().text;
        }
      });
      std::printf("sandbox: rows %s\n", order.c_str());
      std::fflush(stdout);
    });
  }
  return frame;
}

// ENGINE_DEBUG_ATLAS=1: shows atlas page 0 at 1/4 scale on a checkerboard (so transparent
// space and the 8 px gutters around each image are visible), above everything else.
void drawAtlasDebug(engine::IRenderer& renderer, engine::FontId font) {
  constexpr glm::vec2 kTopLeft{740.0F, 190.0F};
  constexpr float kSize = 512.0F;
  constexpr float kCell = 16.0F;
  constexpr std::uint8_t kLayer = 3;
  renderer.drawBox({.center = kTopLeft + glm::vec2{kSize * 0.5F}, .size = glm::vec2{kSize + 8.0F},
                    .color = {0.05F, 0.05F, 0.07F, 1.0F}, .layer = kLayer});
  for (int y = 0; y < static_cast<int>(kSize / kCell); ++y) {
    for (int x = 0; x < static_cast<int>(kSize / kCell); ++x) {
      const bool light = (x + y) % 2 == 0;
      renderer.drawBox({.center = kTopLeft + (glm::vec2{x + 0.5F, y + 0.5F} * kCell),
                        .size = glm::vec2{kCell},
                        .color = light ? glm::vec4{0.42F, 0.42F, 0.45F, 1.0F}
                                       : glm::vec4{0.30F, 0.30F, 0.33F, 1.0F},
                        .layer = kLayer, .z = 0.5F});
    }
  }
  renderer.debugDrawAtlasPage(0, kTopLeft, kSize, kLayer);
  renderer.drawText({.font = font, .utf8 = "atlas page 0 (2048 px shown at 512 px)",
                     .position = kTopLeft + glm::vec2{0.0F, -10.0F}, .size = 15.0F,
                     .layer = kLayer, .z = 2.0F});
}

bool debugAtlasEnabled() {
  const char* value = std::getenv("ENGINE_DEBUG_ATLAS");
  return value != nullptr && std::string_view{value} == "1";
}

}  // namespace

int main() {
  try {
    fruit::Injector<engine::Application, engine::IRenderer, engine::IWindow, engine::IClipboard,
                    engine::IImageCache, engine::IFontCache>
        injector(getRootComponent);
    const engine::IWindow* window = injector.get<engine::IWindow*>();
    engine::IImageCache* images = injector.get<engine::IImageCache*>();
    // The font starts with ASCII; other characters get glyphs when text first uses them.
    const engine::FontHandle fontHandle =
        injector.get<engine::IFontCache*>()->load("fonts/Inter-Regular.ttf");
    const engine::FontId font = fontHandle.id();
    // Hebrew and Arabic come from fallback fonts (Inter has neither). The handle keeps
    // them loaded; the scene's default font is the same cached font, so it gets them too.
    fontHandle.setFallbacks({injector.get<engine::IFontCache*>()->load("fonts/NotoSansHebrew-Regular.ttf"),
                             injector.get<engine::IFontCache*>()->load("fonts/NotoSansArabic-Regular.ttf")});
    const engine::ImageHandle icon = images->load("images/icon-128.png");
    std::vector<engine::ImageHandle> dots = makeDotIcons(*images);
    int frame = 0;

    flecs::world world;
    engine::registerSceneComponents(world);
    engine::registerImageAssets(world, *images);
    // Text in the scene without a font of its own uses this one.
    engine::registerFontAssets(world, *injector.get<engine::IFontCache*>(), "fonts/Inter-Regular.ttf");
    engine::registerInteractionComponents(world);
    engine::PointerInteraction interaction;
    const flecs::entity root = world.entity("scene").set<engine::Transform2D>({});
    engine::registerLayoutComponents(world);
    engine::registerFocusComponents(world);
    engine::registerTextFieldComponents(world, injector.get<engine::IClipboard*>());
    engine::FocusManager focus;
    engine::registerScrollComponents(world);
    engine::ScrollInteraction scrolling;
    const flecs::entity card = buildCard(world, root);
    const flecs::entity panel = buildLayoutPanel(world, root);
    // Resize grip: dragging it sets the panel's width; its rows and fields shrink with it
    // (down to their minimums). It is not a LayoutItem, so it is placed by hand below.
    constexpr float kGrip = 12.0F;
    const flecs::entity grip =
        world.entity()
            .child_of(panel)
            .set<engine::Transform2D>({})
            .set<engine::BoxVisual>({.size = {kGrip, kGrip}, .color = {0.45F, 0.47F, 0.55F, 0.8F},
                                     .pivot = {0.0F, 0.0F}})
            .set<engine::DrawOrder>({.layer = 3, .z = 1.0F})
            .set<engine::Draggable>({.threshold = 0.0F});
    grip.observe<engine::DragMove>([panel](engine::DragMove& move) {
      // No narrower than the panel's content allows (layout reports that minimum).
      const float narrowest = panel.get<engine::LayoutRect>().contentMin.x;
      const float width = std::clamp(move.position.x + kGrip, narrowest, std::max(narrowest, 640.0F));
      panel.ensure<engine::LayoutItem>().width = engine::SizeRule::fixed(width);
    });
    const flecs::entity scrollList = buildScrollList(world, root);
    // A global shortcut: keys nobody focused handled reach the root. F5 puts the dragged
    // panel, card and list back.
    root.observe<engine::KeyInput>([panel, card, scrollList](engine::KeyInput& input) {
      if (input.event.key == engine::Key::F5 && input.event.action == engine::KeyAction::Press) {
        panel.ensure<engine::Transform2D>().position = {930.0F, 370.0F};
        card.ensure<engine::Transform2D>().position = {1080.0F, 200.0F};
        scrollList.ensure<engine::Transform2D>().position = {20.0F, 575.0F};
        input.handled = true;
      }
    });

    const bool showAtlas = debugAtlasEnabled();
    const auto start = std::chrono::steady_clock::now();
    injector.get<engine::Application*>()->run([&](engine::IRenderer& target) {
      const std::chrono::duration<float> elapsed = std::chrono::steady_clock::now() - start;
      const float seconds = elapsed.count();
      drawDemo(target, font, icon.id(), seconds);
      churnDots(*images, dots, frame++);
      drawDotGrid(target, dots, font, seconds);
      if (showAtlas) {
        drawAtlasDebug(target, font);
      }
      // Sway and pulse; the position belongs to the drag.
      engine::Transform2D& cardTransform = card.ensure<engine::Transform2D>();
      cardTransform.rotation = 0.12F * std::sin(seconds);
      cardTransform.scale = glm::vec2{1.0F + (0.05F * std::sin(seconds * 1.3F))};
      card.modified<engine::Transform2D>();
      // Scrolling first, so new offsets show in this frame's layout.
      const engine::PointerState pointer = window->pointer();
      scrolling.update(root, pointer, focus.focused(), window->inputEvents(), seconds);
      engine::updateLayout(panel, glm::vec2{0.0F}, target);
      placeSliderKnobs(world);
      if (!grip.has<engine::Dragging>()) {  // while dragged it follows the pointer
        grip.ensure<engine::Transform2D>().position = panel.get<engine::LayoutRect>().size - kGrip;
      }
      engine::updateLayout(scrollList, glm::vec2{0.0F}, target);
      engine::updateWorldTransforms(root);
      interaction.update(root, pointer);
      focus.update(root, window->inputEvents(), &interaction);
      engine::updateTextFields(world, interaction, pointer, seconds, target);
      if (frame == 2) {  // after the first full layout (the frame counter counts from 0)
        logAnchors(world);
      }
      updateBadgeColors(world);
      engine::submitDrawables(root, target);
      drawFocusRings(world, target);
    });
  } catch (const std::exception& error) {
    std::fprintf(stderr, "fatal: %s\n", error.what());
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}
