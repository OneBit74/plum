// SPDX-License-Identifier: MIT-0
// The Widgets window: tabs with number fields, progress bars (one filled by a worker
// thread through UiPoster), dropdown variants, a tree view and a table.
#include "sandbox.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "my_widgets/rating.hpp"
#include "plum/core/state.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/list_view.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/selection.hpp"
#include "plum/ecs/table_view.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/ui_thread.hpp"
#include "plum/ecs/widgets.hpp"

namespace sandbox {

namespace {

// What the bar's tabs do: order and selection, and leaving into windows of their own.
void connectTabs(flecs::entity tabs) {
  tabs.observe<SelectionChanged>([](flecs::entity self, SelectionChanged& changed) {
    report("tab %s", self.get<Tabs>().labels[static_cast<std::size_t>(changed.index)].c_str());
  });
  tabs.observe<TabMoved>([](flecs::entity self, TabMoved& moved) {
    report("tab %s moved to %d", self.get<Tabs>().labels[static_cast<std::size_t>(moved.to)].c_str(), moved.to);
  });
  // Tear-off with a horizontal bar (the Gallery's is vertical). These tabs cannot be closed:
  // closing a torn-off window puts its tabs back here instead.
  tabs.observe<TabDetachRequested>([](TabDetachRequested& request) {
    report("widgets detached %s", request.tabs.get<Tabs>().labels[static_cast<std::size_t>(request.index)].c_str());
    detachTab(request.tabs, request.index, request.screenPosition);
  });
  tabs.observe<TabMoveRequested>([](TabMoveRequested& request) {
    report("widgets moved %s", request.tabs.get<Tabs>().labels[static_cast<std::size_t>(request.index)].c_str());
    moveTab(request.tabs, request.index, request.to, request.at);
  });
  // Closing a torn-off window asks for its tabs last first: each goes where the first one
  // of that window went, so they keep their order.
  struct Returning {
    flecs::entity_t from{0};
    int at{0};
  };
  tabs.observe<TabCloseRequested>([returning = std::make_shared<Returning>()](flecs::entity self,
                                                                              TabCloseRequested& request) {
    if (request.tabs == self) {
      return;
    }
    if (request.tabs.id() != returning->from) {
      *returning = {.from = request.tabs.id(), .at = static_cast<int>(self.get<Tabs>().labels.size())};
    }
    report("widgets back %s", request.tabs.get<Tabs>().labels[static_cast<std::size_t>(request.index)].c_str());
    moveTab(request.tabs, request.index, self, returning->at);
  });
}

// Numbers: an integer and a decimal field; the copies (a State) fill the bar; a rating.
void numbersPage(flecs::entity page) {
  const State<double> copies{1.0};
  const flecs::entity fill = spawn(page, ProgressBar{});
  bindWith<ProgressBar>(fill, [copies](ProgressBar& bar) { bar.value = static_cast<float>(copies.get() / 20.0); });
  const flecs::entity copiesField = spawn(captioned(page, "Copies"),
                                          NumberField{.min = 1, .max = 20, .scrub = true, .width = 48, .textSize = 14.0F},
                                          Anchor{"CopiesField"},
                                          Tooltip{.text = "1 to 20: type, use Up/Down or the buttons, or drag sideways on the number "
                                                          "(Shift: faster, Alt: finer, Escape: back)"});
  bind(copiesField, &NumberField::value, copies);
  copiesField.observe<ValueChanged>([](ValueChanged& changed) {
    report("copies %.0f", changed.value);
  });
  const flecs::entity scaleRow = captioned(page, "Scale");
  spawn(scaleRow,
        NumberField{.value = 1, .min = 0.25, .max = 4, .step = 0.25, .decimals = 2, .width = 56, .textSize = 14.0F},
        Tooltip{.text = "Steps of 0.25 between 0.25 and 4"})
      .observe<ValueChanged>([](ValueChanged& changed) { report("scale %.2f", changed.value); });
  // Without buttons: a compact field (the Inspector's kind); keys and typing still step.
  spawn(captioned(page, "Offset"),
        NumberField{.min = -50, .max = 50, .buttons = false, .scrub = true, .width = 48, .textSize = 14.0F},
        Tooltip{.text = "No buttons: type a number, use Up/Down or drag sideways"})
      .observe<ValueChanged>([](ValueChanged& changed) { report("offset %.0f", changed.value); });
  // A widget from a library, with its own icon, template file and keys (widget-template/).
  const flecs::entity rating = my_widgets::makeRating(captioned(page, "Rating"), {.value = 3});
  rating.set<Anchor>({"Rating"});
  rating.observe<ValueChanged>([](ValueChanged& changed) { report("rating %.0f", changed.value); });
  placeAfter(fill, scaleRow);  // made first (Copies drives it), shown below the fields
}

#if !defined(__EMSCRIPTEN__)  // the web build has no threads
// Work on another thread: it posts each step to the UI thread (UiPoster), where it sets a
// State that the bar, the label and the button follow.
void backgroundWork(flecs::entity page) {
  const State<int> work{-1};  // -1: not started; 0-100 while running and when done
  const flecs::entity workLabel = makeLabel(page, "", 14.0F, ThemeColor::TextDim);
  workLabel.ensure<TextVisual>().features = "tnum";
  bindText(workLabel, [work] {
    return work.get() < 0 ? std::string{"Background work"} : "Background work " + std::to_string(work.get()) + " %";
  });
  const flecs::entity workBar = spawn(page, ProgressBar{});
  bindWith<ProgressBar>(workBar, [work](ProgressBar& bar) { bar.value = static_cast<float>(std::max(work.get(), 0)) / 100.0F; });
  const flecs::entity start = makeButton(page, "Start").set<Anchor>({"WorkButton"});
  bindText(start, [work] { return work.get() >= 0 && work.get() < 100 ? "Working\u2026" : "Start"; });
  start.observe<Click>([work](flecs::entity self, Click&) {
    if (work.peek() >= 0 && work.peek() < 100) {
      return;  // already running
    }
    work.set(0);
    report("background work started");
    const UiPoster poster = uiPoster(self.world());
    std::thread([poster, work] {
      for (int step = 1; step <= 100; ++step) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));  // the "work"
        poster.post([work, step] {
          work.set(step);  // on the UI thread
          if (step == 100) {
            report("background work done");
          }
        });
      }
    }).detach();
  });
}
#endif

