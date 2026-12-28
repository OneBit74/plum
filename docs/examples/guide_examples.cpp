// SPDX-License-Identifier: MIT-0
#include "guide_examples.hpp"
#include "guide_shaders.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cmath>
#include <cstdio>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "plum/ecs/after_events.hpp"
#include "plum/core/file.hpp"
#include "plum/core/state.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/links.hpp"
#include "plum/ecs/list_view.hpp"
#include "plum/ecs/selection.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/table_view.hpp"
#include "plum/ecs/template_groups.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/themes.hpp"
#include "plum/ecs/widgets.hpp"

// Only the marked parts appear in the guide; keep them self-explaining. Every example may
// use `world` and `root` (the scene root it builds under).

namespace plum::guide {
namespace {

// --- Component reference ---

flecs::entity buttons(flecs::entity root) {
  // guide:begin buttons
  const flecs::entity window = plum::makeWindow(root, {.title = "Buttons"});
  const flecs::entity row = plum::spawn(window, plum::rowLayout());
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
  // guide:begin form
  const flecs::entity window =
      plum::makeWindow(root, {.width = plum::SizeRule::fixed(300), .gap = 8, .title = "Profile"});
  plum::spawn(window, plum::TextField{.text = "Ada Lovelace", .placeholder = "Name"});
  plum::spawn(window, plum::TextField{.placeholder = "Password", .password = true});
  plum::spawn(window,
              plum::TextField{.placeholder = "About you (several lines)", .multiline = true, .rows = 3});
  plum::spawn(window, plum::Checkbox{.checked = true, .label = "Remember me"});
  plum::makeButton(window, "Sign in", {.role = plum::ThemeColor::Accent});
  // guide:end
  return window;
}

flecs::entity choices(flecs::entity root) {
  // guide:begin choices
  const flecs::entity window = plum::makeWindow(root, {.gap = 10, .title = "Settings"});
  plum::spawn(window, plum::Checkbox{.checked = true, .label = "Sound"});
  plum::spawn(window, plum::Checkbox{.label = "Music"});
  plum::spawn(window, plum::ToggleSwitch{.on = true, .label = "Vsync"});
  plum::spawn(window, plum::ToggleSwitch{.label = "Fullscreen"});
  plum::spawn(
      window,
      plum::RadioGroup{.options = {"Low", "Medium", "High"}, .selected = 1, .direction = plum::LayoutDirection::Row});
  // guide:end
  return window;
}

flecs::entity treeView(flecs::entity root) {
  // guide:begin tree-view
  const flecs::entity window = plum::makeWindow(root, {.width = plum::SizeRule::fixed(240), .title = "Project"});
  const flecs::entity scroll = plum::spawn(
      window,
      plum::ScrollContainer{},
      plum::LayoutContainer{.direction = plum::LayoutDirection::Column, .align = plum::LayoutAlign::Stretch},
      plum::LayoutItem{plum::SizeRule::grow(), plum::SizeRule::fixed(150)});
  // Items depth first; each one's key identifies it (a database id, an entity id...).
  const flecs::entity tree = plum::spawn(scroll,
                                         plum::TreeView{.items = {{.key = 1, .label = "src"},
                                                                  {.key = 2, .label = "main.cpp", .depth = 1},
                                                                  {.key = 3, .label = "ui", .depth = 1},
                                                                  {.key = 4, .label = "button.cpp", .depth = 2},
                                                                  {.key = 5, .label = "tree.cpp", .depth = 2},
                                                                  {.key = 6, .label = "assets", .hasChildren = true},
                                                                  {.key = 7, .label = "README.md"}},
                                                        .expanded = {1, 3},
                                                        .selected = 4});
  const plum::State<std::string> chosen{"button.cpp"};
  plum::bindText(plum::makeLabel(window, "", 0.0F, plum::ThemeColor::TextDim), [chosen] { return chosen.get(); });
  tree.observe<plum::TreeSelectionChanged>([chosen](flecs::entity self, plum::TreeSelectionChanged& changed) {
    const std::vector<plum::TreeItem>& items = self.get<plum::TreeView>().items;
    chosen.set(std::ranges::find(items, changed.key, &plum::TreeItem::key)->label);
  });
  // "assets" has no items below it yet (hasChildren shows its arrow): they are added the
  // first time it opens.
  tree.observe<plum::TreeToggled>([](flecs::entity self, plum::TreeToggled& opened) {
    plum::TreeView& view = self.ensure<plum::TreeView>();
    const auto assets = std::ranges::find(view.items, std::uint64_t{6}, &plum::TreeItem::key);
    if (opened.key == 6 && opened.expanded && (assets + 1 == view.items.end() || (assets + 1)->depth == 0)) {
      view.items.insert(assets + 1, {{.key = 8, .label = "icon.png", .depth = 1}, {.key = 9, .label = "font.ttf", .depth = 1}});
      self.modified<plum::TreeView>();
    }
  });
  // guide:end
  return window;
}

flecs::entity tabsNumbersProgress(flecs::entity root) {
  // guide:begin tabs-number-progress
  const flecs::entity window =
      plum::makeWindow(root, {.width = plum::SizeRule::fixed(300), .title = "Export"});
  const flecs::entity tabs =
      plum::spawn(window, plum::Tabs{.labels = {"Image", "Video", "Audio"}});
  // The pages: the Tabs entity's other children, one shown at a time.
  const flecs::entity image = plum::spawn(
      tabs,
      plum::LayoutContainer{.direction = plum::LayoutDirection::Column, .gap = 8, .align = plum::LayoutAlign::Stretch});
  plum::makeLabel(tabs, "Video settings");  // page 2
  plum::makeLabel(tabs, "Audio settings");  // page 3
  const flecs::entity quality = plum::spawn(image, plum::rowLayout(10));
  plum::makeLabel(quality, "Quality").set<plum::LayoutItem>({plum::SizeRule::grow()});
  plum::spawn(quality, plum::NumberField{.value = 85, .min = 1, .max = 100});
  plum::makeLabel(image, "Exporting 3 of 8", 0.0F, plum::ThemeColor::TextDim);
  plum::spawn(image, plum::ProgressBar{.value = 0.4F});
  // guide:end
  return window;
}

flecs::entity verticalTabs(flecs::entity root) {
  // guide:begin tabs-vertical
  const flecs::entity window = plum::makeWindow(root, {.title = "Preferences"});
  const flecs::entity tabs = plum::spawn(
      window,
      plum::Tabs{.labels = {"General", "Appearance", "Shortcuts"}, .selected = 1, .vertical = true});
  plum::makeLabel(tabs, "General settings");
  const flecs::entity appearance = plum::spawn(
      tabs,
      plum::LayoutContainer{.direction = plum::LayoutDirection::Column, .gap = 8});
  plum::spawn(appearance, plum::ToggleSwitch{.on = true, .label = "Dark theme"});
  plum::spawn(appearance, plum::Checkbox{.label = "Reduce motion"});
  plum::makeLabel(tabs, "Keyboard shortcuts");
  // guide:end
  return window;
}

flecs::entity editableTabs(flecs::entity root) {
  // guide:begin tabs-editable
  const flecs::entity window = plum::makeWindow(root, {.width = plum::SizeRule::fixed(340), .title = "Editor"});
  const flecs::entity tabs = plum::spawn(
      window,
      plum::Tabs{.labels = {"main.cpp", "scene.cpp", "notes.md"}, .closable = true, .reorderable = true});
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

struct City {
  std::string name{};
  std::string country{};
  int people{0};  // thousands
  int founded{0};
  friend bool operator==(const City&, const City&) = default;
};

flecs::entity tableColumns(flecs::entity root) {
  // guide:begin table-columns
  const plum::State<std::vector<City>> cities{{{"Lisbon", "Portugal", 546, -1200},
                                               {"Prague", "Czechia", 1357, 870},
                                               {"Tallinn", "Estonia", 461, 1219},
                                               {"Valencia", "Spain", 808, -138}}};
  const flecs::entity table = plum::spawn(
      root,
      plum::TableView{.columns = {{.title = "City", .width = plum::SizeRule::fixed(90)},
                                  {.title = "Country", .width = plum::SizeRule::fixed(110)},
                                  {.title = "Thousands", .width = plum::SizeRule::fixed(100), .align = plum::LayoutJustify::End},
                                  {.title = "Founded", .width = plum::SizeRule::fixed(100), .align = plum::LayoutJustify::End}},
                      .selection = {.mode = plum::SelectionMode::Single, .keys = {plum::itemKey("Prague")}},
                      .reorderable = true,   // drag a header, or Alt+Left and Alt+Right in it
                      .frozenColumns = 1},   // the city stays while the rest scrolls sideways
      plum::LayoutItem{plum::SizeRule::fixed(300), plum::SizeRule::fixed(150)},
      plum::surface(plum::ThemeColor::Field, plum::ThemeRadius::Control));
  plum::bindTable(
      table, cities, &City::name, &City::name, &City::country,
      [](const City& c) { return std::to_string(c.people); },
      [](const City& c) { return std::to_string(c.founded); });
  // guide:end
  // For the picture: scrolled to the right.
  plum::afterEvents(root.world(), [table] {
    if (const flecs::entity last = plum::tableHeader(table, 3); last.is_valid()) {
      plum::scrollIntoView(last);
    }
  });
  return table;
}

struct Stock {
  int id{0};
  std::string item{};
  int count{0};
  friend bool operator==(const Stock&, const Stock&) = default;
};

flecs::entity tableEditing(flecs::entity root) {
  // guide:begin table-editing
  const plum::State<std::vector<Stock>> shelf{{{1, "Apples", 120}, {2, "Pears", 80}, {3, "Plums", 45}}};
  const flecs::entity table = plum::spawn(
      root,
      plum::TableView{.columns = {{.title = "Item"},
                                  {.title = "Count", .width = plum::SizeRule::fixed(90), .align = plum::LayoutJustify::End}},
                      .selection = {.mode = plum::SelectionMode::Single},
                      .cellCursor = true},  // the keyboard goes from cell to cell
      plum::LayoutItem{plum::SizeRule::fixed(300), plum::SizeRule::fixed(150)},
      plum::surface(plum::ThemeColor::Field, plum::ThemeRadius::Control));
  plum::bindTable(
      table, shelf, &Stock::id,
      plum::editable(&Stock::item),  // any text will do
      plum::editable([](const Stock& s) { return std::to_string(s.count); },
                     [](Stock& s, const std::string& typed) -> std::string {
                       const char* end = typed.data() + typed.size();
                       const auto [rest, failed] = std::from_chars(typed.data(), end, s.count);
                       return failed == std::errc{} && rest == end ? "" : "A whole number, please";
                     }));
  // guide:end
  // For the picture: a count is edited.
  plum::afterEvents(root.world(), [table] { plum::editTableCell(table, 2, 1); });
  return table;
}

struct Remark {
  int id{0};
  std::string by{};
  std::string text{};
  friend bool operator==(const Remark&, const Remark&) = default;
};

flecs::entity tableRows(flecs::entity root) {
  // guide:begin table-rows
  const plum::State<std::vector<Remark>> remarks{{{1, "Ada", "Looks good."},
                                                  {2, "Grace", "The second page needs a shorter title: it wraps on small screens."},
                                                  {3, "Barbara", "Agreed, and the picture could go."}}};
  const flecs::entity table = plum::spawn(
      root,
      plum::TableView{.columns = {{.title = "By", .width = plum::SizeRule::fit()},  // as wide as the longest name
                                  {.title = "Remark"}},                             // the rest, and wraps
                      .selection = {.mode = plum::SelectionMode::Single},
                      .fitRows = true},  // each row as high as its texts
      plum::LayoutItem{plum::SizeRule::fixed(300), plum::SizeRule::fixed(170)},
      plum::surface(plum::ThemeColor::Field, plum::ThemeRadius::Control));
  plum::bindTable(table, remarks, &Remark::id, &Remark::by, &Remark::text);
  // guide:end
  return table;
}

flecs::entity contextMenu(flecs::entity root) {
  const flecs::world world = root.world();
  // guide:begin context-menu
  const flecs::entity window = plum::makeWindow(root, {.width = plum::SizeRule::fixed(220), .title = "Files"});
  const flecs::entity row = plum::makeButton(window, "report.pdf",
                                             {.role = plum::ThemeColor::Surface, .justify = plum::LayoutJustify::Start});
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
  row.ensure<plum::ContextMenuState>().submenus = {{.item = 1, .highlighted = 1}};
  row.ensure<plum::ContextMenuState>().highlighted = 1;
  (void)world;
  return window;
}

flecs::entity sliderAndDropdown(flecs::entity root) {
  // guide:begin slider-dropdown
  const flecs::entity window =
      plum::makeWindow(root, {.width = plum::SizeRule::fixed(260), .gap = 10, .title = "Audio"});
  plum::spawn(window,
              plum::LayoutItem{plum::SizeRule::grow(), plum::SizeRule::fixed(6)},
              plum::Slider{.value = 70, .min = 0, .max = 100});
  plum::spawn(window, plum::Dropdown{.options = {"Speakers", "Headphones", "HDMI"}, .selected = 1},
              plum::DropdownState{.open = true});
  // guide:end
  return window;
}

flecs::entity colorPicker(flecs::entity root) {
  const flecs::world world = root.world();
  // guide:begin color-picker
  const flecs::entity window = plum::makeWindow(root, {.title = "Accent color"});
  plum::spawn(window, plum::ColorPicker{.color = {0.36F, 0.42F, 0.95F, 1.0F}})
      .observe<plum::ColorChanged>([](flecs::entity self, plum::ColorChanged& changed) {
        plum::Theme theme = plum::themeOf(self.world());  // the picked color becomes the accent
        theme.set(plum::ThemeColor::Accent, changed.color);
        self.world().set<plum::Theme>(theme);
      });
  // guide:end
  return window;
}

flecs::entity shapes(flecs::entity root) {
  // guide:begin shapes
  // A layout root of its own: its LayoutItem (fit) sizes it to its content.
  const flecs::entity row = plum::spawn(root,
                                        plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 16},
                                        plum::LayoutItem{});
  // A 90 x 60 cell in the row, with the given visuals.
  const auto shape = [&](auto&&... visuals) {
    return plum::spawn(row, plum::LayoutItem{plum::SizeRule::fixed(90), plum::SizeRule::fixed(60)}, visuals...);
  };
  const glm::vec4 blue{0.36F, 0.42F, 0.95F, 1.0F};
  shape(plum::BoxVisual{.color = blue, .cornerRadii = glm::vec4{12}});                // rounded
  shape(plum::BoxVisual{.color = blue, .cornerRadii = {24, 0, 24, 0}});               // two corners
  shape(plum::BorderVisual{.width = 3, .color = blue, .cornerRadii = glm::vec4{8}});  // outline
  shape(plum::GradientVisual{.from = blue, .to = {0.9F, 0.4F, 0.6F, 1.0F}, .cornerRadii = glm::vec4{8}});  // gradient
  shape(plum::BoxVisual{.color = blue, .cornerRadii = glm::vec4{30}});                // pill
  shape(plum::BoxVisual{.color = {0.95F, 0.95F, 0.97F, 1.0F}, .cornerRadii = glm::vec4{10}},
        plum::ShadowVisual{.offset = {0, 6}, .blur = 18, .color = glm::vec4{0, 0, 0, 0.8F}});  // shadow
  // guide:end
  return row;
}

flecs::entity lightTheme(flecs::entity root) {
  const flecs::world world = root.world();
  // guide:begin light-theme
  world.set<plum::Theme>(plum::Theme::light());
  const flecs::entity window =
      plum::makeWindow(root, {.width = plum::SizeRule::fixed(260), .gap = 8, .title = "Light theme"});
  plum::spawn(window, plum::TextField{.placeholder = "Search"});
  plum::spawn(window, plum::ToggleSwitch{.on = true, .label = "Notifications"});
  plum::makeButton(window, "Apply", {.role = plum::ThemeColor::Accent});
  // guide:end
  return window;
}

flecs::entity scrollList(flecs::entity root) {
  // guide:begin scroll-list
  const flecs::entity window = plum::makeWindow(root, {.width = plum::SizeRule::fixed(200), .title = "Files"});
  const flecs::entity list =
      plum::spawn(window,
                  plum::LayoutContainer{.gap = 2, .align = plum::LayoutAlign::Stretch},
                  plum::LayoutItem{plum::SizeRule::grow(), plum::SizeRule::fixed(140)},
                  plum::ScrollContainer{},
                  plum::ReorderableChildren{});  // rows reorder by drag and drop
  for (int i = 1; i <= 20; ++i) {
    plum::makeButton(list, "file-" + std::to_string(i) + ".txt",
                     {.role = i % 2 == 0 ? plum::ThemeColor::Raised : plum::ThemeColor::Surface,
                      .textSize = 14,
                      .padding = {8, 4, 8, 4},
                      .justify = plum::LayoutJustify::Start});
  }
  // guide:end
  return window;
}

// --- Recipes ---

flecs::entity recipeButton(flecs::entity root) {
  // guide:begin recipe-button
  const flecs::entity parent = plum::makeWindow(root, {.align = plum::LayoutAlign::Start, .title = "Two buttons"});
  // By hand, in your own color: a row container with a box, and a text child (both are laid
  // out, and get a Transform2D, without saying so).
  const flecs::entity button =
      plum::spawn(parent,
                  plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .padding = {14, 6, 14, 6}},
                  plum::BoxVisual{.color = {0.36F, 0.42F, 0.95F, 1.0F}, .cornerRadii = glm::vec4{6}},
                  plum::Interactive{},
                  plum::Focusable{});
  plum::spawn(button, plum::TextVisual{.text = "OK", .size = 16.0F});
  button.observe<plum::Click>([](plum::Click&) { /* clicked, by mouse or keyboard */ });

