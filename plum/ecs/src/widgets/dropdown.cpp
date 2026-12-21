// Dropdown and its popup.
#include "widget_parts.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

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

constexpr std::string_view kArrow = "\xE2\x8C\x84";  // U+2304 down arrowhead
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

bool isDisabled(const Dropdown& d, int index) {
  return std::ranges::find(d.disabled, index) != d.disabled.end();
}

bool isChosen(const Dropdown& d, int index) {
  return d.multiple ? std::ranges::find(d.chosen, index) != d.chosen.end() : index == d.selected;
}

// The next enabled option from `from` in `step` direction (no wrapping), or `from`.
int nextEnabled(const Dropdown& d, int from, int step) {
  const int count = static_cast<int>(d.options.size());
  for (int i = from + step; i >= 0 && i < count; i += step) {
    if (!isDisabled(d, i)) {
      return i;
    }
  }
  return from;
}

int firstEnabled(const Dropdown& d) {
  const int found = nextEnabled(d, -1, 1);
  return found >= 0 ? found : 0;
}

std::string shownText(const Dropdown& d) {
  const int count = static_cast<int>(d.options.size());
  if (d.multiple) {
    if (d.chosen.empty()) {
      return d.placeholder;
    }
    if (d.chosen.size() == 1 && d.chosen.front() >= 0 && d.chosen.front() < count) {
      return d.options[static_cast<std::size_t>(d.chosen.front())];
    }
    return std::to_string(d.chosen.size()) + " selected";
  }
  const bool chosen = d.selected >= 0 && d.selected < count;
  return chosen ? d.options[static_cast<std::size_t>(d.selected)] : d.placeholder;
}

void setDropdownText(flecs::entity dropdown) {
  const Dropdown& d = dropdown.get<Dropdown>();
  if (!alive(d.label)) {
    return;
  }
  const std::string text = shownText(d);
  if (d.label.get<TextVisual>().text != text) {
    d.label.ensure<TextVisual>().text = text;
    d.label.modified<TextVisual>();
    markLayoutDirty(d.label);
  }
}

void choose(flecs::entity dropdown, int index) {
  Dropdown& d = dropdown.ensure<Dropdown>();
  const int count = static_cast<int>(d.options.size());
  if (count == 0) {
    return;
  }
  index = std::clamp(index, 0, count - 1);
  if (isDisabled(d, index)) {
    return;
  }
  if (d.multiple) {
    const auto at = std::ranges::find(d.chosen, index);
    if (at != d.chosen.end()) {
      d.chosen.erase(at);
    } else {
      d.chosen.insert(std::ranges::upper_bound(d.chosen, index), index);
    }
  } else {
    if (index == d.selected) {
      return;
    }
    d.selected = index;
  }
  dropdown.modified<Dropdown>();
  setDropdownText(dropdown);
  dropdown.emit<SelectionChanged>({index});
}

void setOpen(flecs::entity dropdown, bool open) {
  Dropdown& d = dropdown.ensure<Dropdown>();
  d.open = open;
  const int start = d.multiple ? (d.chosen.empty() ? -1 : d.chosen.front()) : d.selected;
  d.highlighted = start >= 0 && !isDisabled(d, start) ? start : firstEnabled(d);
  d.search.clear();  // opening or closing starts a new type-to-search
  dropdown.modified<Dropdown>();
}
}  // namespace

namespace detail {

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
                                  .add<WidgetPart>()
                                  .set<Transform2D>({})
                                  .set<DrawOrder>(order)
                                  .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()})
                                  .set<TextVisual>({.text = d.placeholder, .size = d.size});
  styleText(label, d.textColor, ThemeColor::Text);
  const flecs::entity arrow = world.entity()
                                  .child_of(dropdown)
                                  .add<WidgetPart>()
                                  .set<Transform2D>({})
                                  .set<DrawOrder>(order)
                                  .set<LayoutItem>({})
                                  .set<TextVisual>({.text = std::string{kArrow}, .size = d.size});
  styleText(arrow, d.textColor, ThemeColor::Text);
  dropdown.ensure<Dropdown>().label = label;
  dropdown.modified<Dropdown>();
  setDropdownText(dropdown);

  onClick(dropdown, [dropdown](flecs::entity) { setOpen(dropdown, !dropdown.get<Dropdown>().open); });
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
      if (!isDisabled(state, static_cast<int>(i)) && lowerAscii(state.options[i]).starts_with(state.search)) {
        if (state.open) {
          state.highlighted = static_cast<int>(i);
          dropdown.modified<Dropdown>();
        } else if (!state.multiple) {  // a closed multi-select does not choose by typing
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
          state.highlighted = std::clamp(nextEnabled(state, state.highlighted, step), 0, std::max(count - 1, 0));
          dropdown.modified<Dropdown>();
        } else if (!now.multiple) {
          choose(dropdown, now.selected < 0 ? firstEnabled(now) : nextEnabled(now, now.selected, step));
        } else {
          return;  // a closed multi-select does not change by arrows
        }
        break;
      }
      case Key::Enter:
      case Key::Space:
        if (now.open && now.multiple) {
          choose(dropdown, now.highlighted);  // toggle; the list stays open
        } else if (now.open) {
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
}  // namespace detail

