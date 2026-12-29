// SPDX-License-Identifier: MIT-0
// The Settings window: choices kept in States (one value, shown by a checkbox, a switch, a
// radio row, a context menu and a summary line; saved between runs, Forget drops them), the CPU line, a modal reset dialog, a
// Mirror: a native window of its own (another OS window) showing the same States, and the
// Dev mode switch (the Inspector, plum/dev).
#include "sandbox.hpp"

#include <cstdio>
#include <string>
#include <vector>

#include "plum/ecs/after_events.hpp"
#include "plum/core/state.hpp"
#include "plum/dev/dev_mode.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"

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

flecs::entity motionSwitch;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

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
  const flecs::entity buttons = spawn(
      dialog,
      LayoutContainer{.direction = LayoutDirection::Row, .gap = 8, .justify = LayoutJustify::End});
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
void openNativeResetDialog(const flecs::world& world, const Settings& settings) {
  const flecs::entity dialog =
      makeNativeWindow(world, {.title = "Reset settings?", .size = {300.0F, 130.0F}, .resizable = false});
  dialog.add<Modal>();
  makeLabel(dialog, "Sound, Vsync and the detail level go back to their defaults.", 14.0F, ThemeColor::TextDim)
      .ensure<TextVisual>()
      .wrap = true;
  const flecs::entity buttons = spawn(
      dialog,
      LayoutContainer{.direction = LayoutDirection::Row, .gap = 8, .justify = LayoutJustify::End});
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

// The world's Mirror window, once one was opened.
struct OpenMirror {
  flecs::entity window;
  flecs::entity place{};  // the line that says where it is
  bool away{false};       // sent off every screen, not back yet
};
// Where "Send away" puts it: on no screen.
constexpr glm::vec2 kAway{20000.0F, 20000.0F};

// A tool window of its own (an OS window), bound to the same States as the Settings window:
// a change in either shows in both. One at a time; its close button and Close close it.
// Its Reset... asks in an application-modal native dialog.
void openMirror(const flecs::world& world, const Settings& settings) {
  if (const OpenMirror* open = world.try_get<OpenMirror>(); open != nullptr && open->window.is_alive()) {
    report("mirror already open");
    return;
  }
  // Opens where it was last closed (Persist: position and size, also across runs).
  const flecs::entity mirror =
      makeNativeWindow(world, {.title = "Mirror", .size = {260.0F, 200.0F}}).set<Persist>({"mirror"});
  world.set<OpenMirror>({mirror});
  makeLabel(mirror, "The Settings window's States, in a window of its own.", 13.0F, ThemeColor::TextDim)
      .ensure<TextVisual>()
      .wrap = true;
  const flecs::entity sound =
      spawn(mirror, Checkbox{.label = "Sound", .textSize = 14.0F}, Anchor{"MirrorSound"});
  bind(sound, &Checkbox::checked, settings.sound);
  sound.observe<Toggled>([](Toggled& t) { report("sound %s (mirror)", t.on ? "on" : "off"); });
  const flecs::entity vsync = spawn(mirror, ToggleSwitch{.label = "Vsync", .textSize = 14.0F});
  bind(vsync, &ToggleSwitch::on, settings.vsync);
  const flecs::entity detail = spawn(
      mirror,
      RadioGroup{.options = {"Low", "Mid", "High"}, .direction = LayoutDirection::Row, .textSize = 14.0F});
  bind(detail, &RadioGroup::selected, settings.detail);
  const auto close = [mirror](const char* how) {
    report("mirror closed (%s)", how);
    // Its own button deletes its window: after the click has been delivered.
    afterEvents(mirror.world(), [mirror] { mirror.destruct(); });
  };
  // The displays the window system reports (IWindowSystem::monitors): saved windows are
  // kept inside their work areas when they open again.
  for (const Monitor& monitor : windowSystem != nullptr ? windowSystem->monitors() : std::vector<Monitor>{}) {
    char line[160];
    std::snprintf(line, sizeof line, "%s%s: %.0f×%.0f at %.0f, %.0f, scale %.1f", monitor.primary ? "★ " : "",
                  monitor.name.c_str(), static_cast<double>(monitor.size.x), static_cast<double>(monitor.size.y),
                  static_cast<double>(monitor.position.x), static_cast<double>(monitor.position.y),
                  static_cast<double>(monitor.contentScale));
    makeLabel(mirror, line, 12.0F, ThemeColor::TextDim);
  }
  const bool ownWindow = windowSystem != nullptr && windowSystem->supportsWindows();
  if (ownWindow) {
    world.ensure<OpenMirror>().place = makeLabel(mirror, "This window", 12.0F, ThemeColor::TextDim);  // see updateMirror
  }
  const flecs::entity buttons = spawn(mirror, LayoutContainer{.direction = LayoutDirection::Row, .gap = 6});
  // Asks in an application-modal OS window: neither this window nor the main one takes
  // input until it is answered.
  makeButton(buttons, "Reset\u2026").observe<Click>([world, settings](Click&) {
    afterEvents(world, [=] { openNativeResetDialog(world, settings); });
  });
  // NativeWindow::maximized: the window follows, and it opens maximized again next time.
  makeButton(buttons, "Maximize").observe<Click>([mirror](Click&) {
    const bool maximized = !mirror.get<NativeWindow>().maximized;
    mirror.ensure<NativeWindow>().maximized = maximized;
    mirror.modified<NativeWindow>();
    report("mirror %s", maximized ? "maximized" : "restored");
  });
  // A window whose title bar is out of reach comes back by itself (ScreenGuard).
  // Not on Wayland, where windows have no place a program knows.
  if (ownWindow && windowSystem->placesWindows()) {
    makeButton(buttons, "Send away").set<Anchor>({"MirrorAway"}).observe<Click>([mirror](Click&) {
      mirror.ensure<NativeWindow>().position = kAway;
      mirror.world().ensure<OpenMirror>().away = true;
      report("mirror sent away");
    });
  }
  makeButton(buttons, "Close").set<Anchor>({"MirrorClose"}).observe<Click>([close](Click&) { close("button"); });
  mirror.observe<CloseRequested>([close](CloseRequested&) { close("window button"); });
  logAnchorsWhenLaidOut(mirror);  // for the browser test (there it is a window in the page)
  report("mirror opened");
}

}  // namespace