// Progress: one that fills and starts over, one whose progress is unknown, one filled by a
// worker thread.
void progressPage(flecs::entity page) {
  const flecs::entity percent = makeLabel(page, "Download 0 %", 14.0F, ThemeColor::TextDim);
  percent.ensure<TextVisual>().features = "tnum";
  const flecs::entity download = spawn(
      page,
      ProgressBar{},
      Animated{[percent](flecs::entity self, const AnimationTime& time) {
        const float value = time.phase(6.0F);
        self.ensure<ProgressBar>().value = value;
        percent.ensure<TextVisual>().text = "Download " + std::to_string(static_cast<int>(value * 100.0F)) + " %";
      }});
  makeLabel(page, "Waiting for the server", 14.0F, ThemeColor::TextDim);
  const flecs::entity waiting = spawn(page, ProgressBar{.indeterminate = true});
  for (const flecs::entity moving : {download, waiting}) {
    pauseMotion(moving, !demoMotion());
  }
#if !defined(__EMSCRIPTEN__)
  backgroundWork(page);
#endif
}

// Lists: groups and a disabled option; a multi-select.
void listsPage(flecs::entity page) {
  spawn(captioned(page, "Format"),
        Dropdown{.options = {"PNG", "JPEG", "WebP", "AVIF", "TIFF"}, .selected = 0, .disabled = {3}, .groups = {{"Common", 0}, {"Modern", 2}, {"Archive", 4}}, .textSize = 14.0F},
        LayoutItem{SizeRule::fixed(110), SizeRule::fit()},
        Tooltip{.text = "AVIF is not supported yet"})
      .observe<SelectionChanged>([](flecs::entity self, SelectionChanged& changed) {
        report("format %s", self.get<Dropdown>().options[static_cast<std::size_t>(changed.index)].c_str());
      });
  spawn(captioned(page, "Channels"),
        Dropdown{.options = {"Red", "Green", "Blue", "Alpha"}, .multiple = true, .chosen = {0, 1, 2}, .placeholder = "None", .textSize = 14.0F},
        LayoutItem{SizeRule::fixed(110), SizeRule::fit()},
        Tooltip{.text = "Pick any number of channels"})
      .observe<SelectionChanged>([](flecs::entity self, SelectionChanged&) {
        std::string names;
        const Dropdown& d = self.get<Dropdown>();
        for (const int i : d.chosen) {
          names += (names.empty() ? "" : ",") + d.options[static_cast<std::size_t>(i)];
        }
        report("channels %s", names.empty() ? "none" : names.c_str());
      });
}