namespace {

MenuRowStyle menuStyle(const Dropdown& d) {
  return {.size = d.size, .textColor = d.textColor, .rowColor = d.popupColor, .highlightColor = d.highlightColor};
}

flecs::entity createPopup(flecs::entity dropdown) {
  const Dropdown& d = dropdown.get<Dropdown>();
  const int count = static_cast<int>(d.options.size());
  const flecs::entity popup = makePopup(dropdown, d.popupColor).set<DropdownPopup>({dropdown});
  popup.ensure<LayoutItem>() = {SizeRule::fixed(0.0F), SizeRule::fit()};  // width and height: see updatePopup
  if (count > d.maxVisible) {
    popup.set<ScrollContainer>({.smooth = false});
  }
  const MenuRowStyle style = menuStyle(d);
  for (int i = 0; i < count; ++i) {
    for (const DropdownGroup& group : d.groups) {
      if (group.first == i) {
        makeMenuHeader(popup, group.label, style);
      }
    }
    const flecs::entity row =
        makeMenuRow(popup, d.options[static_cast<std::size_t>(i)], isChosen(d, i), style).set<DropdownOption>({i});
    onClick(row, [dropdown, i](flecs::entity) {
      if (dropdown.get<Dropdown>().multiple) {
        choose(dropdown, i);  // toggle; the list stays open
        dropdown.ensure<Dropdown>().highlighted = i;
        return;
      }
      setOpen(dropdown, false);
      choose(dropdown, i);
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
  popup.ensure<LayoutItem>().width = SizeRule::fixed(rect->size.x);
  const MenuRowStyle style = menuStyle(d);
  popup.children([&](flecs::entity row) {
    if (const DropdownOption* option = row.try_get<DropdownOption>()) {
      styleMenuRow(row, option->index == d.highlighted, !isDisabled(d, option->index), style);  // the keyboard highlight
      setMenuRowChecked(row, isChosen(d, option->index));
    }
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
  // A newly highlighted option is scrolled into view in a scrolling popup (laid out again
  // when that scrolled, so it shows in this frame). Only when the highlight changed: the
  // wheel may scroll it out of view afterwards.
  bool scrolled = false;
  const bool newHighlight = !popup.has<DropdownShownHighlight>() || popup.get<DropdownShownHighlight>().index != d.highlighted;
  if (newHighlight) {
    popup.set<DropdownShownHighlight>({d.highlighted});
  }
  ScrollContainer* scroll = newHighlight ? popup.try_get_mut<ScrollContainer>() : nullptr;
  if (scroll != nullptr) {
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
  // Below the dropdown, or above it when there is no room below.
  placePopup(popup, glm::vec2{world->matrix * glm::vec3{0.0F, rect->size.y + 2.0F, 1.0F}},
             glm::vec2{world->matrix * glm::vec3{0.0F, -2.0F, 1.0F}}, renderer);
}
}  // namespace

namespace detail {

void updateDropdown(flecs::entity dropdown, const IRenderer& renderer) {
  setDropdownText(dropdown);
  // A hidden dropdown closes its list.
  if (dropdown.get<Dropdown>().open && hiddenInTree(dropdown)) {
    setOpen(dropdown, false);
  }
  const Dropdown& d = dropdown.get<Dropdown>();
  if (d.open && !alive(d.popup)) {
    const flecs::entity popup = createPopup(dropdown);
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
}  // namespace detail

}  // namespace plum