  // The same with the building block, in theme colors with hover and press feedback:
  const flecs::entity cancel = plum::makeButton(parent, "Cancel", {.textSize = 16.0F});
  cancel.observe<plum::Click>([](plum::Click&) { /* ... */ });
  // guide:end
  return parent;
}

flecs::entity recipeTheming(flecs::entity root) {
  const flecs::world world = root.world();
  // guide:begin recipe-theming
  // Panels and labels take their colors from the theme...
  const flecs::entity panel =
      plum::spawn(root,
                  plum::LayoutContainer{.padding = glm::vec4{12}, .gap = 8},
                  plum::LayoutItem{},
                  plum::BoxVisual{},
                  plum::BorderVisual{.width = 1},
                  plum::Themed{.box = plum::ThemeColor::Window, .border = plum::ThemeColor::Border});
  plum::spawn(panel, plum::TextVisual{.text = "Our brand", .size = 18}, plum::Themed{.text = plum::ThemeColor::Text});
  plum::makeButton(panel, "Buy now", {.role = plum::ThemeColor::Accent});
  // ...so a new theme restyles them (and the widgets) in the next frame.
  plum::Theme brand = plum::Theme::dark();  // or plum::Theme::light()
  brand.set(plum::ThemeColor::Accent, {0.9F, 0.4F, 0.1F, 1.0F});
  world.set<plum::Theme>(brand);
  // guide:end
  return panel;
}

flecs::entity recipePanel(flecs::entity root) {
  // guide:begin recipe-panel
  const flecs::entity panel =
      plum::spawn(root,
                  plum::Transform2D{.position = {40, 40}},  // the panel itself is placed by hand
                  plum::LayoutContainer{.padding = glm::vec4{12}, .gap = 8, .align = plum::LayoutAlign::Stretch},
                  plum::LayoutItem{plum::SizeRule::fixed(300), plum::SizeRule::fit()},
                  plum::BoxVisual{.color = {0.22F, 0.24F, 0.32F, 1.0F}, .cornerRadii = glm::vec4{8}});
  // A row: label on the left, value pushed to the right (pushToEnd). Children of a
  // container are laid out by default; LayoutItem only where the sizing differs.
  const flecs::entity row =
      plum::spawn(panel, plum::LayoutContainer{.direction = plum::LayoutDirection::Row});
  plum::spawn(row, plum::TextVisual{.text = "Volume"});
  plum::spawn(row, plum::TextVisual{.text = "80 %"}, plum::LayoutItem{.pushToEnd = true});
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
  // guide:begin recipe-dragging
  const flecs::entity panel =
      plum::makeWindow(root, {.width = plum::SizeRule::fixed(240), .gap = 10, .draggable = false});
  // Drag the panel by its header. The panel is a layout root (laid out by UiSystem), so
  // layout leaves its own position alone.
  plum::makeLabel(panel, "Drag the panel by this line").set<plum::Draggable>({.target = panel});

  // A slider knob on a 200 px track: horizontal only, clamped to the track. The track is no
  // container, so layout does not place the knob (inside a container, make it Floating).
  const flecs::entity track =
      plum::spawn(panel,
                  plum::LayoutItem{plum::SizeRule::fixed(200), plum::SizeRule::fixed(6)},
                  plum::BoxVisual{.color = {0.3F, 0.32F, 0.4F, 1.0F}, .cornerRadii = glm::vec4{3}});
  const flecs::entity volume = plum::makeLabel(panel, "Volume 60 %", 0.0F, plum::ThemeColor::TextDim);
  plum::spawn(track,
              plum::Transform2D{.position = {120, 3}},
              plum::BoxVisual{.size = {14, 14}, .cornerRadii = glm::vec4{7}},
              plum::Draggable{.vertical = false, .min = {0, 3}, .max = {200, 3}, .threshold = 0})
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
    const flecs::entity row = plum::makeButton(
        list, item, {.role = plum::ThemeColor::Surface, .justify = plum::LayoutJustify::Start});
    // Every row is both draggable and a drop target for rows. Rows are laid out: while one
    // is dragged it keeps its slot; dropped on another row it moves before or after it.
    plum::compose(row, plum::Draggable{.dropKind = "row"}, plum::DropTarget{.accepts = "row"});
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
  // guide:begin recipe-widgets
  const flecs::entity panel =
      plum::makeWindow(root, {.width = plum::SizeRule::fixed(260), .gap = 10, .title = "Widgets"});
  const flecs::entity status = plum::makeLabel(panel, "Change something", 0.0F, plum::ThemeColor::TextDim);
  // A slider: the entity is the track (give it a size); a knob is created for it.
  plum::spawn(panel,
              plum::LayoutItem{plum::SizeRule::grow(), plum::SizeRule::fixed(6)},
              plum::Slider{.value = 50, .min = 0, .max = 100, .step = 1})
      .observe<plum::ValueChanged>([status](plum::ValueChanged& changed) {
        status.ensure<plum::TextVisual>().text = "Volume " + std::to_string(static_cast<int>(changed.value));
      });
  // A dropdown selection.
  plum::spawn(panel, plum::Dropdown{.options = {"Low", "Medium", "High"}, .selected = 1})
      .observe<plum::SelectionChanged>([status](plum::SelectionChanged& chosen) {
        status.ensure<plum::TextVisual>().text = "Quality " + std::to_string(chosen.index);
      });
  // A list whose rows reorder by drag and drop.
  const flecs::entity list = plum::spawn(panel,
                                         plum::LayoutContainer{.gap = 2, .align = plum::LayoutAlign::Stretch},
                                         plum::ReorderableChildren{.kind = "row"});
  for (const char* item : {"First", "Second", "Third"}) {
    plum::makeButton(list, item, {.role = plum::ThemeColor::Surface, .justify = plum::LayoutJustify::Start});
  }
  list.observe<plum::Reordered>([status](plum::Reordered&) {
    status.ensure<plum::TextVisual>().text = "Reordered";
  });
  // A grip at the panel's bottom-right corner that resizes it (never below its content).
  plum::spawn(panel, plum::ResizeHandle{});
  // guide:end
  return panel;
}

flecs::entity recipeTextField(flecs::entity root) {
  // guide:begin recipe-text-field
  const flecs::entity panel = plum::makeWindow(root, {.width = plum::SizeRule::fixed(260), .gap = 8});
  const flecs::entity greeting = plum::makeLabel(panel, "What is your name?");
  const flecs::entity name =
      plum::spawn(panel, plum::TextField{.placeholder = "your name"});
  // The observer gets the field itself as `self`; only the greeting is captured.
  name.observe<plum::TextSubmitted>([greeting](flecs::entity self) {  // Enter
    greeting.ensure<plum::TextVisual>().text = "Hello, " + self.get<plum::TextField>().text + "!";
  });
  // Multi-line: .multiline = true, .rows = 4
  // guide:end
  return panel;
}

flecs::entity recipeCode(flecs::entity root) {
  // guide:begin recipe-code
  const flecs::entity panel = plum::makeWindow(root, {.title = "Code to copy"});
  plum::spawn(panel, plum::TextField{
                         .text = "int main() {\n  return 0;  // done\n}",
                         .fontPath = "fonts/JetBrainsMonoNL-Regular.ttf",
                         .multiline = true,
                         .readOnly = true,
      // Bytes of the text, [begin, end): two keywords and the comment.
                         .spans = {{.begin = 0, .end = 3, .role = plum::ThemeColor::Accent},
                                   {.begin = 15, .end = 21, .role = plum::ThemeColor::Accent},
                                   {.begin = 26, .end = 33, .role = plum::ThemeColor::TextDim}}});
  // guide:end
  return panel;
}

flecs::entity recipeScrolling(flecs::entity root) {
  // guide:begin recipe-scrolling
  const flecs::entity panel = plum::makeWindow(root, {.width = plum::SizeRule::fixed(200), .title = "50 rows"});
  const flecs::entity list =
      plum::spawn(panel,
                  plum::LayoutContainer{.gap = 2, .align = plum::LayoutAlign::Stretch},
                  plum::LayoutItem{plum::SizeRule::grow(), plum::SizeRule::fixed(120)},
                  plum::ScrollContainer{});
  for (int i = 0; i < 50; ++i) {
    plum::spawn(list, plum::TextVisual{.text = "Row " + std::to_string(i)});
  }
  // guide:end
  return panel;
}

flecs::entity recipeFonts(flecs::entity root) {
  // guide:begin recipe-fonts
  const flecs::entity panel = plum::makeWindow(root, {.title = "Fonts"});
  // Uses the default font from registerFontAssets():
  plum::spawn(panel, plum::TextVisual{.text = "Inter, the default font", .size = 20});
  // A specific font by path (loaded once, shared, released with the last entity using it):
  plum::spawn(panel, plum::TextVisual{.fontPath = "fonts/NotoSansHebrew-Regular.ttf", .text = "שלום", .size = 28});
  // guide:end
  return panel;
}

flecs::entity recipeLinks(flecs::entity root) {
  // guide:begin recipe-links
  const flecs::entity panel = plum::makeWindow(root, {.title = "Styled text and links"});
  // Spans are bytes of the text, [begin, end).
  plum::spawn(panel, plum::TextVisual{
                         .text = "Save writes the file. Read the manual or see the shortcuts.",
                         .size = 16,
                         .spans = {{.begin = 0, .end = 4, .role = plum::ThemeColor::Danger},
                                   plum::linkSpan(31, 37, "https://example.com/manual"),
                                   plum::linkSpan(45, 58, "app:shortcuts")}});
  const flecs::entity status = plum::makeLabel(panel, "No link used yet");
  // The program's own links: taken here. The others open in the browser.
  panel.observe<plum::LinkOpened>([status](plum::LinkOpened& link) {
    if (link.url == "app:shortcuts") {
      link.handled = true;
      status.ensure<plum::TextVisual>().text = "Ctrl+S saves";
    }
  });
  // guide:end
  return panel;
}

flecs::entity recipeImages(flecs::entity root) {
  // guide:begin recipe-images
  const flecs::entity panel = plum::makeWindow(root, {.title = "Images by path"});
  const flecs::entity row = plum::spawn(panel,
                                        plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 12});
  plum::spawn(row, plum::ImageVisual{.path = "images/icon-128.png", .size = {48, 48}});
  // A missing file shows a magenta/black checkerboard (and logs an error).
  plum::spawn(row, plum::ImageVisual{.path = "images/missing.png", .size = {48, 48}});
  // Without a size: its own, 48 x 48 logical pixels. On a fine screen density@2x.png is drawn,
  // which has 96 x 96.
  plum::spawn(row, plum::ImageVisual{.path = "images/density.png"});
  // Radii of half its size make a square image a circle.
  plum::spawn(row, plum::ImageVisual{.path = "images/portrait.png", .size = {48, 48}, .cornerRadii = plum::CornerRadii{24}});
  // A frame of any size from one small image: its borders (left, top, right, bottom, 11 pixels
  // here) keep their size, the middle stretches.
  const flecs::entity frame = plum::spawn(panel,
                                          plum::LayoutContainer{.padding = {16, 16, 16, 16}},
                                          plum::ImageVisual{.path = "images/frame.png", .slices = {11, 11, 11, 11}});
  // Images draw over text of the same z, so the text goes in front.
  plum::spawn(frame, plum::TextVisual{.text = "Engine room", .size = 16.0F}, plum::DrawOrder{.z = 1});
  // A patterned one: its diamonds and dots repeat instead, in whole copies.
  const flecs::entity quilt = plum::spawn(panel,
                                          plum::LayoutContainer{.padding = {20, 14, 20, 14}},
                                          plum::ImageVisual{.path = "images/quilt.png", .slices = {8, 8, 8, 8}, .repeatX = plum::ImageRepeat::Round, .repeatY = plum::ImageRepeat::Round});
  plum::spawn(quilt, plum::TextVisual{.text = "Sewing room", .size = 16.0F}, plum::DrawOrder{.z = 1});
  // guide:end
  return panel;
}