// A project's files. "Downloads" gets its children only when opened (lazy loading,
// hasChildren); so does "Numbers", 10 000 of them: in a scroll container the tree makes rows
// only for the items in view.
constexpr std::uint64_t kDownloads = 8;
constexpr std::uint64_t kReadme = 9;
constexpr std::uint64_t kNumbers = 12;
std::vector<TreeItem> projectFiles() {
  return {{.key = 1, .label = "src", .icon = 0},
          {.key = 2, .label = "main.cpp", .depth = 1, .icon = 1},
          {.key = 3, .label = "widgets", .depth = 1, .icon = 0},
          {.key = 4, .label = "button.cpp (changed)", .depth = 2, .icon = 1, .color = ThemeColor::Focus},
          {.key = 5, .label = "tree.cpp", .depth = 2, .icon = 1},
          {.key = 6, .label = "docs", .icon = 0},
          {.key = 7, .label = "guide.md", .depth = 1, .icon = 1},
          {.key = kNumbers, .label = "Numbers", .hasChildren = true},
          {.key = kDownloads, .label = "Downloads", .hasChildren = true, .icon = 0, .color = ThemeColor::TextDim},
          {.key = kReadme, .label = "README.md", .icon = 1}};
}

// The tree's icons: a folder (0) and a file (1), chosen by TreeItem::icon.
std::vector<TreeIcon> fileIcons() {
  Path folder;
  folder.moveTo({1.5F, 3.0F}).lineTo({6.0F, 3.0F}).lineTo({7.5F, 4.8F}).lineTo({14.5F, 4.8F}).lineTo({14.5F, 13.0F})
      .lineTo({1.5F, 13.0F}).close();
  Path file;
  file.moveTo({3.5F, 1.5F}).lineTo({9.5F, 1.5F}).lineTo({12.5F, 4.5F}).lineTo({12.5F, 14.5F}).lineTo({3.5F, 14.5F}).close();
  return {{.path = folder, .color = glm::vec4{0.85F, 0.72F, 0.42F, 1.0F}}, {.path = file, .stroke = 1.4F}};
}

std::string labelOf(flecs::entity tree, std::uint64_t key) {
  const std::vector<TreeItem>& items = tree.get<TreeView>().items;
  const auto found = std::ranges::find(items, key, &TreeItem::key);
  return found != items.end() ? found->label : std::string{};
}

// Lazy loading: the children of Downloads and Numbers are added the first time they open.
void loadChildren(flecs::entity self, const TreeToggled& changed) {
  TreeView& view = self.ensure<TreeView>();
  if (changed.key == kDownloads && changed.expanded && std::ranges::none_of(view.items, [](const TreeItem& item) {
        return item.key == 10;
      })) {
    const auto at = std::ranges::find(view.items, kDownloads, &TreeItem::key) + 1;
    view.items.insert(at, {{.key = 10, .label = "photo.png", .depth = 1, .icon = 1},
                           {.key = 13, .label = "a recording with a name longer than the list is wide.ogg", .depth = 1,
                            .icon = 1},
                           {.key = 11, .label = "song.ogg", .depth = 1, .icon = 1}});
    self.modified<TreeView>();
  }
  constexpr std::uint64_t kFirstNumber = 100;
  if (changed.key == kNumbers && changed.expanded && std::ranges::none_of(view.items, [](const TreeItem& item) {
        return item.key == kFirstNumber;
      })) {
    std::vector<TreeItem> loaded;
    for (std::uint64_t i = 0; i < 10000; ++i) {
      loaded.push_back({.key = kFirstNumber + i, .label = "Number " + std::to_string(i), .depth = 1});
    }
    const auto at = std::ranges::find(view.items, kNumbers, &TreeItem::key) + 1;
    view.items.insert(at, loaded.begin(), loaded.end());
    self.modified<TreeView>();
  }
}