void updateMirror(const flecs::world& world) {
  const OpenMirror* open = world.try_get<OpenMirror>();
  if (open == nullptr || !open->window.is_alive() || !open->place.is_valid() || uiSystem == nullptr) {
    return;
  }
  const IWindow* window = uiSystem->nativeWindow(open->window);
  if (window == nullptr) {
    return;
  }
  const glm::vec2 at = window->screenPosition();
  char line[96];
  if (windowSystem != nullptr && !windowSystem->placesWindows()) {
    std::snprintf(line, sizeof line, "This window: place unknown, scale %.2f", static_cast<double>(window->contentScale()));
  } else {
    std::snprintf(line, sizeof line, "This window: at %.0f, %.0f, scale %.2f", static_cast<double>(at.x),
                  static_cast<double>(at.y), static_cast<double>(window->contentScale()));
  }
  if (open->place.get<TextVisual>().text != line) {
    open->place.ensure<TextVisual>().text = line;
    requestFrame(world);
  }
  if (open->away && open->window.get<NativeWindow>().position != kAway) {
    world.ensure<OpenMirror>().away = false;
    report("mirror back on screen at %.0f, %.0f", static_cast<double>(at.x), static_cast<double>(at.y));
  }
}

bool demoMotion() { return motionSwitch.is_valid() && motionSwitch.is_alive() && motionSwitch.get<ToggleSwitch>().on; }

void pauseMotion(flecs::entity e, bool paused) {
  e.set<DemoMotion>({.paused = paused});
  pauseAnimations(e, paused);
  if (e.has<Animated>()) {
    e.ensure<Animated>().paused = paused;
  } else if (e.has<ProgressBar>()) {  // one that sweeps rests as an empty one
    e.ensure<ProgressBar>().indeterminate = !paused;
    e.modified<ProgressBar>();
  }
}

void setDemoMotion(bool on) {
  if (!motionSwitch.is_valid() || !motionSwitch.is_alive()) {
    return;
  }
  std::vector<flecs::entity> moving;
  motionSwitch.world().query_builder().with<DemoMotion>().build().each([&moving](flecs::entity e) { moving.push_back(e); });
  for (const flecs::entity e : moving) {
    pauseMotion(e, !on);
  }
  motionSwitch.ensure<ToggleSwitch>().on = on;
  motionSwitch.modified<ToggleSwitch>();
  report("demo motion %s", on ? "on" : "off");
}

