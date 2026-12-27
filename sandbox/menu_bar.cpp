// SPDX-License-Identifier: MIT-0
// The sandbox's menus: one description, shown in the system's menu bar on a Mac (View > Menu Bar
// in the Window moves it) and across the top of the window elsewhere. Every item has an id, and
// one handler does what they say, whichever bar they were chosen in.
#include "sandbox.hpp"

#include <string>
#include <utility>
#include <vector>

#include "plum/dev/dev_mode.hpp"
#include "plum/ecs/after_events.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/themes.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/platform/menu.hpp"

namespace sandbox {

namespace {

flecs::entity menuBar;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

std::vector<MenuItem> sandboxMenus() {
  std::vector<MenuItem> file{{.label = "Files\u2026", .shortcut = {.key = Key::O}, .id = "files"},
                             {.separator = true},
                             {.label = "Settings", .id = "settings", .role = MenuRole::Settings}};
#if !defined(__EMSCRIPTEN__)  // a page is closed by the browser
  file.push_back({.separator = true});
  file.push_back({.label = "Quit", .id = "quit", .role = MenuRole::Quit});
#endif
  return {{.label = "File", .submenu = std::move(file)},
          editMenu(),  // for the text field with the focus
          {.label = "View",
           .submenu = {{.label = "Theme", .submenu = {{.label = "Dark", .id = "theme Dark"}, {.label = "Light", .id = "theme Light"}, {.label = "Forest", .id = "theme Forest"}}},
                       {.label = "Demo Motion", .shortcut = {.key = Key::M, .shift = true}, .id = "motion"},
                       {.separator = true},
                       {.label = "Full Screen", .id = "full screen"},
                       {.label = "Dev Mode", .enabled = dev::kAvailable, .id = "dev mode"},
                       {.separator = true},
                       {.label = "Menu Bar in the Window", .id = "in window"},
                       {.label = "Narrow Menu Bar", .id = "narrow bar"}}},
          {.label = "Window",
           .submenu = {{.label = "Put Windows Back", .shortcut = {.key = Key::F5, .primary = false}, .id = "home"}},
           .role = MenuRole::Window},
          {.label = "Help", .submenu = {{.label = "About the Sandbox", .id = "about", .role = MenuRole::About}}, .role = MenuRole::Help}};
}

void openAbout(flecs::entity root) {
  if (root.lookup("about").is_valid()) {
    return;
  }
  const flecs::entity window = makeWindow(root, {.position = {480.0F, 300.0F}, .width = SizeRule::fixed(300.0F), .layer = 3, .title = "About"});
  window.set_name("about");
  makeLabel(window, "The PLUM sandbox: every widget and feature, to try by hand.", 13.0F, ThemeColor::TextDim)
      .ensure<TextVisual>()
      .wrap = true;
  makeButton(window, "Close").set<Anchor>({"AboutClose"}).observe<Click>([window](Click&) {
    afterEvents(window.world(), [window] { window.destruct(); });
  });
  logAnchorsWhenLaidOut(window);
}

// A bar as narrow as the user makes its window: the menus that do not fit are in the last one.
void openNarrowBar(flecs::entity root) {
  if (root.lookup("narrow menu bar").is_valid()) {
    return;
  }
  const flecs::entity window = makeWindow(root, {.position = {420.0F, 260.0F}, .width = SizeRule::fixed(190.0F), .layer = 3, .title = "Narrow menu bar"});
  window.set<Anchor>({"NarrowMenu"});
  window.set_name("narrow menu bar");
  const auto menu = [](const char* name, const std::vector<std::string>& items) {
    MenuItem made{.label = name};
    for (const std::string& item : items) {
      made.submenu.push_back({.label = item, .id = item});
    }
    return made;
  };
  spawn(window,
        MenuBar{.menus = {menu("Song", {"Play", "Stop"}), menu("Track", {"Mute", "Solo"}), menu("Effects", {"Echo", "Chorus"}),
                          menu("Tempo", {"Slower", "Faster"}), menu("Output", {"Speakers", "Phones"})},
                .textSize = 13.0F,
                .inWindow = true},
        Anchor{"NarrowMenuBar"})
      .observe<MenuChosen>([](MenuChosen& chosen) {
        report("narrow menu %s, menu %d item %d", chosen.id.c_str(), chosen.path[0] + 1, chosen.path[1] + 1);
      });
  makeLabel(window, "Drag the corner: menus without room are in the last one.", 13.0F, ThemeColor::TextDim)
      .ensure<TextVisual>()
      .wrap = true;
  makeButton(window, "Close").set<Anchor>({"NarrowMenuClose"}).observe<Click>([window](Click&) {
    afterEvents(window.world(), [window] { window.destruct(); });
  });
  spawn(window, DrawOrder{.z = 1.0F}, ResizeHandle{.min = {90.0F, 0.0F}, .max = {420.0F, 0.0F}});
  logAnchorsWhenLaidOut(window);
}

void choose(flecs::entity root, const std::string& id) {
  const flecs::world world = root.world();
  if (id == "files") {
    openFiles(root);
  } else if (id == "settings") {
    if (settingsWindow.is_valid() && settingsWindow.is_alive()) {
      bringToFront(settingsWindow);
    }
  } else if (id.starts_with("theme ")) {
    useTheme(world, id.substr(6));
  } else if (id == "motion") {
    setDemoMotion(!demoMotion());
  } else if (id == "full screen" && mainWindow != nullptr) {
    mainWindow->setFullscreen(!mainWindow->isFullscreen());
  } else if (id == "dev mode" && uiSystem != nullptr) {
    dev::setEnabled(*uiSystem, !dev::isEnabled(*uiSystem));
  } else if (id == "in window" && menuBar.is_alive()) {
    MenuBar& bar = menuBar.ensure<MenuBar>();
    bar.inWindow = !bar.inWindow;
    menuBar.modified<MenuBar>();
  } else if (id == "narrow bar") {
    openNarrowBar(root);
  } else if (id == "home") {
    world.each([](const Home& home, Transform2D& transform) { transform.position = home.position; });
  } else if (id == "about") {
    openAbout(root);
  }  // quit: the role closes the main window
}

}  // namespace

void buildMenuBar(flecs::entity root) {
  menuBar = spawn(root, DrawOrder{.layer = 3}, Anchor{"MenuBar"}, MenuBar{.menus = sandboxMenus(), .textSize = 14.0F});
  menuBar.observe<MenuChosen>([root](MenuChosen& chosen) {
    if (chosen.id.empty()) {
      report("menu: nothing to edit here");  // an edit command no field used
      return;
    }
    report("menu %s", chosen.id.c_str());
    afterEvents(root.world(), [root, id = chosen.id] { choose(root, id); });
  });
}

void showMenuState() {
  if (!menuBar.is_valid() || !menuBar.is_alive()) {
    return;
  }
  MenuBar& bar = menuBar.ensure<MenuBar>();
  if (MenuItem* item = findMenuItem(bar.menus, "in window")) {
    item->enabled = uiSystem != nullptr && uiSystem->systemMenu() != nullptr && uiSystem->systemMenu()->available();
  }
  const std::string theme = currentTheme(menuBar.world());
  const std::vector<std::pair<const char*, bool>> marks{
      {"theme Dark", theme == "Dark"},
      {"theme Light", theme == "Light"},
      {"theme Forest", theme == "Forest"},
      {"motion", demoMotion()},
      {"full screen", mainWindow != nullptr && mainWindow->isFullscreen()},
      {"dev mode", uiSystem != nullptr && dev::isEnabled(*uiSystem)},
      {"in window", bar.inWindow || !menuBar.has<Hidden>()}};
  for (const auto& [id, on] : marks) {
    if (MenuItem* item = findMenuItem(bar.menus, id); item != nullptr && item->checked != on) {
      item->checked = on;
      requestFrame(menuBar.world());
    }
  }
}

}  // namespace sandbox
