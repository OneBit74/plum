#include "engine/ecs/widgets.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "engine/core/profiling.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/text_field.hpp"
#include "engine/ecs/theme.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/render/affine2d.hpp"
#include "engine/text/utf8.hpp"

namespace engine {
namespace {

// Set-up markers, so each widget part is configured once.
struct ReorderItem {};
struct HandleReady {};
struct SliderReady {};
struct DropdownReady {};
struct ColorPickerReady {};

bool alive(flecs::entity e) { return e.id() != 0 && e.is_alive(); }

// A part's box: an explicit color, or a theme role (resolved when drawing, so theme
// changes show at once). `interactive`: state colors (hover, press...) from it.
void styleBox(flecs::entity e, const std::optional<glm::vec4>& color, ThemeColor role, bool interactive) {
  Themed themed = e.has<Themed>() ? e.get<Themed>() : Themed{};
  if (color) {
    themed.box.reset();
    e.ensure<BoxVisual>().color = *color;
    if (interactive) {
      e.set<InteractiveColors>(InteractiveColors::fromBase(*color));
    }
  } else {
    themed.box = role;
    themed.interactive = interactive;
    if (e.has<InteractiveColors>()) {
      e.remove<InteractiveColors>();
    }
  }
  e.set<Themed>(themed);
}

// A part's corners: the theme's radius for `role` (resolved when drawing), unless the
// part already has a radius role or its own BoxVisual::cornerRadii.
void styleCorners(flecs::entity e, ThemeRadius role) {
  Themed themed = e.has<Themed>() ? e.get<Themed>() : Themed{};
  const BoxVisual* box = e.try_get<BoxVisual>();
  if (themed.radius || (box != nullptr && box->cornerRadii != CornerRadii{0.0F})) {
    return;
  }
  themed.radius = role;
  e.set<Themed>(themed);
}

// A part's text color: explicit, or a theme role.
void styleText(flecs::entity e, const std::optional<glm::vec4>& color, ThemeColor role) {
  Themed themed = e.has<Themed>() ? e.get<Themed>() : Themed{};
  if (color) {
    themed.text.reset();
    e.ensure<TextVisual>().color = *color;
  } else {
    themed.text = role;
  }
  e.set<Themed>(themed);
}

// --- ReorderableChildren ---

void setUpReorderItem(flecs::entity container, flecs::entity item, const std::string& kind) {
  item.set<Draggable>({.dropKind = kind}).set<DropTarget>({.accepts = kind}).add<ReorderItem>();
  item.observe<Drop>([item, container](Drop& drop) {
    const LayoutRect* rect = item.try_get<LayoutRect>();
    const LayoutContainer* layout = container.try_get<LayoutContainer>();
    if (rect == nullptr || !alive(drop.dragged) || drop.dragged.parent() != container) {
      return;
    }
    const int axis = layout != nullptr && layout->direction == LayoutDirection::Row ? 0 : 1;
    if (drop.local[axis] < rect->size[axis] * 0.5F) {
      placeBefore(drop.dragged, item);
    } else {
      placeAfter(drop.dragged, item);
    }
    container.emit<Reordered>({drop.dragged});
  });
}

// --- ResizeHandle ---

flecs::entity handleTarget(flecs::entity handle, const ResizeHandle& resize) {
  return alive(resize.target) ? resize.target : handle.parent();
}

void setUpHandle(flecs::entity handle) {
  if (!handle.has<BoxVisual>()) {
    handle.set<BoxVisual>({}).set<Themed>({.box = ThemeColor::Border});
  }
  handle.set<Draggable>({.threshold = 0.0F}).add<Floating>().add<HandleReady>();
  handle.observe<DragMove>([handle](DragMove& move) {
    const ResizeHandle& resize = handle.get<ResizeHandle>();
    const flecs::entity target = handleTarget(handle, resize);
    if (!alive(target)) {
      return;
    }
    const LayoutRect* rect = target.try_get<LayoutRect>();
    const glm::vec2 floor = glm::max(resize.min, rect != nullptr ? rect->contentMin : glm::vec2{0.0F});
    const glm::vec2 wanted = glm::clamp(move.position + resize.size, floor, glm::max(resize.max, floor));
    LayoutItem& item = target.ensure<LayoutItem>();
    if (resize.horizontal) {
      item.width = SizeRule::fixed(wanted.x);
    }
    if (resize.vertical) {
      item.height = SizeRule::fixed(wanted.y);
    }
    target.modified<LayoutItem>();
  });
}

void placeHandle(flecs::entity handle, const ResizeHandle& resize) {
  const flecs::entity target = handleTarget(handle, resize);
  const LayoutRect* rect = alive(target) ? target.try_get<LayoutRect>() : nullptr;
  if (rect == nullptr || handle.has<Dragging>()) {
    return;  // while dragged it follows the pointer
  }
  handle.ensure<Transform2D>().position = rect->size - resize.size;
  // The grip sits in the target's bottom-right corner: round that corner like the target's,
  // so the grip does not poke out of a rounded window.
  const float corner = std::min(fitCornerRadii(rect->size, cornerRadiiOf(target)).z, resize.size);
  BoxVisual& box = handle.ensure<BoxVisual>();
  box.size = glm::vec2{resize.size};
  box.pivot = glm::vec2{0.0F};
  box.cornerRadii = {0.0F, 0.0F, corner, 0.0F};
}

// --- Slider ---

float sliderValueAt(const Slider& slider, float x, float width) {
  const float t = width > 0.0F ? std::clamp(x / width, 0.0F, 1.0F) : 0.0F;
  float value = slider.min + (t * (slider.max - slider.min));
  if (slider.step > 0.0F) {
    value = slider.min + (std::round((value - slider.min) / slider.step) * slider.step);
  }
  return std::clamp(value, std::min(slider.min, slider.max), std::max(slider.min, slider.max));
}

void setSliderValue(flecs::entity slider, float value) {
  Slider& s = slider.ensure<Slider>();
  if (s.value == value) {
    return;
  }
  s.value = value;
  slider.modified<Slider>();
  slider.emit<ValueChanged>({value});
}

void setUpSlider(flecs::entity slider) {
  const Slider s = slider.get<Slider>();
  if (!slider.has<BoxVisual>()) {
    slider.set<BoxVisual>({});
    styleBox(slider, s.trackColor, ThemeColor::Field, false);
  }
  styleCorners(slider, ThemeRadius::Round);
  slider.add<Interactive>().add<SliderReady>();
  const DrawOrder order = slider.has<DrawOrder>() ? slider.get<DrawOrder>() : DrawOrder{};
  const flecs::entity knob = slider.world()
                                 .entity()
                                 .child_of(slider)
                                 .add<SliderKnob>()
                                 .add<Floating>()
                                 .set<Transform2D>({})
                                 .set<DrawOrder>({.layer = order.layer, .z = order.z + 1.0F})
                                 .set<BoxVisual>({.size = glm::vec2{s.knobSize}})
                                 .set<Draggable>({.vertical = false, .threshold = 0.0F});
  styleBox(knob, s.knobColor, ThemeColor::Accent, true);
  styleCorners(knob, ThemeRadius::Round);
  knob.observe<DragMove>([slider](DragMove& move) {
    const LayoutRect* rect = slider.try_get<LayoutRect>();
    if (rect != nullptr) {
      setSliderValue(slider, sliderValueAt(slider.get<Slider>(), move.position.x, rect->size.x));
    }
  });
  // A click on the track jumps there.
  slider.observe<Click>([slider](Click& click) {
    const LayoutRect* rect = slider.try_get<LayoutRect>();
    const WorldTransform2D* world = slider.try_get<WorldTransform2D>();
    if (rect == nullptr || world == nullptr || std::abs(glm::determinant(world->matrix)) < 1e-12F) {
      return;
    }
    const glm::vec2 local{glm::inverse(world->matrix) * glm::vec3{click.position, 1.0F}};
    setSliderValue(slider, sliderValueAt(slider.get<Slider>(), local.x, rect->size.x));
    click.handled = true;
  });
}

void placeKnob(flecs::entity slider, const Slider& s) {
  const LayoutRect* rect = slider.try_get<LayoutRect>();
  if (rect == nullptr) {
    return;
  }
  slider.children([&](flecs::entity knob) {
    if (!knob.has<SliderKnob>()) {
      return;
    }
    Draggable& drag = knob.ensure<Draggable>();
    drag.min = {0.0F, rect->size.y * 0.5F};
    drag.max = {rect->size.x, rect->size.y * 0.5F};
    if (!knob.has<Dragging>()) {
      const float range = s.max - s.min;
      const float t = range != 0.0F ? std::clamp((s.value - s.min) / range, 0.0F, 1.0F) : 0.0F;
      knob.ensure<Transform2D>().position = {t * rect->size.x, rect->size.y * 0.5F};
    }
  });
}

// --- Dropdown ---

constexpr std::string_view kArrow = "\xE2\x8C\x84";  // U+2304 down arrowhead
constexpr std::string_view kCheck = "\xE2\x9C\x93";  // U+2713 check mark
constexpr double kSearchPause = 1.0;  // seconds after which typing starts a new search

double steadySeconds() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string lowerAscii(std::string text) {
  for (char& c : text) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return text;
}
constexpr float kRowPadding = 4.0F;  // above and below an option

void setDropdownText(flecs::entity dropdown) {
  const Dropdown& d = dropdown.get<Dropdown>();
  if (!alive(d.label)) {
    return;
  }
  const bool chosen = d.selected >= 0 && d.selected < static_cast<int>(d.options.size());
  const std::string& text = chosen ? d.options[static_cast<std::size_t>(d.selected)] : d.placeholder;
  if (d.label.get<TextVisual>().text != text) {
    d.label.ensure<TextVisual>().text = text;
    d.label.modified<TextVisual>();
  }
}

void choose(flecs::entity dropdown, int index) {
  Dropdown& d = dropdown.ensure<Dropdown>();
  const int count = static_cast<int>(d.options.size());
  if (count == 0) {
    return;
  }
  index = std::clamp(index, 0, count - 1);
  if (index == d.selected) {
    return;
  }
  d.selected = index;
  dropdown.modified<Dropdown>();
  setDropdownText(dropdown);
  dropdown.emit<SelectionChanged>({index});
}

void setOpen(flecs::entity dropdown, bool open) {
  Dropdown& d = dropdown.ensure<Dropdown>();
  d.open = open;
  d.highlighted = d.selected >= 0 ? d.selected : 0;
  d.search.clear();  // opening or closing starts a new type-to-search
  dropdown.modified<Dropdown>();
}

void setUpDropdown(flecs::entity dropdown) {
  const Dropdown d = dropdown.get<Dropdown>();
  const DrawOrder order = dropdown.has<DrawOrder>() ? dropdown.get<DrawOrder>() : DrawOrder{};
  if (!dropdown.has<BoxVisual>()) {
    dropdown.set<BoxVisual>({});
  }
  if (!dropdown.has<InteractiveColors>() && !dropdown.has<Themed>()) {
    styleBox(dropdown, d.color, ThemeColor::Raised, true);
  }
  styleCorners(dropdown, ThemeRadius::Control);
  if (!dropdown.has<LayoutContainer>()) {
    dropdown.set<LayoutContainer>({.direction = LayoutDirection::Row, .padding = {10, 5, 8, 5}, .gap = 8,
                                   .align = LayoutAlign::Center});
  }
  dropdown.add<Interactive>().add<Focusable>().add<DropdownReady>();
  flecs::world world = dropdown.world();
  const flecs::entity label = world.entity()
                                  .child_of(dropdown)
                                  .set<Transform2D>({})
                                  .set<DrawOrder>(order)
                                  .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()})
                                  .set<TextVisual>({.text = d.placeholder, .size = d.size});
  styleText(label, d.textColor, ThemeColor::Text);
  const flecs::entity arrow = world.entity()
                                  .child_of(dropdown)
                                  .set<Transform2D>({})
                                  .set<DrawOrder>(order)
                                  .set<LayoutItem>({})
                                  .set<TextVisual>({.text = std::string{kArrow}, .size = d.size});
  styleText(arrow, d.textColor, ThemeColor::Text);
  dropdown.ensure<Dropdown>().label = label;
  dropdown.modified<Dropdown>();
  setDropdownText(dropdown);

