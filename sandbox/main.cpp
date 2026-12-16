#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <tuple>
#include <string_view>
#include <vector>

#if !defined(__EMSCRIPTEN__)
#include <sys/resource.h>
#endif

#include <flecs.h>
#include <fruit/fruit.h>

#include "engine/app/application.hpp"
#include "engine/assets/font_cache.hpp"
#include "engine/assets/image_cache.hpp"
#include "engine/core/profiling.hpp"
#include "engine/ecs/animation.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/modal.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/text_field.hpp"
#include "engine/ecs/ui.hpp"
#include "engine/ecs/theme.hpp"
#include "engine/ecs/widgets.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/render/affine2d.hpp"
#include "engine/platform/window_component.hpp"
#include "engine/render/renderer_component.hpp"
#include "engine/text/slug_font_data.hpp"
#include "engine/text/utf8.hpp"

namespace {

using namespace engine;  // the sandbox is an application of the engine

std::filesystem::path assetsDir() {
  const char* overridden = std::getenv("ENGINE_ASSETS_DIR");
  return overridden != nullptr ? overridden : ENGINE_SANDBOX_ASSETS_DIR;
}

// The composition root: the only place that knows which implementations are used.
fruit::Component<Application, IRenderer, IWindow, IClipboard,
                 IImageCache, IFontCache>
getRootComponent() {
  return fruit::createComponent()
      .registerProvider([] {
        return WindowConfig{.title = "Engine sandbox", .width = 1280, .height = 720};
      })
      .registerProvider([] { return AssetConfig{.root = assetsDir()}; })
      .install(getWindowComponent)
      .install(getRendererComponent)
      .install(getImageCacheComponent)
      .install(getFontCacheComponent);
}

// A soft disc of `size` pixels in a hue picked by `index`.
ImageData makeDot(int index, std::uint32_t size) {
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
  return makeImage(size, size, pixels);
}

// The demo content outside the windows (images, overlapping boxes, text samples, the dot
// grid), as entities under one group. The group is created before the windows and its
// entities in drawing order, so draws with equal layer and z keep that order. What moves
// gets an Animated callback where it is built.
// An entity under `parent` at `position`, drawn at `z` on `layer`.
flecs::entity place(flecs::entity parent, glm::vec2 position, float z = 0.0F, std::uint8_t layer = 0,
                    float rotation = 0.0F) {
  return parent.world()
      .entity()
      .child_of(parent)
      .set<Transform2D>({.position = position, .rotation = rotation})
      .set<DrawOrder>({.layer = layer, .z = z});
}

// Sandbox-only tag: decorative motion that the Settings window's "Demo motion" switch
// pauses (paused Animated components ask for no frames, so the UI can go idle).
struct DemoMotion {};

// The renderer statistics line and the CPU / frame rate line (in the Settings window),
// updated by the frame loop (see main).
flecs::entity statsLine;
flecs::entity cpuLine;

// Turns the entity at `speed` radians per second.
Animated spin(float speed) {
  return {[speed](flecs::entity e, const AnimationTime& time) {
    e.ensure<Transform2D>().rotation = time.seconds * speed;
  }};
}

void buildDemo(flecs::entity root, const ImageHandle& icon, IImageCache& images,
               const IRenderer& renderer) {
  const flecs::entity group = place(root, {0.0F, 0.0F});

  // Images along the top: the same 128 px icon drawn smaller (the small ones read from its
  // mipmaps), one spinning and one tinted.
  float x = 20.0F;
  for (const float size : {96.0F, 48.0F, 24.0F, 12.0F}) {
    place(group, {x + (size * 0.5F), 60.0F}).set<ImageVisual>({.image = icon, .size = glm::vec2{size}});
    x += size + 16.0F;
  }
  place(group, {x + 48.0F, 60.0F}).set<ImageVisual>({.image = icon, .size = glm::vec2{96.0F}}).set(spin(1.0F)).add<DemoMotion>();
  place(group, {x + 160.0F, 60.0F})
      .set<ImageVisual>({.image = icon, .size = glm::vec2{96.0F}, .tint = {1.0F, 0.85F, 0.3F, 0.8F}});

  // Overlapping translucent boxes, to exercise premultiplied blending and (layer, z) order.
  place(group, {640.0F, 360.0F}).set<BoxVisual>({.size = {900.0F, 500.0F}, .color = {0.20F, 0.22F, 0.30F, 1.0F}});
  place(group, {480.0F, 330.0F}, 1.0F).set<BoxVisual>({.size = {320.0F, 220.0F}, .color = {0.95F, 0.35F, 0.35F, 0.6F}});
  place(group, {640.0F, 380.0F}, 2.0F).set<BoxVisual>({.size = {320.0F, 220.0F}, .color = {0.35F, 0.85F, 0.45F, 0.6F}});
  place(group, {800.0F, 330.0F}, 3.0F).set<BoxVisual>({.size = {320.0F, 220.0F}, .color = {0.35F, 0.55F, 0.95F, 0.6F}});
  // On layer 1, so it draws on top of everything above.
  place(group, {640.0F, 360.0F}, 0.0F, 1)
      .set<BoxVisual>({.size = {180.0F, 180.0F}, .color = {1.0F, 1.0F, 1.0F, 0.35F}})
      .set(spin(1.0F)).add<DemoMotion>();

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
                        .size = 22.0F, .color = {0.85F, 0.75F, 1.0F, 1.0F}, .align = TextAlign::Left});

  // Rotated text: one label spinning around its pen start, and a fan of labels at fixed
  // angles to compare how edges look at different rotations.
  place(group, {780.0F, 650.0F}, 10.0F)
      .set<TextVisual>({.text = "spinning", .size = 28.0F, .color = {1.0F, 0.85F, 0.4F, 1.0F}})
      .set(spin(0.5F))
      .add<DemoMotion>();
  for (int i = 0; i < 5; ++i) {
    place(group, {60.0F, 360.0F}, 10.0F, 0, -0.6F + (0.3F * static_cast<float>(i)))
        .set<TextVisual>({.text = "rotated 20 px", .size = 20.0F, .color = {0.92F, 0.92F, 0.95F, 1.0F}});
  }

  // 64 small generated icons (soft discs in different hues). They share one atlas page, so
  // the whole grid draws in a single batch. Each pulses; every 8 frames one of them is
  // replaced by a new one of a random size (12 to 60 px), so atlas slots are freed and
  // reused continuously (watch with ENGINE_DEBUG_ATLAS=1). Replacing the handle releases
  // the old image (its atlas slot is freed after the frame).
  for (int i = 0; i < 64; ++i) {
    const float column = static_cast<float>(i % 16);
    const float row = static_cast<float>(i / 16);
    place(group, {660.0F + (column * 24.0F), 40.0F + (row * 24.0F)}, 20.0F)
        .set<ImageVisual>({.image = images.add(makeDot(i, 20)), .size = glm::vec2{18.0F}})
        .add<DemoMotion>()
        .set<Animated>({[&images, i, column, row](flecs::entity e, const AnimationTime& time) {
          ImageVisual& dot = e.ensure<ImageVisual>();
          const auto step = static_cast<int>(time.frame / 8);
          if (time.frame % 8 == 0 && step * 37 % 64 == i) {
            dot.image = images.add(makeDot(step, static_cast<std::uint32_t>(12 + (step * 13 % 49))));
          }
          dot.size = glm::vec2{18.0F * (1.0F + (0.25F * std::sin(time.seconds * 2.0F + column * 0.4F + row)))};
        }});
  }
  // The last frame's renderer statistics, the CPU use and frames per second (filled in by
  // the frame loop). Tabular digits ("tnum"): changing numbers keep their width, so the
  // line does not jitter.
  statsLine = place(group, {660.0F, 150.0F}, 20.0F)
                  .set<TextVisual>({.size = 15.0F, .color = {0.85F, 0.85F, 0.9F, 1.0F}, .features = "tnum"});
  (void)renderer;
}