flecs::entity recipeMaterials(flecs::entity root) {
  // guide:begin recipe-materials
  const flecs::entity panel = plum::makeWindow(root, {.width = plum::SizeRule::fixed(220), .title = "Batteries"});
  // Both bars have the same shader, and with it one draw call; their parameters differ.
  const auto bar = [&](float charge, float light, glm::vec4 color) {
    return plum::spawn(panel,
                       plum::LayoutItem{plum::SizeRule::grow(), plum::SizeRule::fixed(16)},
                       plum::MaterialVisual{.material = "charge", .p0 = {charge, light, 0, 0}, .p1 = color},
                       plum::Themed{.box = plum::ThemeColor::Field, .radius = plum::ThemeRadius::Round});
  };
  bar(0.3F, 0, {0.85F, 0.35F, 0.3F, 1});
  const flecs::entity charging = bar(0.7F, 0.5F, {0.25F, 0.7F, 0.45F, 1});
  // A changed parameter shows with the next frame.
  plum::makeButton(panel, "Charge").observe<plum::Click>([charging](plum::Click&) {
    plum::MaterialVisual& material = charging.ensure<plum::MaterialVisual>();
    material.p0.x = std::min(material.p0.x + 0.1F, 1.0F);
    charging.modified<plum::MaterialVisual>();
  });
  // guide:end
  return panel;
}

