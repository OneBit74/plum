// SPDX-License-Identifier: MIT-0
// The layout panel: a form built only from layout rules, with text fields, a slider and a
// dropdown whose changes can be undone (Undo/Redo buttons and the shortcuts).
#include "sandbox.hpp"

#include <functional>
#include <tuple>
#include <utility>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

#include "plum/core/undo.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/undo.hpp"
#include "plum/ecs/widgets.hpp"

namespace sandbox {

namespace {

// The panel's undo history (the application chooses one stack per document or window).
// Static: it outlives the panel, as useUndoStack() requires.
UndoStack panelHistory;

}  // namespace

// A dialog-like panel built only from layout rules; no child has a hand-set position.
// Clicking OK or Cancel lengthens its label, and the footer reflows around it.
flecs::entity buildLayoutPanel(flecs::entity root) {
  // Colors come from the theme (switch it with the dropdown in the scroll list window).
  const ThemeColor light = ThemeColor::Text;
  const ThemeColor dim = ThemeColor::TextDim;

  const flecs::entity panel = makeWindow(root, {.position = {930.0F, 350.0F}, .width = SizeRule::fixed(320),
                                                .padding = {14, 12, 14, 14}, .gap = 8, .layer = 3, .draggable = false});
  // Undo: Ctrl+Z, Ctrl+Shift+Z / Ctrl+Y (Cmd on a Mac) inside the panel undo the volume and
  // quality changes; a focused text field undoes its own typing first. A press ends the
  // previous step, so each drag of the slider is one step.
  useUndoStack(panel, panelHistory);
  const State<float> volumeLevel{50.0F};
  const State<int> quality{1};

  // Header: icon, title, close button (pushed to the end). Dragging the header moves the panel.
  const flecs::entity header =
      spawn(panel,
            LayoutContainer{.direction = LayoutDirection::Row, .gap = 8, .align = LayoutAlign::Center},
            Draggable{.target = panel},
            Anchor{"panelHeader"});
  header.observe<DragStart>([](DragStart& start) { report("panel from %.1f %.1f", start.position.x, start.position.y); });
  header.observe<DragEnd>([](DragEnd& end) { report("panel at %.1f %.1f", end.position.x, end.position.y); });
  spawn(header, ImageVisual{.path = "images/icon-128.png", .size = {22, 22}});
  makeLabel(header, "Layout panel", 19.0F, light);
  const flecs::entity hide =
      makeButton(header, "", {.role = ThemeColor::Danger, .padding = glm::vec4{0.0F}, .radius = ThemeRadius::Round});
  compose(hide,
          LayoutItem{.width = SizeRule::fixed(22), .height = SizeRule::fixed(22), .pushToEnd = true},
          Tooltip{.text = "Hide the panel"});

  // Text fields: click or Tab into them; arrows, Ctrl+arrows, Shift to select, Home/End,
  // Ctrl+A/C/X/V, double click selects a word. Long text scrolls and is clipped. Enter
  // shows the submitted text in the status line below.
  // Created now (the fields' observers write to it), attached below them after the loop.
  const flecs::entity status =
      compose(panel.world().entity(), TextVisual{.text = "Enter submits a field", .size = 13.0F}, Themed{.text = dim});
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
    field.observe<TextComposition>(reportComposition);
    field.observe<TextSubmitted>([status, name = caption](flecs::entity self) {
      const std::string& text = self.get<TextField>().text;
      status.ensure<TextVisual>().text = std::string{name}.append(" submitted: \"").append(text).append("\"");
      report("%s submitted \"%s\"", name, text.c_str());
    });
  }
  // A multi-line field: Enter starts a new line, Ctrl+Enter submits; long lines wrap and
  // the field scrolls vertically.
  formRow(form, "Notes", LayoutAlign::Start,
          {.size = 15.0F, .placeholder = "several lines (Ctrl+Enter submits)", .multiline = true, .rows = 3})
      .set<Persist>({"layout panel/Notes"})  // a draft kept across a restart
      .observe<TextSubmitted>([status](flecs::entity self) {
        const std::size_t lines = self.get<TextFieldState>().lines.size();
        status.ensure<TextVisual>().text = "Notes submitted: " + std::to_string(lines) + " line(s)";
      });

  status.child_of(panel);
  // A wrapping paragraph: its lines follow the panel's width (drag the grip to see it
  // reflow), and layout gives it the height of its lines.
  makeLabel(panel, "This paragraph wraps to the panel's width: resize the panel with its grip.", 14.0F, dim)
      .ensure<TextVisual>().wrap = true;