// Sandbox-only component: counts the clicks a badge or button shows in its label (its
// Button::label).
struct ClickCounter {
  int clicks{0};
};

// Where a window starts; F5 puts every window that has one back there.
struct Home {
  glm::vec2 position;
};

flecs::entity remembered(flecs::entity window) { return window.set<Home>({window.get<Transform2D>().position}); }

// Prints "sandbox: <message>" and flushes, for tools/web-interaction-test.mjs, which waits
// for these lines.
[[gnu::format(printf, 1, 2)]] void report(const char* format, ...) {
  std::va_list args;
  va_start(args, format);
  std::printf("sandbox: ");
  std::vprintf(format, args);
  std::printf("\n");
  std::fflush(stdout);
  va_end(args);
}

// Marks a control whose screen position the sandbox logs once after the first frame
// ("sandbox: anchor <name> <x> <y> <w> <h>", center and size in logical pixels), so
// tools/web-interaction-test.mjs can find it without hard-coded coordinates.
struct Anchor {
  std::string name;
};

void logAnchors(flecs::world& world) {
  world.each([](const Anchor& anchor, const LayoutRect& rect, const WorldTransform2D& placement) {
    const glm::vec2 center{placement.matrix * glm::vec3{rect.size * 0.5F, 1.0F}};
    report("anchor %s %.1f %.1f %.1f %.1f", anchor.name.c_str(), center.x, center.y, rect.size.x, rect.size.y);
  });
}

// A small card built from entities: the card's children (header bar, title, badges and
// their labels) follow it as it sways, because their transforms are relative to it.
// The badges are Interactive: hover and click them.
flecs::entity buildCard(flecs::world& world, flecs::entity root) {
  // The header rounds only its top corners, like the card (per-corner radii have no theme
  // role, so it takes the theme's value once).
  const float cardRadius = themeOf(world).windowRadius;

  const flecs::entity card = world.entity("card")
                                 .child_of(root)
                                 .set<Transform2D>({.position = {1080.0F, 200.0F}})
                                 .set<BoxVisual>({.size = {300.0F, 180.0F}})
                                 .set<ShadowVisual>({})
                                 .set<Themed>({.box = ThemeColor::Window, .radius = ThemeRadius::Window})
                                 .set<DrawOrder>({.layer = 3})
                                 // A window: drawn and hit as one unit, raised when pressed.
                                 .set<StackingContext>({})
                                 // Sway and pulse; the position belongs to the drag.
                                 .add<DemoMotion>()
                                 .set<Animated>({[](flecs::entity e, const AnimationTime& time) {
                                   Transform2D& transform = e.ensure<Transform2D>();
                                   transform.rotation = 0.12F * std::sin(time.seconds);
                                   transform.scale = glm::vec2{1.0F + (0.05F * std::sin(time.seconds * 1.3F))};
                                   e.modified<Transform2D>();
                                 }});
  // The header bar drags the card (which keeps swaying while it is dragged).
  world.entity()
      .child_of(card)
      .set<Transform2D>({.position = {0.0F, -70.0F}})
      .set<BoxVisual>({.size = {300.0F, 40.0F}, .cornerRadii = {cardRadius, cardRadius, 0.0F, 0.0F}})
      .set<Themed>({.box = ThemeColor::Accent})
      .set<Draggable>({.target = card});
  // A broken asset path: shows the magenta/black missing-image placeholder (and logs an
  // error), next to a label saying so.
  world.entity()
      .child_of(card)
      .set<Transform2D>({.position = {-130.0F, 112.0F}})
      .set<ImageVisual>({.path = "images/does-not-exist.png", .size = {24.0F, 24.0F}});
  world.entity()
      .child_of(card)
      .set<Transform2D>({.position = {-110.0F, 118.0F}})
      .set<TextVisual>({.text = "images/does-not-exist.png", .size = 15.0F, .color = {1.0F, 0.6F, 0.9F, 1.0F}});
  world.entity()
      .child_of(card)
      .set<Transform2D>({.position = {125.0F, -70.0F}})
      .set<ImageVisual>({.path = "images/icon-128.png", .size = {28.0F, 28.0F}});
  world.entity()
      .child_of(card)
      .set<Transform2D>({.position = {-135.0F, -63.0F}})
      .set<TextVisual>({.text = "ECS card", .size = 20.0F})
      .set<Themed>({.text = ThemeColor::TextOnAccent});
  for (int i = 0; i < 3; ++i) {
    const glm::vec4 color{0.25F + (0.25F * static_cast<float>(i)), 0.7F, 0.6F, 0.9F};
    const flecs::entity badge = world.entity()
                                    .child_of(card)
                                    .set<Transform2D>({.position = {-95.0F + (95.0F * static_cast<float>(i)), 30.0F}})
                                    .set<BoxVisual>({.size = {80.0F, 60.0F}})
                                    .set<InteractiveColors>(InteractiveColors::fromBase(color))  // hover/press
                                    .set<Themed>({.radius = ThemeRadius::Control})
                                    .add<Interactive>();
    const flecs::entity label =
        world.entity()
            .child_of(badge)
            .set<Transform2D>({.position = {-32.0F, 7.0F}})
            .set<TextVisual>({.text = "child " + std::to_string(i + 1), .size = 16.0F, .color = {0.05F, 0.05F, 0.08F, 1.0F}});
    badge.set<Button>({label}).set<ClickCounter>({});
    badge.observe<Click>([](flecs::entity self, Click&) {
      const int clicks = ++self.ensure<ClickCounter>().clicks;
      self.get<Button>().label.ensure<TextVisual>().text = "clicks: " + std::to_string(clicks);
    });
  }
  return card;
}