flecs::entity recipePaths(flecs::entity root) {
  // guide:begin recipe-paths
  const flecs::entity panel = plum::makeWindow(root, {.title = "Curves and chains"});
  // A canvas: paths draw in its coordinates, from its top-left corner.
  const flecs::entity canvas = plum::spawn(panel,
                                           plum::LayoutItem{plum::SizeRule::fixed(300), plum::SizeRule::fixed(130)});
  // A layer of the canvas, not laid out (Floating), with the given path visuals.
  const auto layer = [&](auto&&... visuals) { return plum::spawn(canvas, plum::Floating{}, visuals...); };
  const std::vector<glm::vec2> wave{{10, 110}, {40, 10}, {90, 120}, {130, 20}, {150, 70}};

  plum::Path spline;
  spline.bspline(wave);  // cubic, through the first and last point
  layer(plum::PathVisual{.path = spline,
                         .stroke = plum::Stroke{.cap = plum::LineCap::Round,
                                                .colors = {{0, {0.36F, 0.42F, 0.95F, 1}}, {1, {0.95F, 0.4F, 0.5F, 1}}},
                                                .widths = {{0, 2}, {0.5F, 12}, {1, 2}}}});
  plum::Path blob;
  blob.bspline(std::vector<glm::vec2>{{175, 20}, {230, 5}, {260, 50}, {215, 70}, {180, 60}}, 3, true);
  layer(plum::PathVisual{.path = blob, .fill = glm::vec4{0.36F, 0.42F, 0.95F, 0.4F},
                         .stroke = plum::Stroke{.width = 2, .color = {0.36F, 0.42F, 0.95F, 1}}});
  // A chain: links on the chords of a curve, every other one edge-on.
  plum::Path hanging;
  hanging.moveTo({170, 78}).quadTo({230, 112}, {290, 78});
  layer(plum::PathVisual{.path = hanging},
        plum::ChainVisual{.imagePath = "images/chain-link.png", .alternatePath = "images/chain-link-edge.png",
                          .size = {16, 8}, .along = {.spacing = 11, .chord = true}});
  // A rope: an image bent along a curve, repeating at its own aspect ratio.
  plum::Path rope;
  rope.moveTo({175, 118}).cubicTo({215, 104}, {250, 134}, {295, 116});
  layer(plum::PathVisual{.path = rope}, plum::PathImageVisual{.imagePath = "images/rope.png", .width = 10});
  // guide:end
  return panel;
}

