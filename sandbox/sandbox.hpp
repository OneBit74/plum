#pragma once

// What the sandbox's files share: small helpers, the sandbox-only components, and the
// functions that build each part of the scene (one file each).
//
// The sandbox demonstrates every GUI feature (see CLAUDE.md, "Sandbox"). Actions are
// reported as "sandbox: ..." lines (report()), which tools/web-interaction-test.mjs waits
// for, and controls the test needs carry an Anchor.

#include <cstdint>
#include <string>

#include <flecs.h>
#include <glm/glm.hpp>

#include "engine/accessibility/accessibility.hpp"
#include "engine/assets/image_cache.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/persistence.hpp"
#include "engine/ecs/text_field.hpp"
#include "engine/platform/window.hpp"
#include "engine/render/renderer.hpp"
#include "engine/settings/settings_store.hpp"

namespace sandbox {

using namespace engine;  // the sandbox is an application of the engine

// --- Helpers (common.cpp) ---

// Prints "sandbox: <message>" and flushes, for tools/web-interaction-test.mjs, which waits
// for these lines.
[[gnu::format(printf, 1, 2)]] void report(const char* format, ...);

// Marks a control whose screen position the sandbox logs once after the first frame
// ("sandbox: anchor <name> <x> <y> <w> <h>", center and size in logical pixels), so
// tools/web-interaction-test.mjs can find it without hard-coded coordinates.
struct Anchor {
  std::string name;
};
void logAnchors(flecs::world& world);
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
struct DemoMotion {};

// A new child entity of `parent`: inside a layout container it is laid out (once a visual
// or layout component gives it a Transform2D).
flecs::entity child(flecs::entity parent);
// An entity under `parent` at `position`, drawn at `z` on `layer` (not laid out).
flecs::entity place(flecs::entity parent, glm::vec2 position, float z = 0.0F, std::uint8_t layer = 0,
                    float rotation = 0.0F);
// A caption and a control side by side (the control is added to the returned row).
flecs::entity captioned(flecs::entity parent, const char* caption);
// A form: a grid of a caption column and a growing control column.
flecs::entity makeForm(flecs::entity parent);
// One row of a form: a caption (placed in its row by `align`) and a text field.
flecs::entity formRow(flecs::entity form, const char* caption, LayoutAlign align, TextField field);

// --- The scene ---

// background.cpp: the content outside the windows (images, overlapping boxes, text
// samples, the dot grid, the stats line), the swaying ECS card, and the atlas view
// (ENGINE_DEBUG_ATLAS=1).
void buildDemo(flecs::entity root, const ImageHandle& icon, IImageCache& images);
flecs::entity buildCard(flecs::entity root);
bool debugAtlasEnabled();
void buildAtlasDebug(flecs::entity root);
// The renderer statistics line (background) and the CPU / frame rate line (Settings), set
// by the frame loop.
extern flecs::entity statsLine;
extern flecs::entity cpuLine;
// The window system (main.cpp): the Inspector lists its monitors.
extern IWindowSystem* windowSystem;
// The main window (main.cpp), and the Settings window's Full screen switch, which the frame
// loop keeps showing the window's state (the green title-bar button changes it too).
extern IWindow* mainWindow;
extern flecs::entity fullscreenSwitch;

// One window each: layout_panel.cpp, scroll_list.cpp, accent_picker.cpp, settings.cpp,
// widgets_window.cpp, gallery.cpp.
flecs::entity buildLayoutPanel(flecs::entity root);
flecs::entity buildScrollList(flecs::entity root, SettingsStore& store);
flecs::entity buildAccentPicker(flecs::entity root, SettingsStore& store);
flecs::entity buildSettings(flecs::entity root, SettingsStore& store);
flecs::entity buildWidgets(flecs::entity root);
flecs::entity buildGallery(flecs::entity root);
// gallery.cpp: the Screen reader page's lines (whether one is connected, the tree's size, the
// focused node), updated each frame while the page is shown (before UiSystem::update).
void updateAccessView(flecs::entity root, const IAccessibility& access, float contentScale);

}  // namespace sandbox
