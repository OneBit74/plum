#include "engine/ecs/widgets.hpp"

#include <algorithm>
#include <cmath>

#include "engine/core/profiling.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/theme.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/scene.hpp"

namespace engine {
namespace {

// Set-up markers, so each widget part is configured once.
struct ReorderItem {};
struct HandleReady {};
struct SliderReady {};
struct DropdownReady {};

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
  handle.set<Draggable>({.threshold = 0.0F}).add<HandleReady>();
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
  BoxVisual& box = handle.ensure<BoxVisual>();
  box.size = glm::vec2{resize.size};
  box.pivot = glm::vec2{0.0F};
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
  slider.add<Interactive>().add<SliderReady>();
  const DrawOrder order = slider.has<DrawOrder>() ? slider.get<DrawOrder>() : DrawOrder{};
  const flecs::entity knob = slider.world()
                                 .entity()
                                 .child_of(slider)
                                 .add<SliderKnob>()
                                 .set<Transform2D>({})
                                 .set<DrawOrder>({.layer = order.layer, .z = order.z + 1.0F})
                                 .set<BoxVisual>({.size = glm::vec2{s.knobSize}})
                                 .set<Draggable>({.vertical = false, .threshold = 0.0F});
  styleBox(knob, s.knobColor, ThemeColor::Accent, true);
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
          .add<KeepsFocus>()
          .set<StackingContext>({});  // opens in front of every other window
  styleBox(popup, d.popupColor, ThemeColor::Surface, false);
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

}  // namespace

void registerWidgetComponents(flecs::world& world) {
  world.component<ReorderableChildren>();
  world.component<Reordered>();
  world.component<ResizeHandle>();
  world.component<Slider>();
  world.component<SliderKnob>();
  world.component<ValueChanged>();
  world.component<ReorderItem>();
  world.component<HandleReady>();
  world.component<SliderReady>();
  world.component<Dropdown>();
  world.component<SelectionChanged>();
  world.component<DropdownPopup>();
  world.component<DropdownOption>();
  world.component<DropdownReady>();
}

void updateWidgets(flecs::world& world, const IRenderer& renderer) {
  ENGINE_ZONE_SCOPED;
  // Set-up first (it adds components and observers), collected so no query is iterated
  // while entities change tables.
  std::vector<std::pair<flecs::entity, flecs::entity>> newItems;
  world.each([&](flecs::entity container, const ReorderableChildren&) {
    container.children([&](flecs::entity child) {
      if (child.has<LayoutItem>() && !child.has<ReorderItem>()) {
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
  for (const flecs::entity e : dropdowns) {
    if (!e.has<DropdownReady>()) {
      setUpDropdown(e);
    }
    updateDropdown(e, renderer);
  }
  // Placement from this frame's layout.
  world.each([](flecs::entity e, const ResizeHandle& resize) { placeHandle(e, resize); });
  world.each([](flecs::entity e, const Slider& slider) { placeKnob(e, slider); });
}

}  // namespace engine
