// SPDX-License-Identifier: MIT-0
// A minimal clock: an analog dial with Roman numerals and two hands, and the time as
// HH:MM:SS under the center. Everything on screen is plain ECS: the dial is a round
// BoxVisual, the hands are boxes turned by their Transform2D::rotation, and the numeral
// each hand points at is drawn in the accent color. Frames are drawn on demand: one per
// second, when the time shown changes.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <numbers>
#include <string>

#include <flecs.h>
#include <fruit/fruit.h>

#include "plum/app/application.hpp"
#include "plum/assets/font_cache.hpp"
#include "plum/assets/image_cache.hpp"  // AssetConfig
#include "plum/assets/program_directory.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/platform/window_component.hpp"
#include "plum/render/renderer_component.hpp"

using namespace plum;

namespace {

constexpr float kDial = 300;            // diameter
constexpr float kRadius = kDial / 2;
constexpr float kNumeralRadius = 104;   // where the numerals' centers sit
constexpr float kNumeralSize = 22;
constexpr float kTau = 2 * std::numbers::pi_v<float>;

const std::array<const char*, 12> kNumerals{"XII", "I",   "II",  "III", "IV", "V",
                                            "VI",  "VII", "VIII", "IX", "X",  "XI"};

// ---- The time ------------------------------------------------------------------------

struct LocalTime {
  int hour, minute, second;
};

LocalTime now() {
  const std::time_t t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  std::tm local{};
#ifdef _WIN32
  localtime_s(&local, &t);
#else
  localtime_r(&t, &local);
#endif
  return {local.tm_hour, local.tm_min, local.tm_sec};
}

// Seconds until the next whole second of the wall clock: when the next frame is due.
double untilNextSecond() {
  const auto sinceEpoch = std::chrono::system_clock::now().time_since_epoch();
  const auto into = sinceEpoch - std::chrono::floor<std::chrono::seconds>(sinceEpoch);
  return 1.0 - std::chrono::duration<double>(into).count();
}

// ---- The dial ------------------------------------------------------------------------

struct Clock {
  std::array<flecs::entity, 12> numerals;
  flecs::entity hourHand, minuteHand, digits;
  int shown = -1;  // the second of the day on screen
};

// The point at `fraction` of a turn (0 = 12 o'clock, clockwise) and `radius` from the center.
glm::vec2 onDial(float fraction, float radius) {
  return radius * glm::vec2{std::sin(fraction * kTau), -std::cos(fraction * kTau)};
}

// A hand: a box standing on the dial's center (pivot at its bottom, a little tail below),
// turned by its Transform2D.
flecs::entity makeHand(flecs::entity center, glm::vec2 size, ThemeColor color) {
  return spawn(center,
               Transform2D{},
               BoxVisual{.size = size, .pivot = {0.5F, 1.0F - 14.0F / size.y}, .cornerRadii = CornerRadii{size.x / 2}},
               Themed{.box = color});
}

Clock buildClock(flecs::entity parent) {
  Clock clock;
  // The face: a fixed-size circle (corner radii of half its size) with a rim.
  const flecs::entity face = spawn(parent,
                                   LayoutItem{.width = SizeRule::fixed(kDial), .height = SizeRule::fixed(kDial)},
                                   BoxVisual{.cornerRadii = CornerRadii{kRadius}},
                                   BorderVisual{.width = 4},
                                   Themed{.box = ThemeColor::Surface, .border = ThemeColor::Border});
  // Everything on the face is Floating, placed by hand around its center.
  const flecs::entity center = spawn(face, floatingAt({kRadius, kRadius}));

  // A tick per minute, longer and wider at the hours, each turned to face the center.
  for (int minute = 0; minute < 60; ++minute) {
    const bool hour = minute % 5 == 0;
    const float fraction = static_cast<float>(minute) / 60;
    spawn(center,
          Transform2D{.position = onDial(fraction, kRadius - 10), .rotation = fraction * kTau},
          BoxVisual{.size = hour ? glm::vec2{3, 10} : glm::vec2{1.5F, 5}, .pivot = {0.5F, 0.0F}},
          Themed{.box = hour ? ThemeColor::Text : ThemeColor::TextDim});
  }

  // The numerals stand upright; the pen is on the baseline, so lower each by about half
  // the cap height to center it on its point.
  for (int i = 0; i < 12; ++i) {
    const glm::vec2 at = onDial(static_cast<float>(i) / 12, kNumeralRadius);
    clock.numerals[i] = spawn(center,
                              Transform2D{.position = at + glm::vec2{0, 0.36F * kNumeralSize}},
                              TextVisual{.text = kNumerals[i], .size = kNumeralSize, .align = TextAlign::Center},
                              Themed{.text = ThemeColor::Text});
  }

  // The time in digits under the center ("tnum": all digits equally wide, so the text
  // does not shift as they change).
  clock.digits = spawn(center,
                       Transform2D{.position = {0, 58}},
                       TextVisual{.text = "00:00:00", .size = 26, .features = "tnum", .align = TextAlign::Center},
                       Themed{.text = ThemeColor::TextDim});

  // The hands over everything else (created last, so drawn last), and a cap on their axis.
  clock.hourHand = makeHand(center, {8, 76}, ThemeColor::Text);
  clock.minuteHand = makeHand(center, {5, 118}, ThemeColor::Text);
  spawn(center,
        Transform2D{},
        BoxVisual{.size = {14, 14}, .cornerRadii = CornerRadii{7}},
        Themed{.box = ThemeColor::Accent});
  return clock;
}

// Moves the hands, the highlight and the digits to `time` (when it changed).
void show(Clock& clock, LocalTime time) {
  const int secondOfDay = (time.hour * 60 + time.minute) * 60 + time.second;
  if (secondOfDay == clock.shown) {
    return;
  }
  clock.shown = secondOfDay;

  // Hands as fractions of a turn; both move smoothly with the seconds.
  const float minutes = static_cast<float>(time.minute) + static_cast<float>(time.second) / 60;
  const float hours = static_cast<float>(time.hour % 12) + minutes / 60;
  clock.hourHand.set<Transform2D>({.rotation = hours / 12 * kTau});
  clock.minuteHand.set<Transform2D>({.rotation = minutes / 60 * kTau});

  // The numerals pointed at: the nearest one to each hand.
  const int hourNumeral = static_cast<int>(std::lround(hours)) % 12;
  const int minuteNumeral = static_cast<int>(std::lround(minutes / 5)) % 12;
  for (int i = 0; i < 12; ++i) {
    const bool pointedAt = i == hourNumeral || i == minuteNumeral;
    clock.numerals[i].set<Themed>({.text = pointedAt ? ThemeColor::Accent : ThemeColor::Text});
  }

  char text[16];
  std::snprintf(text, sizeof text, "%02d:%02d:%02d", time.hour, time.minute, time.second);
  clock.digits.ensure<TextVisual>().text = text;
}

// ---- The application -----------------------------------------------------------------

// The services: a window, its renderer and fonts.
fruit::Component<Application, IWindow, IRenderer, IClipboard, IFontCache> getRootComponent() {
  return fruit::createComponent()
      .registerProvider([] {
        return WindowConfig{.title = "Clock", .width = 340, .height = 340, .applicationId = PLUM_APP_ID};
      })
      .registerProvider([] { return AssetConfig{.root = programDirectory() / PLUM_APP_ASSETS_DIR}; })
      .install(getWindowComponent)
      .install(getRendererComponent)
      .install(getFontCacheComponent);
}

}  // namespace

