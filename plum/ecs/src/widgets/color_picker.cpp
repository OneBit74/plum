// SPDX-License-Identifier: MPL-2.0
// ColorPicker, and the HSV and hex helpers.
#include "widget_parts.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <initializer_list>

#include "plum/core/profiling.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/text/utf8.hpp"

namespace plum {

using namespace detail;  // the shared helpers and per-type steps (widget_parts.hpp)

namespace {

constexpr float kBarHeight = 12.0F;

flecs::entity part(flecs::entity parent, const DrawOrder& order) {
  return parent.world().entity().child_of(parent).add<WidgetPart>().set<Transform2D>({}).set<DrawOrder>(order);
}

// A bar's colors are built from several boxes (gradient segments, checker cells); they sit
// in a track that clips them to the bar with the theme's control corners. The marker stays
// outside the track (it reaches past the bar).
flecs::entity barTrack(flecs::entity bar, const DrawOrder& order, float width) {
  return part(bar, order)
      .set<ClipsChildren>({.size = {width, kBarHeight}})
      .set<Themed>({.radius = ThemeRadius::Control});
}

// The user changed the color (field, bars or hex): store it and tell observers.
void pickerChanged(flecs::entity picker, glm::vec3 hsv, float alpha) {
  ColorPicker& p = picker.ensure<ColorPicker>();
  ColorPickerState& state = picker.ensure<ColorPickerState>();
  state.hsv = hsv;
  p.color = glm::vec4{hsvToRgb(hsv), alpha};
  state.shown = glm::vec4{-1.0F};  // redraw the parts
  picker.modified<ColorPicker>();
  picker.emit<ColorChanged>({p.color});
}

// A HSV for `rgb` that keeps `previousHue` (and saturation) where RGB has none.
glm::vec3 hsvKeepingHue(glm::vec3 rgb, glm::vec3 previous) {
  glm::vec3 hsv = rgbToHsv(rgb);
  if (hsv.z <= 0.0F) {
    return {previous.x, previous.y, 0.0F};  // black: any hue and saturation
  }
  if (hsv.y <= 0.0F) {
    hsv.x = previous.x;  // grey: any hue
  }
  return hsv;
}

// Arrow keys on a part, in its own coordinates; the paging keys go along the field's height or
// the bar.
void onPartKey(flecs::entity self, KeyInput& input) {
  const ColorPartOf at = self.get<ColorPartOf>();
  const bool field = at.part == ColorPart::Field;
  if (!adjusts(input.event) || widgetOf<ColorPicker>(at.picker) == nullptr) {
    return;
  }
  glm::vec2 value = colorPartValue(at.picker, at.part);
  if (const std::optional<LocalArrow> arrow = localArrow(self, input.event.key)) {
    if (!field && arrow->axis != 0) {
      return;
    }
    value[arrow->axis] += arrow->sign * (arrow->axis == 1 ? -kKeyStep : kKeyStep);  // the value grows upwards
  } else {
    switch (input.event.key) {
      case Key::PageUp:
        value[field ? 1 : 0] += kKeyPage;
        break;
      case Key::PageDown:
        value[field ? 1 : 0] -= kKeyPage;
        break;
      case Key::Home:
        value.x = 0.0F;
        break;
      case Key::End:
        value.x = 1.0F;
        break;
      default:
        return;
    }
  }
  input.handled = true;
  setColorPartValue(at.picker, at.part, value);
}

void makeAdjustablePart(flecs::entity part, flecs::entity picker, ColorPart which) {
  makeAdjustable(part);
  part.set<ColorPartOf>({picker, which});
  part.observe<PointerHeld>([picker, which](PointerHeld& held) {
    if (const ColorPicker* options = widgetOf<ColorPicker>(picker); options != nullptr) {
      const float size = options->size;
      setColorPartValue(picker, which, {held.local.x / size, 1.0F - (held.local.y / size)});
    }
  });
  part.observe<KeyInput>([part](KeyInput& input) { onPartKey(part, input); });
}

// --- The parts, kept in `state` ---

// Saturation (left to right) and value (top to bottom) for the current hue: white -> hue,
// then transparent -> black over it.
void makeField(flecs::entity picker, ColorPickerState& state, const DrawOrder& order, float size) {
  state.field = part(picker, order)
                    .set<LayoutItem>({SizeRule::fixed(size), SizeRule::fixed(size)})
                    .set<GradientVisual>({})
                    .add<TracksPointer>();
  styleCorners(state.field, ThemeRadius::Control);
  styleCorners(part(state.field, order).set<GradientVisual>({.from = {0, 0, 0, 0}, .to = {0, 0, 0, 1},
                                                             .vertical = true, .size = glm::vec2{size}}),
               ThemeRadius::Control);
  // The marker: a white ring with a thin dark ring around it (round, so it reads as a point).
  state.fieldMarker = part(state.field, order).set<BorderVisual>({.size = {12, 12}, .width = 2, .color = {1, 1, 1, 1}});
  styleCorners(state.fieldMarker, ThemeRadius::Round);
  styleCorners(part(state.fieldMarker, order).set<Transform2D>({.position = {-1, -1}})
                   .set<BorderVisual>({.size = {14, 14}, .width = 1, .color = {0, 0, 0, 0.6F}}),
               ThemeRadius::Round);
}

// Hue: six gradients around the color wheel.
void makeHueBar(flecs::entity picker, ColorPickerState& state, const DrawOrder& order, float size) {
  state.hueBar = part(picker, order)
                     .set<LayoutItem>({SizeRule::fixed(size), SizeRule::fixed(kBarHeight)})
                     .set<FocusRingMargin>({{3, 2}})
                     .add<TracksPointer>();
  styleCorners(state.hueBar, ThemeRadius::Control);  // for the focus ring; its track draws them
  const flecs::entity hueTrack = barTrack(state.hueBar, order, size);
  for (int i = 0; i < 6; ++i) {
    const float from = static_cast<float>(i) / 6.0F;
    const float to = static_cast<float>(i + 1) / 6.0F;
    part(hueTrack, order)
        .set<Transform2D>({.position = {from * size, 0.0F}})
        .set<GradientVisual>({.from = glm::vec4{hsvToRgb({from, 1, 1}), 1}, .to = glm::vec4{hsvToRgb({to, 1, 1}), 1},
                              .size = {(size / 6.0F) + (i < 5 ? 1.0F : 0.0F), kBarHeight}});
    // (Each segment reaches 1 px under the next: their antialiased fractional edges would
    // otherwise let the background show through as thin seams.)
  }
  state.hueMarker = part(state.hueBar, order).set<BorderVisual>({.size = {6, kBarHeight + 4}, .width = 2, .color = {1, 1, 1, 1}});
  styleCorners(state.hueMarker, ThemeRadius::Round);
}

// Alpha: the color from transparent to opaque over a checkerboard.
void makeAlphaBar(flecs::entity picker, ColorPickerState& state, const DrawOrder& order, float size) {
  state.alphaBar = part(picker, order)
                       .set<LayoutItem>({SizeRule::fixed(size), SizeRule::fixed(kBarHeight)})
                       .set<FocusRingMargin>({{3, 2}})  // its marker reaches out
                       .add<TracksPointer>();
  styleCorners(state.alphaBar, ThemeRadius::Control);
  const flecs::entity alphaTrack = barTrack(state.alphaBar, order, size);
  constexpr float kCell = 6.0F;
  for (int y = 0; y < 2; ++y) {
    for (int x = 0; static_cast<float>(x) * kCell < size; ++x) {
      const float light = (x + y) % 2 == 0 ? 0.85F : 0.6F;
      part(alphaTrack, order)
          .set<Transform2D>({.position = {static_cast<float>(x) * kCell, static_cast<float>(y) * kCell}})
          .set<BoxVisual>({.size = {std::min(kCell, size - (static_cast<float>(x) * kCell)), kCell},
                           .color = {light, light, light, 1}, .pivot = {0, 0}});
    }
  }
  state.alphaFill = part(alphaTrack, order).set<GradientVisual>({.size = {size, kBarHeight}});
  state.alphaMarker =
      part(state.alphaBar, order).set<BorderVisual>({.size = {6, kBarHeight + 4}, .width = 2, .color = {1, 1, 1, 1}});
  styleCorners(state.alphaMarker, ThemeRadius::Round);
}

// Swatch and hex entry.
void makeSwatchAndHex(flecs::entity picker, ColorPickerState& state, const DrawOrder& order, bool alpha) {
  const flecs::entity row = state.entry = part(picker, order)
                                              .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()})
                                              .set<LayoutContainer>({.direction = LayoutDirection::Row, .gap = 8, .align = LayoutAlign::Center});
  state.swatch = part(row, order)
                     .set<LayoutItem>({SizeRule::fixed(28), SizeRule::fixed(22)})
                     .set<BoxVisual>({})
                     .set<BorderVisual>({.width = 1})
                     .set<Themed>({.border = ThemeColor::Border, .radius = ThemeRadius::Control});
  state.hex = part(row, order)
                  .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()})
                  .set<TextField>({.textSize = 14.0F, .placeholder = alpha ? "#RRGGBBAA" : "#RRGGBB", .padding = {6, 3}, .maxLength = alpha ? 9U : 7U, .accepts = textFilters::hexDigits});
}