// What a selection or a move is about: the item's name, or how many there are.
std::string namesOf(flecs::entity tree, const std::vector<std::uint64_t>& keys) {
  return keys.size() == 1 ? labelOf(tree, keys.front()) : std::to_string(keys.size()) + " items";
}

// Tree: a click selects, the arrow or a double click opens a folder, arrow keys move and
// open, typing jumps. Several files can be selected and moved together, also by Alt+arrows.
void treePage(flecs::entity page) {
  const flecs::entity treeScroll =
      spawn(page,
            LayoutContainer{.direction = LayoutDirection::Column, .align = LayoutAlign::Stretch},
            LayoutItem{SizeRule::grow(), SizeRule::fixed(150)},
            ScrollContainer{.horizontal = true},  // sideways for long names (open Downloads)
            Themed{.radius = ThemeRadius::Control},  // the tree clips to its rounded corners
            Persist{"widgets/file tree view"},
            Anchor{"FileTreeView"});
  const flecs::entity tree =
      spawn(treeScroll,
            TreeView{.items = projectFiles(),
                     .expanded = {1},
                     .selection = {.mode = SelectionMode::Multiple},
                     .textSize = 14.0F,
                     .draggable = true,
                     .icons = fileIcons()},
            Persist{.key = "widgets/file tree", .selection = true},  // open folders and what is chosen
            Anchor{"FileTree"},
            Tooltip{.text = "Click to select, the arrow or a double click opens a folder; arrow keys, "
                            "Enter and typing work too, * opens all folders beside the selected "
                            "one. Drag a file onto a folder, or between two rows; "
                            "a folder held over opens, the list scrolls at its edges, Escape "
                            "cancels the drag. Ctrl (Cmd) or Shift with a click or the keys selects "
                            "several, which move together; Alt+arrows move them too"});
  const State<std::string> chosen{"Click an item or use the arrow keys"};
  const flecs::entity treeFooter = spawn(page, rowLayout());
  const flecs::entity chosenLabel = makeLabel(treeFooter, "", 13.0F, ThemeColor::TextDim);
  chosenLabel.set<LayoutItem>({SizeRule::grow(), SizeRule::fit()});
  bindText(chosenLabel, [chosen] { return chosen.get(); });
  // A selection made from code is scrolled into view (open Numbers first: README.md is
  // then 10 000 rows down).
  compose(makeButton(treeFooter, "Go to README.md", {.textSize = 13.0F, .padding = {8, 2, 8, 2}}),
          Anchor{"TreeGoToReadme"}, Tooltip{.text = "Selects README.md from code: the tree scrolls to it"})
      .observe<Click>([tree, chosen](Click&) {
        tree.ensure<TreeView>().selected = kReadme;
        tree.modified<TreeView>();
        chosen.set("README.md");
        report("tree selected from code README.md");
      });
  tree.observe<TreeSelectionChanged>([chosen](flecs::entity self, TreeSelectionChanged&) {
    const std::string names = namesOf(self, self.get<TreeView>().selection.keys);
    chosen.set(names);
    report("tree selected %s", names.c_str());
  });
  tree.observe<TreeToggled>([](flecs::entity self, TreeToggled& changed) {
    report("tree %s %s", changed.expanded ? "expanded" : "collapsed", labelOf(self, changed.key).c_str());
    loadChildren(self, changed);
  });
  // Drag and drop, Alt+arrows and a screen reader's moves: the app decides; here it always agrees.
  tree.observe<TreeMoveRequested>([](flecs::entity self, TreeMoveRequested& dropped) {
    static constexpr const char* kPlaces[] = {"before", "after", "into"};
    report("tree moved %s %s %s", namesOf(self, dropped.keys).c_str(), kPlaces[static_cast<int>(dropped.place)],
           labelOf(self, dropped.target).c_str());
    moveTreeItems(self, dropped.keys, dropped.target, dropped.place);
  });
  tree.observe<TreeActivated>([chosen](flecs::entity self, TreeActivated& activated) {
    chosen.set("Opened " + labelOf(self, activated.key));
    report("tree opened %s", labelOf(self, activated.key).c_str());
  });
}