// A new child entity of `parent`: inside a layout container it is laid out (once a visual
// or layout component gives it a Transform2D).
flecs::entity child(flecs::entity parent) { return parent.world().entity().child_of(parent); }

// A caption column and a text field: one row of the panel's form.
flecs::entity formRow(flecs::entity panel, const char* caption, LayoutAlign align, TextField field) {
  const flecs::entity row = child(panel).set<LayoutContainer>({.direction = LayoutDirection::Row, .gap = 10, .align = align});
  makeLabel(row, caption, 15.0F, ThemeColor::TextDim).set<LayoutItem>({SizeRule::fixed(40), SizeRule::fit()});
  return child(row).set<LayoutItem>({SizeRule::grow(), SizeRule::fit()}).set<TextField>(std::move(field));
}

// A dialog-like panel built only from layout rules; no child has a hand-set position.
// Clicking OK or Cancel lengthens its label, and the footer reflows around it.
flecs::entity buildLayoutPanel(flecs::entity root) {
  // Colors come from the theme (switch it with the dropdown in the scroll list window).
  const ThemeColor light = ThemeColor::Text;
  const ThemeColor dim = ThemeColor::TextDim;

  const flecs::entity panel = makeWindow(root, {.position = {930.0F, 350.0F}, .width = SizeRule::fixed(320),
                                                .padding = {14, 12, 14, 14}, .gap = 8, .layer = 3, .draggable = false});

  // Header: icon, title, flexible space, close button. Dragging the header moves the panel.
  const flecs::entity header =
      child(panel)
          .set<LayoutContainer>({.direction = LayoutDirection::Row, .gap = 8, .align = LayoutAlign::Center})
          .set<Draggable>({.target = panel})
          .set<Anchor>({"panelHeader"});
  header.observe<DragStart>([](DragStart& start) { report("panel from %.1f %.1f", start.position.x, start.position.y); });
  header.observe<DragEnd>([](DragEnd& end) { report("panel at %.1f %.1f", end.position.x, end.position.y); });
  child(header).set<ImageVisual>({.path = "images/icon-128.png", .size = {22, 22}});
  makeLabel(header, "Layout panel", 19.0F, light);
  child(header).set<LayoutItem>({SizeRule::grow(), SizeRule::fixed(1)});
  makeButton(header, "", {.role = ThemeColor::Danger, .padding = glm::vec4{0.0F}, .radius = ThemeRadius::Round})
      .set<LayoutItem>({SizeRule::fixed(22), SizeRule::fixed(22)})
      .set<Tooltip>({.text = "Hide the panel"});

  // Text fields: click or Tab into them; arrows, Ctrl+arrows, Shift to select, Home/End,
  // Ctrl+A/C/X/V, double click selects a word. Long text scrolls and is clipped. Enter
  // shows the submitted text in the status line below.
  // Created now (the fields' observers write to it), attached below them after the loop.
  const flecs::entity status = panel.world().entity().set<TextVisual>({.text = "Enter submits a field", .size = 13.0F})
                                   .set<Themed>({.text = dim});
  // PIN: a password field (bullets, no copy) that takes at most 6 digits.
  for (const auto& [caption, hint, secret] : {std::tuple{"Name", "your name", false},
                                              std::tuple{"Note", "something longer than the field", false},
                                              std::tuple{"PIN", "6 digits, hidden", true}}) {
    const flecs::entity field =
        formRow(panel, caption, LayoutAlign::Center,
                {.size = 15.0F, .placeholder = hint, .maxLength = secret ? 6U : 0U,
                 .accepts = secret ? textFilters::digits : std::function<bool(char32_t)>{}, .password = secret});
    const std::string name = caption;
    field.set<Anchor>({name + "Field"});
    field.observe<TextSubmitted>([status, name](flecs::entity self) {
      const std::string& text = self.get<TextField>().text();
      status.ensure<TextVisual>().text = name + " submitted: \"" + text + "\"";
      report("%s submitted \"%s\"", name.c_str(), text.c_str());
    });
  }
  // A multi-line field: Enter starts a new line, Ctrl+Enter submits; long lines wrap and
  // the field scrolls vertically.
  formRow(panel, "Notes", LayoutAlign::Start,
          {.size = 15.0F, .placeholder = "several lines (Ctrl+Enter submits)", .multiline = true, .rows = 3})
      .observe<TextSubmitted>([status](flecs::entity self) {
        const std::size_t lines = self.get<TextField>().lines.size();
        status.ensure<TextVisual>().text = "Notes submitted: " + std::to_string(lines) + " line(s)";
      });

  status.child_of(panel);
  // A wrapping paragraph: its lines follow the panel's width (drag the grip to see it
  // reflow), and layout gives it the height of its lines.
  makeLabel(panel, "This paragraph wraps to the panel's width: resize the panel with its grip.", 14.0F, dim)
      .ensure<TextVisual>().wrap = true;

  // The engine's slider widget: a track with a knob; drag the knob or click the track.
  const flecs::entity volume =
      child(panel).set<LayoutContainer>({.direction = LayoutDirection::Row, .gap = 12, .align = LayoutAlign::Center});
  makeLabel(volume, "Volume", 16.0F, light);
  const flecs::entity slider =
      child(volume)
          .set<LayoutItem>({.width = SizeRule::fixed(170), .height = SizeRule::fixed(6),
                            .minSize = {60.0F, -1.0F}})  // may shrink to 60
          .set<Slider>({.value = 50.0F, .min = 0.0F, .max = 100.0F, .step = 1.0F});
  const flecs::entity value = makeLabel(volume, "50 %", 16.0F, dim);
  value.ensure<TextVisual>().features = "tnum";  // the row does not reflow as digits change
  slider.observe<ValueChanged>([value](ValueChanged& changed) {
    value.ensure<TextVisual>().text = std::to_string(static_cast<int>(changed.value)) + " %";
  });

  // Footer: a dropdown, then the buttons; each button counts its clicks in its label.
  const flecs::entity footer = child(panel).set<LayoutContainer>(
      {.direction = LayoutDirection::Row, .gap = 8, .align = LayoutAlign::Center, .justify = LayoutJustify::End});
  // The engine's dropdown widget: its list opens above (no room below in the window).
  child(footer)
      .set<LayoutItem>({SizeRule::fixed(110), SizeRule::fit()})
      .set<Dropdown>({.options = {"Low", "Medium", "High", "Ultra"}, .selected = 1})
      .set<Anchor>({"QualityDropdown"})
      .observe<SelectionChanged>([](flecs::entity self, SelectionChanged& changed) {
        report("quality %s", self.get<Dropdown>().options[static_cast<std::size_t>(changed.index)].c_str());
      });
  child(footer).set<LayoutItem>({SizeRule::grow(), SizeRule::fixed(1)});  // pushes the buttons right
  for (const auto& [text, role] : {std::pair{"Cancel", ThemeColor::Raised}, std::pair{"OK", ThemeColor::Accent}}) {
    const std::string base = text;
    makeButton(footer, text, {.role = role, .textSize = 16.0F})
        .set<ClickCounter>({})
        .set<Anchor>({base})
        .observe<Click>([base](flecs::entity self, Click&) {
          const int clicks = ++self.ensure<ClickCounter>().clicks;
          self.get<Button>().label.ensure<TextVisual>().text = base + " (clicked " + std::to_string(clicks) + "x)";
          report("%s clicked %dx", base.c_str(), clicks);
        });
  }
  return remembered(panel);
}

