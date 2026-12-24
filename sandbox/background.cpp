// SPDX-License-Identifier: MIT-0
// The demo content outside the windows, the swaying ECS card and the atlas view.
#include "sandbox.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>

#include "plum/ecs/animation.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"

namespace sandbox {

namespace {

constexpr float kTurn = 2.0F * std::numbers::pi_v<float>;  // a full cycle of std::sin

// A soft disc of `size` pixels in a hue picked by `index`.
ImageData makeDot(int index, std::uint32_t size) {
  const float hue = static_cast<float>(index % 64) / 64.0F * 6.2832F;
  const glm::vec3 color = 0.5F + (0.5F * glm::vec3{std::cos(hue), std::cos(hue - 2.094F),
                                                   std::cos(hue + 2.094F)});
  const float radius = static_cast<float>(size) / 2.0F;
  std::vector<std::uint8_t> pixels(std::size_t{size} * size * 4);
  for (std::uint32_t y = 0; y < size; ++y) {
    for (std::uint32_t x = 0; x < size; ++x) {
      const float d = glm::length((glm::vec2{x, y} + 0.5F) - glm::vec2{radius});
      const float alpha = std::clamp(radius - d, 0.0F, 1.0F);
      std::uint8_t* p = &pixels[(std::size_t{y} * size + x) * 4];
      p[0] = static_cast<std::uint8_t>(color.r * 255.0F);
      p[1] = static_cast<std::uint8_t>(color.g * 255.0F);
      p[2] = static_cast<std::uint8_t>(color.b * 255.0F);
      p[3] = static_cast<std::uint8_t>(alpha * 255.0F);
    }
  }
  return makeImage(size, size, pixels);
}

// Turns `e` at `speed` radians per second (the engine's Rate animation), as decoration the
// Settings window's "Demo motion" switch pauses.
flecs::entity spinning(flecs::entity e, float speed) {
  animate(e, spin(speed));
  return e.add<DemoMotion>();
}

}  // namespace

flecs::entity statsLine;
flecs::entity cpuLine;
IWindowSystem* windowSystem = nullptr;
IWindow* mainWindow = nullptr;
ColorBlending colorBlending = ColorBlending::Srgb;
flecs::entity fullscreenSwitch;
UiSystem* uiSystem = nullptr;
flecs::entity devModeSwitch;
flecs::entity settingsWindow;

// The demo content outside the windows (images, overlapping boxes, text samples, the dot
// grid), as entities under one group. The group is created before the windows and its
// entities in drawing order, so draws with equal layer and z keep that order. What moves
// gets its animation (spinning, an Animated callback) where it is built.
void buildDemo(flecs::entity root, const ImageHandle& icon, IImageCache& images) {
  const flecs::entity group = spawn(root, placedAt({0.0F, 0.0F}));

  // Images along the top: the same 128 px icon drawn smaller (the small ones read from its
  // mipmaps), one spinning and one tinted.
  float x = 20.0F;
  for (const float size : {96.0F, 48.0F, 24.0F, 12.0F}) {
    spawn(group, placedAt({x + (size * 0.5F), 60.0F}), ImageVisual{.image = icon, .size = glm::vec2{size}});
    x += size + 16.0F;
  }
  spinning(spawn(group, placedAt({x + 48.0F, 60.0F}), ImageVisual{.image = icon, .size = glm::vec2{96.0F}}), 1.0F);
  spawn(group,
        placedAt({x + 160.0F, 60.0F}),
        ImageVisual{.image = icon, .size = glm::vec2{96.0F}, .tint = {1.0F, 0.85F, 0.3F, 0.8F}});

  // Overlapping translucent boxes, to exercise premultiplied blending and (layer, z) order.
  spawn(group, placedAt({640.0F, 360.0F}), BoxVisual{.size = {900.0F, 500.0F}, .color = {0.20F, 0.22F, 0.30F, 1.0F}});
  spawn(group,
        placedAt({480.0F, 330.0F}, 1.0F),
        BoxVisual{.size = {320.0F, 220.0F}, .color = {0.95F, 0.35F, 0.35F, 0.6F}});
  spawn(group,
        placedAt({640.0F, 380.0F}, 2.0F),
        BoxVisual{.size = {320.0F, 220.0F}, .color = {0.35F, 0.85F, 0.45F, 0.6F}});
  spawn(group,
        placedAt({800.0F, 330.0F}, 3.0F),
        BoxVisual{.size = {320.0F, 220.0F}, .color = {0.35F, 0.55F, 0.95F, 0.6F}});
  // On layer 1, so it draws on top of everything above.
  spinning(spawn(group,
                 placedAt({640.0F, 360.0F}, 0.0F, 1),
                 BoxVisual{.size = {180.0F, 180.0F}, .color = {1.0F, 1.0F, 1.0F, 0.35F}}),
           1.0F);

  // z = 2.5 puts the heading between the green (2) and blue (3) boxes.
  spawn(group, placedAt({220.0F, 190.0F}, 2.5F), TextVisual{.text = "Slug text on bgfx", .size = 56.0F});
  float y = 470.0F;
  for (const float size : {12.0F, 16.0F, 24.0F, 36.0F}) {
    const std::string line = std::to_string(static_cast<int>(size)) +
                             " px: The quick brown fox jumps over the lazy dog. \xC3\xA4\xC3\xB6"
                             "\xC3\xBC\xC3\x9F \xE2\x82\xAC 0123456789";
    spawn(group,
          placedAt({220.0F, y}, 10.0F),
          TextVisual{.text = line, .size = size, .color = {0.92F, 0.92F, 0.95F, 1.0F}});
    y += size * 1.4F;
  }
  // None of these characters are in the font's initial ASCII set: their glyphs are built
  // on demand the first time this line is drawn.
  spawn(
      group,
      placedAt({220.0F, y + 8.0F}, 10.0F),
      TextVisual{.text = "on demand: \xCE\x95\xCE\xBB\xCE\xBB\xCE\xB7\xCE\xBD\xCE\xB9\xCE\xBA\xCE\xAC "
                         "\xC2\xB7 \xD0\x9A\xD0\xB8\xD1\x80\xD0\xB8\xD0\xBB\xD0\xBB\xD0\xB8\xD1\x86\xD0\xB0 "
                         "\xC2\xB7 \xC3\x91" "and\xC3\xBA \xC2\xB7 \xC5\x81\xC3\xB3" "d\xC5\xBA \xC2\xB7 \xE2\x86\x92 \xE2\x9C\x93",
                 .size = 20.0F, .color = {0.75F, 0.9F, 0.75F, 1.0F}});
  // Shaped by HarfBuzz: kerned pairs (AV, To, Wa), Inter's arrow ligatures (->, <->) and a
  // combining accent placed on its base (e + U+0301), next to a precomposed é.
  spawn(group,
        placedAt({220.0F, y + 40.0F}, 10.0F),
        TextVisual{.text = "shaped: AVATAR To Wa \xC2\xB7 a->b <-> \xC2\xB7 e\xCC\x81 \xC3\xA9", .size = 22.0F,
                   .color = {0.95F, 0.8F, 0.6F, 1.0F}});
  // Fallback fonts: Hebrew and Arabic glyphs from Noto Sans, shaped per run (Arabic letters
  // join), each script run right to left.
  spawn(
      group,
      placedAt({220.0F, y + 72.0F}, 10.0F),
      TextVisual{.text = "fallback: \xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D \xC2\xB7 \xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7 \xC2\xB7 Latin",
                 .size = 22.0F, .color = {0.7F, 0.85F, 1.0F, 1.0F}});
  // Bidi: a right-to-left paragraph (it starts with Hebrew) with a number and a Latin word
  // inside; they keep their left-to-right order, placed right to left as units. `Left`
  // starts it at the pen (Start would end a right-to-left line there).
  spawn(
      group,
      placedAt({220.0F, y + 104.0F}, 10.0F),
      TextVisual{.text = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D \xD7\xA2\xD7\x95\xD7\x9C\xD7\x9D 2026 Inter \xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7 :bidi",
                 .size = 22.0F, .color = {0.85F, 0.75F, 1.0F, 1.0F}, .align = TextAlign::Left});

  // Rotated text: one label spinning around its pen start, and a fan of labels at fixed
  // angles to compare how edges look at different rotations.
  spinning(spawn(group,
                 placedAt({780.0F, 650.0F}, 10.0F),
                 TextVisual{.text = "spinning", .size = 28.0F, .color = {1.0F, 0.85F, 0.4F, 1.0F}}),
           0.5F);
  for (int i = 0; i < 5; ++i) {
    spawn(group,
          placedAt({60.0F, 360.0F}, 10.0F, 0, -0.6F + (0.3F * static_cast<float>(i))),
          TextVisual{.text = "rotated 20 px", .size = 20.0F, .color = {0.92F, 0.92F, 0.95F, 1.0F}});
  }

  // 64 small generated icons (soft discs in different hues). They share one atlas page, so
  // the whole grid draws in a single batch. Each pulses; every 8 frames one of them is
  // replaced by a new one of a random size (12 to 60 px), so atlas slots are freed and
  // reused continuously (watch with PLUM_DEBUG_ATLAS=1). Replacing the handle releases
  // the old image (its atlas slot is freed after the frame).
  for (int i = 0; i < 64; ++i) {
    const float column = static_cast<float>(i % 16);
    const float row = std::floor(static_cast<float>(i) / 16.0F);
    spawn(group,
          placedAt({660.0F + (column * 24.0F), 40.0F + (row * 24.0F)}, 20.0F),
          ImageVisual{.image = images.add(makeDot(i, 20)), .size = glm::vec2{18.0F}},
          DemoMotion{},
          Animated{[&images, i, column, row](flecs::entity e, const AnimationTime& time) {
            ImageVisual& dot = e.ensure<ImageVisual>();
            const auto step = static_cast<int>(time.frame / 8);
            if (time.frame % 8 == 0 && step * 37 % 64 == i) {
              dot.image = images.add(makeDot(step, static_cast<std::uint32_t>(12 + (step * 13 % 49))));
            }
            dot.size = glm::vec2{18.0F * (1.0F + (0.25F * std::sin(time.phase(3.0F) * kTurn + column * 0.4F + row)))};
          }});
  }
  // The last frame's renderer statistics, the CPU use and frames per second (filled in by
  // the frame loop). Tabular digits ("tnum"): changing numbers keep their width, so the
  // line does not jitter.
  statsLine = spawn(group,
                    placedAt({660.0F, 150.0F}, 20.0F),
                    TextVisual{.size = 15.0F, .color = {0.85F, 0.85F, 0.9F, 1.0F}, .features = "tnum"});
}

// A small card built from entities: the card's children (header bar, title, badges and
// their labels) follow it as it sways, because their transforms are relative to it.
// The badges are Interactive: hover and click them.
flecs::entity buildCard(flecs::entity root) {
  const flecs::world world = root.world();
  // The header rounds only its top corners, like the card (per-corner radii have no theme
  // role, so it takes the theme's value once).
  const float cardRadius = themeOf(world).windowRadius;

  const flecs::entity card = spawn(root,
                                   Transform2D{.position = {1080.0F, 200.0F}},
                                   BoxVisual{.size = {300.0F, 180.0F}},
                                   ShadowVisual{},
                                   Themed{.box = ThemeColor::Window, .radius = ThemeRadius::Window},
                                   DrawOrder{.layer = 3},
                                   // A window: drawn and hit as one unit, raised when pressed.
                                   StackingContext{},
                                   // Sway and pulse; the position belongs to the drag.
                                   DemoMotion{},
                                   Animated{[](flecs::entity e, const AnimationTime& time) {
                                     Transform2D& transform = e.ensure<Transform2D>();
                                     transform.rotation = 0.12F * std::sin(time.phase(6.0F) * kTurn);
                                     transform.scale = glm::vec2{1.0F + (0.05F * std::sin(time.phase(4.8F) * kTurn))};
                                     e.modified<Transform2D>();
                                   }})
                                 .set_name("card");
  // The header bar drags the card (which keeps swaying while it is dragged).
  spawn(card,
        Transform2D{.position = {0.0F, -70.0F}},
        BoxVisual{.size = {300.0F, 40.0F}, .cornerRadii = {cardRadius, cardRadius, 0.0F, 0.0F}},
        Themed{.box = ThemeColor::Accent},
        Draggable{.target = card});
  // A broken asset path: shows the magenta/black missing-image placeholder (and logs an
  // error), next to a label saying so.
  spawn(card,
        Transform2D{.position = {-130.0F, 112.0F}},
        ImageVisual{.path = "images/does-not-exist.png", .size = {24.0F, 24.0F}});
  spawn(card,
        Transform2D{.position = {-110.0F, 118.0F}},
        TextVisual{.text = "images/does-not-exist.png", .size = 15.0F, .color = {1.0F, 0.6F, 0.9F, 1.0F}});
  spawn(card,
        Transform2D{.position = {125.0F, -70.0F}},
        ImageVisual{.path = "images/icon-128.png", .size = {28.0F, 28.0F}});
  spawn(card,
        Transform2D{.position = {-135.0F, -63.0F}},
        TextVisual{.text = "ECS card", .size = 20.0F},
        Themed{.text = ThemeColor::TextOnAccent});
  for (int i = 0; i < 3; ++i) {
    const glm::vec4 color{0.25F + (0.25F * static_cast<float>(i)), 0.7F, 0.6F, 0.9F};
    const flecs::entity badge = spawn(card,
                                      Transform2D{.position = {-95.0F + (95.0F * static_cast<float>(i)), 30.0F}},
                                      BoxVisual{.size = {80.0F, 60.0F}},
                                      InteractiveColors::fromBase(color),  // hover/press
                                      Themed{.radius = ThemeRadius::Control},
                                      Interactive{});
    const flecs::entity label =
        spawn(badge,
              Transform2D{.position = {-32.0F, 7.0F}},
              TextVisual{.text = "child " + std::to_string(i + 1), .size = 16.0F,
                         .color = {0.05F, 0.05F, 0.08F, 1.0F}});
    compose(badge, Button{label}, ClickCounter{});
    badge.observe<Click>([](flecs::entity self, Click&) {
      const int clicks = ++self.ensure<ClickCounter>().clicks;
      self.get<Button>().label.ensure<TextVisual>().text = "clicks: " + std::to_string(clicks);
    });
  }
  return card;
}

// PLUM_DEBUG_ATLAS=1: shows atlas page 0 at 1/4 scale on a checkerboard (so transparent
// space and the 8 px gutters around each image are visible), above everything else.
void buildAtlasDebug(flecs::entity parent) {
  constexpr glm::vec2 kTopLeft{740.0F, 190.0F};
  constexpr float kSize = 512.0F;
  constexpr float kCell = 16.0F;
  constexpr std::uint8_t kLayer = 4;  // above the windows on layer 3
  spawn(parent,
        placedAt(kTopLeft + glm::vec2{kSize * 0.5F}, 0.0F, kLayer),
        BoxVisual{.size = glm::vec2{kSize + 8.0F}, .color = {0.05F, 0.05F, 0.07F, 1.0F}});
  for (int y = 0; y < static_cast<int>(kSize / kCell); ++y) {
    for (int x = 0; x < static_cast<int>(kSize / kCell); ++x) {
      const bool light = (x + y) % 2 == 0;
      spawn(parent,
            placedAt(kTopLeft + ((glm::vec2{x, y} + 0.5F) * kCell), 0.5F, kLayer),
            BoxVisual{.size = glm::vec2{kCell}, .color = light ? glm::vec4{0.42F, 0.42F, 0.45F, 1.0F} : glm::vec4{0.30F, 0.30F, 0.33F, 1.0F}});
    }
  }
  spawn(parent, placedAt(kTopLeft, 0.0F, kLayer), AtlasPageVisual{.page = 0, .size = kSize});
  spawn(parent,
        placedAt(kTopLeft + glm::vec2{0.0F, -10.0F}, 2.0F, kLayer),
        TextVisual{.text = "atlas page 0 (2048 px shown at 512 px)", .size = 15.0F});
}

bool debugAtlasEnabled() {
  const char* value = std::getenv("PLUM_DEBUG_ATLAS");
  return value != nullptr && std::string_view{value} == "1";
}

}  // namespace sandbox