struct Photo {
  int id{0};
  std::string name{};
  int kilobytes{0};
  std::string camera{};
  bool keep{false};
  friend bool operator==(const Photo&, const Photo&) = default;
};

std::vector<Photo> photoRoll() {
  static constexpr const char* kCameras[] = {"Phone", "Compact", "Mirrorless", "Drone"};
  std::vector<Photo> photos;
  for (int i = 1; i <= 10000; ++i) {
    photos.push_back({.id = i, .name = "IMG " + std::to_string(10000 + i), .kilobytes = 400 + ((i * 7919) % 9000), .camera = kCameras[(i * 31) % 4], .keep = i % 3 == 0});
  }
  return photos;
}

void sortPhotos(std::vector<Photo>& photos, TableSort sort) {
  std::ranges::stable_sort(photos, [sort](const Photo& a, const Photo& b) {
    const Photo& first = sort.descending ? b : a;
    const Photo& second = sort.descending ? a : b;
    return sort.column == 0   ? first.name < second.name
           : sort.column == 1 ? first.kilobytes < second.kilobytes
                              : first.camera < second.camera;
  });
}

// Table: 10000 rows under a header. A click on a title sorts (the last column cannot be sorted
// by), dragging one moves its column (or Alt+Left and Alt+Right), dragging the line after one
// resizes, a double click on it gives the width back; the first column stays while the others
// scroll sideways (Shift+wheel); rows are selected in as in a list. The arrow keys go from cell to
// cell, Enter to the checkbox in one and Escape back; names and sizes are edited with F2, Enter or by
// typing, and a size has to be a number. Widths and order are kept between runs.
void tablePage(flecs::entity page) {
  const State<std::vector<Photo>> photos{photoRoll()};
  const flecs::entity table =
      spawn(page,
            TableView{.columns = {{.title = "Name", .minWidth = 70, .sortable = true},
                                  {.title = "KB", .width = SizeRule::fixed(62), .sortable = true, .align = LayoutJustify::End},
                                  {.title = "Camera", .width = SizeRule::fixed(90), .sortable = true},
                                  {.title = "Keep", .width = SizeRule::fixed(48), .resizable = false, .align = LayoutJustify::Center}},
                      .selection = {.mode = SelectionMode::Multiple},
                      .textSize = 13.0F,
                      .reorderable = true,
                      .frozenColumns = 1,
                      .cellCursor = true},
            LayoutItem{SizeRule::grow(), SizeRule::fixed(180)},
            surface(ThemeColor::Field, ThemeRadius::Control),
            Persist{"widgets/photos"},
            Anchor{"PhotoTable"});
  bindTable(
      table, photos, &Photo::id, editable(&Photo::name),
      editable([](const Photo& p) { return std::to_string(p.kilobytes); },
               [](Photo& p, const std::string& typed) -> std::string {
                 const char* end = typed.data() + typed.size();
                 const auto [rest, failed] = std::from_chars(typed.data(), end, p.kilobytes);
                 return failed == std::errc{} && rest == end && p.kilobytes > 0 ? "" : "A whole number above 0";
               }),
      &Photo::camera,
      [](flecs::entity cell, const State<Photo>& photo) {
        const flecs::entity box = spawn(cell, Checkbox{.textSize = 13.0F});
        bindWith<Checkbox>(box, [photo](Checkbox& c) { c.checked = photo.get().keep; });
        box.observe<Toggled>([photo](Toggled& toggled) {
          photo.mutate([&](Photo& p) { p.keep = toggled.on; });
          report("table %s %s", photo.peek().name.c_str(), toggled.on ? "kept" : "not kept");
        });
      });
  const State<std::size_t> chosen{0};
  const flecs::entity status = makeLabel(page, "", 13.0F, ThemeColor::TextDim);
  bindText(status, [photos, chosen] {
    return std::to_string(photos.get().size()) + " photos, " + std::to_string(chosen.get()) + " selected";
  });
  // Sorting is the application's: it sorts and then shows what it did.
  table.observe<TableSortRequested>([photos](flecs::entity self, TableSortRequested& request) {
    photos.mutate([&](std::vector<Photo>& all) { sortPhotos(all, request.sort); });
    self.ensure<TableView>().sort = request.sort;
    self.modified<TableView>();
    report("table sorted by %d %s", request.sort.column, request.sort.descending ? "falling" : "rising");
  });
  table.observe<TableColumnResized>([](TableColumnResized& resized) {
    report("table column %d %.0f wide", resized.column, static_cast<double>(resized.width));
  });
  table.observe<TableColumnMoved>([](TableColumnMoved& moved) {
    report("table column %d moved from %d to %d", moved.column, moved.from, moved.to);
  });
  table.observe<TableCellEdited>([photos](TableCellEdited& edited) {
    const Photo& photo = photos.peek()[edited.index];
    report("table column %d edited: %s, %d KB", edited.column, photo.name.c_str(), photo.kilobytes);
  });
  table.observe<TableCursorMoved>([photos](TableCursorMoved& moved) {
    report("table cursor on column %d of %s", moved.column, photos.peek()[moved.index].name.c_str());
  });
  table.observe<ListSelectionChanged>([photos, chosen](flecs::entity self, ListSelectionChanged& changed) {
    chosen.set(self.get<TableView>().selection.keys.size());
    report("table %zu selected, at %s", chosen.peek(), photos.peek()[changed.index].name.c_str());
  });
  table.observe<ListActivated>([photos](ListActivated& opened) {
    report("table opened %s", photos.peek()[opened.index].name.c_str());
  });
}

}  // namespace