// A scrolling list of 30 rows at the bottom left: wheel over it, or Tab through its rows
// (focus scrolls them into view). Rows highlight on hover like the badges. Drag the window
// by its title or padding (rows take their presses).
flecs::entity buildScrollList(flecs::entity root) {
  const flecs::entity frame = makeWindow(root, {.position = {20.0F, 535.0F}, .width = SizeRule::fixed(190),
                                                .padding = {8, 6, 8, 8}, .gap = 6, .layer = 3,
                                                .title = "Scroll list (drag rows to reorder)"});
  // Theme switch: every themed color (windows, widgets, focus ring, text fields) follows.
  child(frame)
      .set<Dropdown>({.options = {"Dark theme", "Light theme"}, .selected = 0, .size = 13.0F})
      .observe<SelectionChanged>([](flecs::entity self, SelectionChanged& changed) {
        flecs::world ecs = self.world();
        Theme theme = changed.index == 0 ? Theme::dark() : Theme::light();
        theme.set(ThemeColor::Accent, themeOf(ecs)[ThemeColor::Accent]);  // keep the accent
        ecs.set<Theme>(theme);
      });
  // Rows reorder by drag and drop (the engine widget).
  const flecs::entity list =
      child(frame)
          .set<LayoutContainer>({.direction = LayoutDirection::Column, .gap = 2, .align = LayoutAlign::Stretch})
          .set<LayoutItem>({SizeRule::grow(), SizeRule::fixed(104)})
          .set<ScrollContainer>({})
          .set<Themed>({.radius = ThemeRadius::Window})  // rows clip to its rounded corners
          .set<ReorderableChildren>({.kind = "row"});
  // Logs the first rows' new order, for tools/web-interaction-test.mjs.
  list.observe<Reordered>([](flecs::entity self, Reordered&) {
    std::string order;
    int shown = 0;
    self.children([&](flecs::entity row) {
      const Button* button = row.try_get<Button>();
      if (button != nullptr && shown++ < 5) {
        order += (order.empty() ? "" : ",") + button->label.get<TextVisual>().text;
      }
    });
    report("rows %s", order.c_str());
  });
  for (int i = 1; i <= 30; ++i) {
    const flecs::entity row =
        makeButton(list, "Row " + std::to_string(i),
                   {.role = i % 2 == 0 ? ThemeColor::Raised : ThemeColor::Surface, .textSize = 14.0F, .padding = {8, 4, 8, 4}});
    if (i == 1 || i == 3) {
      row.set<Anchor>({"row" + std::to_string(i)});
    }
    // Right click (or Shift+F10 on a focused row): a context menu; Rename is not there yet.
    row.set<ContextMenu>({.items = {{"Move to top"}, {"Move to bottom"}, {.separator = true}, {"Rename", false}},
                          .size = 14.0F})
        .observe<MenuChosen>([list](flecs::entity self, MenuChosen& chosen) {
          const std::string name = self.get<Button>().label.get<TextVisual>().text;
          report("menu %s on %s", self.get<ContextMenu>().items[static_cast<std::size_t>(chosen.index)].label.c_str(),
                 name.c_str());
          // The rows are the list's children; reorder after the events (see afterEvents).
          afterEvents(list.world(), [list, row = flecs::entity{list.world(), self.id()}, top = chosen.index == 0] {
            flecs::entity first;
            flecs::entity last;
            list.children([&](flecs::entity c) {
              if (c.has<Button>()) {
                first = first.is_valid() ? first : c;
                last = c;
              }
            });
            top ? placeBefore(row, first) : placeAfter(row, last);
          });
        });
  }
  return remembered(frame);
}

