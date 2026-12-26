// SPDX-License-Identifier: MIT-0
// A minimal calculator: an 8-digit seven-segment display and a num pad with + - * /.
// Everything on screen is plain ECS: each segment is a BoxVisual whose color is switched
// on or off, and the keys are makeButton()s in a four-column grid. The keyboard works too.
#include <array>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <iterator>
#include <string>
#include <string_view>

#include <flecs.h>
#include <fruit/fruit.h>

#include "plum/app/application.hpp"
#include "plum/assets/font_cache.hpp"
#include "plum/assets/image_cache.hpp"  // AssetConfig
#include "plum/assets/program_directory.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/platform/window_component.hpp"
#include "plum/render/renderer_component.hpp"

using namespace plum;

namespace {

// ---- The display ---------------------------------------------------------------------

constexpr int kDigits = 8;
constexpr float kWidth = 24;      // one digit, without its decimal point
constexpr float kHeight = 44;
constexpr float kThickness = 4;   // of a segment
const glm::vec4 kLit{1.0F, 0.25F, 0.2F, 1.0F};
const glm::vec4 kUnlit{1.0F, 0.25F, 0.2F, 0.08F};

// Segments a b c d e f g and the decimal point: top-left corner and size of each.
//    aaa
//   f   b
//    ggg
//   e   c
//    ddd .
constexpr float kHalf = kHeight / 2, kSide = kHeight / 2 - 1.5F * kThickness;
const std::array<std::array<glm::vec2, 2>, 8> kSegments{{
    {{{kThickness, 0}, {kWidth - 2 * kThickness, kThickness}}},                      // a
    {{{kWidth - kThickness, kThickness}, {kThickness, kSide}}},                        // b
    {{{kWidth - kThickness, kHalf + kThickness / 2}, {kThickness, kSide}}},            // c
    {{{kThickness, kHeight - kThickness}, {kWidth - 2 * kThickness, kThickness}}},     // d
    {{{0, kHalf + kThickness / 2}, {kThickness, kSide}}},                              // e
    {{{0, kThickness}, {kThickness, kSide}}},                                          // f
    {{{kThickness, kHalf - kThickness / 2}, {kWidth - 2 * kThickness, kThickness}}},   // g
    {{{kWidth + 3, kHeight - kThickness}, {kThickness, kThickness}}},                  // .
}};

// Which segments a character lights: bit 0 = a ... bit 6 = g.
int segmentsOf(char c) {
  switch (c) {
    case '0': return 0x3F;
    case '1': return 0x06;
    case '2': return 0x5B;
    case '3': return 0x4F;
    case '4': return 0x66;
    case '5': return 0x6D;
    case '6': return 0x7D;
    case '7': return 0x07;
    case '8': return 0x7F;
    case '9': return 0x6F;
    case '-': return 0x40;
    case 'E': return 0x79;
    case 'r': return 0x50;
    case 'o': return 0x5C;
    default: return 0;  // blank
  }
}

std::array<std::array<flecs::entity, 8>, kDigits> segments;  // [digit][segment]

void buildDisplay(flecs::entity parent) {
  const flecs::entity display = spawn(
      parent,
      LayoutContainer{.direction = LayoutDirection::Row, .padding = glm::vec4{14}, .gap = 4,
                      .justify = LayoutJustify::Center},
      BoxVisual{.color = {0.05F, 0.03F, 0.03F, 1.0F}},
      Themed{.radius = ThemeRadius::Control});
  for (auto& digit : segments) {
    // A fixed-size cell; the segments inside are Floating, placed by hand.
    const flecs::entity cell = spawn(
        display,
        LayoutItem{.width = SizeRule::fixed(kWidth + 3 + kThickness), .height = SizeRule::fixed(kHeight)});
    for (int s = 0; s < 8; ++s) {
      digit[s] = spawn(cell, floatingAt(kSegments[s][0]),
                       BoxVisual{.size = kSegments[s][1], .color = kUnlit, .pivot = {0, 0},
                                 .cornerRadii = glm::vec4{1.5F}});
    }
  }
}

// Shows `text` right-aligned; a '.' lights the decimal point of the character before it.
void show(const std::string& text) {
  std::array<int, kDigits> lit{};  // segment bits per digit, bit 7 = the decimal point
  int digit = kDigits;
  for (auto c = text.rbegin(); c != text.rend() && digit > 0; ++c) {
    if (*c == '.') {
      lit[digit - 1] |= 0x80;  // belongs to the next character to the left
      continue;
    }
    lit[--digit] |= segmentsOf(*c);
  }
  for (int d = 0; d < kDigits; ++d) {
    for (int s = 0; s < 8; ++s) {
      segments[d][s].ensure<BoxVisual>().color = (lit[d] >> s & 1) != 0 ? kLit : kUnlit;
    }
  }
}

// ---- The calculator ------------------------------------------------------------------

std::string entry = "0";   // the number being typed
double total = 0;          // the result so far
char pending = 0;          // the operator waiting for its second number
bool typing = false;       // false: the next digit starts a new number

// The shortest form that fits the display ("Error" when nothing does).
std::string format(double value) {
  value += 0.0;  // -0 becomes 0
  for (int precision = kDigits; precision > 0; --precision) {
    char text[32];
    std::snprintf(text, sizeof text, "%.*g", precision, value);
    std::string shown = text;
    if (shown.find_first_of("ein") != std::string::npos) {
      break;  // an exponent, inf or nan
    }
    if (std::ssize(shown) - (shown.find('.') != std::string::npos ? 1 : 0) <= kDigits) {
      return shown;
    }
  }
  return "Error";
}

void press(char key) {
  if (key >= '0' && key <= '9') {
    if (!typing) {
      entry = "0";
      typing = true;
    }
    if (entry.size() < kDigits) {
      entry = entry == "0" ? std::string(1, key) : entry + key;
    }
    show(entry);
    return;
  }
  if (key == 'C') {
    entry = "0", total = 0, pending = 0, typing = false;
    show(entry);
    return;
  }
  // An operator or '=': finish the pending operation with the number typed.
  const double value = std::stod(entry);
  switch (pending) {
    case '+': total += value; break;
    case '-': total -= value; break;
    case '*': total *= value; break;
    case '/': total /= value; break;  // x / 0 is inf: shown as Error
    default: total = value; break;
  }
  pending = key == '=' ? '\0' : key;
  typing = false;
  entry = format(total);
  show(entry);
  if (entry == "Error") {
    entry = "0", total = 0, pending = 0;
  }
}

void buildKeypad(flecs::entity parent) {
  const flecs::entity pad = spawn(
      parent,
      LayoutContainer{.gap = 8, .align = LayoutAlign::Stretch, .columns = {SizeRule::grow(), SizeRule::grow(),
                                                                           SizeRule::grow(), SizeRule::grow()}});
  for (const char key : std::string{"789/456*123-C0=+"}) {
    const bool isDigit = key >= '0' && key <= '9';
    const flecs::entity button = makeButton(pad, std::string(1, key),
                                            {.role = isDigit ? ThemeColor::Raised : key == 'C' ? ThemeColor::Danger
                                                                                               : ThemeColor::Accent,
                                             .textSize = 22,
                                             .padding = {0, 12, 0, 12}});
    button.observe<Click>([key](Click&) { press(key); });
  }
}

// ---- The application -----------------------------------------------------------------

// The services: a window, its renderer and fonts.
fruit::Component<Application, IWindow, IRenderer, IClipboard, IFontCache> getRootComponent() {
  return fruit::createComponent()
      .registerProvider([] {
        return WindowConfig{.title = "Calculator", .width = 340, .height = 344, .applicationId = PLUM_APP_ID};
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
  // A column that fills the window: the display on top, the keys below.
  const flecs::entity panel = spawn(root,
                                    LayoutContainer{.padding = glm::vec4{16}, .gap = 16, .align = LayoutAlign::Stretch},
                                    surface(ThemeColor::Window));
  buildDisplay(panel);
  buildKeypad(panel);
  show("0");

  // The keyboard: keys bubble from the focused button up to the root (or arrive there when
  // nothing has focus). Typed characters for digits and operators, Enter for =, Escape for C.
  root.observe<TextInput>([](TextInput& input) {
    const char32_t c = input.codepoint == 'c' ? U'C' : input.codepoint;
    if (c < 128 && std::string_view{"0123456789+-*/=C"}.contains(static_cast<char>(c))) {
      press(static_cast<char>(c));
      input.handled = true;
    }
  });
  root.observe<KeyInput>([](KeyInput& input) {
    if (input.event.action != KeyAction::Press) {
      return;
    }
    if (input.event.key == Key::Enter || input.event.key == Key::Escape) {
      press(input.event.key == Key::Enter ? '=' : 'C');
      input.handled = true;  // not also a click on the focused button
    }
  });

  Application* app = injector.get<Application*>();
  app->setOnDemand(true);  // draw only when something changes
  app->run([&](IRenderer& renderer) {
    ui.update(root, uiInput(*window, app->seconds()), renderer);
    ui.draw(root, renderer);
    app->requestFrameIn(UiSystem::nextFrameIn(world));
  });
} catch (const std::exception& error) {
  std::fprintf(stderr, "calculator: %s\n", error.what());
  return EXIT_FAILURE;
}
