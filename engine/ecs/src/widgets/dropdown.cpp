// Dropdown and its popup.
#include "widget_parts.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "engine/core/profiling.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/text_field.hpp"
#include "engine/ecs/theme.hpp"
#include "engine/render/affine2d.hpp"
#include "engine/text/utf8.hpp"

namespace engine {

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
}  // namespace detail

namespace {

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
}  // namespace

namespace detail {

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
}  // namespace detail

}  // namespace engine
