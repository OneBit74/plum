// The Settings window: choices kept in States (one value, shown by a checkbox, a switch, a
// radio row, a context menu and a summary line; saved between runs, Forget drops them), the CPU line, a modal reset dialog, and an
// Inspector: a native window of its own (another OS window) showing the same States.
#include "sandbox.hpp"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "engine/ecs/after_events.hpp"
#include "engine/core/state.hpp"
#include "engine/ecs/animation.hpp"
#include "engine/ecs/bindings.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/modal.hpp"
#include "engine/ecs/native_window.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/theme.hpp"
#include "engine/ecs/widgets.hpp"

namespace sandbox {

namespace {

// The settings themselves: each widget, the context menu and the reset dialog show and
// change these, and the bindings keep them all in step. Kept between runs in the settings
// store (persistent): the next start shows them as they were left.
struct Settings {
  State<bool> sound;
  State<bool> vsync;
  State<int> detail;
};

constexpr bool kDefaultSound = true;
constexpr bool kDefaultVsync = false;
constexpr int kDefaultDetail = 1;

Settings loadSettings(SettingsStore& store) {
  return {.sound = persistent(store, "settings/sound", kDefaultSound),
          .vsync = persistent(store, "settings/vsync", kDefaultVsync),
          .detail = persistent(store, "settings/detail", kDefaultDetail)};
}

void resetSettings(const Settings& settings) {
  settings.sound.set(kDefaultSound);
  settings.vsync.set(kDefaultVsync);
  settings.detail.set(kDefaultDetail);
}

const char* detailName(int detail) {
  static constexpr const char* kNames[] = {"Low", "Mid", "High"};
  return detail >= 0 && detail < 3 ? kNames[detail] : "?";
}

// A modal confirmation: nothing behind it takes input until Cancel, Reset or Escape.
// Opened and closed through afterEvents(): it creates buttons with Click handlers, and its
// buttons delete their own window, neither of which flecs allows while it delivers a Click.
void openResetDialog(flecs::entity root, const Settings& settings) {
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
      .observe<Click>([dialog, settings](Click&) {
        report("settings reset (sound was %s)", settings.sound.peek() ? "on" : "off");
        // Only the values: the checkbox, switch, radio row, menu and summary follow.
        resetSettings(settings);
        afterEvents(dialog.world(), [dialog] { dialog.destruct(); });
      });
  dialog.observe<CloseRequested>([dialog](CloseRequested&) {
    report("reset cancelled (escape)");
    afterEvents(dialog.world(), [dialog] { dialog.destruct(); });
  });
  logAnchorsWhenLaidOut(dialog);
}

// The same question as an OS window of its own, application-modal (Modal on a
// NativeWindow): no other window takes input until it is answered or closed.
void openNativeResetDialog(flecs::world world, const Settings& settings) {
  const flecs::entity dialog =
      makeNativeWindow(world, {.title = "Reset settings?", .size = {300.0F, 130.0F}, .resizable = false});
  dialog.add<Modal>();
  makeLabel(dialog, "Sound, Vsync and the detail level go back to their defaults.", 14.0F, ThemeColor::TextDim)
      .ensure<TextVisual>()
      .wrap = true;
  const flecs::entity buttons = child(dialog).set<LayoutContainer>(
      {.direction = LayoutDirection::Row, .gap = 8, .justify = LayoutJustify::End});
  const auto close = [dialog](const char* how) {
    report("native reset %s", how);
    afterEvents(dialog.world(), [dialog] { dialog.destruct(); });
  };
  makeButton(buttons, "Cancel").observe<Click>([close](Click&) { close("cancelled"); });
  makeButton(buttons, "Reset", {.role = ThemeColor::Danger}).observe<Click>([close, settings](Click&) {
    resetSettings(settings);
    close("done");
  });
  dialog.observe<CloseRequested>([close](CloseRequested&) { close("cancelled (window button)"); });
  report("native reset dialog opened");
}

// A tool window of its own (an OS window), bound to the same States as the Settings window:
// a change in either shows in both. One at a time; its close button and Close close it.
// Its Reset... asks in an application-modal native dialog.
void openInspector(flecs::world world, const Settings& settings) {
  static flecs::entity open;
  if (open.id() != 0 && open.is_alive()) {
    report("inspector already open");
    return;
  }
  // Opens where it was last closed (Persist: position and size, also across runs).
  const flecs::entity inspector =
      makeNativeWindow(world, {.title = "Inspector", .size = {260.0F, 200.0F}}).set<Persist>({"inspector"});
  open = inspector;
  makeLabel(inspector, "The Settings window's States, in a window of its own.", 13.0F, ThemeColor::TextDim)
      .ensure<TextVisual>()
      .wrap = true;
  const flecs::entity sound =
      child(inspector).set<Checkbox>({.label = "Sound", .size = 14.0F}).set<Anchor>({"InspectorSound"});
  bind(sound, &Checkbox::checked, settings.sound);
  sound.observe<Toggled>([](Toggled& t) { report("sound %s (inspector)", t.on ? "on" : "off"); });
  const flecs::entity vsync = child(inspector).set<ToggleSwitch>({.label = "Vsync", .size = 14.0F});
  bind(vsync, &ToggleSwitch::on, settings.vsync);
  const flecs::entity detail = child(inspector).set<RadioGroup>(
      {.options = {"Low", "Mid", "High"}, .direction = LayoutDirection::Row, .size = 14.0F});
  bind(detail, &RadioGroup::selected, settings.detail);
  const auto close = [inspector](const char* how) {
    report("inspector closed (%s)", how);
    // Its own button deletes its window: after the click has been delivered.
    afterEvents(inspector.world(), [inspector] { inspector.destruct(); });
  };
  // The displays the window system reports (IWindowSystem::monitors): saved windows are
  // kept inside their work areas when they open again.
  for (const Monitor& monitor : windowSystem != nullptr ? windowSystem->monitors() : std::vector<Monitor>{}) {
    char line[160];
    std::snprintf(line, sizeof line, "%s%s: %.0f×%.0f at %.0f, %.0f, scale %.1f", monitor.primary ? "★ " : "",
                  monitor.name.c_str(), static_cast<double>(monitor.size.x), static_cast<double>(monitor.size.y),
                  static_cast<double>(monitor.position.x), static_cast<double>(monitor.position.y),
                  static_cast<double>(monitor.contentScale));
    makeLabel(inspector, line, 12.0F, ThemeColor::TextDim);
  }
  const flecs::entity buttons = child(inspector).set<LayoutContainer>({.direction = LayoutDirection::Row, .gap = 6});
  // Asks in an application-modal OS window: neither this window nor the main one takes
  // input until it is answered.
  makeButton(buttons, "Reset\u2026").observe<Click>([world, settings](Click&) {
    afterEvents(world, [=] { openNativeResetDialog(world, settings); });
  });
  // NativeWindow::maximized: the window follows, and it opens maximized again next time.
  makeButton(buttons, "Maximize").observe<Click>([inspector](Click&) {
    const bool maximized = !inspector.get<NativeWindow>().maximized;
    inspector.ensure<NativeWindow>().maximized = maximized;
    inspector.modified<NativeWindow>();
    report("inspector %s", maximized ? "maximized" : "restored");
  });
  makeButton(buttons, "Close").set<Anchor>({"InspectorClose"}).observe<Click>([close](Click&) { close("button"); });
  inspector.observe<CloseRequested>([close](CloseRequested&) { close("window button"); });
  logAnchorsWhenLaidOut(inspector);  // for the browser test (there it is a window in the page)
  report("inspector opened");
}

}  // namespace

// Choices: a checkbox, a toggle switch and a radio group (the engine widgets), bound to the
// Settings States. Each change by the user is reported, for tools/web-interaction-test.mjs.
// "Reset..." asks first, in a modal dialog.
flecs::entity buildSettings(flecs::entity root, SettingsStore& store) {
  const Settings settings = loadSettings(store);
  const flecs::entity window = makeWindow(root, {.position = {20.0F, 130.0F}, .layer = 3, .title = "Settings"});
  const flecs::entity sound = child(window).set<Checkbox>({.label = "Sound"}).set<Anchor>({"SoundCheckbox"});
  bind(sound, &Checkbox::checked, settings.sound);
  sound.observe<Toggled>([](Toggled& t) { report("sound %s", t.on ? "on" : "off"); });
  const flecs::entity vsync = child(window).set<ToggleSwitch>({.label = "Vsync"}).set<Anchor>({"VsyncToggle"});
  bind(vsync, &ToggleSwitch::on, settings.vsync);
  vsync.observe<Toggled>([](Toggled& t) { report("vsync %s", t.on ? "on" : "off"); });
  // Pauses the decorative motion: with nothing moving, on-demand frames stop and the
  // stats line shows the idle CPU use.
  child(window).set<ToggleSwitch>({.on = true, .label = "Demo motion"}).set<Anchor>({"DemoMotion"}).set<Tooltip>(
      {.text = "Off: nothing moves by itself, so frames are drawn only on input"})
      .observe<Toggled>([](flecs::entity self, Toggled& t) {
        self.world().query_builder<Animated>().with<DemoMotion>().build().each(
            [on = t.on](Animated& animated) { animated.paused = !on; });
        self.world().query_builder().with<DemoMotion>().build().each(
            [on = t.on](flecs::entity e) { pauseAnimations(e, !on); });
        report("demo motion %s", t.on ? "on" : "off");
      });
  // The main window in full screen (macOS: a Space of its own); kept between runs with
  // the window's place (setSettings' main window key).
  fullscreenSwitch = child(window)
                         .set<ToggleSwitch>({.label = "Full screen"})
                         .set<Anchor>({"FullscreenToggle"})
                         .set<Tooltip>({.text = "The main window in full screen; it opens so again next time"});
  fullscreenSwitch.observe<Toggled>([](Toggled& t) {
    if (mainWindow != nullptr) {
      mainWindow->setFullscreen(t.on);
    }
    report("full screen %s", t.on ? "on" : "off");
  });
  cpuLine = makeLabel(window, "CPU", 13.0F, ThemeColor::TextDim);
  cpuLine.ensure<TextVisual>().features = "tnum";
  const flecs::entity detail =
      child(window).set<RadioGroup>({.options = {"Low", "Mid", "High"}, .direction = LayoutDirection::Row});
  bind(detail, &RadioGroup::selected, settings.detail);
  detail.observe<SelectionChanged>([](SelectionChanged& changed) { report("detail %s", detailName(changed.index)); });
  // Computed from all three: follows clicks, the menu and the reset alike. The effect
  // reports each new combination (once at start-up too).
  const flecs::entity summary = makeLabel(window, "", 13.0F, ThemeColor::TextDim);
  bindText(summary, [settings] {
    return std::string{"Sound "} + (settings.sound.get() ? "on" : "off") + " \u00b7 Vsync " +
           (settings.vsync.get() ? "on" : "off") + " \u00b7 " + detailName(settings.detail.get());
  });
  effect(summary, [settings](flecs::entity) {
    report("settings now: sound %s, vsync %s, detail %s", settings.sound.get() ? "on" : "off",
           settings.vsync.get() ? "on" : "off", detailName(settings.detail.get()));
  });
  const flecs::entity actions = child(window).set<LayoutContainer>({.direction = LayoutDirection::Row, .gap = 6});
  makeButton(actions, "Inspector\u2026")
      .set<Anchor>({"InspectorButton"})
      .set<Tooltip>({.text = "The same settings in a window of its own"})
      .observe<Click>([root, settings](Click&) {
        afterEvents(root.world(), [=] { openInspector(root.world(), settings); });
      });
  makeButton(actions, "Reset\u2026")
      .set<Anchor>({"ResetButton"})
      .set<Tooltip>({.text = "Puts Sound, Vsync and the detail level back to their defaults, after asking"})
      .observe<Click>([root, settings](Click&) {
        afterEvents(root.world(), [=] { openResetDialog(root, settings); });
      });
  // The settings, window places, tabs and scroll offsets are kept between runs; Forget
  // drops them all, and the next start begins with the defaults.
  makeButton(actions, "Forget")
      .set<Anchor>({"ForgetButton"})
      .set<Tooltip>({.text = "Forgets the saved settings and layout: the next start begins fresh"})
      .observe<Click>([&store](Click&) {
        store.forget();
        report("settings forgotten");
      });
  // Right click in the window: the same settings from a menu with submenus, whose check
  // marks follow the States too.
  window
      .set<ContextMenu>({.items = {{.label = "Sound", .submenu = {{.label = "On"}, {.label = "Off"}}},
                                   {.label = "Detail", .submenu = {{.label = "Low"}, {.label = "Mid"}, {.label = "High"}}},
                                   {.separator = true},
                                   {.label = "Reset\u2026"}},
                         .size = 14.0F})
      .observe<MenuChosen>([root, settings](MenuChosen& chosen) {
        if (chosen.path.front() == 0) {
          settings.sound.set(chosen.index == 0);
          report("sound %s (menu)", chosen.index == 0 ? "on" : "off");
        } else if (chosen.path.front() == 1) {
          settings.detail.set(chosen.index);
          report("detail %s (menu)", detailName(chosen.index));
        } else {
          afterEvents(root.world(), [=] { openResetDialog(root, settings); });
        }
      });
  bindWith<ContextMenu>(window, [settings](ContextMenu& menu) {
    menu.items[0].submenu[0].checked = settings.sound.get();
    menu.items[0].submenu[1].checked = !settings.sound.get();
    for (int i = 0; i < 3; ++i) {
      menu.items[1].submenu[static_cast<std::size_t>(i)].checked = settings.detail.get() == i;
    }
  });
  return remembered(window, "settings");
}

}  // namespace sandbox