// A small window with the engine's color picker; it sets the theme's accent color, so
// buttons, highlights, the slider knob and the card header follow while you drag.
flecs::entity buildAccentPicker(flecs::entity root) {
  const flecs::entity window = makeWindow(root, {.position = {470.0F, 300.0F}, .align = LayoutAlign::Start, .layer = 3,
                                                 .title = "Accent color", .border = true});
  child(window)
      .set<ColorPicker>({.color = themeOf(window.world())[ThemeColor::Accent], .alpha = false, .size = 140.0F})
      .set<Anchor>({"AccentPicker"})
      .observe<ColorChanged>([](flecs::entity self, ColorChanged& changed) {
        flecs::world ecs = self.world();
        Theme theme = themeOf(ecs);
        theme.set(ThemeColor::Accent, changed.color);
        ecs.set<Theme>(theme);
        report("accent %s", colorToHex(changed.color, false).c_str());
      });
  return window;
}

// Reports the anchors inside `dialog` once it has been laid out (it opens after the
// startup anchors were logged), for tools/web-interaction-test.mjs.
void logAnchorsWhenLaidOut(flecs::entity dialog) {
  dialog.set<Animated>({[](flecs::entity self, const AnimationTime&) {
    bool laidOut = true;
    std::vector<flecs::entity> anchored;
    const auto visit = [&](auto&& recurse, flecs::entity e) -> void {
      if (e.has<Anchor>()) {
        anchored.push_back(e);
        laidOut = laidOut && e.has<LayoutRect>() && e.has<WorldTransform2D>();
      }
      e.children([&](flecs::entity c) { recurse(recurse, c); });
    };
    visit(visit, self);
    if (!laidOut) {
      return;
    }
    for (const flecs::entity e : anchored) {
      const glm::vec2 size = e.get<LayoutRect>().size;
      const glm::vec2 center{e.get<WorldTransform2D>().matrix * glm::vec3{size * 0.5F, 1.0F}};
      report("anchor %s %.1f %.1f %.1f %.1f", e.get<Anchor>().name.c_str(), center.x, center.y, size.x, size.y);
    }
    self.remove<Animated>();
  }});
}

// A modal confirmation: nothing behind it takes input until Cancel, Reset or Escape.
// Opened and closed through afterEvents(): it creates buttons with Click handlers, and its
// buttons delete their own window, neither of which flecs allows while it delivers a Click.
void openResetDialog(flecs::entity root, flecs::entity sound, flecs::entity vsync, flecs::entity detail) {
  const flecs::entity dialog =
      makeWindow(root, {.position = {480.0F, 250.0F}, .width = SizeRule::fixed(300.0F), .border = true});
  dialog.set<Modal>({.closeOnEscape = true});
  makeLabel(dialog, "Reset settings?", 18.0F);
  makeLabel(dialog, "Sound, Vsync and the detail level go back to their defaults.", 14.0F, ThemeColor::TextDim)
      .ensure<TextVisual>()
      .wrap = true;
  const flecs::entity buttons = child(dialog).set<LayoutContainer>(
      {.direction = LayoutDirection::Row, .gap = 8, .justify = LayoutJustify::End});
  makeButton(buttons, "Cancel").set<Anchor>({"ResetCancel"}).observe<Click>([dialog](Click&) {
    report("reset cancelled");
    afterEvents(dialog.world(), [dialog] { dialog.destruct(); });
  });
  makeButton(buttons, "Reset", {.role = ThemeColor::Danger})
      .set<Anchor>({"ResetConfirm"})
      .observe<Click>([dialog, sound, vsync, detail](Click&) {
        report("settings reset (sound was %s)", sound.get<Checkbox>().checked ? "on" : "off");
        sound.ensure<Checkbox>().checked = true;
        vsync.ensure<ToggleSwitch>().on = false;
        detail.ensure<RadioGroup>().selected = 1;
        afterEvents(dialog.world(), [dialog] { dialog.destruct(); });
      });
  dialog.observe<CloseRequested>([dialog](CloseRequested&) {
    report("reset cancelled (escape)");
    afterEvents(dialog.world(), [dialog] { dialog.destruct(); });
  });
  logAnchorsWhenLaidOut(dialog);
}

