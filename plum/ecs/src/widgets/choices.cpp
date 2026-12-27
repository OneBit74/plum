// SPDX-License-Identifier: MPL-2.0
// Checkbox, toggle switch and radio group.
#include "widget_parts.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "plum/core/profiling.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/frames.hpp"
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

// The parts of a choice control: the indicator (box, track or circle), what it shows when
// on (check mark, knob, dot) and the label.
struct ChoiceParts {
  flecs::entity indicator;
  flecs::entity mark;
  flecs::entity label;
};

// A switch knob's slide: `at` goes from 0 (off) to 1 (on) over kSlideSeconds of the
// animation clock.
struct KnobSlide {
  float at{-1.0F};       // -1: not placed yet (the first update puts it in place)
  double seen{0.0};      // clock seconds of the last update
  bool moving{false};    // sliding since an earlier frame
};
constexpr float kSlideSeconds = 0.15F;

float choiceTextSize(flecs::entity e, float size) { return size > 0.0F ? size : themeOf(e.world()).textSize; }

flecs::entity newChild(flecs::entity parent) { return parent.world().entity().child_of(parent).add<WidgetPart>(); }

// A focusable row: indicator, then label.
void setUpChoiceRow(flecs::entity e) {
  if (!e.has<LayoutContainer>()) {
    e.set<LayoutContainer>({.direction = LayoutDirection::Row, .gap = 8.0F, .align = LayoutAlign::Center});
  }
  e.add<Interactive>().add<Focusable>();
}

// Code may delete a part.
bool whole(const ChoiceParts& parts) { return alive(parts.indicator) && alive(parts.mark) && alive(parts.label); }

// Before they are made anew.
void removeParts(const ChoiceParts& parts) {
  for (const flecs::entity part : {parts.indicator, parts.label}) {  // the mark is in the indicator
    if (alive(part)) {
      part.destruct();
    }
  }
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

// A switch's track: at rest the role of its state, so that it follows the theme; while the knob
// slides (`share` of the way to on) a color between the two.
void colorTrack(flecs::entity track, bool on, bool sliding, float share) {
  if (!sliding) {
    setRoles(track, on ? ThemeColor::Accent : ThemeColor::Border, std::nullopt);
    if (track.has<InteractiveColors>()) {
      track.remove<InteractiveColors>();
    }
    return;
  }
  if (Themed themed = track.get<Themed>(); themed.box) {
    themed.box.reset();  // else it wins over the colors
    track.set<Themed>(themed);
  }
  const flecs::world world = track.world();
  const Theme& theme = themeOf(world);
  const glm::vec4 between = glm::mix(theme[ThemeColor::Border], theme[ThemeColor::Accent], share);
  track.set<InteractiveColors>(InteractiveColors::fromBase(between, theme[ThemeColor::Accent]));
}

// A click (or Enter/Space) flips the checkbox's or switch's state and emits Toggled.
template <typename Choice>
void observeToggle(flecs::entity e, bool Choice::*state) {
  onClick(e, [state](flecs::entity self) {
    if (!self.has<Choice>()) {
      return;
    }
    Choice& choice = self.ensure<Choice>();
    choice.*state = !(choice.*state);
    self.modified<Choice>();
    self.emit<Toggled>({choice.*state});
  });
}

void makeCheckboxParts(flecs::entity e) {
  const Checkbox c = e.get<Checkbox>();
  const float size = choiceTextSize(e, c.textSize);
  const float side = std::round(size * 1.1F);
  const flecs::entity box =
      newChild(e)
          .set<LayoutContainer>({.align = LayoutAlign::Center, .justify = LayoutJustify::Center})
          .set<LayoutItem>({SizeRule::fixed(side), SizeRule::fixed(side)})
          .set<BoxVisual>({})
          .set<BorderVisual>({.width = 1.0F})
          .set<Themed>({.box = ThemeColor::Field, .border = ThemeColor::Border, .interactive = true,
                        .radius = ThemeRadius::Control})
          .set<StateFrom>({e});  // lighter while the row is hovered, darker while pressed
  const flecs::entity mark = makeLabel(box, std::string{kCheck}, std::round(size * 0.85F), ThemeColor::TextOnAccent).add<WidgetPart>();
  const flecs::entity label = makeLabel(e, c.label, size, ThemeColor::Text).add<WidgetPart>();
  e.set<ChoiceParts>({box, mark, label});
}

void makeToggleParts(flecs::entity e) {
  const ToggleSwitch t = e.get<ToggleSwitch>();
  const float height = std::round(choiceTextSize(e, t.textSize) * 1.3F);
  const flecs::entity track = newChild(e)
                                  .set<LayoutItem>({SizeRule::fixed(std::round(height * 1.7F)), SizeRule::fixed(height)})
                                  .set<BoxVisual>({})
                                  .set<Themed>({.box = ThemeColor::Border, .interactive = true, .radius = ThemeRadius::Round})
                                  .set<StateFrom>({e});
  const flecs::entity knob = newChild(track)
                                 .add<Floating>()
                                 .set<BoxVisual>({.size = glm::vec2{height - 4.0F}, .pivot = glm::vec2{0.0F}})
                                 .set<Themed>({.box = ThemeColor::TextOnAccent, .radius = ThemeRadius::Round});
  const flecs::entity label = makeLabel(e, t.label, t.textSize > 0.0F ? t.textSize : 0.0F, ThemeColor::Text).add<WidgetPart>();
  e.set<ChoiceParts>({track, knob, label});
}
}  // namespace

