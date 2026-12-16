// The Settings window: choices, the CPU line, a context menu with submenus and a modal reset dialog.
#include "sandbox.hpp"

#include <cmath>
#include <string>
#include <vector>

#include "engine/ecs/after_events.hpp"
#include "engine/ecs/animation.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/modal.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/theme.hpp"
#include "engine/ecs/widgets.hpp"

namespace sandbox {

namespace {

// A modal confirmation: nothing behind it takes input until Cancel, Reset or Escape.
// Opened and closed through afterEvents(): it creates buttons with Click handlers, and its
// buttons delete their own window, neither of which flecs allows while it delivers a Click.
void openResetDialog(flecs::entity root, flecs::entity sound, flecs::entity vsync, flecs::entity detail) {
  const flecs::entity dialog =
      makeWindow(root, {.position = {480.0F, 250.0F}, .width = SizeRule::fixed(300.0F), .border = true});
  dialog.set<Modal>({.closeOnEscape = true});
  makeLabel(dialog, "Reset settings?", 18.0F);
  makeLabel(dialog, "Sound, Vsync and the detail level go back to their defaults.", 14.0F, ThemeColor::TextDim)
      .ensure<TextVisual>()
      .wrap = true;
  const flecs::entity buttons = child(dialog).set<LayoutContainer>(
      {.direction = LayoutDirection::Row, .gap = 8, .justify = LayoutJustify::End});
  makeButton(buttons, "Cancel").set<Anchor>({"ResetCancel"}).observe<Click>([dialog](Click&) {
    report("reset cancelled");
    afterEvents(dialog.world(), [dialog] { dialog.destruct(); });
  });
  makeButton(buttons, "Reset", {.role = ThemeColor::Danger})
      .set<Anchor>({"ResetConfirm"})
      .observe<Click>([dialog, sound, vsync, detail](Click&) {
        report("settings reset (sound was %s)", sound.get<Checkbox>().checked ? "on" : "off");
        sound.ensure<Checkbox>().checked = true;
        vsync.ensure<ToggleSwitch>().on = false;
        detail.ensure<RadioGroup>().selected = 1;
        afterEvents(dialog.world(), [dialog] { dialog.destruct(); });
      });
  dialog.observe<CloseRequested>([dialog](CloseRequested&) {
    report("reset cancelled (escape)");
    afterEvents(dialog.world(), [dialog] { dialog.destruct(); });
  });
  logAnchorsWhenLaidOut(dialog);
}

}  // namespace

// Choices: a checkbox, a toggle switch and a radio group (the engine widgets). Each change is
// reported, for tools/web-interaction-test.mjs. "Reset..." asks first, in a modal dialog.
flecs::entity buildSettings(flecs::entity root) {
  const flecs::entity window = makeWindow(root, {.position = {20.0F, 130.0F}, .layer = 3, .title = "Settings"});
  const flecs::entity sound = child(window).set<Checkbox>({.checked = true, .label = "Sound"}).set<Anchor>({"SoundCheckbox"});
  sound.observe<Toggled>([](Toggled& t) { report("sound %s", t.on ? "on" : "off"); });
  const flecs::entity vsync = child(window).set<ToggleSwitch>({.label = "Vsync"}).set<Anchor>({"VsyncToggle"});
  vsync.observe<Toggled>([](Toggled& t) { report("vsync %s", t.on ? "on" : "off"); });
  // Pauses the decorative motion: with nothing moving, on-demand frames stop and the
  // stats line shows the idle CPU use.
  child(window).set<ToggleSwitch>({.on = true, .label = "Demo motion"}).set<Anchor>({"DemoMotion"}).set<Tooltip>(
      {.text = "Off: nothing moves by itself, so frames are drawn only on input"})
      .observe<Toggled>([](flecs::entity self, Toggled& t) {
        self.world().query_builder<Animated>().with<DemoMotion>().build().each(
            [on = t.on](Animated& animated) { animated.paused = !on; });
        report("demo motion %s", t.on ? "on" : "off");
      });
  cpuLine = makeLabel(window, "CPU", 13.0F, ThemeColor::TextDim);
  cpuLine.ensure<TextVisual>().features = "tnum";
  const flecs::entity detail =
      child(window).set<RadioGroup>({.options = {"Low", "Mid", "High"}, .selected = 1, .direction = LayoutDirection::Row});
  detail.observe<SelectionChanged>([](flecs::entity self, SelectionChanged& changed) {
    report("detail %s", self.get<RadioGroup>().options[static_cast<std::size_t>(changed.index)].c_str());
  });
  makeButton(window, "Reset\u2026")
      .set<Anchor>({"ResetButton"})
      .set<Tooltip>({.text = "Puts Sound, Vsync and the detail level back to their defaults, after asking"})
      .observe<Click>([root, sound, vsync, detail](Click&) {
        afterEvents(root.world(), [=] { openResetDialog(root, sound, vsync, detail); });
      });
  // Right click in the window: the same settings from a menu with a submenu.
  window
      .set<ContextMenu>({.items = {{.label = "Sound", .submenu = {{.label = "On"}, {.label = "Off"}}},
                                   {.label = "Detail", .submenu = {{.label = "Low"}, {.label = "Mid"}, {.label = "High"}}},
                                   {.separator = true},
                                   {.label = "Reset\u2026"}},
                         .size = 14.0F})
      .observe<MenuChosen>([root, sound, vsync, detail](MenuChosen& chosen) {
        if (chosen.path.front() == 0) {
          sound.ensure<Checkbox>().checked = chosen.index == 0;
          report("sound %s (menu)", chosen.index == 0 ? "on" : "off");
        } else if (chosen.path.front() == 1) {
          detail.ensure<RadioGroup>().selected = chosen.index;
          report("detail %s (menu)", detail.get<RadioGroup>().options[static_cast<std::size_t>(chosen.index)].c_str());
        } else {
          afterEvents(root.world(), [=] { openResetDialog(root, sound, vsync, detail); });
        }
      });
  return remembered(window);
}

}  // namespace sandbox