// Choices: a checkbox, a toggle switch and a radio group (the engine widgets). Each change is
// reported, for tools/web-interaction-test.mjs. "Reset..." asks first, in a modal dialog.
flecs::entity buildSettings(flecs::entity root) {
  const flecs::entity window = makeWindow(root, {.position = {20.0F, 130.0F}, .layer = 3, .title = "Settings"});
  const flecs::entity sound = child(window).set<Checkbox>({.checked = true, .label = "Sound"}).set<Anchor>({"SoundCheckbox"});
  sound.observe<Toggled>([](Toggled& t) { report("sound %s", t.on ? "on" : "off"); });
  const flecs::entity vsync = child(window).set<ToggleSwitch>({.label = "Vsync"}).set<Anchor>({"VsyncToggle"});
  vsync.observe<Toggled>([](Toggled& t) { report("vsync %s", t.on ? "on" : "off"); });
  // Pauses the decorative motion: with nothing moving, on-demand frames stop and the
  // stats line shows the idle CPU use.
  child(window).set<ToggleSwitch>({.on = true, .label = "Demo motion"}).set<Anchor>({"DemoMotion"}).set<Tooltip>(
      {.text = "Off: nothing moves by itself, so frames are drawn only on input"})
      .observe<Toggled>([](flecs::entity self, Toggled& t) {
        self.world().query_builder<Animated>().with<DemoMotion>().build().each(
            [on = t.on](Animated& animated) { animated.paused = !on; });
        report("demo motion %s", t.on ? "on" : "off");
      });
  cpuLine = makeLabel(window, "CPU", 13.0F, ThemeColor::TextDim);
  cpuLine.ensure<TextVisual>().features = "tnum";
  const flecs::entity detail =
      child(window).set<RadioGroup>({.options = {"Low", "Mid", "High"}, .selected = 1, .direction = LayoutDirection::Row});
  detail.observe<SelectionChanged>([](flecs::entity self, SelectionChanged& changed) {
    report("detail %s", self.get<RadioGroup>().options[static_cast<std::size_t>(changed.index)].c_str());
  });
  makeButton(window, "Reset\u2026")
      .set<Anchor>({"ResetButton"})
      .set<Tooltip>({.text = "Puts Sound, Vsync and the detail level back to their defaults, after asking"})
      .observe<Click>([root, sound, vsync, detail](Click&) {
        afterEvents(root.world(), [=] { openResetDialog(root, sound, vsync, detail); });
      });
  // Right click in the window: the same settings from a menu with a submenu.
  window
      .set<ContextMenu>({.items = {{.label = "Sound", .submenu = {{.label = "On"}, {.label = "Off"}}},
                                   {.label = "Detail", .submenu = {{.label = "Low"}, {.label = "Mid"}, {.label = "High"}}},
                                   {.separator = true},
                                   {.label = "Reset\u2026"}},
                         .size = 14.0F})
      .observe<MenuChosen>([root, sound, vsync, detail](MenuChosen& chosen) {
        if (chosen.path.front() == 0) {
          sound.ensure<Checkbox>().checked = chosen.index == 0;
          report("sound %s (menu)", chosen.index == 0 ? "on" : "off");
        } else if (chosen.path.front() == 1) {
          detail.ensure<RadioGroup>().selected = chosen.index;
          report("detail %s (menu)", detail.get<RadioGroup>().options[static_cast<std::size_t>(chosen.index)].c_str());
        } else {
          afterEvents(root.world(), [=] { openResetDialog(root, sound, vsync, detail); });
        }
      });
  return remembered(window);
}

// A caption and a control side by side (the control is added to the returned row).
flecs::entity captioned(flecs::entity parent, const char* caption) {
  const flecs::entity row = child(parent).set<LayoutContainer>({.direction = LayoutDirection::Row, .gap = 8,
                                                                 .align = LayoutAlign::Center});
  makeLabel(row, caption, 14.0F, ThemeColor::TextDim).set<LayoutItem>({SizeRule::grow(), SizeRule::fit()});
  return row;
}

