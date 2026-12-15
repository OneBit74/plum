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
#include <tuple>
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
#include "engine/ecs/theme.hpp"
#include "engine/ecs/widgets.hpp"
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

// The demo content outside the windows (images, overlapping boxes, text samples, the dot
// grid), as entities under one group. The group is created before the windows and its
// entities in drawing order, so draws with equal layer and z keep that order.
struct Demo {
  flecs::entity spinningIcon;
  flecs::entity spinningBox;
  flecs::entity spinningText;
  std::vector<flecs::entity> dots;
  flecs::entity stats;
};

// An entity under `parent` at `position`, drawn at `z` on `layer`.
flecs::entity place(flecs::entity parent, glm::vec2 position, float z = 0.0F, std::uint8_t layer = 0,
                    float rotation = 0.0F) {
  return parent.world()
      .entity()
      .child_of(parent)
      .set<engine::Transform2D>({.position = position, .rotation = rotation})
      .set<engine::DrawOrder>({.layer = layer, .z = z});
}

Demo buildDemo(flecs::entity root, const engine::ImageHandle& icon, engine::IImageCache& images) {
  using engine::BoxVisual;
  using engine::ImageVisual;
  using engine::TextVisual;
  Demo demo;
  const flecs::entity group = place(root, {0.0F, 0.0F});

  // Images along the top: the same 128 px icon drawn smaller (the small ones read from its
  // mipmaps), one spinning and one tinted.
  float x = 20.0F;
  for (const float size : {96.0F, 48.0F, 24.0F, 12.0F}) {
    place(group, {x + (size * 0.5F), 60.0F}).set<ImageVisual>({.image = icon, .size = glm::vec2{size}});
    x += size + 16.0F;
  }
  demo.spinningIcon = place(group, {x + 48.0F, 60.0F}).set<ImageVisual>({.image = icon, .size = glm::vec2{96.0F}});
  place(group, {x + 160.0F, 60.0F})
      .set<ImageVisual>({.image = icon, .size = glm::vec2{96.0F}, .tint = {1.0F, 0.85F, 0.3F, 0.8F}});

  // Overlapping translucent boxes, to exercise premultiplied blending and (layer, z) order.
  place(group, {640.0F, 360.0F}).set<BoxVisual>({.size = {900.0F, 500.0F}, .color = {0.20F, 0.22F, 0.30F, 1.0F}});
  place(group, {480.0F, 330.0F}, 1.0F).set<BoxVisual>({.size = {320.0F, 220.0F}, .color = {0.95F, 0.35F, 0.35F, 0.6F}});
  place(group, {640.0F, 380.0F}, 2.0F).set<BoxVisual>({.size = {320.0F, 220.0F}, .color = {0.35F, 0.85F, 0.45F, 0.6F}});
  place(group, {800.0F, 330.0F}, 3.0F).set<BoxVisual>({.size = {320.0F, 220.0F}, .color = {0.35F, 0.55F, 0.95F, 0.6F}});
  // On layer 1, so it draws on top of everything above.
  demo.spinningBox = place(group, {640.0F, 360.0F}, 0.0F, 1)
                         .set<BoxVisual>({.size = {180.0F, 180.0F}, .color = {1.0F, 1.0F, 1.0F, 0.35F}});

  // z = 2.5 puts the heading between the green (2) and blue (3) boxes.
  place(group, {220.0F, 190.0F}, 2.5F).set<TextVisual>({.text = "Slug text on bgfx", .size = 56.0F});
  float y = 470.0F;
  for (const float size : {12.0F, 16.0F, 24.0F, 36.0F}) {
    const std::string line = std::to_string(static_cast<int>(size)) +
                             " px: The quick brown fox jumps over the lazy dog. \xC3\xA4\xC3\xB6"
                             "\xC3\xBC\xC3\x9F \xE2\x82\xAC 0123456789";
    place(group, {220.0F, y}, 10.0F).set<TextVisual>({.text = line, .size = size, .color = {0.92F, 0.92F, 0.95F, 1.0F}});
    y += size * 1.4F;
  }
  // None of these characters are in the font's initial ASCII set: their glyphs are built
  // on demand the first time this line is drawn.
  place(group, {220.0F, y + 8.0F}, 10.0F)
      .set<TextVisual>({.text = "on demand: \xCE\x95\xCE\xBB\xCE\xBB\xCE\xB7\xCE\xBD\xCE\xB9\xCE\xBA\xCE\xAC "
                                "\xC2\xB7 \xD0\x9A\xD0\xB8\xD1\x80\xD0\xB8\xD0\xBB\xD0\xBB\xD0\xB8\xD1\x86\xD0\xB0 "
                                "\xC2\xB7 \xC3\x91" "and\xC3\xBA \xC2\xB7 \xC5\x81\xC3\xB3" "d\xC5\xBA \xC2\xB7 \xE2\x86\x92 \xE2\x9C\x93",
                        .size = 20.0F, .color = {0.75F, 0.9F, 0.75F, 1.0F}});
  // Shaped by HarfBuzz: kerned pairs (AV, To, Wa), Inter's arrow ligatures (->, <->) and a
  // combining accent placed on its base (e + U+0301), next to a precomposed é.
  place(group, {220.0F, y + 40.0F}, 10.0F)
      .set<TextVisual>({.text = "shaped: AVATAR To Wa \xC2\xB7 a->b <-> \xC2\xB7 e\xCC\x81 \xC3\xA9", .size = 22.0F,
                        .color = {0.95F, 0.8F, 0.6F, 1.0F}});
  // Fallback fonts: Hebrew and Arabic glyphs from Noto Sans, shaped per run (Arabic letters
  // join), each script run right to left.
  place(group, {220.0F, y + 72.0F}, 10.0F)
      .set<TextVisual>({.text = "fallback: \xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D \xC2\xB7 \xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7 \xC2\xB7 Latin",
                        .size = 22.0F, .color = {0.7F, 0.85F, 1.0F, 1.0F}});
  // Bidi: a right-to-left paragraph (it starts with Hebrew) with a number and a Latin word
  // inside; they keep their left-to-right order, placed right to left as units. `Left`
  // starts it at the pen (Start would end a right-to-left line there).
  place(group, {220.0F, y + 104.0F}, 10.0F)
      .set<TextVisual>({.text = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D \xD7\xA2\xD7\x95\xD7\x9C\xD7\x9D 2026 Inter \xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7 :bidi",
                        .size = 22.0F, .color = {0.85F, 0.75F, 1.0F, 1.0F}, .align = engine::TextAlign::Left});

  // Rotated text: one label spinning around its pen start, and a fan of labels at fixed
  // angles to compare how edges look at different rotations.
  demo.spinningText = place(group, {780.0F, 650.0F}, 10.0F)
                          .set<TextVisual>({.text = "spinning", .size = 28.0F, .color = {1.0F, 0.85F, 0.4F, 1.0F}});
  for (int i = 0; i < 5; ++i) {
    place(group, {60.0F, 360.0F}, 10.0F, 0, -0.6F + (0.3F * static_cast<float>(i)))
        .set<TextVisual>({.text = "rotated 20 px", .size = 20.0F, .color = {0.92F, 0.92F, 0.95F, 1.0F}});
  }

  // 64 small generated icons (soft discs in different hues). They share one atlas page, so
  // the whole grid draws in a single batch.
  for (int i = 0; i < 64; ++i) {
    const float column = static_cast<float>(i % 16);
    const float row = static_cast<float>(i / 16);
    demo.dots.push_back(place(group, {660.0F + (column * 24.0F), 40.0F + (row * 24.0F)}, 20.0F)
                            .set<ImageVisual>({.image = images.add(makeDot(i, 20)), .size = glm::vec2{18.0F}}));
  }
  // Tabular digits ("tnum"): changing numbers keep their width, so the line does not jitter.
  demo.stats = place(group, {660.0F, 150.0F}, 20.0F)
                   .set<TextVisual>({.size = 15.0F, .color = {0.85F, 0.85F, 0.9F, 1.0F}, .features = "tnum"});
  return demo;
}

