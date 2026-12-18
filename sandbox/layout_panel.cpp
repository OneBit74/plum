// The layout panel: a form built only from layout rules, with text fields, a slider and a dropdown.
#include "sandbox.hpp"

#include <functional>
#include <tuple>
#include <utility>
#include <cmath>
#include <string>
#include <vector>

#include "engine/ecs/animation.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/modal.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/theme.hpp"
#include "engine/ecs/widgets.hpp"

namespace sandbox {

// A dialog-like panel built only from layout rules; no child has a hand-set position.
// Clicking OK or Cancel lengthens its label, and the footer reflows around it.
flecs::entity buildLayoutPanel(flecs::entity root) {
  // Colors come from the theme (switch it with the dropdown in the scroll list window).
  const ThemeColor light = ThemeColor::Text;
  const ThemeColor dim = ThemeColor::TextDim;

  const flecs::entity panel = makeWindow(root, {.position = {930.0F, 350.0F}, .width = SizeRule::fixed(320),
                                                .padding = {14, 12, 14, 14}, .gap = 8, .layer = 3, .draggable = false});

  // Header: icon, title, close button (pushed to the end). Dragging the header moves the panel.
  const flecs::entity header =
      child(panel)
          .set<LayoutContainer>({.direction = LayoutDirection::Row, .gap = 8, .align = LayoutAlign::Center})
          .set<Draggable>({.target = panel})
          .set<Anchor>({"panelHeader"});
  header.observe<DragStart>([](DragStart& start) { report("panel from %.1f %.1f", start.position.x, start.position.y); });
  header.observe<DragEnd>([](DragEnd& end) { report("panel at %.1f %.1f", end.position.x, end.position.y); });
  child(header).set<ImageVisual>({.path = "images/icon-128.png", .size = {22, 22}});
  makeLabel(header, "Layout panel", 19.0F, light);
  makeButton(header, "", {.role = ThemeColor::Danger, .padding = glm::vec4{0.0F}, .radius = ThemeRadius::Round})
      .set<LayoutItem>({.width = SizeRule::fixed(22), .height = SizeRule::fixed(22), .pushToEnd = true})
      .set<Tooltip>({.text = "Hide the panel"});

  // Text fields: click or Tab into them; arrows, Ctrl+arrows, Shift to select, Home/End,
  // Ctrl+A/C/X/V, double click selects a word. Long text scrolls and is clipped. Enter
  // shows the submitted text in the status line below.
  // Created now (the fields' observers write to it), attached below them after the loop.
  const flecs::entity status = panel.world().entity().set<TextVisual>({.text = "Enter submits a field", .size = 13.0F})
                                   .set<Themed>({.text = dim});
  // A grid: the captions form a column as wide as the widest of them.
  const flecs::entity form = makeForm(panel);
  // PIN: a password field (bullets, no copy) that takes at most 6 digits.
  for (const auto& [caption, hint, secret] : {std::tuple{"Name", "your name", false},
                                              std::tuple{"Note", "something longer than the field", false},
                                              std::tuple{"PIN", "6 digits, hidden", true}}) {
    const flecs::entity field =
        formRow(form, caption, LayoutAlign::Center,
                {.size = 15.0F, .placeholder = hint, .maxLength = secret ? 6U : 0U,
                 .accepts = secret ? textFilters::digits : std::function<bool(char32_t)>{}, .password = secret});
    const std::string name = caption;
    field.set<Anchor>({name + "Field"});
    // What was typed comes back after a restart (Persist); the PIN never does (password).
    field.set<Persist>({"layout panel/" + name});
    field.observe<TextSubmitted>([status, name](flecs::entity self) {
      const std::string& text = self.get<TextField>().text();
      status.ensure<TextVisual>().text = name + " submitted: \"" + text + "\"";
      report("%s submitted \"%s\"", name.c_str(), text.c_str());
    });
  }
  // A multi-line field: Enter starts a new line, Ctrl+Enter submits; long lines wrap and
  // the field scrolls vertically.
  formRow(form, "Notes", LayoutAlign::Start,
          {.size = 15.0F, .placeholder = "several lines (Ctrl+Enter submits)", .multiline = true, .rows = 3})
      .set<Persist>({"layout panel/Notes"})  // a draft kept across a restart
      .observe<TextSubmitted>([status](flecs::entity self) {
        const std::size_t lines = self.get<TextField>().lines.size();
        status.ensure<TextVisual>().text = "Notes submitted: " + std::to_string(lines) + " line(s)";
      });

  status.child_of(panel);
  // A wrapping paragraph: its lines follow the panel's width (drag the grip to see it
  // reflow), and layout gives it the height of its lines.
  makeLabel(panel, "This paragraph wraps to the panel's width: resize the panel with its grip.", 14.0F, dim)
      .ensure<TextVisual>().wrap = true;

  // The engine's slider widget: a track with a knob; drag the knob or click the track.
  const flecs::entity volume =
      child(panel).set<LayoutContainer>({.direction = LayoutDirection::Row, .gap = 12, .align = LayoutAlign::Center});
  makeLabel(volume, "Volume", 16.0F, light);
  const flecs::entity slider =
      child(volume)
          .set<LayoutItem>({.width = SizeRule::fixed(170), .height = SizeRule::fixed(6),
                            .minSize = {60.0F, -1.0F}})  // may shrink to 60
          .set<Slider>({.value = 50.0F, .min = 0.0F, .max = 100.0F, .step = 1.0F});
  const flecs::entity value = makeLabel(volume, "50 %", 16.0F, dim);
  value.ensure<TextVisual>().features = "tnum";  // the row does not reflow as digits change
  slider.observe<ValueChanged>([value](ValueChanged& changed) {
    value.ensure<TextVisual>().text = std::to_string(static_cast<int>(changed.value)) + " %";
  });

  // Footer: a dropdown, then the buttons; each button counts its clicks in its label.
  const flecs::entity footer = child(panel).set<LayoutContainer>(
      {.direction = LayoutDirection::Row, .gap = 8, .align = LayoutAlign::Center, .justify = LayoutJustify::End});
  // The engine's dropdown widget: its list opens above (no room below in the window).
  child(footer)
      .set<LayoutItem>({SizeRule::fixed(110), SizeRule::fit()})
      .set<Dropdown>({.options = {"Low", "Medium", "High", "Ultra"}, .selected = 1})
      .set<Anchor>({"QualityDropdown"})
      .observe<SelectionChanged>([](flecs::entity self, SelectionChanged& changed) {
        report("quality %s", self.get<Dropdown>().options[static_cast<std::size_t>(changed.index)].c_str());
      });
  for (const auto& [text, role] : {std::pair{"Cancel", ThemeColor::Raised}, std::pair{"OK", ThemeColor::Accent}}) {
    const std::string base = text;
    const flecs::entity button = makeButton(footer, text, {.role = role, .textSize = 16.0F});
    if (base == "Cancel") {
      button.ensure<LayoutItem>().pushToEnd = true;  // the buttons sit at the right
    }
    button
        .set<ClickCounter>({})
        .set<Anchor>({base})
        .observe<Click>([base](flecs::entity self, Click&) {
          const int clicks = ++self.ensure<ClickCounter>().clicks;
          self.get<Button>().label.ensure<TextVisual>().text = base + " (clicked " + std::to_string(clicks) + "x)";
          report("%s clicked %dx", base.c_str(), clicks);
        });
  }
  return remembered(panel, "layout panel");
}

}  // namespace sandbox
