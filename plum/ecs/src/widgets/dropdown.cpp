// SPDX-License-Identifier: MPL-2.0
// Dropdown and its popup.
#include "widget_parts.hpp"
#include "ascii.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "plum/core/profiling.hpp"
#include "plum/ecs/advanced.hpp"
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
  const flecs::entity label = dropdown.get<DropdownState>().label;
  if (!alive(label)) {
    return;
  }
  const std::string text = shownText(dropdown.get<Dropdown>());
  if (label.get<TextVisual>().text != text) {
    label.ensure<TextVisual>().text = text;
    label.modified<TextVisual>();
    markLayoutDirty(label);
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
  const Dropdown& d = dropdown.get<Dropdown>();
  DropdownState& state = dropdown.ensure<DropdownState>();
  state.open = open;
  const int start = d.multiple ? (d.chosen.empty() ? -1 : d.chosen.front()) : d.selected;
  state.highlighted = start >= 0 && !isDisabled(d, start) ? start : firstEnabled(d);
  state.search.clear();  // opening or closing starts a new type-to-search
  dropdown.modified<DropdownState>();
}

// Type-to-search: letters typed within a second of each other form a prefix.
void onDropdownText(flecs::entity dropdown, TextInput& input) {
  if (!dropdown.has<Dropdown>()) {
    return;
  }
  const Dropdown& d = dropdown.get<Dropdown>();
  DropdownState& state = dropdown.ensure<DropdownState>();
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
  for (std::size_t i = 0; i < d.options.size(); ++i) {
    if (!isDisabled(d, static_cast<int>(i)) && lowerAscii(d.options[i]).starts_with(state.search)) {
      if (state.open) {
        state.highlighted = static_cast<int>(i);
        dropdown.modified<DropdownState>();
      } else if (!d.multiple) {  // a closed multi-select does not choose by typing
        choose(dropdown, static_cast<int>(i));
      }
      return;
    }
  }
}

