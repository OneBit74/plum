// Checkbox, toggle switch and radio group.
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
}  // namespace

namespace detail {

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
}  // namespace detail

namespace {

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
}  // namespace detail

}  // namespace engine