// Per frame: spin, pulse the dots, and show the last frame's renderer statistics. Every
// few frames one dot is replaced by a new one of a random size (12 to 60 px), so atlas
// slots are freed and reused continuously (watch with ENGINE_DEBUG_ATLAS=1); replacing the
// handle releases the old image (its atlas slot is freed after the frame).
void animateDemo(const Demo& demo, engine::IImageCache& images, const engine::RenderStats& stats, float seconds,
                 int frame) {
  demo.spinningIcon.ensure<engine::Transform2D>().rotation = seconds;
  demo.spinningBox.ensure<engine::Transform2D>().rotation = seconds;
  demo.spinningText.ensure<engine::Transform2D>().rotation = seconds * 0.5F;
  if (frame % 8 == 0) {
    const auto i = static_cast<std::size_t>((frame / 8) * 37 % 64);
    const auto size = static_cast<std::uint32_t>(12 + ((frame / 8) * 13 % 49));
    demo.dots[i].ensure<engine::ImageVisual>().image = images.add(makeDot(frame / 8, size));
  }
  for (std::size_t i = 0; i < demo.dots.size(); ++i) {
    const float column = static_cast<float>(i % 16);
    const float row = static_cast<float>(i / 16);
    const float pulse = 1.0F + (0.25F * std::sin(seconds * 2.0F + column * 0.4F + row));
    demo.dots[i].ensure<engine::ImageVisual>().size = glm::vec2{18.0F * pulse};
  }
  demo.stats.ensure<engine::TextVisual>().text =
      "last frame: " + std::to_string(stats.drawCalls) + " draw calls, " + std::to_string(stats.quads) + " quads, " +
      std::to_string(stats.imagePages) + " atlas page(s)";
}