  dropdown.observe<Click>([dropdown](Click& click) {
    setOpen(dropdown, !dropdown.get<Dropdown>().open);
    click.handled = true;
  });
  // Type-to-search: letters typed within a second of each other form a prefix.
  dropdown.observe<TextInput>([dropdown](TextInput& input) {
    Dropdown& state = dropdown.ensure<Dropdown>();
    const double now = steadySeconds();
    if (now - state.lastTyped > kSearchPause) {
      state.search.clear();
    }
    if (input.codepoint == U' ' && state.search.empty()) {
      return;  // Space opens and picks (KeyInput)
    }
    state.lastTyped = now;
    std::string letter;
    appendUtf8(letter, input.codepoint);
    state.search += lowerAscii(letter);
    input.handled = true;
    for (std::size_t i = 0; i < state.options.size(); ++i) {
      if (lowerAscii(state.options[i]).starts_with(state.search)) {
        if (state.open) {
          state.highlighted = static_cast<int>(i);
          dropdown.modified<Dropdown>();
        } else {
          dropdown.modified<Dropdown>();
          choose(dropdown, static_cast<int>(i));
        }
        return;
      }
    }
    dropdown.modified<Dropdown>();
  });
  dropdown.observe<FocusLost>([dropdown] {
    if (dropdown.get<Dropdown>().open) {
      setOpen(dropdown, false);  // clicked or tabbed elsewhere
    }
  });
  dropdown.observe<KeyInput>([dropdown](KeyInput& input) {
    if (input.event.action == KeyAction::Release) {
      return;
    }
    const Dropdown& now = dropdown.get<Dropdown>();
    const int count = static_cast<int>(now.options.size());
    switch (input.event.key) {
      case Key::Escape:
        if (!now.open) {
          return;  // not ours: let it clear focus
        }
        setOpen(dropdown, false);
        break;
      case Key::Up:
      case Key::Down: {
        const int step = input.event.key == Key::Up ? -1 : 1;
        if (now.open) {
          Dropdown& state = dropdown.ensure<Dropdown>();
          state.highlighted = std::clamp(state.highlighted + step, 0, std::max(count - 1, 0));
          dropdown.modified<Dropdown>();
        } else {
          choose(dropdown, now.selected < 0 ? 0 : now.selected + step);
        }
        break;
      }
      case Key::Enter:
      case Key::Space:
        if (now.open) {
          const int picked = now.highlighted;
          setOpen(dropdown, false);
          choose(dropdown, picked);
        } else {
          setOpen(dropdown, true);
        }
        break;
      default:
        return;
    }
    input.handled = true;
  });
}