// The newer widgets on five tabs: number fields driving a progress bar, a filling and an
// indeterminate progress bar, a dropdown with groups and a disabled option, a multi-select,
// a file tree that loads one folder lazily, a table of 10000 photos.
// Changes are reported, for tools/web-interaction-test.mjs.
flecs::entity buildWidgets(flecs::entity root) {
  const flecs::entity window = makeWindow(root, {.position = {250.0F, 424.0F}, .width = SizeRule::fixed(215.0F), .gap = 8, .layer = 3, .title = "Widgets"});
  const flecs::entity tabs =
      spawn(window,
            Tabs{.labels = {"Numbers", "Progress", "Lists", "Tree", "Table"}, .textSize = 14.0F, .reorderable = true, .detachable = true, .group = "widgets"},
            Anchor{"WidgetTabs"},
            Persist{"widgets/tabs"},  // order and selection kept between runs
            Tooltip{.text = "Click a tab, or focus one and use Left/Right; drag tabs or press "
                            "Ctrl+Shift+Left/Right to reorder them, or drag them out "
                            "into a window of their own"});
  connectTabs(tabs);
  const auto page = [&tabs] {
    return spawn(tabs, LayoutContainer{.direction = LayoutDirection::Column, .gap = 8, .align = LayoutAlign::Stretch});
  };
  numbersPage(page());
  progressPage(page());
  listsPage(page());
  const flecs::entity files = page();
  treePage(files);
  const flecs::entity photos = page();
  tablePage(photos);
  // The page's anchors once it shows (hidden pages are not laid out at start).
  tabs.observe<SelectionChanged>([files, photos](flecs::entity self, SelectionChanged& changed) {
    const std::string& shown = self.get<Tabs>().labels[static_cast<std::size_t>(changed.index)];
    if (shown == "Tree" || shown == "Table") {
      logAnchorsWhenLaidOut(shown == "Tree" ? files : photos);
    }
  });
  return remembered(window, "widgets");
}

}  // namespace sandbox