// Sandbox-only component: a clickable badge counts its clicks in its label.
struct ClickCounter {
  int clicks{0};
  flecs::entity label{};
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

// A small card built from entities: the card's children (header bar, title, badges and
// their labels) follow it as it sways, because their transforms are relative to it.
// The badges are Interactive: hover and click them.
flecs::entity buildCard(flecs::world& world, flecs::entity root) {
  using engine::BoxVisual;
  using engine::TextVisual;
  using engine::Transform2D;
  // The header rounds only its top corners, like the card (per-corner radii have no theme
  // role, so it takes the theme's value once).
  const float cardRadius = engine::themeOf(world).windowRadius;

  const flecs::entity card = world.entity("card")
                                 .child_of(root)
                                 .set<Transform2D>({.position = {1080.0F, 200.0F}})
                                 .set<BoxVisual>({.size = {300.0F, 180.0F}})
                                 .set<engine::Themed>({.box = engine::ThemeColor::Window, .radius = engine::ThemeRadius::Window})
                                 .set<engine::DrawOrder>({.layer = 3})
                                 // A window: drawn and hit as one unit, raised when pressed.
                                 .set<engine::StackingContext>({});
  // The header bar drags the card (which keeps swaying while it is dragged).
  world.entity()
      .child_of(card)
      .set<Transform2D>({.position = {0.0F, -70.0F}})
      .set<BoxVisual>({.size = {300.0F, 40.0F}, .cornerRadii = {cardRadius, cardRadius, 0.0F, 0.0F}})
      .set<engine::Themed>({.box = engine::ThemeColor::Accent})
      .set<engine::DrawOrder>({.layer = 3})
      .set<engine::Draggable>({.target = card});
  // A broken asset path: shows the magenta/black missing-image placeholder (and logs an
  // error), next to a label saying so.
  world.entity()
      .child_of(card)
      .set<Transform2D>({.position = {-130.0F, 112.0F}})
      .set<engine::ImageVisual>({.path = "images/does-not-exist.png", .size = {24.0F, 24.0F}})
      .set<engine::DrawOrder>({.layer = 3});
  world.entity()
      .child_of(card)
      .set<Transform2D>({.position = {-110.0F, 118.0F}})
      .set<TextVisual>({.text = "images/does-not-exist.png", .size = 15.0F,
                        .color = {1.0F, 0.6F, 0.9F, 1.0F}})
      .set<engine::DrawOrder>({.layer = 3});
  world.entity()
      .child_of(card)
      .set<Transform2D>({.position = {125.0F, -70.0F}})
      .set<engine::ImageVisual>({.path = "images/icon-128.png", .size = {28.0F, 28.0F}})
      .set<engine::DrawOrder>({.layer = 3});
  world.entity()
      .child_of(card)
      .set<Transform2D>({.position = {-135.0F, -63.0F}})
      .set<TextVisual>({.text = "ECS card", .size = 20.0F})
      .set<engine::Themed>({.text = engine::ThemeColor::TextOnAccent})
      .set<engine::DrawOrder>({.layer = 3});
  for (int i = 0; i < 3; ++i) {
    const glm::vec4 color{0.25F + (0.25F * static_cast<float>(i)), 0.7F, 0.6F, 0.9F};
    const flecs::entity badge =
        world.entity()
            .child_of(card)
            .set<Transform2D>({.position = {-95.0F + (95.0F * static_cast<float>(i)), 30.0F}})
            .set<BoxVisual>({.size = {80.0F, 60.0F}})
            .set<engine::InteractiveColors>(engine::InteractiveColors::fromBase(color))  // hover/press
            .set<engine::Themed>({.radius = engine::ThemeRadius::Control})
            .set<engine::DrawOrder>({.layer = 3})
            .add<engine::Interactive>();
    const flecs::entity label =
        world.entity()
            .child_of(badge)
            .set<Transform2D>({.position = {-32.0F, 7.0F}})
            .set<TextVisual>({.text = "child " + std::to_string(i + 1), .size = 16.0F,
                              .color = {0.05F, 0.05F, 0.08F, 1.0F}})
            .set<engine::DrawOrder>({.layer = 3});
    badge.set<ClickCounter>({.label = label});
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
  // Colors come from the theme (switch it with the dropdown in the scroll list window).
  using engine::ThemeColor;
  auto label = [&](flecs::entity parent, const std::string& text, float size, ThemeColor role) {
    return node(parent).set<LayoutItem>({}).set<TextVisual>({.text = text, .size = size})
        .set<engine::Themed>({.text = role});
  };
  const ThemeColor light = ThemeColor::Text;
  const ThemeColor dim = ThemeColor::TextDim;

  const flecs::entity panel =
      node(root)
          .set<engine::Transform2D>({.position = {930.0F, 350.0F}})
          .set<LayoutContainer>({.direction = LayoutDirection::Column, .padding = {14, 12, 14, 14},
                                 .gap = 8, .align = LayoutAlign::Stretch})
          .set<LayoutItem>({SizeRule::fixed(320), SizeRule::fit()})
          .set<engine::BoxVisual>({})
          .set<engine::Themed>({.box = ThemeColor::Window, .radius = engine::ThemeRadius::Window})
          .set<engine::StackingContext>({});  // a window: drawn and hit as one unit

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
      .set<engine::BoxVisual>({})
      .set<engine::Themed>({.box = ThemeColor::Danger, .interactive = true, .radius = engine::ThemeRadius::Round})
      .add<engine::Interactive>()
      .add<engine::Focusable>();


  // Text fields: click or Tab into them; arrows, Ctrl+arrows, Shift to select, Home/End,
  // Ctrl+A/C/X/V, double click selects a word. Long text scrolls and is clipped. Enter
  // shows the submitted text in the status line below.
  // Created now (the fields' observers write to it), attached below them after the loop.
  const flecs::entity status = world.entity().set<LayoutItem>({}).set<TextVisual>(
      {.text = "Enter submits a field", .size = 13.0F}).set<engine::Themed>({.text = dim});
  // PIN: a password field (bullets, no copy) that takes at most 6 digits.
  for (const auto& [caption, hint, secret] : {std::tuple{"Name", "your name", false},
                                              std::tuple{"Note", "something longer than the field", false},
                                              std::tuple{"PIN", "6 digits, hidden", true}}) {
    const flecs::entity row = node(panel)
                                  .set<LayoutContainer>({.direction = LayoutDirection::Row,
                                                         .gap = 10, .align = LayoutAlign::Center})
                                  .set<LayoutItem>({});
    label(row, caption, 15.0F, dim).set<LayoutItem>({SizeRule::fixed(40), SizeRule::fit()});
    const flecs::entity field = node(row)
                                    .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()})
                                    .set<engine::BoxVisual>({}).set<engine::Themed>({.box = ThemeColor::Field, .radius = engine::ThemeRadius::Control})
                                    .set<engine::TextField>({.size = 15.0F,
                                                             .placeholder = hint,
                                                             .maxLength = secret ? 6U : 0U,
                                                             .password = secret});
    if (secret) {
      field.ensure<engine::TextField>().accepts = engine::textFilters::digits;
    }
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
          .set<engine::BoxVisual>({}).set<engine::Themed>({.box = ThemeColor::Field, .radius = engine::ThemeRadius::Control})
          .set<engine::TextField>({.size = 15.0F,
                                   .placeholder = "several lines (Ctrl+Enter submits)",
                                   .multiline = true, .rows = 3});
  comments.observe<engine::TextSubmitted>([comments, status] {
    const std::size_t lines = comments.get<engine::TextField>().lines.size();
    status.ensure<TextVisual>().text = "Notes submitted: " + std::to_string(lines) + " line(s)";
  });

  status.child_of(panel).set<engine::Transform2D>({}).set<engine::DrawOrder>({.layer = kLayer});
  // A wrapping paragraph: its lines follow the panel's width (drag the grip to see it
  // reflow), and layout gives it the height of its lines.
  node(panel).set<LayoutItem>({}).set<TextVisual>(
      {.text = "This paragraph wraps to the panel's width: resize the panel with its grip.",
       .size = 14.0F, .wrap = true}).set<engine::Themed>({.text = dim});

  // Slider: a knob dragged along a track (horizontal only, limited to the track). The knob
  // is not a LayoutItem, so layout leaves its position to the drag.
  {
    const flecs::entity row = node(panel)
                                  .set<LayoutContainer>({.direction = LayoutDirection::Row,
                                                         .gap = 12, .align = LayoutAlign::Center})
                                  .set<LayoutItem>({});
    label(row, "Volume", 16.0F, light);
    // The engine's slider widget: a track with a knob; drag the knob or click the track.
    const flecs::entity slider = node(row)
                                     .set<LayoutItem>({.width = SizeRule::fixed(170),
                                                       .height = SizeRule::fixed(6),
                                                       .minSize = {60.0F, -1.0F}})  // may shrink to 60
                                     .set<engine::Slider>({.value = 50.0F, .min = 0.0F, .max = 100.0F, .step = 1.0F});
    const flecs::entity value = label(row, "50 %", 16.0F, dim);
    value.ensure<TextVisual>().features = "tnum";  // the row does not reflow as digits change
    slider.observe<engine::ValueChanged>([value](engine::ValueChanged& changed) {
      value.ensure<TextVisual>().text = std::to_string(static_cast<int>(changed.value)) + " %";
    });
  }

  // Footer: a dropdown, then the buttons; each button counts its clicks in its label.
  const flecs::entity footer = node(panel)
                                   .set<LayoutContainer>({.direction = LayoutDirection::Row,
                                                          .gap = 8, .align = LayoutAlign::Center,
                                                          .justify = LayoutJustify::End})
                                   .set<LayoutItem>({});
  // The engine's dropdown widget: its list opens above (no room below in the window).
  const flecs::entity quality =
      node(footer)
          .set<LayoutItem>({SizeRule::fixed(110), SizeRule::fit()})
          .set<engine::Dropdown>({.options = {"Low", "Medium", "High", "Ultra"}, .selected = 1})
          .set<Anchor>({"QualityDropdown"});
  quality.observe<engine::SelectionChanged>([quality](engine::SelectionChanged& changed) {
    std::printf("sandbox: quality %s\n",
                quality.get<engine::Dropdown>().options[static_cast<std::size_t>(changed.index)].c_str());
    std::fflush(stdout);
  });
  node(footer).set<LayoutItem>({SizeRule::grow(), SizeRule::fixed(1)});  // pushes the buttons right
  for (const auto& [text, role] : {std::pair{"Cancel", ThemeColor::Raised}, std::pair{"OK", ThemeColor::Accent}}) {
    const flecs::entity button = node(footer)
                                     .set<LayoutContainer>({.direction = LayoutDirection::Row,
                                                            .padding = {14, 6, 14, 6}})
                                     .set<LayoutItem>({})
                                     .set<engine::BoxVisual>({})
                                     .set<engine::Themed>({.box = role, .interactive = true, .radius = engine::ThemeRadius::Control})
                                     .add<engine::Interactive>()
                                     .add<engine::Focusable>();
    const flecs::entity caption =
        label(button, text, 16.0F, role == ThemeColor::Accent ? ThemeColor::TextOnAccent : light);
    button.set<ClickCounter>({.label = caption}).set<Anchor>({text});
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
          .set<engine::Transform2D>({.position = {20.0F, 535.0F}})
          .set<LayoutContainer>({.direction = LayoutDirection::Column, .padding = {8, 6, 8, 8},
                                 .gap = 6, .align = LayoutAlign::Stretch})
          .set<LayoutItem>({SizeRule::fixed(190), SizeRule::fit()})
          .set<engine::BoxVisual>({})
          .set<engine::Themed>({.box = engine::ThemeColor::Window, .radius = engine::ThemeRadius::Window})
          .set<engine::Draggable>({})  // drag it by its title or padding (rows take their presses)
          .set<engine::StackingContext>({});
  node(frame).set<LayoutItem>({}).set<engine::TextVisual>(
      {.text = "Scroll list (drag rows to reorder)", .size = 13.0F})
      .set<engine::Themed>({.text = engine::ThemeColor::TextDim});
  // Theme switch: every themed color (windows, widgets, focus ring, text fields) follows.
  const flecs::entity themeChoice =
      node(frame)
          .set<LayoutItem>({})
          .set<engine::Dropdown>({.options = {"Dark theme", "Light theme"}, .selected = 0, .size = 13.0F});
  themeChoice.observe<engine::SelectionChanged>([themeChoice](engine::SelectionChanged& changed) {
    flecs::world ecs = themeChoice.world();
    engine::Theme theme = changed.index == 0 ? engine::Theme::dark() : engine::Theme::light();
    theme.set(engine::ThemeColor::Accent, engine::themeOf(ecs)[engine::ThemeColor::Accent]);  // keep the accent
    ecs.set<engine::Theme>(theme);
  });
  const flecs::entity list = node(frame)
                                 .set<LayoutContainer>({.direction = LayoutDirection::Column,
                                                        .gap = 2, .align = LayoutAlign::Stretch})
                                 .set<LayoutItem>({SizeRule::grow(), SizeRule::fixed(104)})
                                 .set<engine::ScrollContainer>({})
                                 // Rows reorder by drag and drop (the engine widget).
                                 .set<engine::ReorderableChildren>({.kind = "row"});
  // Logs the first rows' new order, for tools/web-interaction-test.mjs.
  list.observe<engine::Reordered>([list](engine::Reordered&) {
    std::string order;
    int shown = 0;
    list.children([&](flecs::entity r) {
      const ClickCounter* counter = r.try_get<ClickCounter>();
      if (counter != nullptr && shown++ < 5) {
        order += (order.empty() ? "" : ",") + counter->label.get<engine::TextVisual>().text;
      }
    });
    std::printf("sandbox: rows %s\n", order.c_str());
    std::fflush(stdout);
  });
  for (int i = 1; i <= 30; ++i) {
    const flecs::entity row = node(list)
                                  .set<LayoutContainer>({.direction = LayoutDirection::Row,
                                                         .padding = {8, 4, 8, 4},
                                                         .align = LayoutAlign::Center})
                                  .set<LayoutItem>({})
                                  .set<engine::BoxVisual>({})
                                  .set<engine::Themed>({.box = i % 2 == 0 ? engine::ThemeColor::Raised
                                                                          : engine::ThemeColor::Surface,
                                                        .interactive = true, .radius = engine::ThemeRadius::Control})
                                  .add<engine::Interactive>()
                                  .add<engine::Focusable>();
    const flecs::entity text = node(row).set<LayoutItem>({}).set<engine::TextVisual>(
        {.text = "Row " + std::to_string(i), .size = 14.0F})
        .set<engine::Themed>({.text = engine::ThemeColor::Text});
    row.set<ClickCounter>({.label = text});
    if (i == 1 || i == 3) {
      row.set<Anchor>({"row" + std::to_string(i)});
    }
  }
  return frame;
}

// A small window with the engine's color picker; it sets the theme's accent color, so
// buttons, highlights, the slider knob and the card header follow while you drag.
flecs::entity buildAccentPicker(flecs::world& world, flecs::entity root) {
  using engine::LayoutItem;
  using engine::SizeRule;
  const auto node = [&](flecs::entity parent) {
    return world.entity().child_of(parent).set<engine::Transform2D>({}).set<engine::DrawOrder>({.layer = 3});
  };
  const flecs::entity window =
      node(root)
          .set<engine::Transform2D>({.position = {470.0F, 300.0F}})
          .set<engine::LayoutContainer>({.direction = engine::LayoutDirection::Column, .padding = {10, 8, 10, 10},
                                         .gap = 6})
          .set<LayoutItem>({})
          .set<engine::BoxVisual>({})
          .set<engine::Themed>({.box = engine::ThemeColor::Window, .border = engine::ThemeColor::Border,
                                .radius = engine::ThemeRadius::Window})
          .set<engine::BorderVisual>({.width = 1})
          .set<engine::Draggable>({})  // drag it by its padding or title
          .set<engine::StackingContext>({});
  node(window).set<LayoutItem>({}).set<engine::TextVisual>({.text = "Accent color", .size = 13.0F})
      .set<engine::Themed>({.text = engine::ThemeColor::TextDim});
  const flecs::entity picker =
      node(window).set<LayoutItem>({}).set<engine::ColorPicker>(
          {.color = engine::themeOf(world)[engine::ThemeColor::Accent], .alpha = false, .size = 140.0F})
          .set<Anchor>({"AccentPicker"});
  picker.observe<engine::ColorChanged>([picker](engine::ColorChanged& changed) {
    flecs::world w = picker.world();
    engine::Theme theme = engine::themeOf(w);
    theme.set(engine::ThemeColor::Accent, changed.color);
    w.set<engine::Theme>(theme);
    std::printf("sandbox: accent %s\n", engine::colorToHex(changed.color, false).c_str());
    std::fflush(stdout);
  });
  return window;
}

// ENGINE_DEBUG_ATLAS=1: shows atlas page 0 at 1/4 scale on a checkerboard (so transparent
// space and the 8 px gutters around each image are visible), above everything else.
void buildAtlasDebug(flecs::entity parent) {
  constexpr glm::vec2 kTopLeft{740.0F, 190.0F};
  constexpr float kSize = 512.0F;
  constexpr float kCell = 16.0F;
  constexpr std::uint8_t kLayer = 4;  // above the windows on layer 3
  place(parent, kTopLeft + glm::vec2{kSize * 0.5F}, 0.0F, kLayer)
      .set<engine::BoxVisual>({.size = glm::vec2{kSize + 8.0F}, .color = {0.05F, 0.05F, 0.07F, 1.0F}});
  for (int y = 0; y < static_cast<int>(kSize / kCell); ++y) {
    for (int x = 0; x < static_cast<int>(kSize / kCell); ++x) {
      const bool light = (x + y) % 2 == 0;
      place(parent, kTopLeft + (glm::vec2{x + 0.5F, y + 0.5F} * kCell), 0.5F, kLayer)
          .set<engine::BoxVisual>({.size = glm::vec2{kCell}, .color = light ? glm::vec4{0.42F, 0.42F, 0.45F, 1.0F}
                                                                             : glm::vec4{0.30F, 0.30F, 0.33F, 1.0F}});
    }
  }
  place(parent, kTopLeft, 0.0F, kLayer).set<engine::AtlasPageVisual>({.page = 0, .size = kSize});
  place(parent, kTopLeft + glm::vec2{0.0F, -10.0F}, 2.0F, kLayer)
      .set<engine::TextVisual>({.text = "atlas page 0 (2048 px shown at 512 px)", .size = 15.0F});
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
    // Hebrew and Arabic come from fallback fonts (Inter has neither). The handle keeps
    // them loaded; the scene's default font is the same cached font, so it gets them too.
    fontHandle.setFallbacks({injector.get<engine::IFontCache*>()->load("fonts/NotoSansHebrew-Regular.ttf"),
                             injector.get<engine::IFontCache*>()->load("fonts/NotoSansArabic-Regular.ttf")});
    const engine::ImageHandle icon = images->load("images/icon-128.png");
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
    engine::registerWidgetComponents(world);
    engine::ScrollInteraction scrolling;
    // First, so its entities draw before the windows' where layer and z are equal.
    const Demo demo = buildDemo(root, icon, *images);
    if (debugAtlasEnabled()) {
      buildAtlasDebug(root);
    }
    const flecs::entity card = buildCard(world, root);
    const flecs::entity panel = buildLayoutPanel(world, root);
    // Resize grip (the engine widget): drag it to change the panel's width; its rows and
    // fields shrink with it, down to what their content needs.
    world.entity()
        .child_of(panel)
        .set<engine::Transform2D>({})
        .set<engine::DrawOrder>({.layer = 3, .z = 1.0F})
        .set<engine::ResizeHandle>({.max = {640.0F, 0.0F}});
    const flecs::entity scrollList = buildScrollList(world, root);
    const flecs::entity accentPicker = buildAccentPicker(world, root);
    // A global shortcut: keys nobody focused handled reach the root. F5 puts the dragged
    // panel, card and list back.
    root.observe<engine::KeyInput>([panel, card, scrollList](engine::KeyInput& input) {
      if (input.event.key == engine::Key::F5 && input.event.action == engine::KeyAction::Press) {
        panel.ensure<engine::Transform2D>().position = {930.0F, 350.0F};
        card.ensure<engine::Transform2D>().position = {1080.0F, 200.0F};
        scrollList.ensure<engine::Transform2D>().position = {20.0F, 535.0F};
        input.handled = true;
      }
    });

    const auto start = std::chrono::steady_clock::now();
    injector.get<engine::Application*>()->run([&](engine::IRenderer& target) {
      const std::chrono::duration<float> elapsed = std::chrono::steady_clock::now() - start;
      const float seconds = elapsed.count();
      animateDemo(demo, *images, target.stats(), seconds, frame++);
      // Sway and pulse; the position belongs to the drag.
      engine::Transform2D& cardTransform = card.ensure<engine::Transform2D>();
      cardTransform.rotation = 0.12F * std::sin(seconds);
      cardTransform.scale = glm::vec2{1.0F + (0.05F * std::sin(seconds * 1.3F))};
      card.modified<engine::Transform2D>();
      // Scrolling first, so new offsets show in this frame's layout.
      const engine::PointerState pointer = window->pointer();
      scrolling.update(root, pointer, focus.focused(), window->inputEvents(), seconds);
      engine::updateLayout(panel, glm::vec2{0.0F}, target);
      engine::updateLayout(scrollList, glm::vec2{0.0F}, target);
      engine::updateLayout(accentPicker, glm::vec2{0.0F}, target);
      engine::updateWidgets(world, target);  // slider knobs, resize handle, reorderable rows
      engine::updateWorldTransforms(root);
      interaction.update(root, pointer);
      focus.update(root, window->inputEvents(), &interaction);
      engine::updateTextFields(world, interaction, pointer, seconds, target);
      if (frame == 2) {  // after the first full layout (the frame counter counts from 0)
        logAnchors(world);
      }
      engine::submitDrawables(root, target);  // focus ring included (an entity)
    });
  } catch (const std::exception& error) {
    std::fprintf(stderr, "fatal: %s\n", error.what());
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}