flecs::entity recipeSnapping(flecs::entity root) {
  // guide:begin recipe-snapping
  const flecs::entity panel = plum::makeWindow(root, {.title = "Wire the sockets"});
  // A canvas that clips what it holds: nodes and wire ends are all its children.
  const flecs::entity canvas = plum::spawn(panel,
                                           plum::LayoutItem{plum::SizeRule::fixed(260), plum::SizeRule::fixed(110)},
                                           plum::BoxVisual{.color = {0.1F, 0.11F, 0.14F, 1}},
                                           plum::ClipsChildren{});
  // A node: a draggable box with a socket, a SnapPoint that takes "wire" ends.
  const auto node = [&](glm::vec2 at, float socketX) {
    const flecs::entity box = plum::spawn(
        canvas,
        plum::floatingAt(at),
        plum::BoxVisual{.size = {60, 36}, .color = {0.25F, 0.27F, 0.35F, 1}, .pivot = {0, 0},
                        .cornerRadii = glm::vec4{6}},
        plum::Draggable{});
    return plum::spawn(box,
                       plum::Transform2D{.position = {socketX, 18}},
                       plum::BoxVisual{.size = {10, 10}, .color = {0.7F, 0.72F, 0.8F, 1}, .cornerRadii = glm::vec4{5}},
                       plum::SnapPoint{.accepts = "wire", .radius = 14});
  };
  const flecs::entity out = node({12, 16}, 60);
  node({180, 58}, 0);
  // The wire's ends: dots that snap onto sockets by their centre. They stay children of
  // the canvas (never of a node), so no node's clipping cuts them.
  const auto end = [&](glm::vec2 at) {
    return plum::spawn(canvas,
                       plum::floatingAt(at),
                       plum::BoxVisual{.size = {8, 8}, .color = {0.36F, 0.42F, 0.95F, 1}, .cornerRadii = glm::vec4{4}},
                       plum::Draggable{.dropKind = "wire"});
  };
  const flecs::entity a = end({0, 0}).add<plum::SnappedTo>(out);  // starts on a socket
  const flecs::entity b = end({140, 92});                          // drag it onto the other
  // The wire runs through its ends: rebuilt whenever one moves (dragged, or carried along
  // by the node it is snapped to).
  plum::spawn(
      canvas,
      plum::Floating{},
      plum::PathThrough{.points = {a, b}, .build = [](std::span<const glm::vec2> p) {
                          plum::Path path;
                          path.moveTo(p[0]).cubicTo(p[0] + glm::vec2{40, 0}, p[1] - glm::vec2{40, 0}, p[1]);
                          return plum::PathVisual{
                              .path = path, .stroke = plum::Stroke{.width = 2.5F, .color = {0.36F, 0.42F, 0.95F, 1}}};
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
  // guide:begin recipe-animation
  const flecs::entity window =
      plum::makeWindow(root, {.width = plum::SizeRule::fixed(224), .gap = 8, .title = "Download"});
  const flecs::entity row = plum::spawn(window, plum::rowLayout());
  const flecs::entity more = plum::makeButton(row, "More");
  // A busy square turning at a constant rate. Animated entities are Floating: layout does
  // not place them, so what the animation writes stays.
  const flecs::entity holder = plum::spawn(row, plum::LayoutItem{plum::SizeRule::fixed(16), plum::SizeRule::fixed(16)});
  const flecs::entity spinner = plum::spawn(holder,
                                            plum::Floating{},
                                            plum::Transform2D{.position = {8, 8}, .rotation = 0.4F},
                                            plum::BoxVisual{.size = {10, 10}, .color = {0.4F, 0.6F, 1, 1}});
  plum::animate(spinner, plum::spin(4.0F));
  // A bar whose fill follows its width with a spring and fades to its new color.
  const flecs::entity track = plum::spawn(
      window,
      plum::LayoutItem{plum::SizeRule::fixed(200), plum::SizeRule::fixed(8)},
      plum::surface(plum::ThemeColor::Field, plum::ThemeRadius::Round));
  const flecs::entity fill = plum::spawn(track,
                                         plum::Floating{},
                                         plum::Transform2D{},
                                         plum::BoxVisual{.size = {50, 8}, .color = {0.4F, 0.6F, 1, 1}, .pivot = {0, 0}},
                                         plum::Themed{.radius = plum::ThemeRadius::Round});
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

flecs::entity recipeKeyframes(flecs::entity root) {
  // guide:begin recipe-keyframes
  const flecs::entity window = plum::makeWindow(root, {.width = plum::SizeRule::fixed(200), .title = "Doorbell"});
  const flecs::entity row = plum::spawn(window, plum::rowLayout());
  const flecs::entity holder = plum::spawn(row, plum::LayoutItem{plum::SizeRule::fixed(40), plum::SizeRule::fixed(40)});
  const flecs::entity picture = plum::spawn(holder,
                                            plum::floatingAt({20, 20}),
                                            plum::ImageVisual{.path = "images/portrait.png", .size = {40, 40}, .cornerRadii = plum::CornerRadii{20}});
  plum::makeButton(row, "Ring").observe<plum::Click>([picture](plum::Click&) {
    // To both sides, less each time, and back to rest. Without a frame at 0 it starts from where
    // the picture is: a click while it still swings does not make it jump.
    plum::animate(picture, plum::Keyframes{.field = plum::field(&plum::Transform2D::rotation),
                                           .frames = {{.at = 0.15F, .value = 0.5F},
                                                      {.at = 0.4F, .value = -0.4F},
                                                      {.at = 0.6F, .value = 0.25F},
                                                      {.at = 0.8F, .value = -0.1F},
                                                      {.at = 1.0F, .value = 0.0F}},
                                           .seconds = 0.8F});
  });
  // guide:end
  return window;
}

flecs::entity recipeBindings(flecs::entity root) {
  // guide:begin recipe-bindings
  // The application's state: plain values the UI follows (copies share one value).
  const plum::State<bool> sound{true};
  const plum::State<float> volume{0.6F};

  const flecs::entity window =
      plum::makeWindow(root, {.width = plum::SizeRule::fixed(240), .title = "Audio"});
  // Two-way: the widgets show the States, and what the user changes is written back.
  const flecs::entity enabled = plum::spawn(window, plum::Checkbox{.label = "Sound"});
  plum::bind(enabled, &plum::Checkbox::checked, sound);
  const flecs::entity slider = plum::spawn(window,
                                           plum::LayoutItem{plum::SizeRule::grow(), plum::SizeRule::fixed(6)},
                                           plum::Slider{});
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

flecs::entity recipeFileDialogs(flecs::entity root) {
  // guide:begin recipe-file-dialogs
  // `dialogs`: the program's plum::IFileDialogs*, connected with ui.setFileDialogs(dialogs).
  const flecs::entity window = plum::makeWindow(root, {.width = plum::SizeRule::fixed(260), .title = "Note"});
  const plum::State<std::string> status{"Not saved"};
  plum::bindText(plum::makeLabel(window, "", 0.0F, plum::ThemeColor::TextDim), [status] { return status.get(); });
  const flecs::entity buttons = plum::spawn(
      window, plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 6});

  plum::makeButton(buttons, "Open...").observe<plum::Click>([status](plum::Click&) {
    dialogs->open({.title = "Open a note", .filters = {{"Notes", {"txt", "md"}}, {"All files", {}}}},
                  // Later, at the start of a frame. Nothing chosen: nothing to do.
                  [status](const plum::FileDialogResult& result) {
                    if (result.chosen()) {
                      status.set("Opened " + plum::pathText(result.paths.front().filename()));
                    }
                  });
  });
  plum::makeButton(buttons, "Save...").observe<plum::Click>([status](plum::Click&) {
    dialogs->save({.filters = {{"Notes", {"txt"}}}, .suggestedName = "note.txt"},
                  [status](const plum::FileDialogResult& result) {
                    if (result.outcome == plum::FileDialogOutcome::Unavailable) {
                      status.set("Cannot ask for a file: " + result.message);
                    } else if (result.chosen()) {
                      // Written before this returns: a browser downloads the file then.
                      std::FILE* file = plum::openFile(result.paths.front(), "wb");
                      const bool saved = file != nullptr && std::fputs("Dear diary\n", file) >= 0;
                      const bool closed = file != nullptr && std::fclose(file) == 0;
                      status.set(saved && closed ? "Saved" : "Could not save");
                    }
                  });
  });
  // guide:end
  return window;
}

flecs::entity recipeMenuBar(flecs::entity root) {
  // guide:begin recipe-menu-bar
  const flecs::entity window =
      plum::makeWindow(root, {.width = plum::SizeRule::fixed(360), .align = plum::LayoutAlign::Stretch});
  // On a Mac the menus are in the system's menu bar and this row is hidden
  // (ui.setSystemMenu(...), see "Setting up an application"); elsewhere it is the menu bar.
  const flecs::entity bar = plum::spawn(
      window,
      plum::MenuBar{.menus = {{.label = "File",
                               .submenu = {{.label = "New", .shortcut = {.key = plum::Key::N}, .id = "file.new"},
                                           {.separator = true},
                                           {.label = "Quit", .role = plum::MenuRole::Quit}}},
                              plum::editMenu(),  // for the text field with the focus
                              {.label = "View",
                               .submenu = {{.label = "Word count",
                                            .checked = true,
                                            .shortcut = {.key = plum::Key::L, .shift = true},
                                            .id = "view.count"}}}}});
  const flecs::entity text = plum::spawn(window, plum::TextField{.multiline = true, .rows = 4});
  const flecs::entity count = plum::makeLabel(window, "Word count: 0", 0.0F, plum::ThemeColor::TextDim);

  // Clicks, keys and shortcuts, in either menu bar, arrive here.
  bar.observe<plum::MenuChosen>([text, count](flecs::entity self, plum::MenuChosen& chosen) {
    if (chosen.id == "file.new") {
      text.ensure<plum::TextField>().text = "";
      text.modified<plum::TextField>();
    } else if (chosen.id == "view.count") {
      plum::MenuItem& item = *plum::findMenuItem(self.ensure<plum::MenuBar>().menus, "view.count");
      item.checked = !item.checked;  // the check mark follows
      self.modified<plum::MenuBar>();
      if (item.checked) {
        count.remove<plum::Hidden>();
      } else {
        count.add<plum::Hidden>();
      }
    }  // Quit closes the window by itself (set chosen.handled to do something else)
  });
  // guide:end
  return window;
}

flecs::entity recipeList(flecs::entity root) {
  // guide:begin recipe-list
  // The list is application state; every row follows its item by key (`id`).
  const plum::State<std::vector<Errand>> errands{std::vector<Errand>{
      {1, "Buy milk"}, {2, "Post the letter", true}, {3, "Call the plumber"}}};
  const plum::State<int> nextId{4};

  const flecs::entity window =
      plum::makeWindow(root, {.width = plum::SizeRule::fixed(260), .title = "Errands"});
  const flecs::entity field = plum::spawn(window, plum::TextField{.placeholder = "New errand"});
  field.observe<plum::TextSubmitted>([field, errands, nextId] {
    const int id = nextId.peek();
    nextId.set(id + 1);
    errands.mutate([&](std::vector<Errand>& v) { v.push_back({id, field.get<plum::TextField>().text}); });
    field.ensure<plum::TextField>().text = "";
    field.modified<plum::TextField>();
  });

  const flecs::entity list = plum::spawn(
      window,
      plum::LayoutContainer{.direction = plum::LayoutDirection::Column, .gap = 2, .align = plum::LayoutAlign::Stretch},
      plum::FocusMovesToNextRow{},  // a removed row's focus goes to the next one
      plum::LayoutTransition{});    // and the rows below it move up
  plum::bindEach(list, errands, [](const Errand& e) { return e.id; }, [errands](flecs::entity rows, const plum::State<Errand>& errand) {
    const flecs::entity row = plum::spawn(rows, plum::rowLayout(6));
    const flecs::entity check = plum::spawn(row,
                                            plum::Checkbox{},
                                            plum::LayoutItem{plum::SizeRule::grow(), plum::SizeRule::fit()});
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
    return row; });

  const flecs::entity left = plum::makeLabel(window, "", 0.0F, plum::ThemeColor::TextDim);
  plum::bindText(left, [errands] {
    return std::to_string(std::ranges::count(errands.get(), false, &Errand::done)) + " left";
  });
  // guide:end
  return window;
}

struct Message {
  int id{0};
  std::string subject{};
  friend bool operator==(const Message&, const Message&) = default;
};

flecs::entity recipeLongList(flecs::entity root) {
  // guide:begin recipe-long-list
  // 10000 items; only the rows in view exist.
  const plum::State<std::vector<Message>> messages;
  messages.mutate([](std::vector<Message>& v) {
    for (int i = 1; i <= 10000; ++i) {
      v.push_back({i, "Message " + std::to_string(i)});
    }
  });
  const plum::State<plum::ItemSelection> selection{{.mode = plum::SelectionMode::Multiple}};

  const flecs::entity window =
      plum::makeWindow(root, {.width = plum::SizeRule::fixed(260), .title = "Messages"});
  const flecs::entity list = plum::spawn(
      window,
      plum::LayoutContainer{.direction = plum::LayoutDirection::Column, .align = plum::LayoutAlign::Stretch},
      plum::LayoutItem{plum::SizeRule::grow(), plum::SizeRule::fixed(140)},
      plum::ScrollContainer{});
  const auto makeRow = [](flecs::entity rows, const plum::State<Message>& message) {
    const flecs::entity row = plum::spawn(rows, plum::LayoutContainer{.padding = {8, 4, 8, 4}});
    plum::bindText(plum::makeLabel(row, ""), [message] { return message.get().subject; });
    return row;
  };
  // The same as bindEach, with rows for what is in view.
  plum::bindList(list, messages, [](const Message& m) { return m.id; }, makeRow);
  plum::bind(list, &plum::ListView::selection, selection);

  const flecs::entity status = plum::makeLabel(window, "", 0.0F, plum::ThemeColor::TextDim);
  plum::bindText(status, [selection] { return std::to_string(selection.get().keys.size()) + " selected"; });
  // Enter or a double click; what opening means is the application's.
  list.observe<plum::ListActivated>([messages, status](plum::ListActivated& opened) {
    plum::spawn(status.parent(), plum::TextVisual{.text = "Opened " + messages.peek()[opened.index].subject});
  });
  // Deleting the selected ones: the keyboard goes on from their place.
  plum::makeButton(window, "Delete").observe<plum::Click>([messages, selection](plum::Click&) {
    messages.mutate([&](std::vector<Message>& v) {
      std::erase_if(v, [&](const Message& m) { return plum::isSelected(selection.peek(), plum::itemKey(m.id)); });
    });
    selection.mutate([](plum::ItemSelection& s) { s.keys.clear(); });
  });
  // guide:end
  return window;
}

struct Track {
  int id{0};
  std::string title{};
  int seconds{0};
  friend bool operator==(const Track&, const Track&) = default;
};

flecs::entity recipeTable(flecs::entity root) {
  // guide:begin recipe-table
  const plum::State<std::vector<Track>> tracks{{{1, "Nocturne", 271}, {2, "Overture", 402}, {3, "Etude", 154}}};

  const flecs::entity window =
      plum::makeWindow(root, {.width = plum::SizeRule::fixed(300), .title = "Playlist"});
  const flecs::entity table = plum::spawn(
      window,
      plum::TableView{.columns = {{.title = "Title", .sortable = true},
                                  {.title = "Seconds",
                                   .width = plum::SizeRule::fixed(90),
                                   .sortable = true,
                                   .align = plum::LayoutJustify::End}},
                      .selection = {.mode = plum::SelectionMode::Single}},
      plum::LayoutItem{plum::SizeRule::grow(), plum::SizeRule::fixed(130)},
      plum::surface(plum::ThemeColor::Field, plum::ThemeRadius::Control),
      plum::Persist{"playlist"});  // the widths the user gives the columns
  // One function per column. One that takes (cell, item) can put any widget into the cell.
  plum::bindTable(table, tracks, &Track::id, &Track::title,
                  [](const Track& t) { return std::to_string(t.seconds); });

  // The table only asks: sorting is the application's, and so is what the header shows.
  table.observe<plum::TableSortRequested>([tracks](flecs::entity self, plum::TableSortRequested& request) {
    tracks.mutate([&](std::vector<Track>& all) {
      if (request.sort.column == 0) {
        std::ranges::stable_sort(all, {}, &Track::title);
      } else {
        std::ranges::stable_sort(all, {}, &Track::seconds);
      }
      if (request.sort.descending) {
        std::ranges::reverse(all);
      }
    });
    self.ensure<plum::TableView>().sort = request.sort;
    self.modified<plum::TableView>();
  });
  const flecs::entity status = plum::makeLabel(window, "Nothing playing", 0.0F, plum::ThemeColor::TextDim);
  // Enter or a double click on a row.
  table.observe<plum::ListActivated>([tracks, status](plum::ListActivated& played) {
    status.ensure<plum::TextVisual>().text = "Playing " + tracks.peek()[played.index].title;
  });
  // guide:end
  return window;
}

flecs::entity recipeModal(flecs::entity root) {
  const flecs::world world = root.world();
  // guide:begin recipe-modal
  const flecs::entity note = plum::makeWindow(root, {.width = plum::SizeRule::fixed(300), .title = "Note"});
  const flecs::entity status = plum::makeLabel(note, "Unsaved changes");
  plum::spawn(note, plum::TextField{.placeholder = "Blocked while the dialog is open"});

  // A decision the user has to make: nothing behind the dialog takes input until it closes.
  const flecs::entity dialog = plum::makeWindow(
      root, {.position = {40, 50}, .width = plum::SizeRule::fixed(280), .border = true});
  // Escape asks to close; outside clicks do not. Everything behind it is dimmed.
  dialog.set<plum::Modal>({.closeOnEscape = true, .dim = 0.35F});
  plum::makeLabel(dialog, "Discard changes?", 17.0F);
  plum::makeLabel(dialog, "Your edits to this note will be lost.", 0.0F, plum::ThemeColor::TextDim);
  const flecs::entity buttons = plum::spawn(
      dialog,
      plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 8, .justify = plum::LayoutJustify::End});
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
  // guide:begin layout-grid-wrap
  using plum::SizeRule;
  const flecs::entity window = plum::makeWindow(root, {.width = SizeRule::fixed(300), .gap = 10});
  // A header: the close button pushed to the end.
  const flecs::entity header =
      plum::spawn(window,
                  plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .align = plum::LayoutAlign::Center});
  plum::makeLabel(header, "New contact");
  plum::makeButton(header, "Close").set<plum::LayoutItem>({.pushToEnd = true});
  // A form: a grid with a caption column as wide as its widest caption.
  const flecs::entity form = plum::spawn(
      window,
      plum::LayoutContainer{.gap = 8, .align = plum::LayoutAlign::Center,
                            .columns = {SizeRule::fit(), SizeRule::grow()}});
  for (const char* caption : {"Name", "E-mail"}) {
    plum::makeLabel(form, caption, 0.0F, plum::ThemeColor::TextDim);
    plum::spawn(form, plum::TextField{.placeholder = caption}, plum::LayoutItem{SizeRule::grow(), SizeRule::fit()});
  }
  // Tags that wrap into lines.
  const flecs::entity tags = plum::spawn(
      window,
      plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 6, .wrap = true});
  for (const char* tag : {"family", "work", "sports club", "neighbours", "book club", "school"}) {
    plum::makeButton(tags, tag, {.padding = {8, 2, 8, 2}, .radius = plum::ThemeRadius::Round});
  }
  // Bars of 30 % and 70 % of the window's inner width.
  const flecs::entity bars = plum::spawn(window, plum::LayoutContainer{.direction = plum::LayoutDirection::Row});
  for (const auto& [share, role] : {std::pair{30.0F, plum::ThemeColor::Accent}, std::pair{70.0F, plum::ThemeColor::Raised}}) {
    plum::spawn(bars, plum::LayoutItem{SizeRule::percent(share), SizeRule::fixed(8)}, plum::surface(role));
  }
  // guide:end
  return window;
}

flecs::entity recipeTemplates(flecs::entity root) {
  // guide:begin recipe-templates
  const flecs::world world = root.world();
  // The template: a tag with a dot and a name, made once (a hidden prefab tree).
  const flecs::entity tag = plum::makeTemplate(
      world, "Tag",
      plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .padding = {10, 4, 10, 4}, .gap = 6,
                            .align = plum::LayoutAlign::Center},
      plum::surface(plum::ThemeColor::Raised, plum::ThemeRadius::Round));
  plum::spawn(tag, plum::LayoutItem{plum::SizeRule::fixed(8), plum::SizeRule::fixed(8)},
              plum::surface(plum::ThemeColor::TextDim, plum::ThemeRadius::Round), plum::Part{"dot"});
  plum::makeLabel(tag, "Tag").set<plum::Part>({"name"});

  // Instances: plain entities; code finds their parts by name and may override values.
  const flecs::entity row = plum::spawn(
      root, plum::Transform2D{.position = {20, 20}},
      plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .padding = glm::vec4{12}, .gap = 8},
      plum::LayoutItem{plum::SizeRule::fit(), plum::SizeRule::fit()});
  for (const char* name : {"family", "work", "sports"}) {
    plum::part(plum::instantiate(row, tag), "name").ensure<plum::TextVisual>().text = name;
  }
  // A change to the template reaches every instance (writeField marks the template changed;
  // after set<C>() on a template's entity, call plum::templateChanged(entity)).
  plum::writeField<plum::Themed>(plum::part(tag, "dot"), "box", R"(["Accent"])");
  // guide:end
  return row;
}