// The newer widgets on three tabs: number fields driving a progress bar, a filling and an
// indeterminate progress bar, a dropdown with groups and a disabled option, a multi-select.
// Changes are reported, for tools/web-interaction-test.mjs.
flecs::entity buildWidgets(flecs::entity root) {
  const flecs::entity window = makeWindow(root, {.position = {240.0F, 330.0F}, .width = SizeRule::fixed(215.0F),
                                                 .gap = 8, .layer = 3, .title = "Widgets"});
  const flecs::entity tabs =
      child(window)
          .set<Tabs>({.labels = {"Numbers", "Progress", "Lists"}, .size = 14.0F, .reorderable = true})
          .set<Anchor>({"WidgetTabs"})
          .set<Tooltip>({.text = "Click a tab, or focus one and use Left/Right; drag tabs to reorder"});
  tabs.observe<SelectionChanged>([](flecs::entity self, SelectionChanged& changed) {
    report("tab %s", self.get<Tabs>().labels[static_cast<std::size_t>(changed.index)].c_str());
  });
  tabs.observe<TabMoved>([](flecs::entity self, TabMoved& moved) {
    report("tab %s moved to %d", self.get<Tabs>().labels[static_cast<std::size_t>(moved.to)].c_str(), moved.to);
  });
  const auto page = [&tabs] {
    return child(tabs).set<LayoutContainer>(
        {.direction = LayoutDirection::Column, .gap = 8, .align = LayoutAlign::Stretch});
  };

  // Numbers: an integer and a decimal field; the copies fill the bar.
  const flecs::entity numbers = page();
  const flecs::entity fill = child(numbers).set<ProgressBar>({.value = 1.0F / 20.0F});
  child(captioned(numbers, "Copies"))
      .set<NumberField>({.value = 1, .min = 1, .max = 20, .width = 48, .size = 14.0F})
      .set<Anchor>({"CopiesField"})
      .set<Tooltip>({.text = "1 to 20: type, use Up/Down, or the buttons"})
      .observe<ValueChanged>([fill](ValueChanged& changed) {
        fill.ensure<ProgressBar>().value = changed.value / 20.0F;
        report("copies %.0f", static_cast<double>(changed.value));
      });
  const flecs::entity scaleRow = captioned(numbers, "Scale");
  child(scaleRow)
      .set<NumberField>({.value = 1, .min = 0.25F, .max = 4, .step = 0.25F, .decimals = 2, .width = 56, .size = 14.0F})
      .set<Tooltip>({.text = "Steps of 0.25 between 0.25 and 4"})
      .observe<ValueChanged>([](ValueChanged& changed) { report("scale %.2f", static_cast<double>(changed.value)); });
  placeAfter(fill, scaleRow);  // made first (Copies drives it), shown below the fields

  // Progress: one that fills and starts over, and one whose progress is unknown.
  const flecs::entity progress = page();
  const flecs::entity percent = makeLabel(progress, "Download 0 %", 14.0F, ThemeColor::TextDim);
  percent.ensure<TextVisual>().features = "tnum";
  child(progress)
      .set<ProgressBar>({})
      .set<Animated>({[percent](flecs::entity self, const AnimationTime& time) {
        const float value = std::fmod(time.seconds / 6.0F, 1.0F);
        self.ensure<ProgressBar>().value = value;
        percent.ensure<TextVisual>().text = "Download " + std::to_string(static_cast<int>(value * 100.0F)) + " %";
      }});
  makeLabel(progress, "Waiting for the server", 14.0F, ThemeColor::TextDim);
  child(progress).set<ProgressBar>({.indeterminate = true});

  // Lists: groups and a disabled option; a multi-select.
  const flecs::entity lists = page();
  child(captioned(lists, "Format"))
      .set<Dropdown>({.options = {"PNG", "JPEG", "WebP", "AVIF", "TIFF"}, .selected = 0, .disabled = {3},
                      .groups = {{"Common", 0}, {"Modern", 2}, {"Archive", 4}}, .size = 14.0F})
      .set<LayoutItem>({SizeRule::fixed(110), SizeRule::fit()})
      .set<Tooltip>({.text = "AVIF is not supported yet"})
      .observe<SelectionChanged>([](flecs::entity self, SelectionChanged& changed) {
        report("format %s", self.get<Dropdown>().options[static_cast<std::size_t>(changed.index)].c_str());
      });
  child(captioned(lists, "Channels"))
      .set<Dropdown>({.options = {"Red", "Green", "Blue", "Alpha"}, .multiple = true, .chosen = {0, 1, 2},
                      .placeholder = "None", .size = 14.0F})
      .set<LayoutItem>({SizeRule::fixed(110), SizeRule::fit()})
      .set<Tooltip>({.text = "Pick any number of channels"})
      .observe<SelectionChanged>([](flecs::entity self, SelectionChanged&) {
        std::string names;
        const Dropdown& d = self.get<Dropdown>();
        for (const int i : d.chosen) {
          names += (names.empty() ? "" : ",") + d.options[static_cast<std::size_t>(i)];
        }
        report("channels %s", names.empty() ? "none" : names.c_str());
      });
  return remembered(window);
}

// ENGINE_DEBUG_ATLAS=1: shows atlas page 0 at 1/4 scale on a checkerboard (so transparent
// space and the 8 px gutters around each image are visible), above everything else.
void buildAtlasDebug(flecs::entity parent) {
  constexpr glm::vec2 kTopLeft{740.0F, 190.0F};
  constexpr float kSize = 512.0F;
  constexpr float kCell = 16.0F;
  constexpr std::uint8_t kLayer = 4;  // above the windows on layer 3
  place(parent, kTopLeft + glm::vec2{kSize * 0.5F}, 0.0F, kLayer)
      .set<BoxVisual>({.size = glm::vec2{kSize + 8.0F}, .color = {0.05F, 0.05F, 0.07F, 1.0F}});
  for (int y = 0; y < static_cast<int>(kSize / kCell); ++y) {
    for (int x = 0; x < static_cast<int>(kSize / kCell); ++x) {
      const bool light = (x + y) % 2 == 0;
      place(parent, kTopLeft + (glm::vec2{x + 0.5F, y + 0.5F} * kCell), 0.5F, kLayer)
          .set<BoxVisual>({.size = glm::vec2{kCell}, .color = light ? glm::vec4{0.42F, 0.42F, 0.45F, 1.0F}
                                                                             : glm::vec4{0.30F, 0.30F, 0.33F, 1.0F}});
    }
  }
  place(parent, kTopLeft, 0.0F, kLayer).set<AtlasPageVisual>({.page = 0, .size = kSize});
  place(parent, kTopLeft + glm::vec2{0.0F, -10.0F}, 2.0F, kLayer)
      .set<TextVisual>({.text = "atlas page 0 (2048 px shown at 512 px)", .size = 15.0F});
}

bool debugAtlasEnabled() {
  const char* value = std::getenv("ENGINE_DEBUG_ATLAS");
  return value != nullptr && std::string_view{value} == "1";
}

}  // namespace

// The process's CPU use (user + system time, as a share of one core) and the frames
// drawn per second, measured each second by a thread of its own (it keeps measuring while
// the main loop sleeps). Shown in the stats line; SANDBOX_REPORT_CPU=1 also prints them.
std::atomic<std::uint64_t> framesDrawn{0};
std::atomic<float> cpuPercent{0.0F};
std::atomic<float> framesPerSecond{0.0F};

void startCpuMeasurement() {
#if !defined(__EMSCRIPTEN__)
  const char* value = std::getenv("SANDBOX_REPORT_CPU");
  const bool print = value != nullptr && std::string_view{value} == "1";
  std::thread([print] {
    ENGINE_THREAD_NAME("CPU measurement");
    const auto cpuSeconds = [] {
      rusage usage{};
      getrusage(RUSAGE_SELF, &usage);
      const auto seconds = [](timeval t) { return static_cast<double>(t.tv_sec) + (static_cast<double>(t.tv_usec) / 1e6); };
      return seconds(usage.ru_utime) + seconds(usage.ru_stime);
    };
    double lastCpu = cpuSeconds();
    std::uint64_t lastFrames = framesDrawn.load();
    for (;;) {
      std::this_thread::sleep_for(std::chrono::seconds(1));
      const double cpu = cpuSeconds();
      const std::uint64_t frames = framesDrawn.load();
      cpuPercent = static_cast<float>((cpu - lastCpu) * 100.0);
      framesPerSecond = static_cast<float>(frames - lastFrames);
      ENGINE_PLOT("Sandbox CPU %", static_cast<double>(cpuPercent.load()));
      ENGINE_PLOT("Sandbox frames/s", static_cast<double>(framesPerSecond.load()));
      if (print) {
        report("cpu %.1f%% of a core, %.0f frames/s", static_cast<double>(cpuPercent.load()),
               static_cast<double>(framesPerSecond.load()));
      }
      lastCpu = cpu;
      lastFrames = frames;
    }
  }).detach();
#endif
}

