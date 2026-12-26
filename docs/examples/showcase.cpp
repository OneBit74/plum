// SPDX-License-Identifier: MIT-0
// The picture at the top of README.md: a screen as a program might have it, a music library.
// guide_images renders it to docs/images/showcase.png.
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "plum/core/state.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/table_view.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"

#include "guide_examples.hpp"

namespace plum::guide {
namespace {

struct Song {
  int id{0};
  std::string title{};
  std::string artist{};
  int seconds{0};
  friend bool operator==(const Song&, const Song&) = default;
};

std::string minutes(const Song& song) {
  char text[16];
  std::snprintf(text, sizeof text, "%d:%02d", song.seconds / 60, song.seconds % 60);
  return text;
}

flecs::entity caption(flecs::entity parent, const char* text) { return makeLabel(parent, text, 13.0F, ThemeColor::TextDim); }

LayoutContainer column(glm::vec4 padding, float gap) {
  return {.padding = padding, .gap = gap, .align = LayoutAlign::Stretch};
}
LayoutContainer row(float gap) { return {.direction = LayoutDirection::Row, .gap = gap, .align = LayoutAlign::Center}; }

void addSidebar(flecs::entity parent) {
  const flecs::entity side = spawn(parent, column(glm::vec4{12}, 8), LayoutItem{SizeRule::fixed(190), SizeRule::grow()}, surface(ThemeColor::Surface));
  caption(side, "Library");
  spawn(side, TreeView{.items = {{.key = 1, .label = "Playlists"},
                                 {.key = 2, .label = "Evening", .depth = 1},
                                 {.key = 3, .label = "Focus", .depth = 1},
                                 {.key = 4, .label = "Road trip", .depth = 1},
                                 {.key = 5, .label = "Albums", .hasChildren = true},
                                 {.key = 6, .label = "Artists", .hasChildren = true},
                                 {.key = 7, .label = "Podcasts"}},
                       .expanded = {1},
                       .selected = 2});
}

void addSongs(flecs::entity parent, const std::function<void(flecs::entity main)>& above) {
  const State<std::vector<Song>> songs{{{1, "Clair de lune", "Claude Debussy", 302},
                                        {2, "Gymnop\u00e9die No. 1", "Erik Satie", 185},
                                        {3, "Nocturne in E-flat", "Fr\u00e9d\u00e9ric Chopin", 271},
                                        {4, "Prelude in C", "Johann Sebastian Bach", 134},
                                        {5, "The Lark Ascending", "Ralph Vaughan Williams", 914},
                                        {6, "Tr\u00e4umerei", "Robert Schumann", 158},
                                        {7, "Waltz in A-flat", "Johannes Brahms", 99}}};
  const flecs::entity main = spawn(parent, column(glm::vec4{16}, 12), LayoutItem{SizeRule::grow(), SizeRule::grow()});
  const flecs::entity top = spawn(main, row(10));
  makeLabel(top, "Evening", 24.0F);
  spawn(top, TextField{.placeholder = "Search"}, LayoutItem{.width = SizeRule::fixed(150), .pushToEnd = true});
  makeButton(top, "Play all", {.role = ThemeColor::Accent});
  if (above) {
    above(main);
  }

  const flecs::entity table = spawn(main,
                                    TableView{.columns = {{.title = "Title", .width = SizeRule::grow(), .sortable = true},
                                                          {.title = "Artist", .width = SizeRule::grow(), .sortable = true},
                                                          {.title = "Time", .width = SizeRule::fixed(64), .align = LayoutJustify::End}},
                                              .selection = {.mode = SelectionMode::Single, .keys = {itemKey(3)}},
                                              .sort = {.column = 0}},
                                    LayoutItem{SizeRule::grow(), SizeRule::grow()}, surface(ThemeColor::Field, ThemeRadius::Control));
  bindTable(table, songs, &Song::id, &Song::title, &Song::artist, minutes);

  const flecs::entity player = spawn(main, row(12));
  makeButton(player, "Pause");
  spawn(player, ProgressBar{.value = 0.42F}, LayoutItem{SizeRule::grow(), SizeRule::fixed(6)});
  caption(player, "1:54 / 4:31");
}

void addDetails(flecs::entity parent) {
  const flecs::entity side = spawn(parent, column(glm::vec4{16}, 12), LayoutItem{SizeRule::fixed(230), SizeRule::grow()}, surface(ThemeColor::Surface));
  const flecs::entity cover = spawn(side, LayoutContainer{.align = LayoutAlign::Center, .justify = LayoutJustify::Center},
                                    LayoutItem{SizeRule::grow(), SizeRule::fixed(104)},
                                    GradientVisual{.from = {0.44F, 0.17F, 0.69F, 1}, .to = {0.95F, 0.55F, 0.45F, 1}, .cornerRadii = CornerRadii{8}});
  spawn(cover, TextVisual{.text = "Nocturne", .size = 26, .color = {1, 1, 1, 1}});
  caption(side, "Volume");
  spawn(side, Slider{.value = 0.7F}, LayoutItem{SizeRule::grow(), SizeRule::fixed(6)});
  spawn(side, Dropdown{.options = {"Living room", "Headphones"}, .selected = 0});
  spawn(side, ToggleSwitch{.on = true, .label = "Fade between songs"});
  spawn(side, Checkbox{.checked = true, .label = "Repeat the playlist"});
  spawn(side, Checkbox{.label = "Shuffle"});
}

}  // namespace

flecs::entity musicLibrary(flecs::entity root, const MusicLibrary& options) {
  const flecs::entity window =
      spawn(root, LayoutContainer{.align = LayoutAlign::Stretch}, LayoutItem{SizeRule::fixed(options.size.x), SizeRule::fixed(options.size.y)},
            surface(ThemeColor::Window, ThemeRadius::Window), ClipsChildren{}, ShadowVisual{.offset = {0, 6}, .blur = 20, .color = glm::vec4{0, 0, 0, 0.5F}});
  spawn(window, MenuBar{.menus = {{.label = "File", .submenu = {{.label = "Open"}}},
                                  {.label = "Edit", .submenu = {{.label = "Undo"}}},
                                  {.label = "Playback", .submenu = {{.label = "Pause"}}},
                                  {.label = "Help", .submenu = {{.label = "About"}}}}});
  const flecs::entity body = spawn(window, LayoutContainer{.direction = LayoutDirection::Row, .align = LayoutAlign::Stretch},
                                   LayoutItem{SizeRule::grow(), SizeRule::grow()});
  addSidebar(body);
  addSongs(body, options.aboveSongs);
  if (options.details) {
    addDetails(body);
  }
  return window;
}

Example showcase() {
  return {"showcase", "A music library made with PLUM: playlists in a tree, songs in a table, and a panel with a cover, a slider, a dropdown and switches",
          [](flecs::entity root) { return musicLibrary(root); }};
}

}  // namespace plum::guide