// The topmost ancestor: popups hang there, outside every panel and scroll list.
flecs::entity topOf(flecs::entity e) {
  while (e.parent().id() != 0) {
    e = e.parent();
  }
  return e;
}

flecs::entity createPopup(flecs::entity dropdown, const IRenderer& renderer) {
  const Dropdown& d = dropdown.get<Dropdown>();
  flecs::world world = dropdown.world();
  (void)renderer;
  const int count = static_cast<int>(d.options.size());
  const bool scrolls = count > d.maxVisible;
  const flecs::entity popup =
      world.entity()
          .child_of(topOf(dropdown))
          .set<Transform2D>({})
          .set<DrawOrder>({.layer = effectiveDrawOrder(dropdown).layer})
          .set<LayoutContainer>({.direction = LayoutDirection::Column, .padding = {2, 2, 2, 2},
                                 .align = LayoutAlign::Stretch})
          .set<LayoutItem>({SizeRule::fixed(0.0F), SizeRule::fit()})  // height: see updatePopup
          .set<BoxVisual>({})
          .set<BorderVisual>({.width = 1.0F})
          .set<Themed>({.border = ThemeColor::Border})
          .set<DropdownPopup>({dropdown})
          .set<ShadowVisual>({.offset = {0.0F, 3.0F}, .blur = 12.0F})
          .add<Floating>()  // the top entity may be a container
          .add<KeepsFocus>()
          .set<StackingContext>({});  // opens in front of every other window
  styleBox(popup, d.popupColor, ThemeColor::Surface, false);
  styleCorners(popup, ThemeRadius::Window);
  if (scrolls) {
    popup.set<ScrollContainer>({.smooth = false});
  }
  for (int i = 0; i < count; ++i) {
    const flecs::entity row =
        world.entity()
            .child_of(popup)
            .set<Transform2D>({})
            .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()})
            .set<LayoutContainer>({.direction = LayoutDirection::Row,
                                   .padding = {8, kRowPadding, 8, kRowPadding}, .gap = 6,
                                   .align = LayoutAlign::Center})
            .set<BoxVisual>({})
            .set<DropdownOption>({i})
            .add<Interactive>();
    // A check mark column (filled at the selected option), then the option's text.
    const flecs::entity mark = world.entity().child_of(row).set<Transform2D>({})
        .set<LayoutItem>({SizeRule::fixed(d.size), SizeRule::fit()})
        .set<TextVisual>({.text = i == d.selected ? std::string{kCheck} : std::string{}, .size = d.size});
    styleText(mark, d.textColor, ThemeColor::Text);
    const flecs::entity text = world.entity().child_of(row).set<Transform2D>({})
        .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()})
        .set<TextVisual>({.text = d.options[static_cast<std::size_t>(i)], .size = d.size});
    styleText(text, d.textColor, ThemeColor::Text);
    row.observe<Click>([dropdown, i](Click& click) {
      setOpen(dropdown, false);
      choose(dropdown, i);
      click.handled = true;
    });
  }
  return popup;
}

