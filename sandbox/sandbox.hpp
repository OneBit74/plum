// SPDX-License-Identifier: MIT-0
#pragma once

// What the sandbox's files share: small helpers, the sandbox-only components, and the
// functions that build each part of the scene (one file each).
//
// The sandbox demonstrates every GUI feature (see CLAUDE.md, "Sandbox"). Actions are
// reported as "sandbox: ..." lines (report()), which tools/web-interaction-test.mjs waits
// for, and controls the test needs carry an Anchor.

#include <cstdint>
#include <functional>
#include <string>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/accessibility/accessibility.hpp"
#include "plum/assets/image_cache.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/platform/window.hpp"
#include "plum/settings/settings_store.hpp"

namespace sandbox {

using namespace plum;  // the sandbox is an application of the engine

class IOwnTextures;  // own_textures.hpp

// --- Helpers (common.cpp) ---

// Prints "sandbox: <message>" and flushes, for tools/web-interaction-test.mjs, which waits
// for these lines.
[[gnu::format(printf, 1, 2)]] void report(const char* format, ...);
// When set, gets the messages instead (tests/sandbox_test.cpp).
extern std::function<void(const std::string&)> onReport;

// Reports what an input method composes in a text field, and the clause it is converting.
void reportComposition(TextComposition& composition);

// Marks a control whose screen position the sandbox logs once after the first frame
// ("sandbox: anchor <name> <x> <y> <w> <h>", center and size in logical pixels), so
// tools/web-interaction-test.mjs can find it without hard-coded coordinates.
struct Anchor {
  std::string name;
};
void logAnchors(const flecs::world& world);
// For windows opened later (dialogs): reports the anchors inside `window` once it has been
// laid out.
void logAnchorsWhenLaidOut(flecs::entity window);

// Where a window starts; F5 puts every window that has one back there.
struct Home {
  glm::vec2 position;
};
// Gives `window` a Home, and keeps its place between runs (Persist "windows/<key>").
flecs::entity remembered(flecs::entity window, const char* key);

// Counts the clicks a badge or button shows in its label (its Button::label).
struct ClickCounter {
  int clicks{0};
};

// Decorative motion that the Settings window's "Demo motion" switch pauses (paused
// Animated components and animations ask for no frames, so the UI can go idle).
struct DemoMotion {
  bool paused{false};
};

// A bundle (see spawn): placed by hand at `position`, drawn at `z` on `layer`. Used for the
// freely placed content outside the windows: spawn(root, placedAt({40, 60}, 2), BoxVisual{...}).
struct PlacedAt : Bundle {
  Transform2D transform{};
  DrawOrder order{};
};
inline PlacedAt placedAt(glm::vec2 position, float z = 0.0F, std::uint8_t layer = 0, float rotation = 0.0F) {
  return {.transform = {.position = position, .rotation = rotation}, .order = {.layer = layer, .z = z}};
}
// A caption and a control side by side (the control is added to the returned row).
flecs::entity captioned(flecs::entity parent, const char* caption);
// A form: a grid of a caption column and a growing control column.
flecs::entity makeForm(flecs::entity parent);
// One row of a form: a caption (placed in its row by `align`) and a text field.
flecs::entity formRow(flecs::entity form, const char* caption, LayoutAlign align, TextField field);

// --- The scene ---

// background.cpp: the content outside the windows (images, overlapping boxes, text
// samples, the dot grid, the stats line), the swaying ECS card, and the atlas view
// (PLUM_DEBUG_ATLAS=1).
void buildDemo(flecs::entity root, const ImageHandle& icon, IImageCache& images);
flecs::entity buildCard(flecs::entity root);
bool debugAtlasEnabled();
void buildAtlasDebug(flecs::entity root);
// Thai's words, an asset of Plum::words_thai; loaded at the start (scene.cpp).
inline constexpr const char* kThaiWords = "words-thai/thai.words";
// The renderer statistics line (background) and the CPU / frame rate line (Settings), set
// by the frame loop.
extern flecs::entity statsLine;
extern flecs::entity cpuLine;
// The window system (main.cpp): the Mirror window lists its monitors.
extern IWindowSystem* windowSystem;
// The main window (main.cpp), and the Settings window's Full screen switch, which the frame
// loop keeps showing the window's state (the green title-bar button changes it too).
extern IWindow* mainWindow;
extern flecs::entity fullscreenSwitch;
// How the renderer mixes colors (main.cpp): the Gallery's Shapes page tells.
extern ColorBlending colorBlending;
// The UiSystem (main.cpp), and the Settings window's Dev mode switch, which the frame loop
// keeps showing whether dev mode is on (F12 and the Inspector's close button change it too).
extern UiSystem* uiSystem;
extern flecs::entity devModeSwitch;
// The Settings window: the menu brings it to the front.
extern flecs::entity settingsWindow;

// One window each: layout_panel.cpp, scroll_list.cpp, accent_picker.cpp, settings.cpp,
// widgets_window.cpp, gallery.cpp.
flecs::entity buildLayoutPanel(flecs::entity root);
flecs::entity buildScrollList(flecs::entity root, SettingsStore& store);
flecs::entity buildAccentPicker(flecs::entity root);
flecs::entity buildSettings(flecs::entity root, SettingsStore& store, IOwnTextures* textures);
// Once per frame: the open Mirror window's line about its place and scale.
void updateMirror(const flecs::world& world);
flecs::entity buildWidgets(flecs::entity root);
flecs::entity buildGallery(flecs::entity root);
/// Selects the Gallery's page of this name, if there is one (it may be closed or torn off).
void showGalleryPage(const flecs::world& world, const std::string& name);
/// Called with a page's name when the user went to it.
extern std::function<void(const std::string&)> whenGalleryPageShows;
// files_window.cpp, which uses the UiSystem's file dialogs: opened from the Settings window (after the event that asked for it).
void openFiles(flecs::entity root);
// menu_bar.cpp: the program's menus, in the system's menu bar on a Mac and across the top of the
// window elsewhere. showMenuState, each frame: the check marks of what other controls change too.
void buildMenuBar(flecs::entity root);
void showMenuState();
// settings.cpp: whether the decorative motion runs (the Settings window's Demo motion switch).
bool demoMotion();
void setDemoMotion(bool on);
// Pauses or resumes what `e` has that moves by itself, and marks it for the switch.
void pauseMotion(flecs::entity e, bool paused);
// screen_window.cpp, a UI in a texture: opened from the Settings window as well; and the
// window's input passed on to it, each frame before UiSystem::update.
void openScreen(flecs::entity root);
void sendScreenInput(UiSystem& ui, flecs::entity root, const UiInput& input);
// picture_window.cpp: textures of the program's own, opened from the Settings window as well;
// null without a GPU.
void openPicture(flecs::entity root, IOwnTextures* textures);
/// Its component for the Inspector.
void describePicture(const flecs::world& world);
// keys_window.cpp: the keyboard, opened from the Settings window as well.
void openKeys(flecs::entity root);
// gallery.cpp: the Screen reader page's lines (whether one is connected, the tree's size, the
// focused node), updated each frame while the page is shown (before UiSystem::update).
void updateAccessView(flecs::entity root, const IAccessibility& access, float contentScale);

}  // namespace sandbox