  // The engine's slider widget: a track with a knob; drag the knob or click the track.
  const flecs::entity volume =
      spawn(panel, LayoutContainer{.direction = LayoutDirection::Row, .gap = 12, .align = LayoutAlign::Center});
  makeLabel(volume, "Volume", 16.0F, light);
  const flecs::entity slider =
      spawn(volume,
            LayoutItem{.width = SizeRule::fixed(170), .height = SizeRule::fixed(6),
                       .minSize = {60.0F, -1.0F}},  // may shrink to 60
            Slider{.value = 50.0F, .min = 0.0F, .max = 100.0F, .step = 1.0F});
  const flecs::entity value = makeLabel(volume, "", 16.0F, dim);
  value.ensure<TextVisual>().features = "tnum";  // the row does not reflow as digits change
  bind(slider, &Slider::value, volumeLevel);
  bindText(value, [volumeLevel] { return std::to_string(static_cast<int>(volumeLevel.get())) + " %"; });
  // What the user changes goes into the history; the slider follows the State, also when
  // a step is undone. A drag's values merge into one step.
  slider.observe<ValueChanged>([volumeLevel](ValueChanged& changed) {
    setState(panelHistory, "Volume", volumeLevel, changed.value, true);
  });

  // Undo and Redo buttons named after the step they would undo or redo; each takes half
  // the row, so they stay in place while their labels change.
  const flecs::entity history = spawn(panel, LayoutContainer{.direction = LayoutDirection::Row, .gap = 8});
  const auto historyReport = [volumeLevel, quality](const char* action, const std::string& step) {
    report("%s %s, volume %d, quality %d", action, step.c_str(), static_cast<int>(volumeLevel.peek()), quality.peek());
  };
  const flecs::entity undo = makeButton(history, "Undo");
  bindText(undo.get<Button>().label, [] {
    return panelHistory.canUndo().get() ? "Undo " + panelHistory.undoLabel().get() : std::string{"Nothing to undo"};
  });
  compose(undo, LayoutItem{.width = SizeRule::grow()}, Anchor{"UndoButton"}).observe<Click>([historyReport](Click&) {
    const std::string step = panelHistory.undoLabel().peek();
    if (panelHistory.undo()) {
      historyReport("undo", step);
    }
  });
  const flecs::entity redo = makeButton(history, "Redo");
  bindText(redo.get<Button>().label, [] {
    return panelHistory.canRedo().get() ? "Redo " + panelHistory.redoLabel().get() : std::string{"Nothing to redo"};
  });
  compose(redo, LayoutItem{.width = SizeRule::grow()}, Anchor{"RedoButton"}).observe<Click>([historyReport](Click&) {
    const std::string step = panelHistory.redoLabel().peek();
    if (panelHistory.redo()) {
      historyReport("redo", step);
    }
  });

  // Footer: a dropdown, then the buttons; each button counts its clicks in its label.
  const flecs::entity footer = spawn(
      panel,
      LayoutContainer{.direction = LayoutDirection::Row, .gap = 8, .align = LayoutAlign::Center,
                      .justify = LayoutJustify::End});
  // The engine's dropdown widget: its list opens above (no room below in the window).
  const flecs::entity qualityDropdown = spawn(footer,
                                              LayoutItem{SizeRule::fixed(110), SizeRule::fit()},
                                              Dropdown{.options = {"Low", "Medium", "High", "Ultra"}},
                                              Anchor{"QualityDropdown"});
  bind(qualityDropdown, &Dropdown::selected, quality);
  qualityDropdown.observe<SelectionChanged>([quality](flecs::entity self, SelectionChanged& changed) {
    setState(panelHistory, "Quality", quality, changed.index);
    report("quality %s", self.get<Dropdown>().options[static_cast<std::size_t>(changed.index)].c_str());
  });
  for (const auto& [text, role] : {std::pair{"Cancel", ThemeColor::Raised}, std::pair{"OK", ThemeColor::Accent}}) {
    const flecs::entity button = makeButton(footer, text, {.role = role, .textSize = 16.0F});
    if (std::string_view{text} == "Cancel") {
      button.ensure<LayoutItem>().pushToEnd = true;  // the buttons sit at the right
    }
    compose(button, ClickCounter{}, Anchor{text})
        .observe<Click>([base = text](flecs::entity self, Click&) {
          const int clicks = ++self.ensure<ClickCounter>().clicks;
          self.get<Button>().label.ensure<TextVisual>().text = std::string{base} + " (clicked " + std::to_string(clicks) + "x)";
          report("%s clicked %dx", base, clicks);
        });
  }
  return remembered(panel, "layout panel");
}

}  // namespace sandbox