flecs::entity recipeVariants(flecs::entity root) {
  // guide:begin recipe-variants
  const flecs::world world = root.world();
  const flecs::entity tag = plum::makeTemplate(
      world, "PlainTag",
      plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .padding = {10, 4, 10, 4}, .gap = 6,
                            .align = plum::LayoutAlign::Center},
      plum::surface(plum::ThemeColor::Raised));
  plum::makeLabel(tag, "Tag").set<plum::Part>({"name"});

  // The variant: a template of its own that follows the tag, except for its color, its
  // name and the mark it adds.
  const flecs::entity urgent = plum::makeVariant(world, "UrgentTag", tag);
  plum::writeField<plum::Themed>(urgent, "box", R"(["Danger"])");
  plum::writeField<plum::TextVisual>(plum::part(urgent, "name"), "text", "\"Urgent\"");
  plum::makeLabel(urgent, "!").set<plum::Part>({"mark"});

  const flecs::entity row = plum::spawn(
      root, plum::Transform2D{.position = {20, 20}},
      plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .padding = glm::vec4{12}, .gap = 8},
      plum::LayoutItem{plum::SizeRule::fit(), plum::SizeRule::fit()});
  plum::instantiate(row, tag);
  plum::instantiate(row, urgent);
  // Round corners for the tag: the variant and its instances get them too.
  plum::writeField<plum::Themed>(tag, "radius", R"(["Round"])");
  // guide:end
  return row;
}