// The hex entry's text, when it is a color.
void applyHex(flecs::entity picker) {
  if (widgetOf<ColorPicker>(picker) == nullptr) {
    return;
  }
  const ColorPicker& now = picker.get<ColorPicker>();
  const ColorPickerState& state = picker.get<ColorPickerState>();
  if (const std::optional<glm::vec4> parsed = colorFromHex(state.hex.get<TextField>().text)) {
    const glm::vec4 color = now.alpha ? *parsed : glm::vec4{glm::vec3{*parsed}, 1.0F};
    if (color != now.color) {
      pickerChanged(picker, hsvKeepingHue(glm::vec3{color}, state.hsv), color.a);
    }
  }
}

void makeParts(flecs::entity picker) {
  const DrawOrder order = picker.has<DrawOrder>() ? picker.get<DrawOrder>() : DrawOrder{};
  const ColorPicker options = picker.get<ColorPicker>();
  ColorPickerState state{.hsv = hsvKeepingHue(glm::vec3{options.color}, picker.get<ColorPickerState>().hsv)};
  makeField(picker, state, order, options.size);
  makeHueBar(picker, state, order, options.size);
  if (options.alpha) {
    makeAlphaBar(picker, state, order, options.size);
  }
  makeSwatchAndHex(picker, state, order, options.alpha);
  picker.set<ColorPickerState>(state);

  makeAdjustablePart(state.field, picker, ColorPart::Field);
  makeAdjustablePart(state.hueBar, picker, ColorPart::Hue);
  if (alive(state.alphaBar)) {
    makeAdjustablePart(state.alphaBar, picker, ColorPart::Alpha);
  }
  state.hex.observe<TextChanged>([picker] { applyHex(picker); });
  state.hex.observe<TextSubmitted>([picker] { applyHex(picker); });
}