namespace detail {

void setUpCheckbox(flecs::entity e) {
  setUpChoiceRow(e);
  makeCheckboxParts(e);
  e.add<CheckboxReady>();
  observeToggle(e, &Checkbox::checked);
}

void updateCheckbox(flecs::entity e) {
  if (const ChoiceParts parts = e.get<ChoiceParts>(); !whole(parts)) {
    removeParts(parts);
    makeCheckboxParts(e);
  }
  const Checkbox& c = e.get<Checkbox>();
  const ChoiceParts& parts = e.get<ChoiceParts>();
  setRoles(parts.indicator, c.checked ? ThemeColor::Accent : ThemeColor::Field,
           c.checked ? ThemeColor::Accent : ThemeColor::Border);
  setShown(parts.mark, c.checked);
  setLabel(parts.label, c.label);
}

void setUpToggle(flecs::entity e) {
  setUpChoiceRow(e);
  makeToggleParts(e);
  e.set<KnobSlide>({}).add<ToggleReady>();
  observeToggle(e, &ToggleSwitch::on);
}

void updateToggle(flecs::entity e) {
  if (const ChoiceParts parts = e.get<ChoiceParts>(); !whole(parts)) {
    removeParts(parts);
    makeToggleParts(e);
  }
  const ToggleSwitch& t = e.get<ToggleSwitch>();
  const ChoiceParts& parts = e.get<ChoiceParts>();
  // The knob slides to its side (eased) on the animation clock; without one (or hidden, or
  // the first time) it jumps.
  KnobSlide& slide = e.ensure<KnobSlide>();
  const AnimationClock* clock = e.world().try_get<AnimationClock>();
  const double now = clock != nullptr && clock->started ? clock->last.seconds : 0.0;
  const float target = t.on ? 1.0F : 0.0F;
  if (slide.at < 0.0F || clock == nullptr || !clock->started || hiddenInTree(e)) {
    slide.at = target;
    slide.moving = false;
  } else if (slide.at != target) {
    if (slide.moving) {
      const float step = std::max(static_cast<float>(now - slide.seen), 0.0F) / kSlideSeconds;
      slide.at = slide.at < target ? std::min(slide.at + step, target) : std::max(slide.at - step, target);
    }
    // Starting from rest, the slide counts from this frame (the previous one may have been
    // long ago with on-demand frames).
    slide.moving = slide.at != target;
    if (slide.moving) {
      requestFrame(e.world());  // still sliding
    }
  }
  slide.seen = now;
  const float eased = slide.at * slide.at * (3.0F - (2.0F * slide.at));  // smoothstep
  const LayoutItem& track = layoutItemOf(parts.indicator);
  const float knob = parts.mark.get<BoxVisual>().size.x;
  const float travel = track.width.value - knob - 4.0F;
  parts.mark.ensure<Transform2D>().position = {2.0F + (eased * travel), 2.0F};
  setLabel(parts.label, t.label);
  colorTrack(parts.indicator, t.on, slide.moving, eased);  // last: it may move the components read here
}
}  // namespace detail