// Places an open popup under its dropdown, matches its width, lays it out and shows the
// keyboard highlight.
void updatePopup(flecs::entity dropdown, const IRenderer& renderer) {
  const Dropdown& d = dropdown.get<Dropdown>();
  const flecs::entity popup = d.popup;
  const LayoutRect* rect = dropdown.try_get<LayoutRect>();
  const WorldTransform2D* world = dropdown.try_get<WorldTransform2D>();
  if (rect == nullptr || world == nullptr) {
    return;
  }
  const flecs::entity top = popup.parent();
  const WorldTransform2D* topWorld = top.try_get<WorldTransform2D>();
  const glm::mat3 toTop = topWorld != nullptr && std::abs(glm::determinant(topWorld->matrix)) > 1e-12F
                              ? glm::inverse(topWorld->matrix)
                              : glm::mat3{1.0F};
  popup.ensure<LayoutItem>().width = SizeRule::fixed(rect->size.x);
  popup.children([&](flecs::entity row) {
    const DropdownOption* option = row.try_get<DropdownOption>();
    if (option == nullptr) {
      return;
    }
    // The keyboard highlight: accent background with accent text, else the popup's.
    const bool highlighted = option->index == d.highlighted;
    styleBox(row, highlighted ? d.highlightColor : d.popupColor,
             highlighted ? ThemeColor::Accent : ThemeColor::Surface, true);
    styleCorners(row, ThemeRadius::Control);
    row.children([&](flecs::entity text) {
      if (text.has<TextVisual>()) {
        styleText(text, d.textColor, highlighted ? ThemeColor::TextOnAccent : ThemeColor::Text);
      }
    });
  });
  updateLayout(popup, glm::vec2{0.0F}, renderer);
  // A scrolling popup is exactly `maxVisible` rows high (measured, so any font fits).
  if (popup.has<ScrollContainer>()) {
    float height = -1.0F;
    popup.children([&](flecs::entity row) {
      const DropdownOption* option = row.try_get<DropdownOption>();
      const LayoutRect* rowRect = row.try_get<LayoutRect>();
      if (option != nullptr && rowRect != nullptr && option->index == d.maxVisible - 1) {
        height = row.get<Transform2D>().position.y + popup.get<ScrollContainer>().offset.y + rowRect->size.y +
                 popup.get<LayoutContainer>().padding.w;
      }
    });
    if (height > 0.0F && popup.get<LayoutItem>().height.value != height) {
      popup.ensure<LayoutItem>().height = SizeRule::fixed(height);
      updateLayout(popup, glm::vec2{0.0F}, renderer);
    }
  }
  // Keep the highlighted option in view in a scrolling popup (laid out again when that
  // scrolled, so it shows in this frame).
  bool scrolled = false;
  if (ScrollContainer* scroll = popup.try_get_mut<ScrollContainer>()) {
    popup.children([&](flecs::entity row) {
      const DropdownOption* option = row.try_get<DropdownOption>();
      const LayoutRect* rowRect = row.try_get<LayoutRect>();
      if (option == nullptr || rowRect == nullptr || option->index != d.highlighted) {
        return;
      }
      const float rowTop = row.get<Transform2D>().position.y + scroll->offset.y;
      const float bottom = rowTop + rowRect->size.y;
      if (rowTop < scroll->offset.y) {
        scroll->offset.y = rowTop;
        scrolled = true;
      } else if (bottom > scroll->offset.y + scroll->viewport.y) {
        scroll->offset.y = bottom - scroll->viewport.y;
        scrolled = true;
      }
    });
  }
  if (scrolled) {
    updateLayout(popup, glm::vec2{0.0F}, renderer);
  }
  // Below the dropdown, or above it when it would leave the window there and fits above
  // (as native dropdowns do).
  const float height = popup.get<LayoutRect>().size.y;
  const glm::vec2 below{world->matrix * glm::vec3{0.0F, rect->size.y + 2.0F, 1.0F}};
  const glm::vec2 above{world->matrix * glm::vec3{0.0F, -2.0F - height, 1.0F}};
  const float viewport = renderer.viewportSize().y;
  const bool flip = viewport > 0.0F && below.y + height > viewport && above.y >= 0.0F;
  popup.ensure<Transform2D>().position = glm::vec2{toTop * glm::vec3{flip ? above : below, 1.0F}};
}

void updateDropdown(flecs::entity dropdown, const IRenderer& renderer) {
  setDropdownText(dropdown);
  // A hidden dropdown closes its list.
  if (dropdown.get<Dropdown>().open) {
    for (flecs::entity e = dropdown; e.id() != 0; e = e.parent()) {
      if (e.has<Hidden>()) {
        setOpen(dropdown, false);
        break;
      }
    }
  }
  const Dropdown& d = dropdown.get<Dropdown>();
  if (d.open && !alive(d.popup)) {
    const flecs::entity popup = createPopup(dropdown, renderer);
    dropdown.ensure<Dropdown>().popup = popup;
    dropdown.modified<Dropdown>();
  } else if (!d.open && alive(d.popup)) {
    d.popup.destruct();
    dropdown.ensure<Dropdown>().popup = flecs::entity{};
    dropdown.modified<Dropdown>();
  }
  if (alive(dropdown.get<Dropdown>().popup)) {
    updatePopup(dropdown, renderer);
  }
}

// --- ColorPicker ---

constexpr float kBarHeight = 12.0F;

flecs::entity part(flecs::entity parent, const DrawOrder& order) {
  return parent.world().entity().child_of(parent).set<Transform2D>({}).set<DrawOrder>(order);
}

