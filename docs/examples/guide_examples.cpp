#include "guide_examples.hpp"

#include <string>

#include "engine/ecs/components.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/text_field.hpp"
#include "engine/ecs/theme.hpp"
#include "engine/ecs/widgets.hpp"

// Only the marked parts appear in the guide; keep them self-explaining. `root` is the scene
// root the example builds under.

namespace engine::guide {
namespace {

flecs::entity buttons(flecs::entity root) {
  // guide:begin buttons
  const flecs::entity window = engine::makeWindow(root, {.title = "Buttons"});
  const flecs::entity row = root.world().entity().child_of(window).set<engine::LayoutContainer>(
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
  // guide:begin form
  const flecs::entity window =
      engine::makeWindow(root, {.width = engine::SizeRule::fixed(300), .gap = 8, .title = "Profile"});
  const flecs::entity name = root.world().entity().child_of(window).set<engine::TextField>(
      {.size = 15, .placeholder = "Name"});
  name.ensure<engine::TextField>().editor.setText("Ada Lovelace");
  root.world().entity().child_of(window).set<engine::TextField>(
      {.size = 15, .placeholder = "Password", .password = true});
  root.world().entity().child_of(window).set<engine::TextField>(
      {.size = 15, .placeholder = "About you (several lines)", .multiline = true, .rows = 3});
  root.world().entity().child_of(window).set<engine::Checkbox>({.checked = true, .label = "Remember me"});
  engine::makeButton(window, "Sign in", {.role = engine::ThemeColor::Accent});
  // guide:end
  return window;
}

flecs::entity choices(flecs::entity root) {
  // guide:begin choices
  const flecs::entity window = engine::makeWindow(root, {.gap = 10, .title = "Settings"});
  const flecs::world world = root.world();
  world.entity().child_of(window).set<engine::Checkbox>({.checked = true, .label = "Sound"});
  world.entity().child_of(window).set<engine::Checkbox>({.label = "Music"});
  world.entity().child_of(window).set<engine::ToggleSwitch>({.on = true, .label = "Vsync"});
  world.entity().child_of(window).set<engine::ToggleSwitch>({.label = "Fullscreen"});
  world.entity().child_of(window).set<engine::RadioGroup>(
      {.options = {"Low", "Medium", "High"}, .selected = 1, .direction = engine::LayoutDirection::Row});
  // guide:end
  return window;
}

flecs::entity sliderAndDropdown(flecs::entity root) {
  // guide:begin slider-dropdown
  const flecs::entity window =
      engine::makeWindow(root, {.width = engine::SizeRule::fixed(260), .gap = 10, .title = "Audio"});
  root.world().entity().child_of(window)
      .set<engine::LayoutItem>({engine::SizeRule::grow(), engine::SizeRule::fixed(6)})
      .set<engine::Slider>({.value = 70, .min = 0, .max = 100});
  root.world().entity().child_of(window).set<engine::Dropdown>(
      {.options = {"Speakers", "Headphones", "HDMI"}, .selected = 1, .open = true});
  // guide:end
  return window;
}

flecs::entity colorPicker(flecs::entity root) {
  // guide:begin color-picker
  const flecs::entity window = engine::makeWindow(root, {.title = "Accent color"});
  root.world().entity().child_of(window).set<engine::ColorPicker>({.color = {0.36F, 0.42F, 0.95F, 1.0F}});
  // guide:end
  return window;
}

flecs::entity shapes(flecs::entity root) {
  // guide:begin shapes
  // A layout root of its own: its LayoutItem (fit) sizes it to its content.
  const flecs::entity row = root.world().entity().child_of(root)
      .set<engine::LayoutContainer>({.direction = engine::LayoutDirection::Row, .gap = 16})
      .set<engine::LayoutItem>({});
  const auto shape = [&] {
    return root.world().entity().child_of(row).set<engine::LayoutItem>(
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
  // guide:begin light-theme
  root.world().set<engine::Theme>(engine::Theme::light());
  const flecs::entity window =
      engine::makeWindow(root, {.width = engine::SizeRule::fixed(260), .gap = 8, .title = "Light theme"});
  root.world().entity().child_of(window).set<engine::TextField>({.size = 15, .placeholder = "Search"});
  root.world().entity().child_of(window).set<engine::ToggleSwitch>({.on = true, .label = "Notifications"});
  engine::makeButton(window, "Apply", {.role = engine::ThemeColor::Accent});
  // guide:end
  return window;
}

flecs::entity scrollList(flecs::entity root) {
  // guide:begin scroll-list
  const flecs::entity window =
      engine::makeWindow(root, {.width = engine::SizeRule::fixed(200), .title = "Files"});
  const flecs::entity list =
      root.world().entity().child_of(window)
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

}  // namespace

std::vector<Example> examples() {
  return {
      {.name = "buttons", .title = "Buttons in a window", .build = buttons},
      {.name = "form", .title = "A form with text fields, a checkbox and a button", .build = form},
      {.name = "choices", .title = "Checkboxes, toggle switches and a radio group", .build = choices},
      {.name = "slider-dropdown", .title = "A slider and an open dropdown", .build = sliderAndDropdown},
      {.name = "color-picker", .title = "The color picker", .build = colorPicker},
      {.name = "shapes", .title = "Rounded, outlined, gradient, pill and shadowed boxes", .build = shapes},
      {.name = "light-theme", .title = "Controls in the light theme", .build = lightTheme},
      {.name = "scroll-list", .title = "A scrolling list", .build = scrollList},
  };
}

}  // namespace engine::guide