int main() try {
  fruit::Injector<Application, IWindow, IRenderer, IClipboard, IFontCache> injector(getRootComponent);
  IWindow* window = injector.get<IWindow*>();

  flecs::world world;  // after the injector, so it is destroyed first
  UiSystem ui(world, injector.get<IClipboard*>());
  registerFontAssets(world, *injector.get<IFontCache*>(), "fonts/Inter-Regular.ttf");

  const flecs::entity root = world.entity("scene").set<Transform2D>({});
  // A panel that fills the window and keeps the dial in its middle.
  const flecs::entity panel = spawn(root,
                                    LayoutContainer{.align = LayoutAlign::Center, .justify = LayoutJustify::Center},
                                    surface(ThemeColor::Window));
  Clock clock = buildClock(panel);

  Application* app = injector.get<Application*>();
  app->setOnDemand(true);  // draw only when something changes: here, once a second
  app->run([&](IRenderer& renderer) {
    show(clock, now());
    ui.update(root, uiInput(*window, static_cast<float>(app->seconds())), renderer);
    ui.draw(root, renderer);
    app->requestFrameIn(std::min<double>(UiSystem::nextFrameIn(world), untilNextSecond()));
  });
} catch (const std::exception& error) {
  std::fprintf(stderr, "clock: %s\n", error.what());
  return EXIT_FAILURE;
}