// The user changed the color (field, bars or hex): store it and tell observers.
void pickerChanged(flecs::entity picker, glm::vec3 hsv, float alpha) {
  ColorPicker& p = picker.ensure<ColorPicker>();
  p.hsv = hsv;
  p.color = glm::vec4{hsvToRgb(hsv), alpha};
  p.shown = glm::vec4{-1.0F};  // redraw the parts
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

void setUpColorPicker(flecs::entity picker) {
  const ColorPicker p = picker.get<ColorPicker>();
  const DrawOrder order = picker.has<DrawOrder>() ? picker.get<DrawOrder>() : DrawOrder{};
  if (!picker.has<LayoutContainer>()) {
    picker.set<LayoutContainer>({.direction = LayoutDirection::Column, .gap = 6});
  }
  ColorPicker& state = picker.ensure<ColorPicker>();
  state.hsv = rgbToHsv(glm::vec3{p.color});

  // Saturation (left to right) and value (top to bottom) for the current hue: white -> hue,
  // then transparent -> black over it.
  state.field = part(picker, order)
                    .set<LayoutItem>({SizeRule::fixed(p.size), SizeRule::fixed(p.size)})
                    .set<GradientVisual>({})
                    .add<Interactive>()
                    .add<TracksPointer>();
  styleCorners(state.field, ThemeRadius::Control);
  styleCorners(part(state.field, order).set<GradientVisual>({.from = {0, 0, 0, 0}, .to = {0, 0, 0, 1},
                                                             .vertical = true, .size = glm::vec2{p.size}}),
               ThemeRadius::Control);
  // The marker: a white ring with a thin dark ring around it (round, so it reads as a point).
  state.fieldMarker = part(state.field, order).set<BorderVisual>({.size = {12, 12}, .width = 2, .color = {1, 1, 1, 1}});
  styleCorners(state.fieldMarker, ThemeRadius::Round);
  styleCorners(part(state.fieldMarker, order).set<Transform2D>({.position = {-1, -1}})
                   .set<BorderVisual>({.size = {14, 14}, .width = 1, .color = {0, 0, 0, 0.6F}}),
               ThemeRadius::Round);

  // Hue: six gradients around the color wheel.
  state.hueBar = part(picker, order)
                     .set<LayoutItem>({SizeRule::fixed(p.size), SizeRule::fixed(kBarHeight)})
                     .add<Interactive>()
                     .add<TracksPointer>();
  for (int i = 0; i < 6; ++i) {
    const float from = static_cast<float>(i) / 6.0F;
    const float to = static_cast<float>(i + 1) / 6.0F;
    part(state.hueBar, order)
        .set<Transform2D>({.position = {from * p.size, 0.0F}})
        .set<GradientVisual>({.from = glm::vec4{hsvToRgb({from, 1, 1}), 1}, .to = glm::vec4{hsvToRgb({to, 1, 1}), 1},
                              .size = {p.size / 6.0F, kBarHeight}});
  }
  state.hueMarker = part(state.hueBar, order).set<BorderVisual>({.size = {6, kBarHeight + 4}, .width = 2, .color = {1, 1, 1, 1}});
  styleCorners(state.hueMarker, ThemeRadius::Round);

  // Alpha: the color from transparent to opaque over a checkerboard.
  if (p.alpha) {
    state.alphaBar = part(picker, order)
                         .set<LayoutItem>({SizeRule::fixed(p.size), SizeRule::fixed(kBarHeight)})
                         .add<Interactive>()
                         .add<TracksPointer>();
    constexpr float kCell = 6.0F;
    for (int y = 0; y < 2; ++y) {
      for (int x = 0; x * kCell < p.size; ++x) {
        const float light = (x + y) % 2 == 0 ? 0.85F : 0.6F;
        part(state.alphaBar, order)
            .set<Transform2D>({.position = {static_cast<float>(x) * kCell, static_cast<float>(y) * kCell}})
            .set<BoxVisual>({.size = {std::min(kCell, p.size - (static_cast<float>(x) * kCell)), kCell},
                             .color = {light, light, light, 1}, .pivot = {0, 0}});
      }
    }
    state.alphaFill = part(state.alphaBar, order).set<GradientVisual>({.size = {p.size, kBarHeight}});
    state.alphaMarker =
        part(state.alphaBar, order).set<BorderVisual>({.size = {6, kBarHeight + 4}, .width = 2, .color = {1, 1, 1, 1}});
    styleCorners(state.alphaMarker, ThemeRadius::Round);
  }

  // Swatch and hex entry.
  const flecs::entity row = part(picker, order)
                                .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()})
                                .set<LayoutContainer>({.direction = LayoutDirection::Row, .gap = 8,
                                                       .align = LayoutAlign::Center});
  state.swatch = part(row, order)
                     .set<LayoutItem>({SizeRule::fixed(28), SizeRule::fixed(22)})
                     .set<BoxVisual>({})
                     .set<BorderVisual>({.width = 1})
                     .set<Themed>({.border = ThemeColor::Border, .radius = ThemeRadius::Control});
  state.hex = part(row, order)
                  .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()})
                  .set<TextField>({.size = 14.0F, .placeholder = p.alpha ? "#RRGGBBAA" : "#RRGGBB",
                                   .padding = {6, 3}, .maxLength = p.alpha ? 9U : 7U,
                                   .accepts = textFilters::hexDigits});
  picker.modified<ColorPicker>();
  picker.add<ColorPickerReady>();

  state.field.observe<PointerHeld>([picker](PointerHeld& held) {
    const ColorPicker& now = picker.get<ColorPicker>();
    const float s = std::clamp(held.local.x / now.size, 0.0F, 1.0F);
    const float v = 1.0F - std::clamp(held.local.y / now.size, 0.0F, 1.0F);
    pickerChanged(picker, {now.hsv.x, s, v}, now.color.a);
  });
  state.hueBar.observe<PointerHeld>([picker](PointerHeld& held) {
    const ColorPicker& now = picker.get<ColorPicker>();
    pickerChanged(picker, {std::clamp(held.local.x / now.size, 0.0F, 0.9999F), now.hsv.y, now.hsv.z}, now.color.a);
  });
  if (alive(state.alphaBar)) {
    state.alphaBar.observe<PointerHeld>([picker](PointerHeld& held) {
      const ColorPicker& now = picker.get<ColorPicker>();
      pickerChanged(picker, now.hsv, std::clamp(held.local.x / now.size, 0.0F, 1.0F));
    });
  }
  const auto applyHex = [picker] {
    const ColorPicker& now = picker.get<ColorPicker>();
    if (const std::optional<glm::vec4> parsed = colorFromHex(now.hex.get<TextField>().text())) {
      const glm::vec4 color = now.alpha ? *parsed : glm::vec4{glm::vec3{*parsed}, 1.0F};
      if (color != now.color) {
        pickerChanged(picker, hsvKeepingHue(glm::vec3{color}, now.hsv), color.a);
      }
    }
  };
  state.hex.observe<TextChanged>(applyHex);
  state.hex.observe<TextSubmitted>(applyHex);
}