flecs::entity recipeTemplateGroups(flecs::entity root) {
  // guide:begin recipe-template-groups
  const flecs::world world = root.world();
  // The regular template: what code and other templates refer to.
  const flecs::entity plate = plum::makeTemplate(
      world, "NamePlate", plum::LayoutContainer{.padding = {10, 4, 10, 4}, .align = plum::LayoutAlign::Center},
      plum::surface(plum::ThemeColor::Raised));
  plum::makeLabel(plate, "Name").set<plum::Part>({"name"});

  // The group's version of it, built differently: the name in a frame, over a ribbon. Parts
  // that are the same in both have the same name.
  const flecs::entity medieval = plum::makeTemplateGroup(world, "Medieval");
  const flecs::entity ornate = plum::makeGroupTemplate(
      medieval, "NamePlate",
      plum::LayoutContainer{.direction = plum::LayoutDirection::Column, .padding = glm::vec4{4}, .gap = 3, .align = plum::LayoutAlign::Stretch},
      plum::surface(plum::ThemeColor::Accent, plum::ThemeRadius::Window));
  const flecs::entity frame = plum::spawn(ornate, plum::LayoutContainer{.padding = {14, 6, 14, 6}},
                                          plum::surface(plum::ThemeColor::Surface), plum::Part{"frame"});
  plum::makeLabel(frame, "Name").set<plum::Part>({"name"});
  plum::spawn(ornate, plum::LayoutItem{.height = plum::SizeRule::fixed(4)},
              plum::surface(plum::ThemeColor::Danger, plum::ThemeRadius::Round), plum::Part{"ribbon"});

  // The group goes with a theme: useTheme(world, "Castle") enables it, another theme takes
  // it back. A program can enable it as well: enableTemplateGroup(medieval).
  plum::setTheme(world, "Castle", plum::Theme::dark());
  plum::setThemeTemplateGroups(world, "Castle", {"Medieval"});
  plum::useTheme(world, "Castle");

  const flecs::entity row = plum::spawn(
      root, plum::Transform2D{.position = {20, 20}},
      plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .padding = glm::vec4{12}, .gap = 8},
      plum::LayoutItem{plum::SizeRule::fit(), plum::SizeRule::fit()});
  for (const char* name : {"Ada", "Grace"}) {
    // An instance of the version that is shown, whichever that is; the name is its own.
    plum::part(plum::instantiate(row, plate), "name").ensure<plum::TextVisual>().text = name;
  }
  // guide:end
  return row;
}