// Whether the parts are all there (code may delete one), made for the picker's present size and
// with the bars it asks for.
bool partsFit(flecs::entity picker) {
  const ColorPicker& options = picker.get<ColorPicker>();
  const ColorPickerState& state = picker.get<ColorPickerState>();
  const auto whole = [](std::initializer_list<flecs::entity> parts) { return std::ranges::all_of(parts, alive); };
  return whole({state.field, state.fieldMarker, state.hueBar, state.hueMarker, state.swatch, state.hex}) &&
         state.field.get<LayoutItem>().width.value == options.size && alive(state.alphaBar) == options.alpha &&
         (!options.alpha || whole({state.alphaFill, state.alphaMarker}));
}

void removeParts(flecs::entity picker) {
  const ColorPickerState state = picker.get<ColorPickerState>();
  for (const flecs::entity part : {state.field, state.hueBar, state.alphaBar, state.entry}) {
    if (alive(part)) {
      part.destruct();
    }
  }
}
}  // namespace

namespace detail {

glm::vec2 colorPartValue(flecs::entity picker, ColorPart part) {
  const glm::vec3 hsv = picker.get<ColorPickerState>().hsv;
  switch (part) {
    case ColorPart::Field:
      return {hsv.y, hsv.z};
    case ColorPart::Hue:
      return {hsv.x, 0.0F};
    case ColorPart::Alpha:
      return {picker.get<ColorPicker>().color.a, 0.0F};
  }
  return glm::vec2{0.0F};
}

void setColorPartValue(flecs::entity picker, ColorPart part, glm::vec2 value) {
  const float alphaBefore = picker.get<ColorPicker>().color.a;
  const glm::vec3 before = picker.get<ColorPickerState>().hsv;
  value = glm::clamp(value, glm::vec2{0.0F}, glm::vec2{1.0F});
  glm::vec3 hsv = before;
  float alpha = alphaBefore;
  switch (part) {
    case ColorPart::Field:
      hsv = {hsv.x, value};
      break;
    case ColorPart::Hue:
      hsv.x = std::min(value.x, 0.9999F);
      break;
    case ColorPart::Alpha:
      alpha = value.x;
      break;
  }
  if (hsv != before || alpha != alphaBefore) {
    pickerChanged(picker, hsv, alpha);
  }
}

void setUpColorPicker(flecs::entity picker) {
  if (!picker.has<LayoutContainer>()) {
    picker.set<LayoutContainer>({.direction = LayoutDirection::Column, .gap = 6});
  }
  makeParts(picker);
  picker.add<ColorPickerReady>();
}

void updateColorPicker(flecs::entity picker) {
  if (!partsFit(picker)) {
    removeParts(picker);
    makeParts(picker);
  }
  const ColorPicker& p = picker.get<ColorPicker>();
  ColorPickerState& s = picker.ensure<ColorPickerState>();
  keepKeysAlong(s.field, {true, true});
  keepKeysAlong(s.hueBar, {true, false});
  if (alive(s.alphaBar)) {
    keepKeysAlong(s.alphaBar, {true, false});
  }
  if (s.shown == p.color) {
    return;
  }
  // Set from code when the color no longer matches the stored HSV (the widget keeps them
  // in step itself).
  const glm::vec3 fromHsv = hsvToRgb(s.hsv);
  if (glm::any(glm::greaterThan(glm::abs(fromHsv - glm::vec3{p.color}), glm::vec3{1e-4F}))) {
    s.hsv = hsvKeepingHue(glm::vec3{p.color}, s.hsv);
  }
  s.shown = p.color;
  const glm::vec3 hue = hsvToRgb({s.hsv.x, 1.0F, 1.0F});
  const glm::vec3 rgb{p.color};
  s.field.ensure<GradientVisual>() = {.from = {1, 1, 1, 1}, .to = glm::vec4{hue, 1.0F}};
  s.fieldMarker.ensure<Transform2D>().position = glm::vec2{s.hsv.y * p.size, (1.0F - s.hsv.z) * p.size} - 6.0F;
  s.hueMarker.ensure<Transform2D>().position = {(s.hsv.x * p.size) - 3.0F, -2.0F};
  if (alive(s.alphaFill)) {
    s.alphaFill.ensure<GradientVisual>() = {.from = glm::vec4{rgb, 0.0F}, .to = glm::vec4{rgb, 1.0F}, .size = {p.size, kBarHeight}};
    s.alphaMarker.ensure<Transform2D>().position = {(p.color.a * p.size) - 3.0F, -2.0F};
  }
  s.swatch.ensure<BoxVisual>().color = p.color;
  // The hex field follows unless the user is typing in it.
  if (!s.hex.has<Focused>()) {
    const std::string text = colorToHex(p.color, p.alpha);
    if (s.hex.get<TextField>().text != text) {
      s.hex.ensure<TextField>().text = text;
      s.hex.modified<TextField>();
    }
  }
}
}  // namespace detail