// Choices: a checkbox, a toggle switch and a radio group (the engine widgets), bound to the
// Settings States. Each change by the user is reported, for tools/web-interaction-test.mjs.
// "Reset..." asks first, in a modal dialog.
flecs::entity buildSettings(flecs::entity root, SettingsStore& store, IOwnTextures* textures) {
  const Settings settings = loadSettings(store);
  const flecs::entity window = makeWindow(root, {.position = {20.0F, 130.0F}, .layer = 3, .title = "Settings"});
  const flecs::entity sound = spawn(window, Checkbox{.label = "Sound"}, Anchor{"SoundCheckbox"});
  bind(sound, &Checkbox::checked, settings.sound);
  sound.observe<Toggled>([](Toggled& t) { report("sound %s", t.on ? "on" : "off"); });
  const flecs::entity vsync = spawn(window, ToggleSwitch{.label = "Vsync"}, Anchor{"VsyncToggle"});
  bind(vsync, &ToggleSwitch::on, settings.vsync);
  vsync.observe<Toggled>([](Toggled& t) { report("vsync %s", t.on ? "on" : "off"); });
  // Pauses the decorative motion: with nothing moving, on-demand frames stop and the
  // stats line shows the idle CPU use.
  motionSwitch = spawn(window,
                       ToggleSwitch{.on = true, .label = "Demo motion"},
                       Anchor{"DemoMotion"},
                       Tooltip{.text = "Off: nothing moves by itself but the shaders on the Materials page, so frames are drawn only on input"});
  motionSwitch.observe<Toggled>([](Toggled& t) { setDemoMotion(t.on); });
  // The main window in full screen (macOS: a Space of its own); kept between runs with
  // the window's place (setSettings' main window key).
  fullscreenSwitch = spawn(window,
                           ToggleSwitch{.label = "Full screen"},
                           Anchor{"FullscreenToggle"},
                           Tooltip{.text = "The main window in full screen; it opens so again next time"});
  fullscreenSwitch.observe<Toggled>([](Toggled& t) {
    if (mainWindow != nullptr) {
      mainWindow->setFullscreen(t.on);
    }
    report("full screen %s", t.on ? "on" : "off");
  });
  // Dev mode (plum/dev): opens the Inspector, a window of its own looking into this UI. F12
  // toggles it too; the frame loop keeps the switch showing whether it is on. Builds without
  // dev tools (the release preset) keep it off.
  devModeSwitch = spawn(window,
                        ToggleSwitch{.label = "Dev mode"},
                        Anchor{"DevModeToggle"},
                        Tooltip{.text = dev::kAvailable ? "Opens the Inspector (F12)"
                                                        : "Not in this build (CMake option PLUM_DEV_TOOLS)"});
  devModeSwitch.observe<Toggled>([](Toggled& t) {
    if (uiSystem != nullptr) {
      dev::setEnabled(*uiSystem, t.on);
    }
    report("dev mode %s%s", t.on ? "on" : "off", dev::kAvailable ? "" : " (not in this build)");
  });
  cpuLine = makeLabel(window, "CPU", 13.0F, ThemeColor::TextDim);
  cpuLine.ensure<TextVisual>().features = "tnum";
  const flecs::entity detail =
      spawn(window, RadioGroup{.options = {"Low", "Mid", "High"}, .direction = LayoutDirection::Row}, Anchor{"DetailRadio"});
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
  const flecs::entity actions = spawn(window, LayoutContainer{.direction = LayoutDirection::Row, .gap = 6});
  compose(makeButton(actions, "Mirror\u2026"), Anchor{"MirrorButton"},
          Tooltip{.text = "The same settings in a window of its own"})
      .observe<Click>([root, settings](Click&) {
        afterEvents(root.world(), [=] { openMirror(root.world(), settings); });
      });
  compose(makeButton(actions, "Reset\u2026"), Anchor{"ResetButton"},
          Tooltip{.text = "Puts Sound, Vsync and the detail level back to their defaults, after asking"})
      .observe<Click>([root, settings](Click&) {
        afterEvents(root.world(), [=] { openResetDialog(root, settings); });
      });
  // The settings, window places, tabs and scroll offsets are kept between runs; Forget
  // drops them all, and the next start begins with the defaults.
  compose(makeButton(actions, "Forget"), Anchor{"ForgetButton"},
          Tooltip{.text = "Forgets the saved settings and layout: the next start begins fresh"})
      .observe<Click>([&store](Click&) {
        store.forget();
        report("settings forgotten");
      });
  const flecs::entity more = spawn(window, LayoutContainer{.direction = LayoutDirection::Row, .gap = 6});
  compose(makeButton(more, "Files\u2026"), Anchor{"FilesButton"},
          Tooltip{.text = "Files dropped from the desktop or a file manager"})
      .observe<Click>([root](Click&) { afterEvents(root.world(), [root] { openFiles(root); }); });
  compose(makeButton(more, "Screen\u2026"), Anchor{"ScreenOpen"},
          Tooltip{.text = "A UI drawn into a texture, turned and still usable"})
      .observe<Click>([root](Click&) { afterEvents(root.world(), [root] { openScreen(root); }); });
  compose(makeButton(more, "Keys\u2026"), Anchor{"KeysOpen"},
          Tooltip{.text = "What a key is in your keyboard layout, and where it lies"})
      .observe<Click>([root](Click&) { afterEvents(root.world(), [root] { openKeys(root); }); });
  // A row of its own: a longer one would go under the Gallery.
  const flecs::entity evenMore = spawn(window, rowLayout(6));
  compose(makeButton(evenMore, "Picture\u2026"), Anchor{"PictureOpen"},
          Tooltip{.text = "Textures the program fills itself, as a video player does"})
      .observe<Click>([root, textures](Click&) { afterEvents(root.world(), [root, textures] { openPicture(root, textures); }); });
  // Right click in the window: the same settings from a menu with submenus, whose check
  // marks follow the States too.
  window
      .set<ContextMenu>({.items = {{.label = "Sound", .submenu = {{.label = "On"}, {.label = "Off"}}},
                                   {.label = "Detail", .submenu = {{.label = "Low"}, {.label = "Mid"}, {.label = "High"}}},
                                   {.separator = true},
                                   {.label = "Reset\u2026"}},
                         .textSize = 14.0F})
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
  settingsWindow = window;
  return remembered(window, "settings");
}

}  // namespace sandbox
