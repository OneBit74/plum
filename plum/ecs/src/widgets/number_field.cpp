// SPDX-License-Identifier: MPL-2.0
// NumberField: a text field for numbers between a minus and a plus button.
#include "widget_parts.hpp"
#include "mixed_number.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <optional>
#include <string>

#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/text_field.hpp"

namespace plum {

using namespace detail;

namespace {

constexpr int kMostDecimals = 17;
constexpr const char* kMixed = "\xE2\x80\x93";  // U+2013

std::string format(const NumberField& n, double value) {
  // Room for the largest double written out (309 digits) and as many decimals as mean anything.
  char text[400];
  std::snprintf(text, sizeof text, "%.*f", std::clamp(n.decimals, 0, kMostDecimals), value);
  std::string result = text;
  if (result.starts_with('-') && result.find_first_not_of("-0.") == std::string::npos) {
    result.erase(0, 1);  // no "-0"
  }
  return result;
}

// Clamped to [min, max], snapped to steps from min (or 0), rounded to the shown decimals.
double normalized(const NumberField& n, double value) {
  if (n.step > 0.0) {
    const double base = std::isfinite(n.min) ? n.min : 0.0;
    value = base + (std::round((value - base) / n.step) * n.step);
  }
  const double scale = std::pow(10.0, std::clamp(n.decimals, 0, kMostDecimals));
  // A number too large to have such decimals is left as it is.
  if (const double scaled = value * scale; std::abs(scaled) < 0x1p53) {
    value = std::round(scaled) / scale;
  }
  return std::clamp(value, n.min, n.max);
}

flecs::entity fieldOf(flecs::entity number) { return number.get<NumberFieldState>().field; }

}  // namespace

void detail::setNumberValue(flecs::entity number, double value) {
  NumberField& n = number.ensure<NumberField>();
  value = normalized(n, value);
  if (const flecs::entity field = fieldOf(number); alive(field)) {
    TextField& shown = field.ensure<TextField>();
    shown.text = format(n, value);
    shown.placeholder.clear();  // MixedNumber's
    field.modified<TextField>();  // also when unchanged: undo an invalid entry
  }
  const bool mixed = number.has<MixedNumber>();
  if (value == n.value && !mixed) {
    return;
  }
  n.value = value;
  if (mixed) {  // after the last use of `n`: the entity's components move
    number.remove<MixedNumber>();
  }
  number.modified<NumberField>();
  number.emit<ValueChanged>({value});
}

void detail::stepNumber(flecs::entity number, double steps) {
  const NumberField& n = number.get<NumberField>();
  setNumberValue(number, n.value + (steps * (n.step > 0.0 ? n.step : 1.0)));
}

namespace {

// Applies what was typed; text that is not a number goes back to the value.
void apply(flecs::entity number) {
  if (widgetOf<NumberField>(number) == nullptr) {
    return;
  }
  const flecs::entity field = fieldOf(number);
  if (!alive(field)) {
    return;
  }
  std::string text = field.get<TextField>().text;
  std::replace(text.begin(), text.end(), ',', '.');
  char* end = nullptr;
  const double parsed = std::strtod(text.c_str(), &end);
  const bool valid = !text.empty() && end != nullptr && *end == '\0' && std::isfinite(parsed);
  if (!valid && number.has<MixedNumber>()) {
    field.ensure<TextField>().text.clear();  // they stay as they are
    field.modified<TextField>();
    return;
  }
  setNumberValue(number, valid ? parsed : number.get<NumberField>().value);
}

flecs::entity stepper(flecs::entity number, const char* text, double steps, float size) {
  const flecs::entity button = makeButton(number, text, {.textSize = size, .padding = {9, 3, 9, 3}}).add<WidgetPart>();
  onClick(button, [number, steps](flecs::entity) {
    if (widgetOf<NumberField>(number) != nullptr) {
      stepNumber(number, steps);
    }
  });
  return button;
}

constexpr float kScrubStart = 4.0F;     // pixels the pointer moves before a press drags the value
constexpr double kScrubPerStep = 4.0;   // pixels per step
constexpr double kScrubFaster = 10.0;   // with Shift; with Alt as much slower

// A press held on the text field of a NumberField with `scrub`: moved sideways (in the field's
// own coordinates) it changes the value, unless the text was being edited at the press.
void onFieldHeld(flecs::entity number, const PointerHeld& held) {
  if (!number.has<NumberField>() || !number.has<NumberScrub>()) {
    return;
  }
  const NumberField& n = number.get<NumberField>();
  NumberScrub& scrub = number.ensure<NumberScrub>();
  if (!scrub.held) {  // the press
    scrub = {.held = true, .editing = !n.scrub || fieldOf(number).has<Focused>(), .start = held.local.x, .last = held.local.x, .from = n.value, .wanted = n.value, .mixed = number.has<MixedNumber>()};
  }
  if (!scrub.editing && !scrub.active && std::abs(held.local.x - scrub.start) >= kScrubStart) {
    scrub.active = true;
    // From where it began, however far the pointer went since the last frame.
    scrub.last = scrub.start + std::copysign(kScrubStart, held.local.x - scrub.start);
    fieldOf(number).ensure<TextFieldState>().dragging = false;  // no selecting text
  }
  std::optional<double> value;
  if (scrub.active && held.local.x != scrub.last) {
    const double speed = held.modifiers.shift ? kScrubFaster : held.modifiers.alt ? 1.0 / kScrubFaster
                                                                                  : 1.0;
    const double moved = static_cast<double>(held.local.x - scrub.last) / kScrubPerStep * speed * (n.step > 0.0 ? n.step : 1.0);
    // Unrounded, so slow moves add up; within the limits, so turning back acts at once.
    scrub.wanted = std::clamp(scrub.wanted + moved, n.min, n.max);
    scrub.last = held.local.x;
    value = scrub.wanted;
  }
  if (held.released) {
    // Not left in the text: the next drag is to change the value again.
    if (scrub.active) {
      requestFocus(number.world(), {});
    }
    scrub = {};
  }
  if (value) {
    setNumberValue(number, *value);
  }
}

// Escape: back to the value before the drag, whose press does nothing more. False without one.
bool cancelScrub(flecs::entity number) {
  NumberScrub* scrub = number.try_get_mut<NumberScrub>();
  if (scrub == nullptr || !scrub->active) {
    return false;
  }
  scrub->active = false;
  scrub->editing = true;  // until the release
  const double from = scrub->from;
  requestFocus(number.world(), {});
  if (scrub->mixed) {
    number.ensure<NumberField>().value = from;
    number.modified<NumberField>();
    number.add<MixedNumber>();
    number.emit<ValueChanged>({std::numeric_limits<double>::quiet_NaN()});
    return true;
  }
  setNumberValue(number, from);
  return true;
}

}  // namespace

namespace detail {

void setUpNumberField(flecs::entity number) {
  number.add<NumberFieldReady>();
  number.set<NumberScrub>({});
  if (!number.has<LayoutContainer>()) {
    number.set<LayoutContainer>({.direction = LayoutDirection::Row, .gap = 4, .align = LayoutAlign::Center});
  }
  const NumberField n = number.get<NumberField>();
  const float size = n.textSize > 0.0F ? n.textSize : themeOf(number.world()).textSize;
  const flecs::entity minus = n.buttons ? stepper(number, "\xE2\x88\x92", -1.0, size)  // U+2212 minus sign
                                        : flecs::entity{};
  const flecs::entity field =
      number.world().entity().child_of(number).add<WidgetPart>().add<TracksPointer>()  // presses held: dragging the value (NumberField::scrub)
          .set<detail::FingerDrags>({.vertical = false})
          .set<LayoutItem>({SizeRule::fixed(n.width), SizeRule::fit()})
          .set<TextField>({.textSize = size, .align = TextAlign::Right, .accepts = n.decimals > 0 ? textFilters::decimal : [](char32_t c) {
                             return textFilters::digits(c) || c == U'-';
                           }});
  const flecs::entity plus = n.buttons ? stepper(number, "+", 1.0, size) : flecs::entity{};
  field.observe<TextSubmitted>([number] { apply(number); });
  field.observe<FocusLost>([number] { apply(number); });
  field.observe<PointerHeld>([number](PointerHeld& held) { onFieldHeld(number, held); });
  // Up/Down are not used by a single-line field, so they bubble here.
  number.observe<KeyInput>([number](KeyInput& input) {
    if (input.event.action == KeyAction::Release || !number.has<NumberField>()) {
      return;
    }
    switch (input.event.key) {
      case Key::Up:
        stepNumber(number, 1.0);
        break;
      case Key::Down:
        stepNumber(number, -1.0);
        break;
      case Key::Escape:
        if (!cancelScrub(number)) {
          return;
        }
        break;
      default:
        return;
    }
    input.handled = true;
  });
  number.set<NumberFieldState>({.field = field, .minus = minus, .plus = plus});
  NumberField& state = number.ensure<NumberField>();
  state.value = normalized(state, state.value);
  number.modified<NumberField>();
  field.ensure<TextField>().text = format(state, state.value);
  field.modified<TextField>();
}

void updateNumberField(flecs::entity number) {
  const NumberField& n = number.get<NumberField>();
  const flecs::entity field = fieldOf(number);
  if (!alive(field) || field.has<Focused>()) {
    return;  // being edited: applies on Enter or when it loses focus
  }
  const bool mixed = number.has<MixedNumber>();
  const std::string text = mixed ? std::string{} : format(n, n.value);
  const char* placeholder = mixed ? kMixed : "";
  if (const TextField& shown = field.get<TextField>(); shown.text != text || shown.placeholder != placeholder) {
    TextField& changed = field.ensure<TextField>();
    changed.text = text;
    changed.placeholder = placeholder;
    field.modified<TextField>();  // the value changed from code
  }
}

}  // namespace detail

}  // namespace plum