void onDropdownKey(flecs::entity dropdown, KeyInput& input) {
  if (input.event.action == KeyAction::Release || !dropdown.has<Dropdown>()) {
    return;
  }
  const Dropdown& now = dropdown.get<Dropdown>();
  const DropdownState& list = dropdown.get<DropdownState>();
  const int count = static_cast<int>(now.options.size());
  switch (input.event.key) {
    case Key::Escape:
      if (!list.open) {
        return;  // not ours: let it clear focus
      }
      setOpen(dropdown, false);
      break;
    case Key::Up:
    case Key::Down: {
      const int step = input.event.key == Key::Up ? -1 : 1;
      if (list.open) {
        dropdown.ensure<DropdownState>().highlighted =
            std::clamp(nextEnabled(now, list.highlighted, step), 0, std::max(count - 1, 0));
        dropdown.modified<DropdownState>();
      } else if (!now.multiple) {
        choose(dropdown, now.selected < 0 ? firstEnabled(now) : nextEnabled(now, now.selected, step));
      } else {
        return;  // a closed multi-select does not change by arrows
      }
      break;
    }
    case Key::Enter:
    case Key::Space:
      if (list.open && now.multiple) {
        choose(dropdown, list.highlighted);  // toggle; the list stays open
      } else if (list.open) {
        const int picked = list.highlighted;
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
}

float textSizeOf(flecs::entity dropdown) {
  const float size = dropdown.get<Dropdown>().textSize;
  return size > 0.0F ? size : themeOf(dropdown.world()).textSize;
}

// A text in the control: the choice, the arrow.
flecs::entity controlText(flecs::entity dropdown, std::string text, SizeRule width) {
  // NOLINTNEXTLINE(performance-unnecessary-copy-initialization): what it refers to moves
  const Dropdown d = dropdown.get<Dropdown>();
  const DrawOrder order = dropdown.has<DrawOrder>() ? dropdown.get<DrawOrder>() : DrawOrder{};
  const flecs::entity part = dropdown.world()
                                 .entity()
                                 .child_of(dropdown)
                                 .add<WidgetPart>()
                                 .set<Transform2D>({})
                                 .set<DrawOrder>(order)
                                 .set<LayoutItem>({width, SizeRule::fit()})
                                 .set<TextVisual>({.text = std::move(text), .size = textSizeOf(dropdown)});
  styleText(part, d.textColor, ThemeColor::Text);
  return part;
}
}  // namespace

namespace detail {

void setUpDropdown(flecs::entity dropdown) {
  // NOLINTNEXTLINE(performance-unnecessary-copy-initialization): what it refers to moves
  const Dropdown d = dropdown.get<Dropdown>();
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
  const flecs::entity label = controlText(dropdown, d.placeholder, SizeRule::grow());
  controlText(dropdown, std::string{kArrow}, SizeRule::fit());
  dropdown.ensure<DropdownState>().label = label;
  setDropdownText(dropdown);

  onClick(dropdown, [dropdown](flecs::entity) {
    if (dropdown.has<Dropdown>()) {
      setOpen(dropdown, !dropdown.get<DropdownState>().open);
    }
  });
  dropdown.observe<TextInput>([dropdown](TextInput& input) { onDropdownText(dropdown, input); });
  dropdown.observe<KeyInput>([dropdown](KeyInput& input) { onDropdownKey(dropdown, input); });
  dropdown.observe<FocusLost>([dropdown] {
    if (dropdown.has<Dropdown>() && dropdown.get<DropdownState>().open) {
      setOpen(dropdown, false);  // clicked or tabbed elsewhere
    }
  });
}
}  // namespace detail

namespace {

MenuRowStyle menuStyle(flecs::entity dropdown) {
  const Dropdown& d = dropdown.get<Dropdown>();
  return {.size = textSizeOf(dropdown), .textColor = d.textColor, .rowColor = d.popupColor, .highlightColor = d.highlightColor};
}

// Whether the open list was made for the dropdown's present options.
bool showsOptions(flecs::entity popup, const Dropdown& d) {
  const DropdownRows& rows = popup.get<DropdownRows>();
  return rows.options == d.options && rows.groups == d.groups;
}

flecs::entity createPopup(flecs::entity dropdown) {
  const Dropdown& d = dropdown.get<Dropdown>();
  const int count = static_cast<int>(d.options.size());
  const flecs::entity popup = makePopup(dropdown, d.popupColor).set<DropdownPopup>({dropdown}).set<DropdownRows>({d.options, d.groups});
  popup.ensure<LayoutItem>() = {SizeRule::fixed(0.0F), SizeRule::fit()};  // width and height: see updatePopup
  if (count > d.maxVisible) {
    popup.set<ScrollContainer>({.smooth = false});
  }
  const MenuRowStyle style = menuStyle(dropdown);
  for (int i = 0; i < count; ++i) {
    for (const DropdownGroup& group : d.groups) {
      if (group.first == i) {
        makeMenuHeader(popup, group.label, style);
      }
    }
    const flecs::entity row =
        makeMenuRow(popup, d.options[static_cast<std::size_t>(i)], isChosen(d, i), style).set<DropdownOption>({i});
    onClick(row, [dropdown, i](flecs::entity) {
      if (widgetOf<Dropdown>(dropdown) == nullptr) {
        return;  // the list goes in the next update
      }
      if (dropdown.get<Dropdown>().multiple) {
        choose(dropdown, i);  // toggle; the list stays open
        dropdown.ensure<DropdownState>().highlighted = i;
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
  const DropdownState& list = dropdown.get<DropdownState>();
  const flecs::entity popup = list.popup;
  const LayoutRect* rect = dropdown.try_get<LayoutRect>();
  const WorldTransform2D* world = dropdown.try_get<WorldTransform2D>();
  if (rect == nullptr || world == nullptr) {
    return;
  }
  popup.ensure<LayoutItem>().width = SizeRule::fixed(rect->size.x);
  const MenuRowStyle style = menuStyle(dropdown);
  popup.children([&](flecs::entity row) {
    if (const DropdownOption* option = row.try_get<DropdownOption>()) {
      styleMenuRow(row, option->index == list.highlighted, !isDisabled(d, option->index), style);  // the keyboard highlight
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
        height = row.get<Transform2D>().position.y + popup.get<ScrollState>().offset.y + rowRect->size.y +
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
  const bool newHighlight = !popup.has<DropdownShownHighlight>() || popup.get<DropdownShownHighlight>().index != list.highlighted;
  if (newHighlight) {
    popup.set<DropdownShownHighlight>({list.highlighted});
  }
  ScrollState* scroll = newHighlight ? popup.try_get_mut<ScrollState>() : nullptr;
  if (scroll != nullptr) {
    popup.children([&](flecs::entity row) {
      const DropdownOption* option = row.try_get<DropdownOption>();
      const LayoutRect* rowRect = row.try_get<LayoutRect>();
      if (option == nullptr || rowRect == nullptr || option->index != list.highlighted) {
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

void closeOrphanedLists(const flecs::world& world) {
  std::vector<std::pair<flecs::entity, flecs::entity>> orphans;  // and their owners
  world.each([&](flecs::entity e, const DropdownPopup& popup) {
    if (widgetOf<Dropdown>(popup.owner) == nullptr) {
      orphans.emplace_back(e, popup.owner);
    }
  });
  for (const auto& [popup, owner] : orphans) {
    popup.destruct();
    if (DropdownState* state = alive(owner) ? owner.try_get_mut<DropdownState>() : nullptr; state != nullptr) {
      state->open = false;  // not open again if it is made a dropdown again
      state->popup = flecs::entity{};
    }
  }
}

void updateDropdown(flecs::entity dropdown, const IRenderer& renderer) {
  setDropdownText(dropdown);
  // A hidden dropdown closes its list.
  if (dropdown.get<DropdownState>().open && hiddenInTree(dropdown)) {
    setOpen(dropdown, false);
  }
  const DropdownState& list = dropdown.get<DropdownState>();
  if (list.open && alive(list.popup) && !showsOptions(list.popup, dropdown.get<Dropdown>())) {
    list.popup.destruct();  // its options changed: made again below
  }
  if (list.open && !alive(list.popup)) {
    const flecs::entity popup = createPopup(dropdown);
    dropdown.ensure<DropdownState>().popup = popup;
  } else if (!list.open && alive(list.popup)) {
    list.popup.destruct();
    dropdown.ensure<DropdownState>().popup = flecs::entity{};
  }
  if (alive(dropdown.get<DropdownState>().popup)) {
    updatePopup(dropdown, renderer);
  }
}
}  // namespace detail

}  // namespace plum
