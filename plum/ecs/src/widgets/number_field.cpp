// NumberField: a text field for numbers between a minus and a plus button.
#include "widget_parts.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/text_field.hpp"

namespace plum {

using namespace detail;

namespace {

std::string format(const NumberField& n, float value) {
  char text[64];
  std::snprintf(text, sizeof text, "%.*f", std::max(n.decimals, 0), static_cast<double>(value));
  std::string result = text;
  if (result.starts_with('-') && result.find_first_not_of("-0.") == std::string::npos) {
    result.erase(0, 1);  // no "-0"
  }
  return result;
}

// Clamped to [min, max], snapped to steps from min (or 0), rounded to the shown decimals.
float normalized(const NumberField& n, float value) {
  if (n.step > 0.0F) {
    const float base = std::isfinite(n.min) ? n.min : 0.0F;
    value = base + (std::round((value - base) / n.step) * n.step);
  }
  const float scale = std::pow(10.0F, static_cast<float>(std::max(n.decimals, 0)));
  value = std::round(value * scale) / scale;
  return std::clamp(value, n.min, n.max);
}

void setValue(flecs::entity number, float value) {
  NumberField& n = number.ensure<NumberField>();
  value = normalized(n, value);
  if (alive(n.field)) {
    n.field.ensure<TextField>().editor.setText(format(n, value));  // also when unchanged: undo an invalid entry
  }
  if (value == n.value) {
    return;
  }
  n.value = value;
  number.modified<NumberField>();
  number.emit<ValueChanged>({value});
}

void stepBy(flecs::entity number, float steps) {
  const NumberField& n = number.get<NumberField>();
  setValue(number, n.value + (steps * (n.step > 0.0F ? n.step : 1.0F)));
}

// Applies what was typed; text that is not a number goes back to the value.
void apply(flecs::entity number) {
  const NumberField& n = number.get<NumberField>();
  if (!alive(n.field)) {
    return;
  }
  std::string text = n.field.get<TextField>().text();
  std::replace(text.begin(), text.end(), ',', '.');
  char* end = nullptr;
  const float parsed = std::strtof(text.c_str(), &end);
  const bool valid = !text.empty() && end != nullptr && *end == '\0' && std::isfinite(parsed);
  setValue(number, valid ? parsed : n.value);
}

flecs::entity stepper(flecs::entity number, const char* text, float steps, float size) {
  const flecs::entity button = makeButton(number, text, {.textSize = size, .padding = {9, 3, 9, 3}}).add<WidgetPart>();
  onClick(button, [number, steps](flecs::entity) { stepBy(number, steps); });
  return button;
}

}  // namespace

namespace detail {

void setUpNumberField(flecs::entity number) {
  number.add<NumberFieldReady>();
  if (!number.has<LayoutContainer>()) {
    number.set<LayoutContainer>({.direction = LayoutDirection::Row, .gap = 4, .align = LayoutAlign::Center});
  }
  const NumberField n = number.get<NumberField>();
  const float size = n.size > 0.0F ? n.size : themeOf(number.world()).textSize;
  const flecs::entity minus = n.buttons ? stepper(number, "\xE2\x88\x92", -1.0F, size)  // U+2212 minus sign
                                        : flecs::entity{};
  const flecs::entity field =
      number.world().entity()
          .child_of(number)
          .add<WidgetPart>()
          .set<LayoutItem>({SizeRule::fixed(n.width), SizeRule::fit()})
          .set<TextField>({.size = size, .align = TextAlign::Right,
                           .accepts = n.decimals > 0 ? textFilters::decimal : [](char32_t c) {
                             return textFilters::digits(c) || c == U'-';
                           }});
  const flecs::entity plus = n.buttons ? stepper(number, "+", 1.0F, size) : flecs::entity{};
  field.observe<TextSubmitted>([number] { apply(number); });
  field.observe<FocusLost>([number] { apply(number); });
  // Up/Down are not used by a single-line field, so they bubble here.
  number.observe<KeyInput>([number](KeyInput& input) {
    if (input.event.action == KeyAction::Release) {
      return;
    }
    switch (input.event.key) {
      case Key::Up: stepBy(number, 1.0F); break;
      case Key::Down: stepBy(number, -1.0F); break;
      default: return;
    }
    input.handled = true;
  });
  NumberField& state = number.ensure<NumberField>();
  state.field = field;
  state.minus = minus;
  state.plus = plus;
  state.value = normalized(state, state.value);
  number.modified<NumberField>();
  field.ensure<TextField>().editor.setText(format(state, state.value));
}

void updateNumberField(flecs::entity number) {
  const NumberField& n = number.get<NumberField>();
  if (!alive(n.field) || n.field.has<Focused>()) {
    return;  // being edited: applies on Enter or when it loses focus
  }
  const std::string text = format(n, n.value);
  if (n.field.get<TextField>().text() != text) {
    n.field.ensure<TextField>().editor.setText(text);  // the value changed from code
  }
}

}  // namespace detail

}  // namespace plum