void updateColorPicker(flecs::entity picker) {
  ColorPicker& p = picker.ensure<ColorPicker>();
  if (p.shown == p.color) {
    return;
  }
  // Set from code when the color no longer matches the stored HSV (the widget keeps them
  // in step itself).
  const glm::vec3 fromHsv = hsvToRgb(p.hsv);
  if (glm::any(glm::greaterThan(glm::abs(fromHsv - glm::vec3{p.color}), glm::vec3{1e-4F}))) {
    p.hsv = hsvKeepingHue(glm::vec3{p.color}, p.hsv);
  }
  p.shown = p.color;
  const glm::vec3 hue = hsvToRgb({p.hsv.x, 1.0F, 1.0F});
  const glm::vec3 rgb{p.color};
  p.field.ensure<GradientVisual>() = {.from = {1, 1, 1, 1}, .to = glm::vec4{hue, 1.0F}};
  p.fieldMarker.ensure<Transform2D>().position = glm::vec2{p.hsv.y * p.size, (1.0F - p.hsv.z) * p.size} - 6.0F;
  p.hueMarker.ensure<Transform2D>().position = {(p.hsv.x * p.size) - 3.0F, -2.0F};
  if (alive(p.alphaFill)) {
    p.alphaFill.ensure<GradientVisual>() = {.from = glm::vec4{rgb, 0.0F}, .to = glm::vec4{rgb, 1.0F},
                                            .size = {p.size, kBarHeight}};
    p.alphaMarker.ensure<Transform2D>().position = {(p.color.a * p.size) - 3.0F, -2.0F};
  }
  p.swatch.ensure<BoxVisual>().color = p.color;
  // The hex field follows unless the user is typing in it.
  if (!p.hex.has<Focused>()) {
    const std::string text = colorToHex(p.color, p.alpha);
    if (p.hex.get<TextField>().text() != text) {
      p.hex.ensure<TextField>().editor.setText(text);
    }
  }
}

}  // namespace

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

// --- Checkbox, toggle switch, radio group ---

struct CheckboxReady {};
struct ToggleReady {};
struct RadioReady {};

// The parts of a choice control: the indicator (box, track or circle), what it shows when
// on (check mark, knob, dot) and the label.
struct ChoiceParts {
  flecs::entity indicator;
  flecs::entity mark;
  flecs::entity label;
};

float choiceTextSize(flecs::entity e, float size) { return size > 0.0F ? size : themeOf(e.world()).textSize; }

flecs::entity newChild(flecs::entity parent) { return parent.world().entity().child_of(parent); }

// A focusable row: indicator, then label.
void setUpChoiceRow(flecs::entity e) {
  if (!e.has<LayoutContainer>()) {
    e.set<LayoutContainer>({.direction = LayoutDirection::Row, .gap = 8.0F, .align = LayoutAlign::Center});
  }
  e.add<Interactive>().add<Focusable>();
}

// Sets the entity's Themed box (and border) roles, only when they change.
void setRoles(flecs::entity e, ThemeColor box, std::optional<ThemeColor> border) {
  Themed themed = e.get<Themed>();
  if (themed.box != box || themed.border != border) {
    themed.box = box;
    themed.border = border;
    e.set<Themed>(themed);
  }
}

void setShown(flecs::entity e, bool shown) {
  if (shown == e.has<Hidden>()) {
    shown ? e.remove<Hidden>() : e.add<Hidden>();
  }
}

void setLabel(flecs::entity label, const std::string& text) {
  if (alive(label) && label.get<TextVisual>().text != text) {
    label.ensure<TextVisual>().text = text;
  }
}

// A click (or Enter/Space) flips the checkbox's or switch's state and emits Toggled.
template <typename Choice>
void observeToggle(flecs::entity e, bool Choice::*state) {
  e.observe<Click>([state](flecs::entity self, Click& click) {
    Choice& choice = self.ensure<Choice>();
    choice.*state = !(choice.*state);
    self.modified<Choice>();
    self.emit<Toggled>({choice.*state});
    click.handled = true;
  });
}

void setUpCheckbox(flecs::entity e) {
  const Checkbox c = e.get<Checkbox>();
  const float size = choiceTextSize(e, c.size);
  const float side = std::round(size * 1.1F);
  setUpChoiceRow(e);
  const flecs::entity box =
      newChild(e)
          .set<LayoutContainer>({.align = LayoutAlign::Center, .justify = LayoutJustify::Center})
          .set<LayoutItem>({SizeRule::fixed(side), SizeRule::fixed(side)})
          .set<BoxVisual>({})
          .set<BorderVisual>({.width = 1.0F})
          .set<Themed>({.box = ThemeColor::Field, .border = ThemeColor::Border, .radius = ThemeRadius::Control});
  const flecs::entity mark = makeLabel(box, std::string{kCheck}, std::round(size * 0.85F), ThemeColor::TextOnAccent);
  const flecs::entity label = makeLabel(e, c.label, size, ThemeColor::Text);
  e.set<ChoiceParts>({box, mark, label}).add<CheckboxReady>();
  observeToggle(e, &Checkbox::checked);
}

void updateCheckbox(flecs::entity e) {
  const Checkbox& c = e.get<Checkbox>();
  const ChoiceParts& parts = e.get<ChoiceParts>();
  setRoles(parts.indicator, c.checked ? ThemeColor::Accent : ThemeColor::Field,
           c.checked ? ThemeColor::Accent : ThemeColor::Border);
  setShown(parts.mark, c.checked);
  setLabel(parts.label, c.label);
}

void setUpToggle(flecs::entity e) {
  const ToggleSwitch t = e.get<ToggleSwitch>();
  const float height = std::round(choiceTextSize(e, t.size) * 1.3F);
  setUpChoiceRow(e);
  const flecs::entity track = newChild(e)
                                  .set<LayoutItem>({SizeRule::fixed(std::round(height * 1.7F)), SizeRule::fixed(height)})
                                  .set<BoxVisual>({})
                                  .set<Themed>({.box = ThemeColor::Border, .radius = ThemeRadius::Round});
  const flecs::entity knob = newChild(track)
                                 .add<Floating>()
                                 .set<BoxVisual>({.size = glm::vec2{height - 4.0F}, .pivot = glm::vec2{0.0F}})
                                 .set<Themed>({.box = ThemeColor::TextOnAccent, .radius = ThemeRadius::Round});
  const flecs::entity label = makeLabel(e, t.label, t.size > 0.0F ? t.size : 0.0F, ThemeColor::Text);
  e.set<ChoiceParts>({track, knob, label}).add<ToggleReady>();
  observeToggle(e, &ToggleSwitch::on);
}

void updateToggle(flecs::entity e) {
  const ToggleSwitch& t = e.get<ToggleSwitch>();
  const ChoiceParts& parts = e.get<ChoiceParts>();
  setRoles(parts.indicator, t.on ? ThemeColor::Accent : ThemeColor::Border, std::nullopt);
  const LayoutItem& track = layoutItemOf(parts.indicator);
  const float knob = parts.mark.get<BoxVisual>().size.x;
  parts.mark.ensure<Transform2D>().position = {t.on ? track.width.value - knob - 2.0F : 2.0F, 2.0F};
  setLabel(parts.label, t.label);
}