namespace {

void selectRadio(flecs::entity group, int index) {
  if (widgetOf<RadioGroup>(group) == nullptr) {
    return;
  }
  RadioGroup& g = group.ensure<RadioGroup>();
  if (g.selected == index) {
    return;
  }
  g.selected = index;
  group.modified<RadioGroup>();
  group.emit<SelectionChanged>({index});
}

// One row per option (rebuilt when their number changes, or a row lost a part).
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
  // NOLINTNEXTLINE(performance-unnecessary-copy-initialization): what it refers to moves
  const RadioGroup g = group.get<RadioGroup>();
  const float size = choiceTextSize(group, g.textSize);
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
            .set<Themed>({.box = ThemeColor::Field, .border = ThemeColor::Border, .interactive = true,
                          .radius = ThemeRadius::Round})
            .set<StateFrom>({row});
    const float dotSide = std::round(side * 0.5F);
    const flecs::entity dot = newChild(circle)
                                  .set<LayoutItem>({SizeRule::fixed(dotSide), SizeRule::fixed(dotSide)})
                                  .set<BoxVisual>({})
                                  .set<Themed>({.box = ThemeColor::Accent, .radius = ThemeRadius::Round});
    const flecs::entity label = makeLabel(row, g.options[static_cast<std::size_t>(i)], size, ThemeColor::Text).add<WidgetPart>();
    row.set<ChoiceParts>({circle, dot, label});
    onClick(row, [](flecs::entity self) { selectRadio(self.parent(), self.get<RadioOption>().index); });
    // Arrow keys choose the next or previous option (wrapping) and take focus along.
    row.observe<KeyInput>([](flecs::entity self, KeyInput& input) {
      const RadioGroup* radio = widgetOf<RadioGroup>(self.parent());
      if (input.event.action == KeyAction::Release || input.event.modifiers != KeyModifiers{} || radio == nullptr ||
          radio->options.empty()) {
        return;
      }
      int step = 0;
      switch (input.event.key) {
        case Key::Down:
        case Key::Right:
          step = 1;
          break;
        case Key::Up:
        case Key::Left:
          step = -1;
          break;
        default:
          return;
      }
      input.handled = true;
      const flecs::entity owner = self.parent();
      const int count = static_cast<int>(radio->options.size());
      const int target = (self.get<RadioOption>().index + step + count) % count;
      selectRadio(owner, target);
      owner.children([&](flecs::entity other) {
        if (const RadioOption* option = other.try_get<RadioOption>(); option != nullptr && option->index == target) {
          requestFocus(self.world(), other);
        }
      });
    });
  }
}
}  // namespace

namespace detail {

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
  group.children([&](flecs::entity c) { rows += c.has<RadioOption>() && whole(c.get<ChoiceParts>()) ? 1 : 0; });
  if (rows != static_cast<int>(group.get<RadioGroup>().options.size())) {
    buildRadioRows(group);
  }
  const RadioGroup& g = group.get<RadioGroup>();
  // Collected first: adding or removing tags below must not happen while iterating.
  std::vector<flecs::entity> rowEntities;
  group.children([&](flecs::entity row) {
    if (row.has<RadioOption>()) {
      rowEntities.push_back(row);
    }
  });
  for (const flecs::entity row : rowEntities) {
    const int index = row.get<RadioOption>().index;
    const bool chosen = index == g.selected;
    // One Tab stop: the chosen row (the first while none is). Copies only: the tag moves
    // the row to another table.
    const bool none = g.selected < 0 || g.selected >= static_cast<int>(g.options.size());
    const bool stop = chosen || (index == 0 && none);
    if (stop == row.has<OutOfTabOrder>()) {
      stop ? row.remove<OutOfTabOrder>() : row.add<OutOfTabOrder>();
    }
    const ChoiceParts parts = row.get<ChoiceParts>();
    setRoles(parts.indicator, ThemeColor::Field, chosen ? ThemeColor::Accent : ThemeColor::Border);
    setShown(parts.mark, chosen);
    setLabel(parts.label, g.options[static_cast<std::size_t>(index)]);
  }
}
}  // namespace detail

}  // namespace plum