int main() {
  ENGINE_THREAD_NAME("Main");
  ENGINE_PLOT_PERCENT("Sandbox CPU %");
  try {
    fruit::Injector<Application, IRenderer, IWindow, IClipboard,
                    IImageCache, IFontCache>
        injector(getRootComponent);
    const IWindow* window = injector.get<IWindow*>();
    IImageCache* images = injector.get<IImageCache*>();
    // The font starts with ASCII; other characters get glyphs when text first uses them.
    const FontHandle fontHandle =
        injector.get<IFontCache*>()->load("fonts/Inter-Regular.ttf");
    // Hebrew and Arabic come from fallback fonts (Inter has neither). The handle keeps
    // them loaded; the scene's default font is the same cached font, so it gets them too.
    fontHandle.setFallbacks({injector.get<IFontCache*>()->load("fonts/NotoSansHebrew-Regular.ttf"),
                             injector.get<IFontCache*>()->load("fonts/NotoSansArabic-Regular.ttf")});
    const ImageHandle icon = images->load("images/icon-128.png");
    int frame = 0;

    flecs::world world;
    // Every UI component, and the per-frame steps in their order (see the loop below).
    UiSystem ui(world, injector.get<IClipboard*>());
    registerImageAssets(world, *images);
    // Text in the scene without a font of its own uses this one.
    registerFontAssets(world, *injector.get<IFontCache*>(), "fonts/Inter-Regular.ttf");
    const flecs::entity root = world.entity("scene").set<Transform2D>({});
    // First, so its entities draw before the windows' where layer and z are equal.
    buildDemo(root, icon, *images, *injector.get<IRenderer*>());
    if (debugAtlasEnabled()) {
      buildAtlasDebug(root);
    }
    remembered(buildCard(world, root));
    const flecs::entity panel = buildLayoutPanel(root);
    // Resize grip (the engine widget): drag it to change the panel's width; its rows and
    // fields shrink with it, down to what their content needs.
    child(panel).set<DrawOrder>({.z = 1.0F}).set<ResizeHandle>({.max = {640.0F, 0.0F}});
    buildScrollList(root);
    buildAccentPicker(root);
    buildSettings(root);
    buildWidgets(root);
    // A global shortcut: keys nobody focused handled reach the root. F5 puts the dragged
    // panel, card and list back where they started (their Home).
    root.observe<KeyInput>([](flecs::entity self, KeyInput& input) {
      if (input.event.key == Key::F5 && input.event.action == KeyAction::Press) {
        self.world().each([](const Home& home, Transform2D& transform) { transform.position = home.position; });
        input.handled = true;
      }
    });

    startCpuMeasurement();
    const auto start = std::chrono::steady_clock::now();
    // Frames only when something changes (input, motion, a blinking caret...);
    // SANDBOX_CONTINUOUS=1 draws every display refresh instead.
    Application* app = injector.get<Application*>();
    const char* continuous = std::getenv("SANDBOX_CONTINUOUS");
    app->setOnDemand(continuous == nullptr || std::string_view{continuous} != "1");
    app->run([&](IRenderer& target) {
      const std::chrono::duration<float> elapsed = std::chrono::steady_clock::now() - start;
      const float seconds = elapsed.count();
      ++frame;
      ui.update(root, uiInput(*window, seconds), target);  // animations, layout, input, widgets
      ENGINE_ZONE_SCOPED_N("Sandbox stats and draw");
      if (frame == 2) {  // after the first full layout (the frame counter counts from 0)
        logAnchors(world);
      }
      // Statistics of the previous frame, the CPU use and the frame rate (web: no CPU figure).
      const RenderStats stats = target.stats();
      char line[160];
      std::snprintf(line, sizeof line, "last frame: %u draw calls, %u quads", stats.drawCalls, stats.quads);
      statsLine.ensure<TextVisual>().text = line;
#if defined(__EMSCRIPTEN__)
      // No CPU figure in a browser; frames per second counted here.
      static int counted = 0;
      static float countStart = seconds;
      ++counted;
      if (seconds - countStart >= 1.0F) {
        framesPerSecond = static_cast<float>(counted) / (seconds - countStart);
        counted = 0;
        countStart = seconds;
      }
      std::snprintf(line, sizeof line, "%.0f frames/s", static_cast<double>(framesPerSecond.load()));
#else
      std::snprintf(line, sizeof line, "CPU %.0f %% \xC2\xB7 GPU %.1f ms \xC2\xB7 %.0f/s",
                    static_cast<double>(cpuPercent.load()), static_cast<double>(stats.gpuMilliseconds),
                    static_cast<double>(framesPerSecond.load()));
#endif
      cpuLine.ensure<TextVisual>().text = line;
      ui.draw(root, target);  // focus ring included (an entity)
      ++framesDrawn;
      // On-demand frames: the next one when the UI needs it, and at least once a second so
      // the stats line stays current.
      app->requestFrameIn(std::min(static_cast<double>(UiSystem::nextFrameIn(world)), 1.0));
    });
  } catch (const std::exception& error) {
    std::fprintf(stderr, "fatal: %s\n", error.what());
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}