void selectRadio(flecs::entity group, int index) {
  RadioGroup& g = group.ensure<RadioGroup>();
  if (g.selected == index) {
    return;
  }
  g.selected = index;
  group.modified<RadioGroup>();
  group.emit<SelectionChanged>({index});
}

// One row per option (rebuilt when the options change).
void buildRadioRows(flecs::entity group) {
  std::vector<flecs::entity> old;
  group.children([&](flecs::entity c) {
    if (c.has<RadioOption>()) {
      old.push_back(c);
    }
  });
  for (const flecs::entity c : old) {
    c.destruct();
  }
  const RadioGroup g = group.get<RadioGroup>();
  const float size = choiceTextSize(group, g.size);
  const float side = std::round(size * 1.1F);
  for (int i = 0; i < static_cast<int>(g.options.size()); ++i) {
    const flecs::entity row = newChild(group).set<RadioOption>({i});
    setUpChoiceRow(row);
    const flecs::entity circle =
        newChild(row)
            .set<LayoutContainer>({.align = LayoutAlign::Center, .justify = LayoutJustify::Center})
            .set<LayoutItem>({SizeRule::fixed(side), SizeRule::fixed(side)})
            .set<BoxVisual>({})
            .set<BorderVisual>({.width = 1.0F})
            .set<Themed>({.box = ThemeColor::Field, .border = ThemeColor::Border, .radius = ThemeRadius::Round});
    const float dotSide = std::round(side * 0.5F);
    const flecs::entity dot = newChild(circle)
                                  .set<LayoutItem>({SizeRule::fixed(dotSide), SizeRule::fixed(dotSide)})
                                  .set<BoxVisual>({})
                                  .set<Themed>({.box = ThemeColor::Accent, .radius = ThemeRadius::Round});
    const flecs::entity label = makeLabel(row, g.options[static_cast<std::size_t>(i)], size, ThemeColor::Text);
    row.set<ChoiceParts>({circle, dot, label});
    row.observe<Click>([](flecs::entity self, Click& click) {
      selectRadio(self.parent(), self.get<RadioOption>().index);
      click.handled = true;
    });
  }
}

void setUpRadioGroup(flecs::entity group) {
  const RadioGroup& g = group.get<RadioGroup>();
  if (!group.has<LayoutContainer>()) {
    const bool row = g.direction == LayoutDirection::Row;
    group.set<LayoutContainer>({.direction = g.direction, .gap = row ? 16.0F : 6.0F, .align = LayoutAlign::Start});
  }
  group.add<RadioReady>();
  buildRadioRows(group);
}

void updateRadioGroup(flecs::entity group) {
  int rows = 0;
  group.children([&](flecs::entity c) { rows += c.has<RadioOption>() ? 1 : 0; });
  if (rows != static_cast<int>(group.get<RadioGroup>().options.size())) {
    buildRadioRows(group);
  }
  const RadioGroup& g = group.get<RadioGroup>();
  group.children([&](flecs::entity row) {
    const RadioOption* option = row.try_get<RadioOption>();
    if (option == nullptr) {
      return;
    }
    const ChoiceParts& parts = row.get<ChoiceParts>();
    const bool chosen = option->index == g.selected;
    setRoles(parts.indicator, ThemeColor::Field, chosen ? ThemeColor::Accent : ThemeColor::Border);
    setShown(parts.mark, chosen);
    setLabel(parts.label, g.options[static_cast<std::size_t>(option->index)]);
  });
}

flecs::entity makeLabel(flecs::entity parent, std::string text, float size, ThemeColor role) {
  flecs::world world = parent.world();
  const float pixels = size > 0.0F ? size : themeOf(world).textSize;
  return world.entity()
      .child_of(parent)
      .set<TextVisual>({.text = std::move(text), .size = pixels})
      .set<Themed>({.text = role});
}

flecs::entity makeButton(flecs::entity parent, std::string text, const ButtonStyle& style) {
  flecs::world world = parent.world();
  const flecs::entity button = world.entity()
                                   .child_of(parent)
                                   .set<LayoutContainer>({.direction = LayoutDirection::Row, .padding = style.padding})
                                   .set<BoxVisual>({})
                                   .set<Themed>({.box = style.role, .interactive = true, .radius = style.radius})
                                   .add<Interactive>()
                                   .add<Focusable>();
  flecs::entity label;
  if (!text.empty()) {
    const bool onAccent = style.role == ThemeColor::Accent || style.role == ThemeColor::Danger;
    label = makeLabel(button, std::move(text), style.textSize, onAccent ? ThemeColor::TextOnAccent : ThemeColor::Text);
  }
  return button.set<Button>({label});
}

flecs::entity makeWindow(flecs::entity parent, const WindowStyle& style) {
  flecs::world world = parent.world();
  Themed themed{.box = ThemeColor::Window, .radius = ThemeRadius::Window};
  if (style.border) {
    themed.border = ThemeColor::Border;
  }
  const flecs::entity window = world.entity()
                                   .child_of(parent)
                                   .set<Transform2D>({.position = style.position})
                                   .set<DrawOrder>({.layer = style.layer})
                                   .set<LayoutContainer>({.direction = LayoutDirection::Column,
                                                          .padding = style.padding,
                                                          .gap = style.gap,
                                                          .align = style.align})
                                   .set<LayoutItem>({style.width, SizeRule::fit()})
                                   .set<BoxVisual>({})
                                   .set<Themed>(themed);
  if (style.border) {
    window.set<BorderVisual>({.width = 1.0F});
  }
  if (style.draggable) {
    window.set<Draggable>({});  // children that take presses (buttons, fields, rows) keep them
  }
  if (style.shadow) {
    window.set<ShadowVisual>({});
  }
  window.set<StackingContext>({});
  if (!style.title.empty()) {
    makeLabel(window, style.title, themeOf(world).smallTextSize, ThemeColor::TextDim);
  }
  return window;
}

