#include "guide_examples.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "engine/ecs/after_events.hpp"
#include "engine/core/state.hpp"
#include "engine/ecs/animation.hpp"
#include "engine/ecs/bindings.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/modal.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/text_field.hpp"
#include "engine/ecs/theme.hpp"
#include "engine/ecs/widgets.hpp"

// Only the marked parts appear in the guide; keep them self-explaining. Every example may
// use `world` and `root` (the scene root it builds under).

namespace engine::guide {
namespace {

// --- Component reference ---

flecs::entity buttons(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin buttons
  const flecs::entity window = engine::makeWindow(root, {.title = "Buttons"});
  const flecs::entity row = world.entity().child_of(window).set<engine::LayoutContainer>(
      {.direction = engine::LayoutDirection::Row, .gap = 8, .align = engine::LayoutAlign::Center});
  engine::makeButton(row, "Cancel");
  engine::makeButton(row, "Save", {.role = engine::ThemeColor::Accent});
  engine::makeButton(row, "Delete", {.role = engine::ThemeColor::Danger});
  // An icon-sized round button: no text, no padding, a fixed size.
  engine::makeButton(row, "", {.role = engine::ThemeColor::Danger, .padding = glm::vec4{0},
                               .radius = engine::ThemeRadius::Round})
      .set<engine::LayoutItem>({engine::SizeRule::fixed(22), engine::SizeRule::fixed(22)});
  // guide:end
  return window;
}

flecs::entity form(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin form
  const flecs::entity window =
      engine::makeWindow(root, {.width = engine::SizeRule::fixed(300), .gap = 8, .title = "Profile"});
  const flecs::entity name =
      world.entity().child_of(window).set<engine::TextField>({.size = 15, .placeholder = "Name"});
  name.ensure<engine::TextField>().editor.setText("Ada Lovelace");
  world.entity().child_of(window).set<engine::TextField>({.size = 15, .placeholder = "Password", .password = true});
  world.entity().child_of(window).set<engine::TextField>(
      {.size = 15, .placeholder = "About you (several lines)", .multiline = true, .rows = 3});
  world.entity().child_of(window).set<engine::Checkbox>({.checked = true, .label = "Remember me"});
  engine::makeButton(window, "Sign in", {.role = engine::ThemeColor::Accent});
  // guide:end
  return window;
}

flecs::entity choices(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin choices
  const flecs::entity window = engine::makeWindow(root, {.gap = 10, .title = "Settings"});
  world.entity().child_of(window).set<engine::Checkbox>({.checked = true, .label = "Sound"});
  world.entity().child_of(window).set<engine::Checkbox>({.label = "Music"});
  world.entity().child_of(window).set<engine::ToggleSwitch>({.on = true, .label = "Vsync"});
  world.entity().child_of(window).set<engine::ToggleSwitch>({.label = "Fullscreen"});
  world.entity().child_of(window).set<engine::RadioGroup>(
      {.options = {"Low", "Medium", "High"}, .selected = 1, .direction = engine::LayoutDirection::Row});
  // guide:end
  return window;
}

flecs::entity tabsNumbersProgress(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin tabs-number-progress
  const flecs::entity window =
      engine::makeWindow(root, {.width = engine::SizeRule::fixed(300), .title = "Export"});
  const flecs::entity tabs =
      world.entity().child_of(window).set<engine::Tabs>({.labels = {"Image", "Video", "Audio"}});
  // The pages: the Tabs entity's other children, one shown at a time.
  const flecs::entity image = world.entity().child_of(tabs).set<engine::LayoutContainer>(
      {.direction = engine::LayoutDirection::Column, .gap = 8, .align = engine::LayoutAlign::Stretch});
  engine::makeLabel(tabs, "Video settings");  // page 2
  engine::makeLabel(tabs, "Audio settings");  // page 3
  const flecs::entity quality = world.entity().child_of(image).set<engine::LayoutContainer>(
      {.direction = engine::LayoutDirection::Row, .gap = 10, .align = engine::LayoutAlign::Center});
  engine::makeLabel(quality, "Quality").set<engine::LayoutItem>({engine::SizeRule::grow()});
  world.entity().child_of(quality).set<engine::NumberField>({.value = 85, .min = 1, .max = 100});
  engine::makeLabel(image, "Exporting 3 of 8", 0.0F, engine::ThemeColor::TextDim);
  world.entity().child_of(image).set<engine::ProgressBar>({.value = 0.4F});
  // guide:end
  return window;
}

flecs::entity verticalTabs(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin tabs-vertical
  const flecs::entity window = engine::makeWindow(root, {.title = "Preferences"});
  const flecs::entity tabs = world.entity().child_of(window).set<engine::Tabs>(
      {.labels = {"General", "Appearance", "Shortcuts"}, .selected = 1, .vertical = true});
  engine::makeLabel(tabs, "General settings");
  const flecs::entity appearance = world.entity().child_of(tabs).set<engine::LayoutContainer>(
      {.direction = engine::LayoutDirection::Column, .gap = 8});
  world.entity().child_of(appearance).set<engine::ToggleSwitch>({.on = true, .label = "Dark theme"});
  world.entity().child_of(appearance).set<engine::Checkbox>({.label = "Reduce motion"});
  engine::makeLabel(tabs, "Keyboard shortcuts");
  // guide:end
  return window;
}

flecs::entity editableTabs(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin tabs-editable
  const flecs::entity window = engine::makeWindow(root, {.width = engine::SizeRule::fixed(340), .title = "Editor"});
  const flecs::entity tabs = world.entity().child_of(window).set<engine::Tabs>(
      {.labels = {"main.cpp", "scene.cpp", "notes.md"}, .closable = true, .reorderable = true});
  for (const char* text : {"int main() { ... }", "void submit() { ... }", "# Notes"}) {
    engine::makeLabel(tabs, text, 0.0F, engine::ThemeColor::TextDim);
  }
  // Nothing closes by itself: the app agrees (or asks to save first).
  tabs.observe<engine::TabCloseRequested>([](engine::TabCloseRequested& request) {
    engine::closeTab(request.tabs, request.index);
  });
  // guide:end
  return window;
}

flecs::entity contextMenu(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin context-menu
  const flecs::entity window = engine::makeWindow(root, {.width = engine::SizeRule::fixed(220), .title = "Files"});
  const flecs::entity row = engine::makeButton(window, "report.pdf", {.role = engine::ThemeColor::Surface});
  row.set<engine::ContextMenu>(
         {.items = {{.label = "Open"},
                    {.label = "Open with", .submenu = {{.label = "Viewer"}, {.label = "Editor"}, {.label = "Browser"}}},
                    {.separator = true},
                    {.label = "Rename", .enabled = false},
                    {.label = "Delete"}}})
      .observe<engine::MenuChosen>([](flecs::entity self, engine::MenuChosen& chosen) {
        // chosen.path: {0} Open, {1, 0..2} Open with > ..., {4} Delete
        if (chosen.path == std::vector<int>{4}) {
          self.add<engine::Hidden>();
        }
      });
  // guide:end
  // The picture shows it open, with its submenu.
  engine::openContextMenu(row, {150, 75});
  row.ensure<engine::ContextMenu>().submenus = {{.item = 1, .highlighted = 1}};
  row.ensure<engine::ContextMenu>().highlighted = 1;
  (void)world;
  return window;
}

flecs::entity sliderAndDropdown(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin slider-dropdown
  const flecs::entity window =
      engine::makeWindow(root, {.width = engine::SizeRule::fixed(260), .gap = 10, .title = "Audio"});
  world.entity().child_of(window)
      .set<engine::LayoutItem>({engine::SizeRule::grow(), engine::SizeRule::fixed(6)})
      .set<engine::Slider>({.value = 70, .min = 0, .max = 100});
  world.entity().child_of(window).set<engine::Dropdown>(
      {.options = {"Speakers", "Headphones", "HDMI"}, .selected = 1, .open = true});
  // guide:end
  return window;
}

flecs::entity colorPicker(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin color-picker
  const flecs::entity window = engine::makeWindow(root, {.title = "Accent color"});
  world.entity().child_of(window)
      .set<engine::ColorPicker>({.color = {0.36F, 0.42F, 0.95F, 1.0F}})
      .observe<engine::ColorChanged>([](flecs::entity self, engine::ColorChanged& changed) {
        engine::Theme theme = engine::themeOf(self.world());  // the picked color becomes the accent
        theme.set(engine::ThemeColor::Accent, changed.color);
        self.world().set<engine::Theme>(theme);
      });
  // guide:end
  return window;
}

flecs::entity shapes(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin shapes
  // A layout root of its own: its LayoutItem (fit) sizes it to its content.
  const flecs::entity row = world.entity().child_of(root)
      .set<engine::LayoutContainer>({.direction = engine::LayoutDirection::Row, .gap = 16})
      .set<engine::LayoutItem>({});
  const auto shape = [&] {
    return world.entity().child_of(row).set<engine::LayoutItem>(
        {engine::SizeRule::fixed(90), engine::SizeRule::fixed(60)});
  };
  const glm::vec4 blue{0.36F, 0.42F, 0.95F, 1.0F};
  shape().set<engine::BoxVisual>({.color = blue, .cornerRadii = glm::vec4{12}});               // rounded
  shape().set<engine::BoxVisual>({.color = blue, .cornerRadii = {24, 0, 24, 0}});              // two corners
  shape().set<engine::BorderVisual>({.width = 3, .color = blue, .cornerRadii = glm::vec4{8}}); // outline
  shape().set<engine::GradientVisual>({.from = blue, .to = {0.9F, 0.4F, 0.6F, 1.0F},
                                       .cornerRadii = glm::vec4{8}});                         // gradient
  shape().set<engine::BoxVisual>({.color = blue, .cornerRadii = glm::vec4{30}});               // pill
  shape()
      .set<engine::BoxVisual>({.color = {0.95F, 0.95F, 0.97F, 1.0F}, .cornerRadii = glm::vec4{10}})
      .set<engine::ShadowVisual>({.offset = {0, 6}, .blur = 18,
                                  .color = glm::vec4{0, 0, 0, 0.8F}});                         // shadow
  // guide:end
  return row;
}

flecs::entity lightTheme(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin light-theme
  world.set<engine::Theme>(engine::Theme::light());
  const flecs::entity window =
      engine::makeWindow(root, {.width = engine::SizeRule::fixed(260), .gap = 8, .title = "Light theme"});
  world.entity().child_of(window).set<engine::TextField>({.size = 15, .placeholder = "Search"});
  world.entity().child_of(window).set<engine::ToggleSwitch>({.on = true, .label = "Notifications"});
  engine::makeButton(window, "Apply", {.role = engine::ThemeColor::Accent});
  // guide:end
  return window;
}

flecs::entity scrollList(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin scroll-list
  const flecs::entity window = engine::makeWindow(root, {.width = engine::SizeRule::fixed(200), .title = "Files"});
  const flecs::entity list =
      world.entity().child_of(window)
          .set<engine::LayoutContainer>({.gap = 2, .align = engine::LayoutAlign::Stretch})
          .set<engine::LayoutItem>({engine::SizeRule::grow(), engine::SizeRule::fixed(140)})
          .set<engine::ScrollContainer>({})
          .set<engine::ReorderableChildren>({});  // rows reorder by drag and drop
  for (int i = 1; i <= 20; ++i) {
    engine::makeButton(list, "file-" + std::to_string(i) + ".txt",
                       {.role = i % 2 == 0 ? engine::ThemeColor::Raised : engine::ThemeColor::Surface,
                        .textSize = 14, .padding = {8, 4, 8, 4}});
  }
  // guide:end
  return window;
}

// --- Recipes ---

flecs::entity recipeButton(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-button
  const flecs::entity parent = engine::makeWindow(root, {.align = engine::LayoutAlign::Start, .title = "Two buttons"});
  // By hand, in your own color: a row container with a box, and a text child (both are laid
  // out, and get a Transform2D, without saying so).
  const flecs::entity button =
      world.entity()
          .child_of(parent)
          .set<engine::LayoutContainer>({.direction = engine::LayoutDirection::Row, .padding = {14, 6, 14, 6}})
          .set<engine::BoxVisual>({.color = {0.36F, 0.42F, 0.95F, 1.0F}, .cornerRadii = glm::vec4{6}})
          .add<engine::Interactive>()
          .add<engine::Focusable>();
  world.entity().child_of(button).set<engine::TextVisual>({.text = "OK", .size = 16.0F});
  button.observe<engine::Click>([](engine::Click&) { /* clicked, by mouse or keyboard */ });

  // The same with the building block, in theme colors with hover and press feedback:
  const flecs::entity cancel = engine::makeButton(parent, "Cancel", {.textSize = 16.0F});
  cancel.observe<engine::Click>([](engine::Click&) { /* ... */ });
  // guide:end
  return parent;
}

flecs::entity recipeTheming(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-theming
  // Panels and labels take their colors from the theme...
  const flecs::entity panel =
      world.entity()
          .child_of(root)
          .set<engine::LayoutContainer>({.padding = glm::vec4{12}, .gap = 8})
          .set<engine::LayoutItem>({})
          .set<engine::BoxVisual>({})
          .set<engine::BorderVisual>({.width = 1})
          .set<engine::Themed>({.box = engine::ThemeColor::Window, .border = engine::ThemeColor::Border});
  world.entity().child_of(panel).set<engine::TextVisual>({.text = "Our brand", .size = 18})
      .set<engine::Themed>({.text = engine::ThemeColor::Text});
  engine::makeButton(panel, "Buy now", {.role = engine::ThemeColor::Accent});
  // ...so a new theme restyles them (and the widgets) in the next frame.
  engine::Theme brand = engine::Theme::dark();  // or engine::Theme::light()
  brand.set(engine::ThemeColor::Accent, {0.9F, 0.4F, 0.1F, 1.0F});
  world.set<engine::Theme>(brand);
  // guide:end
  return panel;
}

flecs::entity recipePanel(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-panel
  const flecs::entity panel =
      world.entity()
          .child_of(root)
          .set<engine::Transform2D>({.position = {40, 40}})  // the panel itself is placed by hand
          .set<engine::LayoutContainer>({.padding = glm::vec4{12}, .gap = 8, .align = engine::LayoutAlign::Stretch})
          .set<engine::LayoutItem>({engine::SizeRule::fixed(300), engine::SizeRule::fit()})
          .set<engine::BoxVisual>({.color = {0.22F, 0.24F, 0.32F, 1.0F}, .cornerRadii = glm::vec4{8}});
  // A row: label on the left, value pushed to the right (pushToEnd). Children of a
  // container are laid out by default; LayoutItem only where the sizing differs.
  const flecs::entity row =
      world.entity().child_of(panel).set<engine::LayoutContainer>({.direction = engine::LayoutDirection::Row});
  world.entity().child_of(row).set<engine::TextVisual>({.text = "Volume"});
  world.entity().child_of(row)
      .set<engine::TextVisual>({.text = "80 %"})
      .set<engine::LayoutItem>({.pushToEnd = true});
  // A layout root: UiSystem::update lays it out every frame.
  // guide:end
  return panel;
}

flecs::entity recipeDragging(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-dragging
  const flecs::entity panel =
      engine::makeWindow(root, {.width = engine::SizeRule::fixed(240), .gap = 10, .draggable = false});
  // Drag the panel by its header. The panel is a layout root (laid out by UiSystem), so
  // layout leaves its own position alone.
  engine::makeLabel(panel, "Drag the panel by this line").set<engine::Draggable>({.target = panel});

  // A slider knob on a 200 px track: horizontal only, clamped to the track. The track is no
  // container, so layout does not place the knob (inside a container, make it Floating).
  const flecs::entity track =
      world.entity().child_of(panel)
          .set<engine::LayoutItem>({engine::SizeRule::fixed(200), engine::SizeRule::fixed(6)})
          .set<engine::BoxVisual>({.color = {0.3F, 0.32F, 0.4F, 1.0F}, .cornerRadii = glm::vec4{3}});
  const flecs::entity volume = engine::makeLabel(panel, "Volume 60 %", 0.0F, engine::ThemeColor::TextDim);
  world.entity().child_of(track)
      .set<engine::Transform2D>({.position = {120, 3}})
      .set<engine::BoxVisual>({.size = {14, 14}, .cornerRadii = glm::vec4{7}})
      .set<engine::Draggable>({.vertical = false, .min = {0, 3}, .max = {200, 3}, .threshold = 0})
      .observe<engine::DragMove>([volume](engine::DragMove& move) {
        const int percent = static_cast<int>(move.position.x / 2.0F);  // 0..200 px -> 0..100 %
        volume.ensure<engine::TextVisual>().text = "Volume " + std::to_string(percent) + " %";
      });
  // guide:end
  return panel;
}

flecs::entity recipeDragAndDrop(flecs::entity root) {
  // guide:begin recipe-drag-drop
  const flecs::entity list =
      engine::makeWindow(root, {.width = engine::SizeRule::fixed(180), .gap = 2, .title = "Drag a row"});
  for (const char* item : {"Apples", "Bread", "Cheese", "Dates"}) {
    const flecs::entity row = engine::makeButton(list, item, {.role = engine::ThemeColor::Surface});
    // Every row is both draggable and a drop target for rows. Rows are laid out: while one
    // is dragged it keeps its slot; dropped on another row it moves before or after it.
    row.set<engine::Draggable>({.dropKind = "row"}).set<engine::DropTarget>({.accepts = "row"});
    row.observe<engine::Drop>([](flecs::entity self, engine::Drop& drop) {
      if (drop.local.y < self.get<engine::LayoutRect>().size.y * 0.5F) {
        engine::placeBefore(drop.dragged, self);
      } else {
        engine::placeAfter(drop.dragged, self);
      }
    });
  }
  // guide:end
  return list;
}

flecs::entity recipeWidgets(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-widgets
  const flecs::entity panel =
      engine::makeWindow(root, {.width = engine::SizeRule::fixed(260), .gap = 10, .title = "Widgets"});
  const flecs::entity status = engine::makeLabel(panel, "Change something", 0.0F, engine::ThemeColor::TextDim);
  // A slider: the entity is the track (give it a size); a knob is created for it.
  world.entity().child_of(panel)
      .set<engine::LayoutItem>({engine::SizeRule::grow(), engine::SizeRule::fixed(6)})
      .set<engine::Slider>({.value = 50, .min = 0, .max = 100, .step = 1})
      .observe<engine::ValueChanged>([status](engine::ValueChanged& changed) {
        status.ensure<engine::TextVisual>().text = "Volume " + std::to_string(static_cast<int>(changed.value));
      });
  // A dropdown selection.
  world.entity().child_of(panel)
      .set<engine::Dropdown>({.options = {"Low", "Medium", "High"}, .selected = 1})
      .observe<engine::SelectionChanged>([status](engine::SelectionChanged& chosen) {
        status.ensure<engine::TextVisual>().text = "Quality " + std::to_string(chosen.index);
      });
  // A list whose rows reorder by drag and drop.
  const flecs::entity list = world.entity().child_of(panel)
      .set<engine::LayoutContainer>({.gap = 2, .align = engine::LayoutAlign::Stretch})
      .set<engine::ReorderableChildren>({.kind = "row"});
  for (const char* item : {"First", "Second", "Third"}) {
    engine::makeButton(list, item, {.role = engine::ThemeColor::Surface});
  }
  list.observe<engine::Reordered>([status](engine::Reordered&) {
    status.ensure<engine::TextVisual>().text = "Reordered";
  });
  // A grip at the panel's bottom-right corner that resizes it (never below its content).
  world.entity().child_of(panel).set<engine::ResizeHandle>({});
  // guide:end
  return panel;
}

flecs::entity recipeTextField(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-text-field
  const flecs::entity panel = engine::makeWindow(root, {.width = engine::SizeRule::fixed(260), .gap = 8});
  const flecs::entity greeting = engine::makeLabel(panel, "What is your name?");
  const flecs::entity name =
      world.entity().child_of(panel).set<engine::TextField>({.size = 15.0F, .placeholder = "your name"});
  // The observer gets the field itself as `self`; only the greeting is captured.
  name.observe<engine::TextSubmitted>([greeting](flecs::entity self) {  // Enter
    greeting.ensure<engine::TextVisual>().text = "Hello, " + self.get<engine::TextField>().text() + "!";
  });
  // Multi-line: .multiline = true, .rows = 4
  // guide:end
  return panel;
}

flecs::entity recipeScrolling(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-scrolling
  const flecs::entity panel = engine::makeWindow(root, {.width = engine::SizeRule::fixed(200), .title = "50 rows"});
  const flecs::entity list =
      world.entity()
          .child_of(panel)
          .set<engine::LayoutContainer>({.gap = 2, .align = engine::LayoutAlign::Stretch})
          .set<engine::LayoutItem>({engine::SizeRule::grow(), engine::SizeRule::fixed(120)})
          .set<engine::ScrollContainer>({});
  for (int i = 0; i < 50; ++i) {
    world.entity().child_of(list).set<engine::TextVisual>({.text = "Row " + std::to_string(i)});
  }
  // guide:end
  return panel;
}

flecs::entity recipeFonts(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-fonts
  const flecs::entity panel = engine::makeWindow(root, {.title = "Fonts"});
  // Uses the default font from registerFontAssets():
  world.entity().child_of(panel).set<engine::TextVisual>({.text = "Inter, the default font", .size = 20});
  // A specific font by path (loaded once, shared, released with the last entity using it):
  world.entity().child_of(panel).set<engine::TextVisual>(
      {.fontPath = "fonts/NotoSansHebrew-Regular.ttf", .text = "שלום", .size = 28});
  // guide:end
  return panel;
}

flecs::entity recipeImages(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-images
  const flecs::entity panel = engine::makeWindow(root, {.title = "Images by path"});
  const flecs::entity row = world.entity().child_of(panel).set<engine::LayoutContainer>(
      {.direction = engine::LayoutDirection::Row, .gap = 12});
  world.entity().child_of(row).set<engine::ImageVisual>({.path = "images/icon-128.png", .size = {48, 48}});
  // A missing file shows a magenta/black checkerboard (and logs an error).
  world.entity().child_of(row).set<engine::ImageVisual>({.path = "images/missing.png", .size = {48, 48}});
  // guide:end
  return panel;
}

flecs::entity recipePaths(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-paths
  const flecs::entity panel = engine::makeWindow(root, {.title = "Curves and chains"});
  // A canvas: paths draw in its coordinates, from its top-left corner.
  const flecs::entity canvas = world.entity().child_of(panel).set<engine::LayoutItem>(
      {engine::SizeRule::fixed(300), engine::SizeRule::fixed(130)});
  const auto layer = [&] { return world.entity().child_of(canvas).add<engine::Floating>(); };
  const std::vector<glm::vec2> wave{{10, 110}, {40, 10}, {90, 120}, {130, 20}, {150, 70}};

  engine::Path spline;
  spline.bspline(wave);  // cubic, through the first and last point
  layer().set<engine::PathVisual>({.path = spline,
                                   .stroke = engine::Stroke{.cap = engine::LineCap::Round,
                                                            .colors = {{0, {0.36F, 0.42F, 0.95F, 1}}, {1, {0.95F, 0.4F, 0.5F, 1}}},
                                                            .widths = {{0, 2}, {0.5F, 12}, {1, 2}}}});
  engine::Path blob;
  blob.bspline(std::vector<glm::vec2>{{175, 20}, {230, 5}, {260, 50}, {215, 70}, {180, 60}}, 3, true);
  layer().set<engine::PathVisual>({.path = blob, .fill = glm::vec4{0.36F, 0.42F, 0.95F, 0.4F},
                                   .stroke = engine::Stroke{.width = 2, .color = {0.36F, 0.42F, 0.95F, 1}}});
  // A chain: links on the chords of a curve, every other one edge-on.
  engine::Path hanging;
  hanging.moveTo({170, 78}).quadTo({230, 112}, {290, 78});
  layer().set<engine::PathVisual>({.path = hanging})
      .set<engine::ChainVisual>({.imagePath = "images/chain-link.png", .alternatePath = "images/chain-link-edge.png",
                                 .size = {16, 8}, .along = {.spacing = 11, .chord = true}});
  // A rope: an image bent along a curve, repeating at its own aspect ratio.
  engine::Path rope;
  rope.moveTo({175, 118}).cubicTo({215, 104}, {250, 134}, {295, 116});
  layer().set<engine::PathVisual>({.path = rope})
      .set<engine::PathImageVisual>({.imagePath = "images/rope.png", .width = 10});
  // guide:end
  return panel;
}

flecs::entity recipeSnapping(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-snapping
  const flecs::entity panel = engine::makeWindow(root, {.title = "Wire the sockets"});
  // A canvas that clips what it holds: nodes and wire ends are all its children.
  const flecs::entity canvas = world.entity().child_of(panel)
      .set<engine::LayoutItem>({engine::SizeRule::fixed(260), engine::SizeRule::fixed(110)})
      .set<engine::BoxVisual>({.color = {0.1F, 0.11F, 0.14F, 1}})
      .set<engine::ClipsChildren>({});
  // A node: a draggable box with a socket, a SnapPoint that takes "wire" ends.
  const auto node = [&](glm::vec2 at, float socketX) {
    const flecs::entity box = world.entity().child_of(canvas).add<engine::Floating>()
        .set<engine::Transform2D>({.position = at})
        .set<engine::BoxVisual>({.size = {60, 36}, .color = {0.25F, 0.27F, 0.35F, 1}, .pivot = {0, 0},
                                 .cornerRadii = glm::vec4{6}})
        .set<engine::Draggable>({});
    return world.entity().child_of(box)
        .set<engine::Transform2D>({.position = {socketX, 18}})
        .set<engine::BoxVisual>({.size = {10, 10}, .color = {0.7F, 0.72F, 0.8F, 1}, .cornerRadii = glm::vec4{5}})
        .set<engine::SnapPoint>({.accepts = "wire", .radius = 14});
  };
  const flecs::entity out = node({12, 16}, 60);
  node({180, 58}, 0);
  // The wire's ends: dots that snap onto sockets by their centre. They stay children of
  // the canvas (never of a node), so no node's clipping cuts them.
  const flecs::entity wireEnd = world.entity();  // a tag for the observer below
  const auto end = [&](glm::vec2 at) {
    return world.entity().child_of(canvas).add<engine::Floating>().add(wireEnd)
        .set<engine::Transform2D>({.position = at})
        .set<engine::BoxVisual>({.size = {8, 8}, .color = {0.36F, 0.42F, 0.95F, 1}, .cornerRadii = glm::vec4{4}})
        .set<engine::Draggable>({.dropKind = "wire"});
  };
  const flecs::entity a = end({0, 0}).add<engine::SnappedTo>(out);  // starts on a socket
  const flecs::entity b = end({140, 92});                          // drag it onto the other
  // The curve between the ends, redrawn whenever an end moves: dragged, or carried along
  // by the node it is snapped to.
  const flecs::entity wire = world.entity().child_of(canvas).add<engine::Floating>();
  const auto redraw = [wire, a, b] {
    const glm::vec2 p0 = a.get<engine::Transform2D>().position;
    const glm::vec2 p1 = b.get<engine::Transform2D>().position;
    engine::Path path;
    path.moveTo(p0).cubicTo(p0 + glm::vec2{40, 0}, p1 - glm::vec2{40, 0}, p1);
    wire.set<engine::PathVisual>({.path = path, .stroke = engine::Stroke{.width = 2.5F, .color = {0.36F, 0.42F, 0.95F, 1}}});
  };
  world.observer<const engine::Transform2D>().with(wireEnd).event(flecs::OnSet)
      .each([redraw](const engine::Transform2D&) { redraw(); });
  redraw();
  // guide:end
  return panel;
}

flecs::entity recipeLiveLabel(flecs::entity root) {
  // guide:begin recipe-live-label
  const flecs::entity window =
      engine::makeWindow(root, {.width = engine::SizeRule::fixed(220), .layer = 2, .title = "Status"});
  engine::makeLabel(window, "Everything is fine");
  // The label's update lives with it: updateAnimations() runs it every frame.
  const flecs::entity uptime = engine::makeLabel(window, "", 0.0F, engine::ThemeColor::TextDim);
  uptime.set<engine::Animated>({[](flecs::entity e, const engine::AnimationTime& time) {
    e.ensure<engine::TextVisual>().text = "up " + std::to_string(static_cast<int>(time.seconds)) + " s";
  }});
  engine::makeButton(window, "Close").observe<engine::Click>([window](engine::Click&) {
    window.add<engine::Hidden>();
  });
  // guide:end
  return window;
}

flecs::entity recipeAnimation(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-animation
  const flecs::entity window =
      engine::makeWindow(root, {.width = engine::SizeRule::fixed(224), .gap = 8, .title = "Download"});
  const flecs::entity row = world.entity().child_of(window).set<engine::LayoutContainer>(
      {.direction = engine::LayoutDirection::Row, .gap = 8, .align = engine::LayoutAlign::Center});
  const flecs::entity more = engine::makeButton(row, "More");
  // A busy square turning at a constant rate. Animated entities are Floating: layout does
  // not place them, so what the animation writes stays.
  const flecs::entity holder = world.entity().child_of(row).set<engine::LayoutItem>(
      {engine::SizeRule::fixed(16), engine::SizeRule::fixed(16)});
  const flecs::entity spinner = world.entity().child_of(holder).add<engine::Floating>()
      .set<engine::Transform2D>({.position = {8, 8}, .rotation = 0.4F})
      .set<engine::BoxVisual>({.size = {10, 10}, .color = {0.4F, 0.6F, 1, 1}});
  engine::animate(spinner, engine::spin(4.0F));
  // A bar whose fill follows its width with a spring and fades to its new color.
  const flecs::entity track = world.entity().child_of(window)
      .set<engine::LayoutItem>({engine::SizeRule::fixed(200), engine::SizeRule::fixed(8)})
      .set<engine::BoxVisual>({})
      .set<engine::Themed>({.box = engine::ThemeColor::Field, .radius = engine::ThemeRadius::Round});
  const flecs::entity fill = world.entity().child_of(track).add<engine::Floating>()
      .set<engine::Transform2D>({})
      .set<engine::BoxVisual>({.size = {50, 8}, .color = {0.4F, 0.6F, 1, 1}, .pivot = {0, 0}})
      .set<engine::Themed>({.radius = engine::ThemeRadius::Round});
  const engine::AnimatedField size = engine::field(&engine::BoxVisual::size);
  engine::animate(fill, engine::Spring{.field = size});
  engine::animate(fill, engine::Transition{.field = engine::field(&engine::BoxVisual::color), .seconds = 0.5F});
  // The handler only sets the new values; the animations show the way there.
  more.observe<engine::Click>([fill, size, spinner](engine::Click&) {
    // Where the width is heading, not where it is on the way.
    const float width = std::min(engine::animationTarget(fill, size)->x + 50.0F, 200.0F);
    engine::BoxVisual& box = fill.ensure<engine::BoxVisual>();
    box.size.x = width;
    if (width == 200.0F) {
      box.color = {0.3F, 0.8F, 0.4F, 1};
      engine::stopAnimations(spinner);
    }
    fill.modified<engine::BoxVisual>();
  });
  // guide:end
  return window;
}

flecs::entity recipeBindings(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-bindings
  // The application's state: plain values the UI follows (copies share one value).
  const engine::State<bool> sound{true};
  const engine::State<float> volume{0.6F};

  const flecs::entity window =
      engine::makeWindow(root, {.width = engine::SizeRule::fixed(240), .title = "Audio"});
  // Two-way: the widgets show the States, and what the user changes is written back.
  const flecs::entity enabled = world.entity().child_of(window).set<engine::Checkbox>({.label = "Sound"});
  engine::bind(enabled, &engine::Checkbox::checked, sound);
  const flecs::entity slider = world.entity().child_of(window)
      .set<engine::LayoutItem>({engine::SizeRule::grow(), engine::SizeRule::fixed(6)})
      .set<engine::Slider>({});
  engine::bind(slider, &engine::Slider::value, volume);
  // Computed: they run again whenever a State they read changes.
  engine::bindShown(slider, [sound] { return sound.get(); });
  const flecs::entity status = engine::makeLabel(window, "", 0.0F, engine::ThemeColor::TextDim);
  engine::bindText(status, [sound, volume] {
    return sound.get() ? "Volume " + std::to_string(static_cast<int>(std::lround(volume.get() * 100))) + " %"
                       : std::string{"Muted"};
  });
  // Code changes only the State; the checkbox, the slider and the label follow in this frame.
  engine::makeButton(window, "Mute").observe<engine::Click>([sound](engine::Click&) { sound.set(false); });
  // guide:end
  return window;
}

// The recipe's item type (outside the snippet, like an application's model).
struct Errand {
  int id{};
  std::string title;
  bool done{false};
  bool operator==(const Errand&) const = default;
};

flecs::entity recipeList(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-list
  // The list is application state; every row follows its item by key (`id`).
  const engine::State<std::vector<Errand>> errands{std::vector<Errand>{
      {1, "Buy milk"}, {2, "Post the letter", true}, {3, "Call the plumber"}}};
  const engine::State<int> nextId{4};

  const flecs::entity window =
      engine::makeWindow(root, {.width = engine::SizeRule::fixed(260), .title = "Errands"});
  const flecs::entity field = world.entity().child_of(window).set<engine::TextField>({.placeholder = "New errand"});
  field.observe<engine::TextSubmitted>([field, errands, nextId] {
    const int id = nextId.peek();
    nextId.set(id + 1);
    errands.mutate([&](std::vector<Errand>& v) { v.push_back({id, field.get<engine::TextField>().text()}); });
    field.ensure<engine::TextField>().editor.setText("");
    field.modified<engine::TextField>();
  });

  const flecs::entity list = world.entity().child_of(window).set<engine::LayoutContainer>(
      {.direction = engine::LayoutDirection::Column, .gap = 2, .align = engine::LayoutAlign::Stretch});
  engine::bindEach(list, errands, [](const Errand& e) { return e.id; },
                   [errands](flecs::entity list, engine::State<Errand> errand) {
    const flecs::entity row = list.world().entity().child_of(list).set<engine::LayoutContainer>(
        {.direction = engine::LayoutDirection::Row, .gap = 6, .align = engine::LayoutAlign::Center});
    const flecs::entity check = row.world().entity().child_of(row).set<engine::Checkbox>({})
        .set<engine::LayoutItem>({engine::SizeRule::grow(), engine::SizeRule::fit()});
    // The row shows its item...
    engine::bindWith<engine::Checkbox>(check, [errand](engine::Checkbox& c) {
      c.checked = errand.get().done;
      c.label = errand.get().title;
    });
    // ...and changes it: the change is written into the list.
    check.observe<engine::Toggled>([errand](engine::Toggled& t) {
      errand.mutate([&](Errand& e) { e.done = t.on; });
    });
    // Removing the item removes its row (after the events, so this click is safe).
    engine::makeButton(row, "\u00d7", {.padding = {6, 0, 6, 0}}).observe<engine::Click>([errands, errand](engine::Click&) {
      errands.mutate([id = errand.peek().id](std::vector<Errand>& v) {
        std::erase_if(v, [id](const Errand& e) { return e.id == id; });
      });
    });
    return row;
  });

  const flecs::entity left = engine::makeLabel(window, "", 0.0F, engine::ThemeColor::TextDim);
  engine::bindText(left, [errands] {
    return std::to_string(std::ranges::count(errands.get(), false, &Errand::done)) + " left";
  });
  // guide:end
  return window;
}

flecs::entity recipeModal(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-modal
  const flecs::entity note = engine::makeWindow(root, {.width = engine::SizeRule::fixed(300), .title = "Note"});
  const flecs::entity status = engine::makeLabel(note, "Unsaved changes");
  world.entity().child_of(note).set<engine::TextField>({.placeholder = "Blocked while the dialog is open"});

  // A decision the user has to make: nothing behind the dialog takes input until it closes.
  const flecs::entity dialog = engine::makeWindow(
      root, {.position = {40, 50}, .width = engine::SizeRule::fixed(280), .border = true});
  // Escape asks to close; outside clicks do not. Everything behind it is dimmed.
  dialog.set<engine::Modal>({.closeOnEscape = true, .dim = 0.35F});
  engine::makeLabel(dialog, "Discard changes?", 17.0F);
  engine::makeLabel(dialog, "Your edits to this note will be lost.", 0.0F, engine::ThemeColor::TextDim);
  const flecs::entity buttons = world.entity().child_of(dialog).set<engine::LayoutContainer>(
      {.direction = engine::LayoutDirection::Row, .gap = 8, .justify = engine::LayoutJustify::End});
  // The close action is the application's: both buttons and Escape remove the dialog.
  // After the events: deleting the window of the button being clicked must wait until the
  // click has been delivered (see afterEvents).
  const auto close = [status](flecs::entity window, const char* outcome) {
    status.ensure<engine::TextVisual>().text = outcome;
    engine::afterEvents(window.world(), [window] { window.destruct(); });
  };
  engine::makeButton(buttons, "Keep editing").observe<engine::Click>([dialog, close](engine::Click&) {
    close(dialog, "Still editing");
  });
  engine::makeButton(buttons, "Discard", {.role = engine::ThemeColor::Danger})
      .observe<engine::Click>([dialog, close](engine::Click&) { close(dialog, "Discarded"); });
  dialog.observe<engine::CloseRequested>([dialog, close](engine::CloseRequested&) {
    close(dialog, "Still editing");
  });
  // guide:end
  return note;
}

flecs::entity layoutGridWrap(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin layout-grid-wrap
  using engine::SizeRule;
  const flecs::entity window = engine::makeWindow(root, {.width = SizeRule::fixed(300), .gap = 10});
  // A header: the close button pushed to the end.
  const flecs::entity header =
      world.entity().child_of(window).set<engine::LayoutContainer>(
          {.direction = engine::LayoutDirection::Row, .align = engine::LayoutAlign::Center});
  engine::makeLabel(header, "New contact");
  engine::makeButton(header, "Close").set<engine::LayoutItem>({.pushToEnd = true});
  // A form: a grid with a caption column as wide as its widest caption.
  const flecs::entity form = world.entity().child_of(window).set<engine::LayoutContainer>(
      {.gap = 8, .align = engine::LayoutAlign::Center, .columns = {SizeRule::fit(), SizeRule::grow()}});
  for (const char* caption : {"Name", "E-mail"}) {
    engine::makeLabel(form, caption, 0.0F, engine::ThemeColor::TextDim);
    world.entity().child_of(form).set<engine::TextField>({.placeholder = caption}).set<engine::LayoutItem>(
        {SizeRule::grow(), SizeRule::fit()});
  }
  // Tags that wrap into lines.
  const flecs::entity tags = world.entity().child_of(window).set<engine::LayoutContainer>(
      {.direction = engine::LayoutDirection::Row, .gap = 6, .wrap = true});
  for (const char* tag : {"family", "work", "sports club", "neighbours", "book club", "school"}) {
    engine::makeButton(tags, tag, {.padding = {8, 2, 8, 2}, .radius = engine::ThemeRadius::Round});
  }
  // Bars of 30 % and 70 % of the window's inner width.
  const flecs::entity bars = world.entity().child_of(window).set<engine::LayoutContainer>(
      {.direction = engine::LayoutDirection::Row});
  for (const auto& [share, role] : {std::pair{30.0F, engine::ThemeColor::Accent}, std::pair{70.0F, engine::ThemeColor::Raised}}) {
    world.entity().child_of(bars)
        .set<engine::LayoutItem>({SizeRule::percent(share), SizeRule::fixed(8)})
        .set<engine::BoxVisual>({})
        .set<engine::Themed>({.box = role});
  }
  // guide:end
  return window;
}

}  // namespace

const std::vector<Example>& examples() {
  static const std::vector<Example> all{
      {.name = "buttons", .title = "Buttons in a window", .build = buttons},
      {.name = "form", .title = "A form with text fields, a checkbox and a button", .build = form},
      {.name = "choices", .title = "Checkboxes, toggle switches and a radio group", .build = choices},
      {.name = "tabs-number-progress", .title = "Tabs, a number field and a progress bar", .build = tabsNumbersProgress},
      {.name = "tabs-vertical", .title = "Vertical tabs", .build = verticalTabs},
      {.name = "tabs-editable", .title = "Closable, reorderable tabs", .build = editableTabs},
      {.name = "context-menu", .title = "A context menu with a separator and an open submenu", .build = contextMenu},
      {.name = "slider-dropdown", .title = "A slider and an open dropdown", .build = sliderAndDropdown},
      {.name = "color-picker", .title = "The color picker", .build = colorPicker},
      {.name = "shapes", .title = "Rounded, outlined, gradient, pill and shadowed boxes", .build = shapes},
      {.name = "light-theme", .title = "Controls in the light theme", .build = lightTheme},
      {.name = "scroll-list", .title = "A scrolling list", .build = scrollList},
      {.name = "layout-grid-wrap", .title = "A pushed button, a grid form, wrapping tags and percentage bars", .build = layoutGridWrap},
      {.name = "recipe-button", .title = "A hand-built button and a makeButton one", .build = recipeButton},
      {.name = "recipe-theming", .title = "A themed panel with a brand accent color", .build = recipeTheming},
      {.name = "recipe-panel", .title = "A laid-out panel with a label and a value", .build = recipePanel},
      {.name = "recipe-dragging", .title = "A panel dragged by its header and a hand-made slider", .build = recipeDragging},
      {.name = "recipe-drag-drop", .title = "Rows reordered by drag and drop", .build = recipeDragAndDrop},
      {.name = "recipe-widgets", .title = "A slider, a dropdown, a reorderable list and a resize grip", .build = recipeWidgets},
      {.name = "recipe-text-field", .title = "A text field that greets on Enter", .build = recipeTextField},
      {.name = "recipe-scrolling", .title = "A list of 50 rows in a scroll container", .build = recipeScrolling},
      {.name = "recipe-fonts", .title = "The default font and a font by path", .build = recipeFonts},
      {.name = "recipe-images", .title = "An image by path and the missing-image placeholder", .build = recipeImages},
      {.name = "recipe-paths", .title = "A tapered B-spline, a filled closed spline, a chain and a rope", .build = recipePaths},
      {.name = "recipe-snapping", .title = "A wire whose ends snap onto the sockets of two nodes", .build = recipeSnapping},
      {.name = "recipe-live-label", .title = "A window with a live label and a close button", .build = recipeLiveLabel},
      {.name = "recipe-animation", .title = "A window with a spinning square and a progress bar", .build = recipeAnimation},
      {.name = "recipe-modal", .title = "A modal dialog over a status label", .build = recipeModal},
      {.name = "recipe-bindings", .title = "Audio settings kept in States", .build = recipeBindings},
      {.name = "recipe-list", .title = "Errands kept in a State, one row per item", .build = recipeList},
  };
  return all;
}

const Example& example(const std::string& name) {
  const auto& all = examples();
  const auto it = std::ranges::find(all, name, &Example::name);
  if (it == all.end()) {
    throw std::out_of_range("no guide example " + name);
  }
  return *it;
}

}  // namespace engine::guide
