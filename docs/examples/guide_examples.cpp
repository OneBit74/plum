#include "guide_examples.hpp"

#include <algorithm>
#include <cmath>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "plum/ecs/after_events.hpp"
#include "plum/core/state.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"

// Only the marked parts appear in the guide; keep them self-explaining. Every example may
// use `world` and `root` (the scene root it builds under).

namespace plum::guide {
namespace {

// --- Component reference ---

flecs::entity buttons(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin buttons
  const flecs::entity window = plum::makeWindow(root, {.title = "Buttons"});
  const flecs::entity row = world.entity().child_of(window).set<plum::LayoutContainer>(
      {.direction = plum::LayoutDirection::Row, .gap = 8, .align = plum::LayoutAlign::Center});
  plum::makeButton(row, "Cancel");
  plum::makeButton(row, "Save", {.role = plum::ThemeColor::Accent});
  plum::makeButton(row, "Delete", {.role = plum::ThemeColor::Danger});
  // An icon-sized round button: no text, no padding, a fixed size.
  plum::makeButton(row, "", {.role = plum::ThemeColor::Danger, .padding = glm::vec4{0},
                               .radius = plum::ThemeRadius::Round})
      .set<plum::LayoutItem>({plum::SizeRule::fixed(22), plum::SizeRule::fixed(22)});
  // guide:end
  return window;
}

flecs::entity form(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin form
  const flecs::entity window =
      plum::makeWindow(root, {.width = plum::SizeRule::fixed(300), .gap = 8, .title = "Profile"});
  const flecs::entity name =
      world.entity().child_of(window).set<plum::TextField>({.size = 15, .placeholder = "Name"});
  name.ensure<plum::TextField>().editor.setText("Ada Lovelace");
  world.entity().child_of(window).set<plum::TextField>({.size = 15, .placeholder = "Password", .password = true});
  world.entity().child_of(window).set<plum::TextField>(
      {.size = 15, .placeholder = "About you (several lines)", .multiline = true, .rows = 3});
  world.entity().child_of(window).set<plum::Checkbox>({.checked = true, .label = "Remember me"});
  plum::makeButton(window, "Sign in", {.role = plum::ThemeColor::Accent});
  // guide:end
  return window;
}

flecs::entity choices(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin choices
  const flecs::entity window = plum::makeWindow(root, {.gap = 10, .title = "Settings"});
  world.entity().child_of(window).set<plum::Checkbox>({.checked = true, .label = "Sound"});
  world.entity().child_of(window).set<plum::Checkbox>({.label = "Music"});
  world.entity().child_of(window).set<plum::ToggleSwitch>({.on = true, .label = "Vsync"});
  world.entity().child_of(window).set<plum::ToggleSwitch>({.label = "Fullscreen"});
  world.entity().child_of(window).set<plum::RadioGroup>(
      {.options = {"Low", "Medium", "High"}, .selected = 1, .direction = plum::LayoutDirection::Row});
  // guide:end
  return window;
}

flecs::entity tabsNumbersProgress(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin tabs-number-progress
  const flecs::entity window =
      plum::makeWindow(root, {.width = plum::SizeRule::fixed(300), .title = "Export"});
  const flecs::entity tabs =
      world.entity().child_of(window).set<plum::Tabs>({.labels = {"Image", "Video", "Audio"}});
  // The pages: the Tabs entity's other children, one shown at a time.
  const flecs::entity image = world.entity().child_of(tabs).set<plum::LayoutContainer>(
      {.direction = plum::LayoutDirection::Column, .gap = 8, .align = plum::LayoutAlign::Stretch});
  plum::makeLabel(tabs, "Video settings");  // page 2
  plum::makeLabel(tabs, "Audio settings");  // page 3
  const flecs::entity quality = world.entity().child_of(image).set<plum::LayoutContainer>(
      {.direction = plum::LayoutDirection::Row, .gap = 10, .align = plum::LayoutAlign::Center});
  plum::makeLabel(quality, "Quality").set<plum::LayoutItem>({plum::SizeRule::grow()});
  world.entity().child_of(quality).set<plum::NumberField>({.value = 85, .min = 1, .max = 100});
  plum::makeLabel(image, "Exporting 3 of 8", 0.0F, plum::ThemeColor::TextDim);
  world.entity().child_of(image).set<plum::ProgressBar>({.value = 0.4F});
  // guide:end
  return window;
}

flecs::entity verticalTabs(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin tabs-vertical
  const flecs::entity window = plum::makeWindow(root, {.title = "Preferences"});
  const flecs::entity tabs = world.entity().child_of(window).set<plum::Tabs>(
      {.labels = {"General", "Appearance", "Shortcuts"}, .selected = 1, .vertical = true});
  plum::makeLabel(tabs, "General settings");
  const flecs::entity appearance = world.entity().child_of(tabs).set<plum::LayoutContainer>(
      {.direction = plum::LayoutDirection::Column, .gap = 8});
  world.entity().child_of(appearance).set<plum::ToggleSwitch>({.on = true, .label = "Dark theme"});
  world.entity().child_of(appearance).set<plum::Checkbox>({.label = "Reduce motion"});
  plum::makeLabel(tabs, "Keyboard shortcuts");
  // guide:end
  return window;
}

flecs::entity editableTabs(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin tabs-editable
  const flecs::entity window = plum::makeWindow(root, {.width = plum::SizeRule::fixed(340), .title = "Editor"});
  const flecs::entity tabs = world.entity().child_of(window).set<plum::Tabs>(
      {.labels = {"main.cpp", "scene.cpp", "notes.md"}, .closable = true, .reorderable = true});
  for (const char* text : {"int main() { ... }", "void submit() { ... }", "# Notes"}) {
    plum::makeLabel(tabs, text, 0.0F, plum::ThemeColor::TextDim);
  }
  // Nothing closes by itself: the app agrees (or asks to save first).
  tabs.observe<plum::TabCloseRequested>([](plum::TabCloseRequested& request) {
    plum::closeTab(request.tabs, request.index);
  });
  // guide:end
  return window;
}

flecs::entity contextMenu(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin context-menu
  const flecs::entity window = plum::makeWindow(root, {.width = plum::SizeRule::fixed(220), .title = "Files"});
  const flecs::entity row = plum::makeButton(window, "report.pdf", {.role = plum::ThemeColor::Surface});
  row.set<plum::ContextMenu>(
         {.items = {{.label = "Open"},
                    {.label = "Open with", .submenu = {{.label = "Viewer"}, {.label = "Editor"}, {.label = "Browser"}}},
                    {.separator = true},
                    {.label = "Rename", .enabled = false},
                    {.label = "Delete"}}})
      .observe<plum::MenuChosen>([](flecs::entity self, plum::MenuChosen& chosen) {
        // chosen.path: {0} Open, {1, 0..2} Open with > ..., {4} Delete
        if (chosen.path == std::vector<int>{4}) {
          self.add<plum::Hidden>();
        }
      });
  // guide:end
  // The picture shows it open, with its submenu.
  plum::openContextMenu(row, {150, 75});
  row.ensure<plum::ContextMenu>().submenus = {{.item = 1, .highlighted = 1}};
  row.ensure<plum::ContextMenu>().highlighted = 1;
  (void)world;
  return window;
}

flecs::entity sliderAndDropdown(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin slider-dropdown
  const flecs::entity window =
      plum::makeWindow(root, {.width = plum::SizeRule::fixed(260), .gap = 10, .title = "Audio"});
  world.entity().child_of(window)
      .set<plum::LayoutItem>({plum::SizeRule::grow(), plum::SizeRule::fixed(6)})
      .set<plum::Slider>({.value = 70, .min = 0, .max = 100});
  world.entity().child_of(window).set<plum::Dropdown>(
      {.options = {"Speakers", "Headphones", "HDMI"}, .selected = 1, .open = true});
  // guide:end
  return window;
}

flecs::entity colorPicker(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin color-picker
  const flecs::entity window = plum::makeWindow(root, {.title = "Accent color"});
  world.entity().child_of(window)
      .set<plum::ColorPicker>({.color = {0.36F, 0.42F, 0.95F, 1.0F}})
      .observe<plum::ColorChanged>([](flecs::entity self, plum::ColorChanged& changed) {
        plum::Theme theme = plum::themeOf(self.world());  // the picked color becomes the accent
        theme.set(plum::ThemeColor::Accent, changed.color);
        self.world().set<plum::Theme>(theme);
      });
  // guide:end
  return window;
}

flecs::entity shapes(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin shapes
  // A layout root of its own: its LayoutItem (fit) sizes it to its content.
  const flecs::entity row = world.entity().child_of(root)
      .set<plum::LayoutContainer>({.direction = plum::LayoutDirection::Row, .gap = 16})
      .set<plum::LayoutItem>({});
  const auto shape = [&] {
    return world.entity().child_of(row).set<plum::LayoutItem>(
        {plum::SizeRule::fixed(90), plum::SizeRule::fixed(60)});
  };
  const glm::vec4 blue{0.36F, 0.42F, 0.95F, 1.0F};
  shape().set<plum::BoxVisual>({.color = blue, .cornerRadii = glm::vec4{12}});               // rounded
  shape().set<plum::BoxVisual>({.color = blue, .cornerRadii = {24, 0, 24, 0}});              // two corners
  shape().set<plum::BorderVisual>({.width = 3, .color = blue, .cornerRadii = glm::vec4{8}}); // outline
  shape().set<plum::GradientVisual>({.from = blue, .to = {0.9F, 0.4F, 0.6F, 1.0F},
                                       .cornerRadii = glm::vec4{8}});                         // gradient
  shape().set<plum::BoxVisual>({.color = blue, .cornerRadii = glm::vec4{30}});               // pill
  shape()
      .set<plum::BoxVisual>({.color = {0.95F, 0.95F, 0.97F, 1.0F}, .cornerRadii = glm::vec4{10}})
      .set<plum::ShadowVisual>({.offset = {0, 6}, .blur = 18,
                                  .color = glm::vec4{0, 0, 0, 0.8F}});                         // shadow
  // guide:end
  return row;
}

flecs::entity lightTheme(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin light-theme
  world.set<plum::Theme>(plum::Theme::light());
  const flecs::entity window =
      plum::makeWindow(root, {.width = plum::SizeRule::fixed(260), .gap = 8, .title = "Light theme"});
  world.entity().child_of(window).set<plum::TextField>({.size = 15, .placeholder = "Search"});
  world.entity().child_of(window).set<plum::ToggleSwitch>({.on = true, .label = "Notifications"});
  plum::makeButton(window, "Apply", {.role = plum::ThemeColor::Accent});
  // guide:end
  return window;
}

flecs::entity scrollList(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin scroll-list
  const flecs::entity window = plum::makeWindow(root, {.width = plum::SizeRule::fixed(200), .title = "Files"});
  const flecs::entity list =
      world.entity().child_of(window)
          .set<plum::LayoutContainer>({.gap = 2, .align = plum::LayoutAlign::Stretch})
          .set<plum::LayoutItem>({plum::SizeRule::grow(), plum::SizeRule::fixed(140)})
          .set<plum::ScrollContainer>({})
          .set<plum::ReorderableChildren>({});  // rows reorder by drag and drop
  for (int i = 1; i <= 20; ++i) {
    plum::makeButton(list, "file-" + std::to_string(i) + ".txt",
                       {.role = i % 2 == 0 ? plum::ThemeColor::Raised : plum::ThemeColor::Surface,
                        .textSize = 14, .padding = {8, 4, 8, 4}});
  }
  // guide:end
  return window;
}

// --- Recipes ---

flecs::entity recipeButton(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-button
  const flecs::entity parent = plum::makeWindow(root, {.align = plum::LayoutAlign::Start, .title = "Two buttons"});
  // By hand, in your own color: a row container with a box, and a text child (both are laid
  // out, and get a Transform2D, without saying so).
  const flecs::entity button =
      world.entity()
          .child_of(parent)
          .set<plum::LayoutContainer>({.direction = plum::LayoutDirection::Row, .padding = {14, 6, 14, 6}})
          .set<plum::BoxVisual>({.color = {0.36F, 0.42F, 0.95F, 1.0F}, .cornerRadii = glm::vec4{6}})
          .add<plum::Interactive>()
          .add<plum::Focusable>();
  world.entity().child_of(button).set<plum::TextVisual>({.text = "OK", .size = 16.0F});
  button.observe<plum::Click>([](plum::Click&) { /* clicked, by mouse or keyboard */ });

  // The same with the building block, in theme colors with hover and press feedback:
  const flecs::entity cancel = plum::makeButton(parent, "Cancel", {.textSize = 16.0F});
  cancel.observe<plum::Click>([](plum::Click&) { /* ... */ });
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
          .set<plum::LayoutContainer>({.padding = glm::vec4{12}, .gap = 8})
          .set<plum::LayoutItem>({})
          .set<plum::BoxVisual>({})
          .set<plum::BorderVisual>({.width = 1})
          .set<plum::Themed>({.box = plum::ThemeColor::Window, .border = plum::ThemeColor::Border});
  world.entity().child_of(panel).set<plum::TextVisual>({.text = "Our brand", .size = 18})
      .set<plum::Themed>({.text = plum::ThemeColor::Text});
  plum::makeButton(panel, "Buy now", {.role = plum::ThemeColor::Accent});
  // ...so a new theme restyles them (and the widgets) in the next frame.
  plum::Theme brand = plum::Theme::dark();  // or plum::Theme::light()
  brand.set(plum::ThemeColor::Accent, {0.9F, 0.4F, 0.1F, 1.0F});
  world.set<plum::Theme>(brand);
  // guide:end
  return panel;
}

flecs::entity recipePanel(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-panel
  const flecs::entity panel =
      world.entity()
          .child_of(root)
          .set<plum::Transform2D>({.position = {40, 40}})  // the panel itself is placed by hand
          .set<plum::LayoutContainer>({.padding = glm::vec4{12}, .gap = 8, .align = plum::LayoutAlign::Stretch})
          .set<plum::LayoutItem>({plum::SizeRule::fixed(300), plum::SizeRule::fit()})
          .set<plum::BoxVisual>({.color = {0.22F, 0.24F, 0.32F, 1.0F}, .cornerRadii = glm::vec4{8}});
  // A row: label on the left, value pushed to the right (pushToEnd). Children of a
  // container are laid out by default; LayoutItem only where the sizing differs.
  const flecs::entity row =
      world.entity().child_of(panel).set<plum::LayoutContainer>({.direction = plum::LayoutDirection::Row});
  world.entity().child_of(row).set<plum::TextVisual>({.text = "Volume"});
  world.entity().child_of(row)
      .set<plum::TextVisual>({.text = "80 %"})
      .set<plum::LayoutItem>({.pushToEnd = true});
  // A layout root: UiSystem::update lays it out every frame.
  // guide:end
  return panel;
}

flecs::entity recipeSpawn(flecs::entity root) {
  // guide:begin recipe-spawn
  // A bundle: components that go together, put on the entity in this order.
  struct Caption : plum::Bundle {
    plum::TextVisual text{.size = 13};
    plum::Themed theme{.text = plum::ThemeColor::TextDim};
  };
  // spawn(parent, ...) makes a child with all of them; compose(entity, ...) adds to one.
  // surface() is a bundle too: a BoxVisual in a theme color and radius.
  const flecs::entity card =
      plum::spawn(root, plum::Transform2D{.position = {40, 40}},
                  plum::LayoutContainer{.padding = glm::vec4{12}, .gap = 6, .align = plum::LayoutAlign::Stretch},
                  plum::LayoutItem{plum::SizeRule::fixed(220), plum::SizeRule::fit()},
                  plum::surface(plum::ThemeColor::Raised, plum::ThemeRadius::Window));
  plum::spawn(card, plum::TextVisual{.text = "Storage", .size = 16}, plum::Themed{.text = plum::ThemeColor::Text});
  plum::spawn(card, Caption{.text = {.text = "38 GB of 64 GB used", .size = 13}});
  const flecs::entity track =
      plum::spawn(card, plum::LayoutContainer{}, plum::LayoutItem{plum::SizeRule::grow(), plum::SizeRule::fixed(6)},
                  plum::surface(plum::ThemeColor::Field, plum::ThemeRadius::Round));
  plum::spawn(track, plum::LayoutItem{plum::SizeRule::percent(60), plum::SizeRule::fixed(6)},
              plum::surface(plum::ThemeColor::Accent, plum::ThemeRadius::Round));
  // Placed by hand inside the laid-out card (Floating + Transform2D); an empty component
  // such as plum::Floating{} is added as a tag.
  plum::spawn(card, plum::floatingAt({200, 18}), plum::BoxVisual{.size = {8, 8}},
              plum::Themed{.box = plum::ThemeColor::Accent, .radius = plum::ThemeRadius::Round});
  // guide:end
  return card;
}

flecs::entity recipeDragging(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-dragging
  const flecs::entity panel =
      plum::makeWindow(root, {.width = plum::SizeRule::fixed(240), .gap = 10, .draggable = false});
  // Drag the panel by its header. The panel is a layout root (laid out by UiSystem), so
  // layout leaves its own position alone.
  plum::makeLabel(panel, "Drag the panel by this line").set<plum::Draggable>({.target = panel});

  // A slider knob on a 200 px track: horizontal only, clamped to the track. The track is no
  // container, so layout does not place the knob (inside a container, make it Floating).
  const flecs::entity track =
      world.entity().child_of(panel)
          .set<plum::LayoutItem>({plum::SizeRule::fixed(200), plum::SizeRule::fixed(6)})
          .set<plum::BoxVisual>({.color = {0.3F, 0.32F, 0.4F, 1.0F}, .cornerRadii = glm::vec4{3}});
  const flecs::entity volume = plum::makeLabel(panel, "Volume 60 %", 0.0F, plum::ThemeColor::TextDim);
  world.entity().child_of(track)
      .set<plum::Transform2D>({.position = {120, 3}})
      .set<plum::BoxVisual>({.size = {14, 14}, .cornerRadii = glm::vec4{7}})
      .set<plum::Draggable>({.vertical = false, .min = {0, 3}, .max = {200, 3}, .threshold = 0})
      .observe<plum::DragMove>([volume](plum::DragMove& move) {
        const int percent = static_cast<int>(move.position.x / 2.0F);  // 0..200 px -> 0..100 %
        volume.ensure<plum::TextVisual>().text = "Volume " + std::to_string(percent) + " %";
      });
  // guide:end
  return panel;
}

flecs::entity recipeDragAndDrop(flecs::entity root) {
  // guide:begin recipe-drag-drop
  const flecs::entity list =
      plum::makeWindow(root, {.width = plum::SizeRule::fixed(180), .gap = 2, .title = "Drag a row"});
  for (const char* item : {"Apples", "Bread", "Cheese", "Dates"}) {
    const flecs::entity row = plum::makeButton(list, item, {.role = plum::ThemeColor::Surface});
    // Every row is both draggable and a drop target for rows. Rows are laid out: while one
    // is dragged it keeps its slot; dropped on another row it moves before or after it.
    row.set<plum::Draggable>({.dropKind = "row"}).set<plum::DropTarget>({.accepts = "row"});
    row.observe<plum::Drop>([](flecs::entity self, plum::Drop& drop) {
      if (drop.local.y < self.get<plum::LayoutRect>().size.y * 0.5F) {
        plum::placeBefore(drop.dragged, self);
      } else {
        plum::placeAfter(drop.dragged, self);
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
      plum::makeWindow(root, {.width = plum::SizeRule::fixed(260), .gap = 10, .title = "Widgets"});
  const flecs::entity status = plum::makeLabel(panel, "Change something", 0.0F, plum::ThemeColor::TextDim);
  // A slider: the entity is the track (give it a size); a knob is created for it.
  world.entity().child_of(panel)
      .set<plum::LayoutItem>({plum::SizeRule::grow(), plum::SizeRule::fixed(6)})
      .set<plum::Slider>({.value = 50, .min = 0, .max = 100, .step = 1})
      .observe<plum::ValueChanged>([status](plum::ValueChanged& changed) {
        status.ensure<plum::TextVisual>().text = "Volume " + std::to_string(static_cast<int>(changed.value));
      });
  // A dropdown selection.
  world.entity().child_of(panel)
      .set<plum::Dropdown>({.options = {"Low", "Medium", "High"}, .selected = 1})
      .observe<plum::SelectionChanged>([status](plum::SelectionChanged& chosen) {
        status.ensure<plum::TextVisual>().text = "Quality " + std::to_string(chosen.index);
      });
  // A list whose rows reorder by drag and drop.
  const flecs::entity list = world.entity().child_of(panel)
      .set<plum::LayoutContainer>({.gap = 2, .align = plum::LayoutAlign::Stretch})
      .set<plum::ReorderableChildren>({.kind = "row"});
  for (const char* item : {"First", "Second", "Third"}) {
    plum::makeButton(list, item, {.role = plum::ThemeColor::Surface});
  }
  list.observe<plum::Reordered>([status](plum::Reordered&) {
    status.ensure<plum::TextVisual>().text = "Reordered";
  });
  // A grip at the panel's bottom-right corner that resizes it (never below its content).
  world.entity().child_of(panel).set<plum::ResizeHandle>({});
  // guide:end
  return panel;
}

flecs::entity recipeTextField(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-text-field
  const flecs::entity panel = plum::makeWindow(root, {.width = plum::SizeRule::fixed(260), .gap = 8});
  const flecs::entity greeting = plum::makeLabel(panel, "What is your name?");
  const flecs::entity name =
      world.entity().child_of(panel).set<plum::TextField>({.size = 15.0F, .placeholder = "your name"});
  // The observer gets the field itself as `self`; only the greeting is captured.
  name.observe<plum::TextSubmitted>([greeting](flecs::entity self) {  // Enter
    greeting.ensure<plum::TextVisual>().text = "Hello, " + self.get<plum::TextField>().text() + "!";
  });
  // Multi-line: .multiline = true, .rows = 4
  // guide:end
  return panel;
}

flecs::entity recipeScrolling(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-scrolling
  const flecs::entity panel = plum::makeWindow(root, {.width = plum::SizeRule::fixed(200), .title = "50 rows"});
  const flecs::entity list =
      world.entity()
          .child_of(panel)
          .set<plum::LayoutContainer>({.gap = 2, .align = plum::LayoutAlign::Stretch})
          .set<plum::LayoutItem>({plum::SizeRule::grow(), plum::SizeRule::fixed(120)})
          .set<plum::ScrollContainer>({});
  for (int i = 0; i < 50; ++i) {
    world.entity().child_of(list).set<plum::TextVisual>({.text = "Row " + std::to_string(i)});
  }
  // guide:end
  return panel;
}

flecs::entity recipeFonts(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-fonts
  const flecs::entity panel = plum::makeWindow(root, {.title = "Fonts"});
  // Uses the default font from registerFontAssets():
  world.entity().child_of(panel).set<plum::TextVisual>({.text = "Inter, the default font", .size = 20});
  // A specific font by path (loaded once, shared, released with the last entity using it):
  world.entity().child_of(panel).set<plum::TextVisual>(
      {.fontPath = "fonts/NotoSansHebrew-Regular.ttf", .text = "שלום", .size = 28});
  // guide:end
  return panel;
}

flecs::entity recipeImages(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-images
  const flecs::entity panel = plum::makeWindow(root, {.title = "Images by path"});
  const flecs::entity row = world.entity().child_of(panel).set<plum::LayoutContainer>(
      {.direction = plum::LayoutDirection::Row, .gap = 12});
  world.entity().child_of(row).set<plum::ImageVisual>({.path = "images/icon-128.png", .size = {48, 48}});
  // A missing file shows a magenta/black checkerboard (and logs an error).
  world.entity().child_of(row).set<plum::ImageVisual>({.path = "images/missing.png", .size = {48, 48}});
  // guide:end
  return panel;
}

flecs::entity recipePaths(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-paths
  const flecs::entity panel = plum::makeWindow(root, {.title = "Curves and chains"});
  // A canvas: paths draw in its coordinates, from its top-left corner.
  const flecs::entity canvas = world.entity().child_of(panel).set<plum::LayoutItem>(
      {plum::SizeRule::fixed(300), plum::SizeRule::fixed(130)});
  const auto layer = [&] { return world.entity().child_of(canvas).add<plum::Floating>(); };
  const std::vector<glm::vec2> wave{{10, 110}, {40, 10}, {90, 120}, {130, 20}, {150, 70}};

  plum::Path spline;
  spline.bspline(wave);  // cubic, through the first and last point
  layer().set<plum::PathVisual>({.path = spline,
                                   .stroke = plum::Stroke{.cap = plum::LineCap::Round,
                                                            .colors = {{0, {0.36F, 0.42F, 0.95F, 1}}, {1, {0.95F, 0.4F, 0.5F, 1}}},
                                                            .widths = {{0, 2}, {0.5F, 12}, {1, 2}}}});
  plum::Path blob;
  blob.bspline(std::vector<glm::vec2>{{175, 20}, {230, 5}, {260, 50}, {215, 70}, {180, 60}}, 3, true);
  layer().set<plum::PathVisual>({.path = blob, .fill = glm::vec4{0.36F, 0.42F, 0.95F, 0.4F},
                                   .stroke = plum::Stroke{.width = 2, .color = {0.36F, 0.42F, 0.95F, 1}}});
  // A chain: links on the chords of a curve, every other one edge-on.
  plum::Path hanging;
  hanging.moveTo({170, 78}).quadTo({230, 112}, {290, 78});
  layer().set<plum::PathVisual>({.path = hanging})
      .set<plum::ChainVisual>({.imagePath = "images/chain-link.png", .alternatePath = "images/chain-link-edge.png",
                                 .size = {16, 8}, .along = {.spacing = 11, .chord = true}});
  // A rope: an image bent along a curve, repeating at its own aspect ratio.
  plum::Path rope;
  rope.moveTo({175, 118}).cubicTo({215, 104}, {250, 134}, {295, 116});
  layer().set<plum::PathVisual>({.path = rope})
      .set<plum::PathImageVisual>({.imagePath = "images/rope.png", .width = 10});
  // guide:end
  return panel;
}

flecs::entity recipeSnapping(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-snapping
  const flecs::entity panel = plum::makeWindow(root, {.title = "Wire the sockets"});
  // A canvas that clips what it holds: nodes and wire ends are all its children.
  const flecs::entity canvas = world.entity().child_of(panel)
      .set<plum::LayoutItem>({plum::SizeRule::fixed(260), plum::SizeRule::fixed(110)})
      .set<plum::BoxVisual>({.color = {0.1F, 0.11F, 0.14F, 1}})
      .set<plum::ClipsChildren>({});
  // A node: a draggable box with a socket, a SnapPoint that takes "wire" ends.
  const auto node = [&](glm::vec2 at, float socketX) {
    const flecs::entity box = world.entity().child_of(canvas).add<plum::Floating>()
        .set<plum::Transform2D>({.position = at})
        .set<plum::BoxVisual>({.size = {60, 36}, .color = {0.25F, 0.27F, 0.35F, 1}, .pivot = {0, 0},
                                 .cornerRadii = glm::vec4{6}})
        .set<plum::Draggable>({});
    return world.entity().child_of(box)
        .set<plum::Transform2D>({.position = {socketX, 18}})
        .set<plum::BoxVisual>({.size = {10, 10}, .color = {0.7F, 0.72F, 0.8F, 1}, .cornerRadii = glm::vec4{5}})
        .set<plum::SnapPoint>({.accepts = "wire", .radius = 14});
  };
  const flecs::entity out = node({12, 16}, 60);
  node({180, 58}, 0);
  // The wire's ends: dots that snap onto sockets by their centre. They stay children of
  // the canvas (never of a node), so no node's clipping cuts them.
  const auto end = [&](glm::vec2 at) {
    return world.entity().child_of(canvas).add<plum::Floating>()
        .set<plum::Transform2D>({.position = at})
        .set<plum::BoxVisual>({.size = {8, 8}, .color = {0.36F, 0.42F, 0.95F, 1}, .cornerRadii = glm::vec4{4}})
        .set<plum::Draggable>({.dropKind = "wire"});
  };
  const flecs::entity a = end({0, 0}).add<plum::SnappedTo>(out);  // starts on a socket
  const flecs::entity b = end({140, 92});                          // drag it onto the other
  // The wire runs through its ends: rebuilt whenever one moves (dragged, or carried along
  // by the node it is snapped to).
  world.entity().child_of(canvas).add<plum::Floating>().set<plum::PathThrough>(
      {.points = {a, b}, .build = [](std::span<const glm::vec2> p) {
         plum::Path path;
         path.moveTo(p[0]).cubicTo(p[0] + glm::vec2{40, 0}, p[1] - glm::vec2{40, 0}, p[1]);
         return plum::PathVisual{.path = path, .stroke = plum::Stroke{.width = 2.5F, .color = {0.36F, 0.42F, 0.95F, 1}}};
       }});
  // guide:end
  return panel;
}

flecs::entity recipeLiveLabel(flecs::entity root) {
  // guide:begin recipe-live-label
  const flecs::entity window =
      plum::makeWindow(root, {.width = plum::SizeRule::fixed(220), .layer = 2, .title = "Status"});
  plum::makeLabel(window, "Everything is fine");
  // The label's update lives with it: updateAnimations() runs it every frame.
  const flecs::entity uptime = plum::makeLabel(window, "", 0.0F, plum::ThemeColor::TextDim);
  uptime.set<plum::Animated>({[](flecs::entity e, const plum::AnimationTime& time) {
    e.ensure<plum::TextVisual>().text = "up " + std::to_string(static_cast<int>(time.seconds)) + " s";
  }});
  plum::makeButton(window, "Close").observe<plum::Click>([window](plum::Click&) {
    window.add<plum::Hidden>();
  });
  // guide:end
  return window;
}

flecs::entity recipeAnimation(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-animation
  const flecs::entity window =
      plum::makeWindow(root, {.width = plum::SizeRule::fixed(224), .gap = 8, .title = "Download"});
  const flecs::entity row = world.entity().child_of(window).set<plum::LayoutContainer>(
      {.direction = plum::LayoutDirection::Row, .gap = 8, .align = plum::LayoutAlign::Center});
  const flecs::entity more = plum::makeButton(row, "More");
  // A busy square turning at a constant rate. Animated entities are Floating: layout does
  // not place them, so what the animation writes stays.
  const flecs::entity holder = world.entity().child_of(row).set<plum::LayoutItem>(
      {plum::SizeRule::fixed(16), plum::SizeRule::fixed(16)});
  const flecs::entity spinner = world.entity().child_of(holder).add<plum::Floating>()
      .set<plum::Transform2D>({.position = {8, 8}, .rotation = 0.4F})
      .set<plum::BoxVisual>({.size = {10, 10}, .color = {0.4F, 0.6F, 1, 1}});
  plum::animate(spinner, plum::spin(4.0F));
  // A bar whose fill follows its width with a spring and fades to its new color.
  const flecs::entity track = world.entity().child_of(window)
      .set<plum::LayoutItem>({plum::SizeRule::fixed(200), plum::SizeRule::fixed(8)})
      .set<plum::BoxVisual>({})
      .set<plum::Themed>({.box = plum::ThemeColor::Field, .radius = plum::ThemeRadius::Round});
  const flecs::entity fill = world.entity().child_of(track).add<plum::Floating>()
      .set<plum::Transform2D>({})
      .set<plum::BoxVisual>({.size = {50, 8}, .color = {0.4F, 0.6F, 1, 1}, .pivot = {0, 0}})
      .set<plum::Themed>({.radius = plum::ThemeRadius::Round});
  const plum::AnimatedField size = plum::field(&plum::BoxVisual::size);
  plum::animate(fill, plum::Spring{.field = size});
  plum::animate(fill, plum::Transition{.field = plum::field(&plum::BoxVisual::color), .seconds = 0.5F});
  // The handler only sets the new values; the animations show the way there.
  more.observe<plum::Click>([fill, size, spinner](plum::Click&) {
    // Where the width is heading, not where it is on the way.
    const float width = std::min(plum::animationTarget(fill, size)->x + 50.0F, 200.0F);
    plum::BoxVisual& box = fill.ensure<plum::BoxVisual>();
    box.size.x = width;
    if (width == 200.0F) {
      box.color = {0.3F, 0.8F, 0.4F, 1};
      plum::stopAnimations(spinner);
    }
    fill.modified<plum::BoxVisual>();
  });
  // guide:end
  return window;
}

flecs::entity recipeBindings(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-bindings
  // The application's state: plain values the UI follows (copies share one value).
  const plum::State<bool> sound{true};
  const plum::State<float> volume{0.6F};

  const flecs::entity window =
      plum::makeWindow(root, {.width = plum::SizeRule::fixed(240), .title = "Audio"});
  // Two-way: the widgets show the States, and what the user changes is written back.
  const flecs::entity enabled = world.entity().child_of(window).set<plum::Checkbox>({.label = "Sound"});
  plum::bind(enabled, &plum::Checkbox::checked, sound);
  const flecs::entity slider = world.entity().child_of(window)
      .set<plum::LayoutItem>({plum::SizeRule::grow(), plum::SizeRule::fixed(6)})
      .set<plum::Slider>({});
  plum::bind(slider, &plum::Slider::value, volume);
  // Computed: they run again whenever a State they read changes.
  plum::bindShown(slider, [sound] { return sound.get(); });
  const flecs::entity status = plum::makeLabel(window, "", 0.0F, plum::ThemeColor::TextDim);
  plum::bindText(status, [sound, volume] {
    return sound.get() ? "Volume " + std::to_string(static_cast<int>(std::lround(volume.get() * 100))) + " %"
                       : std::string{"Muted"};
  });
  // Code changes only the State; the checkbox, the slider and the label follow in this frame.
  plum::makeButton(window, "Mute").observe<plum::Click>([sound](plum::Click&) { sound.set(false); });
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
  const plum::State<std::vector<Errand>> errands{std::vector<Errand>{
      {1, "Buy milk"}, {2, "Post the letter", true}, {3, "Call the plumber"}}};
  const plum::State<int> nextId{4};

  const flecs::entity window =
      plum::makeWindow(root, {.width = plum::SizeRule::fixed(260), .title = "Errands"});
  const flecs::entity field = world.entity().child_of(window).set<plum::TextField>({.placeholder = "New errand"});
  field.observe<plum::TextSubmitted>([field, errands, nextId] {
    const int id = nextId.peek();
    nextId.set(id + 1);
    errands.mutate([&](std::vector<Errand>& v) { v.push_back({id, field.get<plum::TextField>().text()}); });
    field.ensure<plum::TextField>().editor.setText("");
    field.modified<plum::TextField>();
  });

  const flecs::entity list = world.entity().child_of(window).set<plum::LayoutContainer>(
      {.direction = plum::LayoutDirection::Column, .gap = 2, .align = plum::LayoutAlign::Stretch});
  plum::bindEach(list, errands, [](const Errand& e) { return e.id; },
                   [errands](flecs::entity rows, plum::State<Errand> errand) {
    const flecs::entity row = rows.world().entity().child_of(rows).set<plum::LayoutContainer>(
        {.direction = plum::LayoutDirection::Row, .gap = 6, .align = plum::LayoutAlign::Center});
    const flecs::entity check = row.world().entity().child_of(row).set<plum::Checkbox>({})
        .set<plum::LayoutItem>({plum::SizeRule::grow(), plum::SizeRule::fit()});
    // The row shows its item...
    plum::bindWith<plum::Checkbox>(check, [errand](plum::Checkbox& c) {
      c.checked = errand.get().done;
      c.label = errand.get().title;
    });
    // ...and changes it: the change is written into the list.
    check.observe<plum::Toggled>([errand](plum::Toggled& t) {
      errand.mutate([&](Errand& e) { e.done = t.on; });
    });
    // Removing the item removes its row (after the events, so this click is safe).
    plum::makeButton(row, "\u00d7", {.padding = {6, 0, 6, 0}}).observe<plum::Click>([errands, errand](plum::Click&) {
      errands.mutate([id = errand.peek().id](std::vector<Errand>& v) {
        std::erase_if(v, [id](const Errand& e) { return e.id == id; });
      });
    });
    return row;
  });

  const flecs::entity left = plum::makeLabel(window, "", 0.0F, plum::ThemeColor::TextDim);
  plum::bindText(left, [errands] {
    return std::to_string(std::ranges::count(errands.get(), false, &Errand::done)) + " left";
  });
  // guide:end
  return window;
}

flecs::entity recipeModal(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin recipe-modal
  const flecs::entity note = plum::makeWindow(root, {.width = plum::SizeRule::fixed(300), .title = "Note"});
  const flecs::entity status = plum::makeLabel(note, "Unsaved changes");
  world.entity().child_of(note).set<plum::TextField>({.placeholder = "Blocked while the dialog is open"});

  // A decision the user has to make: nothing behind the dialog takes input until it closes.
  const flecs::entity dialog = plum::makeWindow(
      root, {.position = {40, 50}, .width = plum::SizeRule::fixed(280), .border = true});
  // Escape asks to close; outside clicks do not. Everything behind it is dimmed.
  dialog.set<plum::Modal>({.closeOnEscape = true, .dim = 0.35F});
  plum::makeLabel(dialog, "Discard changes?", 17.0F);
  plum::makeLabel(dialog, "Your edits to this note will be lost.", 0.0F, plum::ThemeColor::TextDim);
  const flecs::entity buttons = world.entity().child_of(dialog).set<plum::LayoutContainer>(
      {.direction = plum::LayoutDirection::Row, .gap = 8, .justify = plum::LayoutJustify::End});
  // The close action is the application's: both buttons and Escape remove the dialog.
  // After the events: deleting the window of the button being clicked must wait until the
  // click has been delivered (see afterEvents).
  const auto close = [status](flecs::entity window, const char* outcome) {
    status.ensure<plum::TextVisual>().text = outcome;
    plum::afterEvents(window.world(), [window] { window.destruct(); });
  };
  plum::makeButton(buttons, "Keep editing").observe<plum::Click>([dialog, close](plum::Click&) {
    close(dialog, "Still editing");
  });
  plum::makeButton(buttons, "Discard", {.role = plum::ThemeColor::Danger})
      .observe<plum::Click>([dialog, close](plum::Click&) { close(dialog, "Discarded"); });
  dialog.observe<plum::CloseRequested>([dialog, close](plum::CloseRequested&) {
    close(dialog, "Still editing");
  });
  // guide:end
  return note;
}

flecs::entity layoutGridWrap(flecs::entity root) {
  flecs::world world = root.world();
  // guide:begin layout-grid-wrap
  using plum::SizeRule;
  const flecs::entity window = plum::makeWindow(root, {.width = SizeRule::fixed(300), .gap = 10});
  // A header: the close button pushed to the end.
  const flecs::entity header =
      world.entity().child_of(window).set<plum::LayoutContainer>(
          {.direction = plum::LayoutDirection::Row, .align = plum::LayoutAlign::Center});
  plum::makeLabel(header, "New contact");
  plum::makeButton(header, "Close").set<plum::LayoutItem>({.pushToEnd = true});
  // A form: a grid with a caption column as wide as its widest caption.
  const flecs::entity form = world.entity().child_of(window).set<plum::LayoutContainer>(
      {.gap = 8, .align = plum::LayoutAlign::Center, .columns = {SizeRule::fit(), SizeRule::grow()}});
  for (const char* caption : {"Name", "E-mail"}) {
    plum::makeLabel(form, caption, 0.0F, plum::ThemeColor::TextDim);
    world.entity().child_of(form).set<plum::TextField>({.placeholder = caption}).set<plum::LayoutItem>(
        {SizeRule::grow(), SizeRule::fit()});
  }
  // Tags that wrap into lines.
  const flecs::entity tags = world.entity().child_of(window).set<plum::LayoutContainer>(
      {.direction = plum::LayoutDirection::Row, .gap = 6, .wrap = true});
  for (const char* tag : {"family", "work", "sports club", "neighbours", "book club", "school"}) {
    plum::makeButton(tags, tag, {.padding = {8, 2, 8, 2}, .radius = plum::ThemeRadius::Round});
  }
  // Bars of 30 % and 70 % of the window's inner width.
  const flecs::entity bars = world.entity().child_of(window).set<plum::LayoutContainer>(
      {.direction = plum::LayoutDirection::Row});
  for (const auto& [share, role] : {std::pair{30.0F, plum::ThemeColor::Accent}, std::pair{70.0F, plum::ThemeColor::Raised}}) {
    world.entity().child_of(bars)
        .set<plum::LayoutItem>({SizeRule::percent(share), SizeRule::fixed(8)})
        .set<plum::BoxVisual>({})
        .set<plum::Themed>({.box = role});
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
      {.name = "recipe-spawn", .title = "A storage card composed with spawn and bundles", .build = recipeSpawn},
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

}  // namespace plum::guide