glm::vec3 hsvToRgb(glm::vec3 hsv) {
  const float h = (hsv.x - std::floor(hsv.x)) * 6.0F;
  const float s = std::clamp(hsv.y, 0.0F, 1.0F);
  const float v = std::clamp(hsv.z, 0.0F, 1.0F);
  const auto channel = [&](float n) {
    const float k = std::fmod(n + h, 6.0F);
    return v - (v * s * std::clamp(std::min(k, 4.0F - k), 0.0F, 1.0F));
  };
  return {channel(5.0F), channel(3.0F), channel(1.0F)};
}

glm::vec3 rgbToHsv(glm::vec3 rgb) {
  const float high = std::max({rgb.r, rgb.g, rgb.b});
  const float low = std::min({rgb.r, rgb.g, rgb.b});
  const float range = high - low;
  float h = 0.0F;
  if (range > 0.0F) {
    if (high == rgb.r) {
      h = std::fmod(((rgb.g - rgb.b) / range) + 6.0F, 6.0F);
    } else if (high == rgb.g) {
      h = ((rgb.b - rgb.r) / range) + 2.0F;
    } else {
      h = ((rgb.r - rgb.g) / range) + 4.0F;
    }
  }
  return {h / 6.0F, high > 0.0F ? range / high : 0.0F, high};
}

std::string colorToHex(glm::vec4 color, bool withAlpha) {
  constexpr char kDigits[] = "0123456789ABCDEF";
  std::string out = "#";
  const auto put = [&](float c) {
    const int value = static_cast<int>(std::lround(std::clamp(c, 0.0F, 1.0F) * 255.0F));
    out += kDigits[value >> 4];
    out += kDigits[value & 15];
  };
  put(color.r);
  put(color.g);
  put(color.b);
  if (withAlpha) {
    put(color.a);
  }
  return out;
}

std::optional<glm::vec4> colorFromHex(std::string_view text) {
  if (!text.empty() && text.front() == '#') {
    text.remove_prefix(1);
  }
  const auto digit = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  };
  std::vector<int> values;
  for (const char c : text) {
    const int d = digit(c);
    if (d < 0) {
      return std::nullopt;
    }
    values.push_back(d);
  }
  if (values.size() == 3) {  // #RGB: each digit doubled
    return glm::vec4{static_cast<float>(values[0] * 17) / 255.0F, static_cast<float>(values[1] * 17) / 255.0F,
                     static_cast<float>(values[2] * 17) / 255.0F, 1.0F};
  }
  if (values.size() != 6 && values.size() != 8) {
    return std::nullopt;
  }
  glm::vec4 color{1.0F};
  for (std::size_t i = 0; i < values.size() / 2; ++i) {
    color[static_cast<glm::length_t>(i)] = static_cast<float>((values[2 * i] * 16) + values[(2 * i) + 1]) / 255.0F;
  }
  return color;
}

}  // namespace plum