void registerWidgetComponents(flecs::world& world) {
  world.component<ReorderableChildren>();
  world.component<Reordered>();
  world.component<ResizeHandle>().add(flecs::With, world.component<Floating>());  // never laid out
  world.component<Button>();
  world.component<Toggled>();
  world.component<Checkbox>().add(flecs::With, world.component<Transform2D>());
  world.component<ToggleSwitch>().add(flecs::With, world.component<Transform2D>());
  world.component<RadioGroup>().add(flecs::With, world.component<Transform2D>());
  world.component<RadioOption>();
  world.component<Slider>().add(flecs::With, world.component<Transform2D>());
  world.component<SliderKnob>();
  world.component<ValueChanged>();
  world.component<ReorderItem>();
  world.component<HandleReady>();
  world.component<SliderReady>();
  world.component<Dropdown>().add(flecs::With, world.component<Transform2D>());
  world.component<SelectionChanged>();
  world.component<DropdownPopup>();
  world.component<DropdownOption>();
  world.component<DropdownReady>();
  world.component<ColorPicker>().add(flecs::With, world.component<Transform2D>());
  world.component<ColorChanged>();
  world.component<ColorPickerReady>();
}

namespace {

// Shifts outermost windows back inside the viewport (see StackingContext::keepInView).
void keepWindowsInView(flecs::world& world, glm::vec2 viewport) {
  if (viewport.x <= 0.0F || viewport.y <= 0.0F) {
    return;
  }
  world.each([&](flecs::entity e, const StackingContext& context, Transform2D& transform) {
    if (!context.keepInView || e.has<BeingDragged>() || stackingContextOf(e) != e) {
      return;
    }
    glm::vec2 lo{0.0F};
    glm::vec2 hi{0.0F};
    if (const LayoutRect* rect = e.try_get<LayoutRect>()) {
      hi = rect->size;
    } else if (const BoxVisual* box = e.try_get<BoxVisual>()) {
      lo = localCenter(*box) - (box->size * 0.5F);
      hi = lo + box->size;
    } else {
      return;
    }
    // From the parent's world transform and this frame's local one (it may have moved).
    glm::mat3 parent{1.0F};
    for (flecs::entity p = e.parent(); p.id() != 0; p = p.parent()) {
      if (const WorldTransform2D* w = p.try_get<WorldTransform2D>()) {
        parent = w->matrix;
        break;
      }
    }
    const ClipRect bounds =
        transformedBounds(parent * affine2D(transform.position, transform.rotation, transform.scale), lo, hi);
    glm::vec2 shift{0.0F};
    for (int axis = 0; axis < 2; ++axis) {
      if (bounds.max[axis] - bounds.min[axis] >= viewport[axis] || bounds.min[axis] < 0.0F) {
        shift[axis] = -bounds.min[axis];  // too big: keep its top-left corner in view
      } else if (bounds.max[axis] > viewport[axis]) {
        shift[axis] = viewport[axis] - bounds.max[axis];
      }
    }
    if (shift == glm::vec2{0.0F}) {
      return;
    }
    // The shift is in window pixels; the position is in the parent's space.
    if (std::abs(glm::determinant(parent)) < 1e-12F) {
      return;
    }
    transform.position += glm::vec2{glm::inverse(parent) * glm::vec3{shift, 0.0F}};
  });
}

}  // namespace

void updateWidgets(flecs::world& world, const IRenderer& renderer) {
  ENGINE_ZONE_SCOPED;
  // Set-up first (it adds components and observers), collected so no query is iterated
  // while entities change tables.
  std::vector<std::pair<flecs::entity, flecs::entity>> newItems;
  world.each([&](flecs::entity container, const ReorderableChildren&) {
    container.children([&](flecs::entity child) {
      if (isLayoutItem(child) && !child.has<ReorderItem>()) {
        newItems.emplace_back(container, child);
      }
    });
  });
  for (const auto& [container, child] : newItems) {
    setUpReorderItem(container, child, container.get<ReorderableChildren>().kind);
  }
  std::vector<flecs::entity> newHandles;
  std::vector<flecs::entity> newSliders;
  world.each([&](flecs::entity e, const ResizeHandle&) {
    if (!e.has<HandleReady>()) {
      newHandles.push_back(e);
    }
  });
  world.each([&](flecs::entity e, const Slider&) {
    if (!e.has<SliderReady>()) {
      newSliders.push_back(e);
    }
  });
  for (const flecs::entity e : newHandles) {
    setUpHandle(e);
  }
  for (const flecs::entity e : newSliders) {
    setUpSlider(e);
  }
  std::vector<flecs::entity> dropdowns;
  std::vector<flecs::entity> orphans;
  world.each([&](flecs::entity e, const Dropdown&) { dropdowns.push_back(e); });
  world.each([&](flecs::entity e, const DropdownPopup& popup) {
    if (!alive(popup.owner)) {
      orphans.push_back(e);  // its dropdown was deleted
    }
  });
  for (const flecs::entity e : orphans) {
    e.destruct();
  }
  std::vector<flecs::entity> pickers;
  world.each([&](flecs::entity e, const ColorPicker&) { pickers.push_back(e); });
  for (const flecs::entity e : pickers) {
    if (!e.has<ColorPickerReady>()) {
      setUpColorPicker(e);
    }
    updateColorPicker(e);
  }
  for (const flecs::entity e : dropdowns) {
    if (!e.has<DropdownReady>()) {
      setUpDropdown(e);
    }
    updateDropdown(e, renderer);
  }
  // Choices: set up new ones, then follow their state (it may change from code).
  std::vector<flecs::entity> checkboxes;
  std::vector<flecs::entity> toggles;
  std::vector<flecs::entity> radios;
  world.each([&](flecs::entity e, const Checkbox&) { checkboxes.push_back(e); });
  world.each([&](flecs::entity e, const ToggleSwitch&) { toggles.push_back(e); });
  world.each([&](flecs::entity e, const RadioGroup&) { radios.push_back(e); });
  for (const flecs::entity e : checkboxes) {
    if (!e.has<CheckboxReady>()) {
      setUpCheckbox(e);
    }
    updateCheckbox(e);
  }
  for (const flecs::entity e : toggles) {
    if (!e.has<ToggleReady>()) {
      setUpToggle(e);
    }
    updateToggle(e);
  }
  for (const flecs::entity e : radios) {
    if (!e.has<RadioReady>()) {
      setUpRadioGroup(e);
    }
    updateRadioGroup(e);
  }
  keepWindowsInView(world, renderer.viewportSize());
  // Placement from this frame's layout.
  world.each([](flecs::entity e, const ResizeHandle& resize) { placeHandle(e, resize); });
  world.each([](flecs::entity e, const Slider& slider) { placeKnob(e, slider); });
}

}  // namespace engine