flecs::entity recipeBehaviors(flecs::entity root) {
  // guide:begin recipe-behaviors
  const flecs::world world = root.world();
  // The parts the code needs, by name; a part may be optional.
  struct StepperParts {
    plum::PartRef less{"less"};
    plum::PartRef value{"value"};
    plum::PartRef more{"more"};
    plum::PartRef reset{"reset", plum::PartRef::Optional};
  };
  // The behavior: runs once for every instance of a template that names it.
  plum::behavior<StepperParts>(world, "stepper", [](flecs::entity, const StepperParts& parts) {
    const plum::State<int> count{0};
    plum::bindText(parts.value, [count] { return std::to_string(count.get()); });
    parts.less->observe<plum::Click>([count](plum::Click&) { count.set(count.peek() - 1); });
    parts.more->observe<plum::Click>([count](plum::Click&) { count.set(count.peek() + 1); });
    if (parts.reset) {
      parts.reset->observe<plum::Click>([count](plum::Click&) { count.set(0); });
    }
  });

  // The template: how a stepper looks, and the behavior it wants.
  const flecs::entity stepper = plum::makeTemplate(
      world, "Stepper",
      plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .padding = glm::vec4{6}, .gap = 8,
                            .align = plum::LayoutAlign::Center},
      plum::surface(plum::ThemeColor::Window, plum::ThemeRadius::Control), plum::Behaviors{{"stepper"}});
  plum::makeButton(stepper, "-").set<plum::Part>({"less"});
  plum::makeLabel(stepper, "0").set<plum::Part>({"value"});
  plum::makeButton(stepper, "+").set<plum::Part>({"more"});

  // Each instance counts on its own.
  const flecs::entity row = plum::spawn(
      root, plum::Transform2D{.position = {20, 20}},
      plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .padding = glm::vec4{12}, .gap = 8},
      plum::LayoutItem{plum::SizeRule::fit(), plum::SizeRule::fit()});
  plum::instantiate(row, stepper);
  plum::instantiate(row, stepper);
  // guide:end
  return row;
}

}  // namespace

IFileDialogs* dialogs = nullptr;

std::span<const MaterialShader> shaders() { return guide_shaders(); }

const std::vector<Example>& examples() {
  static const std::vector<Example> all{
      {.name = "buttons", .title = "Buttons in a window", .build = buttons},
      {.name = "form", .title = "A form with text fields, a checkbox and a button", .build = form},
      {.name = "choices", .title = "Checkboxes, toggle switches and a radio group", .build = choices},
      {.name = "tree-view", .title = "A tree view with an expanded folder and a selected file", .build = treeView},
      {.name = "tabs-number-progress", .title = "Tabs, a number field and a progress bar", .build = tabsNumbersProgress},
      {.name = "tabs-vertical", .title = "Vertical tabs", .build = verticalTabs},
      {.name = "tabs-editable", .title = "Closable, reorderable tabs", .build = editableTabs},
      {.name = "table-columns", .title = "A table scrolled sideways under its first column", .build = tableColumns},
      {.name = "table-editing", .title = "A table with a count being edited", .build = tableEditing},
      {.name = "table-rows", .title = "A table whose rows are as high as their wrapped texts", .build = tableRows, .pictureToCome = true},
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
      {.name = "recipe-templates", .title = "Three tags made from one template", .build = recipeTemplates},
      {.name = "recipe-variants", .title = "A tag and its variant", .build = recipeVariants},
      {.name = "recipe-template-groups", .title = "Two name plates as a theme's template group builds them", .build = recipeTemplateGroups},
      {.name = "recipe-behaviors", .title = "Two steppers whose buttons work through a behavior", .build = recipeBehaviors},
      {.name = "recipe-dragging", .title = "A panel dragged by its header and a hand-made slider", .build = recipeDragging},
      {.name = "recipe-drag-drop", .title = "Rows reordered by drag and drop", .build = recipeDragAndDrop},
      {.name = "recipe-widgets", .title = "A slider, a dropdown, a reorderable list and a resize grip", .build = recipeWidgets},
      {.name = "recipe-text-field", .title = "A text field that greets on Enter", .build = recipeTextField},
      {.name = "recipe-code", .title = "Colored code in a read-only text field", .build = recipeCode},
      {.name = "recipe-scrolling", .title = "A list of 50 rows in a scroll container", .build = recipeScrolling},
      {.name = "recipe-links", .title = "A text with a colored word and two links", .build = recipeLinks},
      {.name = "recipe-fonts", .title = "The default font and a font by path", .build = recipeFonts},
      {.name = "recipe-images", .title = "Images by path, the missing-image placeholder and two frames of nine slices", .build = recipeImages},
      {.name = "recipe-materials", .title = "Two battery bars drawn by a shader", .build = recipeMaterials},
      {.name = "recipe-paths", .title = "A tapered B-spline, a filled closed spline, a chain and a rope", .build = recipePaths},
      {.name = "recipe-snapping", .title = "A wire whose ends snap onto the sockets of two nodes", .build = recipeSnapping},
      {.name = "recipe-live-label", .title = "A window with a live label and a close button", .build = recipeLiveLabel},
      {.name = "recipe-animation", .title = "A window with a spinning square and a progress bar", .build = recipeAnimation},
      {.name = "recipe-keyframes", .title = "A round picture and a button that lets it swing", .build = recipeKeyframes},
      {.name = "recipe-modal", .title = "A modal dialog over a status label", .build = recipeModal},
      {.name = "recipe-bindings", .title = "Audio settings kept in States", .build = recipeBindings},
      {.name = "recipe-file-dialogs", .title = "A note's window with buttons to open and save a file", .build = recipeFileDialogs},
      {.name = "recipe-menu-bar", .title = "A text window with a menu bar", .build = recipeMenuBar},
      {.name = "recipe-list", .title = "Errands kept in a State, one row per item", .build = recipeList},
      {.name = "recipe-long-list", .title = "A list of 10000 messages with a button to delete the selected ones", .build = recipeLongList},
      {.name = "recipe-table", .title = "A playlist in a table with sortable columns", .build = recipeTable},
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
