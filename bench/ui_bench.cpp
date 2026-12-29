// SPDX-License-Identifier: MPL-2.0
// Measures a realistic application screen: per-phase CPU time of the frame loop, draw calls,
// quads and shaped-run cache hits. Needs a GPU (the window stays hidden), like guide_images:
//
//   ./build/release/bench/ui_bench [rows] [frames] [static|clock|row|paragraph|scroll|far|moves|transition|resizes|growth] [ui] [list|table] [fit|heights] [inspector] [size=WxH] [redraw] [cover=box|material]
//
// The screen: a sidebar of navigation buttons, a toolbar (title, dropdown, search field,
// buttons), a scrolling list of `rows` rows (default 200; each a box with a name, a detail
// line, a status and a button), and a settings column (form rows with text fields,
// checkboxes, switches, a radio group, a slider, a wrapping paragraph). While it runs, the
// pointer sweeps over the list, the list scrolls every half second and a clock label changes
// every frame, as on a live screen. With "static" only the pointer moves (hover changes no
// layout), so the layouts are reused.
//
// "row", "paragraph" and "scroll" change one other thing every frame instead of the clock
// (and leave out the wheel): a label in a list row, the wrapping paragraph, the list's
// scroll offset. They show what a small change costs in re-layout. "far" scrolls on and on instead,
// into rows that were not seen before.
//
// "moves" gives the list's first row another height every ten frames, which moves all the others;
// "transition" does the same with a LayoutTransition on the list: all rows are on their way in every frame.
// "resizes" and "growth" are the same pair with another height for every row: all move and grow or shrink.
//
// "size=1920x1080": the window in logical pixels (default 1280x800). "redraw": every frame is
// drawn whole, though through the buffer of partial redraws, as when everything changes; for
// the cost of filling pixels (e.g. PLUM_COLOR_BLENDING=linear against srgb).
//
// "cover=box" lays one translucent box over the whole window, "cover=material" the same drawn by
// a material that returns its color: what the pixels of a material cost besides its shader.
//
// endFrame() waits for vsync, so its time is reported apart from the CPU phases.
//
// "list" (implies "ui") makes the list a ListView: rows only for what is in view, so 10000
// and 100000 rows should cost about the same. "table" (also) makes it a TableView of six
// columns, one with a button. "fit" with one of them: rows as high as their content, a text that
// wraps to one to five lines; "heights": the program gives each row its height, and in the table two
// columns are as wide as their content.
//
// "inspector" (implies "ui"; needs a build with PLUM_DEV_TOOLS, e.g. the release preset
// configured with -DPLUM_DEV_TOOLS=ON) turns dev mode on and expands the Inspector's whole
// entity tree during the warm-up: the Inspector's update and draw then count in the
// UiSystem::update and submit phases (design note decision D7: is a virtualized tree needed?).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <flecs.h>
#include <fruit/fruit.h>

#include "plum/assets/font_cache.hpp"
#include "plum/dev/dev_mode.hpp"
#include "plum/dev/inspector_parts.hpp"
#include "plum/assets/image_cache.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/list_view.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/selection.hpp"
#include "plum/ecs/table_view.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/platform/window_component.hpp"
#include "plum/render/renderer_component.hpp"
#include "plum/text/slug_font_data.hpp"
#include "ui_bench_shaders.hpp"

namespace {

using namespace plum;
using Clock = std::chrono::steady_clock;

int windowWidth = 1280;
int windowHeight = 800;
constexpr int kWarmupFrames = 30;

fruit::Component<IRenderer, IWindow, IImageCache, IFontCache> getComponent() {
  return fruit::createComponent()
      .registerProvider([] { return WindowConfig{.title = "ui bench", .width = windowWidth, .height = windowHeight, .visible = false}; })
      .registerProvider([] { return AssetConfig{.root = PLUM_BENCH_ASSETS_DIR, .imagesInBackground = false}; })
      .install(getWindowComponent)
      .install(getRendererComponent)
      .install(getImageCacheComponent)
      .install(getFontCacheComponent);
}

flecs::entity column(flecs::entity parent, LayoutItem item, float gap = 8.0F, glm::vec4 padding = glm::vec4{0.0F}) {
  return parent.world().entity().child_of(parent)
      .set<LayoutContainer>({.direction = LayoutDirection::Column, .padding = padding, .gap = gap, .align = LayoutAlign::Stretch})
      .set<LayoutItem>(item);
}

flecs::entity row(flecs::entity parent, LayoutItem item = {}, float gap = 8.0F, glm::vec4 padding = glm::vec4{0.0F}) {
  return parent.world().entity().child_of(parent)
      .set<LayoutContainer>({.direction = LayoutDirection::Row, .padding = padding, .gap = gap, .align = LayoutAlign::Center})
      .set<LayoutItem>(item);
}

void spacer(flecs::entity parent) {
  parent.world().entity().child_of(parent).set<LayoutItem>({.width = SizeRule::grow(), .height = SizeRule::fixed(1)});
}

struct Screen {
  flecs::entity layoutRoot;
  flecs::entity list;
  flecs::entity clock;
  flecs::entity firstRow;
  std::vector<flecs::entity> rows;
  flecs::entity rowStatus;  // a label in the middle of the visible rows
  flecs::entity paragraph;
  int entities{};
};

flecs::entity buildListRow(flecs::entity list, int i, flecs::entity& status, const std::string& wrapped = {}) {
  const flecs::entity item = row(list, {.width = SizeRule::grow()}, 12.0F, {10, 6, 10, 6})
                                 .set<BoxVisual>({})
                                 .set<Themed>({.box = ThemeColor::Surface, .interactive = true, .radius = ThemeRadius::Control})
                                 .add<Interactive>()
                                 .add<Focusable>();
  const flecs::entity text = column(item, {.width = SizeRule::grow()}, 2.0F);
  makeLabel(text, "Project " + std::to_string(i + 1) + ": " + (i % 3 == 0 ? "Website redesign" : i % 3 == 1 ? "Quarterly report"
                                                                                                            : "Mobile app"));
  const flecs::entity detail = makeLabel(text, wrapped.empty() ? "Updated " + std::to_string((i * 7) % 59 + 1) + " minutes ago by member " + std::to_string(i % 17) : wrapped, 12.0F,
                                         ThemeColor::TextDim);
  if (!wrapped.empty()) {
    detail.get_mut<TextVisual>().wrap = true;
    detail.set<LayoutItem>({.width = SizeRule::grow()});
  }
  status = makeLabel(item, std::to_string((i * 37) % 100) + "%", 14.0F);
  status.get_mut<TextVisual>().features = "tnum";
  makeButton(item, "Open", {.textSize = 13.0F, .padding = {10, 4, 10, 4}});
  return item;
}

// What the rows are: entities for all of them, or those of a ListView or a TableView, made for
// what is in view.
enum class Rows : std::uint8_t { All,
                                 List,
                                 Table };
enum class Heights : std::uint8_t { Uniform,
                                    Fit,
                                    Given };

// One to five lines.
std::string wrappedText(int i) {
  std::string text = "Updated by member " + std::to_string(i % 17);
  for (int sentence = 0; sentence < (i * 5) % 7; ++sentence) {
    text += ", then looked at again by somebody else on the team";
  }
  return text;
}
float givenHeight(int i) { return 34.0F + static_cast<float>((i * 7) % 41); }

// Six columns, one with a button; `list` becomes what scrolls the rows.
void buildTable(flecs::entity content, std::vector<int> numbers, flecs::entity& table, Heights heights) {
  table = content.world().entity().child_of(content).set<LayoutItem>({.width = SizeRule::grow(), .height = SizeRule::grow()}).set<BoxVisual>({}).set<Themed>({.box = ThemeColor::Surface, .radius = ThemeRadius::Window}).set<TableView>({.columns = {{.title = "Project", .width = SizeRule::grow(2), .sortable = true}, {.title = "Kind", .sortable = true}, {.title = "Member", .width = SizeRule::fixed(90)}, {.title = "Updated", .width = SizeRule::fixed(80), .align = LayoutJustify::End}, {.title = "Done", .width = SizeRule::fixed(60), .align = LayoutJustify::End}, {.title = "", .width = SizeRule::fixed(70), .resizable = false}}, .selection = {.mode = SelectionMode::Multiple}, .sort = {.column = 0}});
  const State<std::vector<int>> items{std::move(numbers)};
  const auto key = [](int i) { return i; };
  const auto project = [](int i) { return "Project " + std::to_string(i + 1); };
  const auto subject = [](int i) { return i % 3 == 0 ? "Website redesign" : i % 3 == 1 ? "Quarterly report"
                                                                                       : "Mobile app"; };
  const auto member = [](int i) { return "Member " + std::to_string(i % 17); };
  const auto updated = [](int i) { return std::to_string(((i * 7) % 59) + 1) + " min"; };
  const auto done = [](int i) { return std::to_string((i * 37) % 100) + "%"; };
  const auto open = [](flecs::entity cell, const State<int>&) {
    makeButton(cell, "Open", {.textSize = 13.0F, .padding = {10, 4, 10, 4}});
  };
  TableView& view = table.get_mut<TableView>();
  if (heights == Heights::Fit) {
    view.fitRows = true;
    bindTable(table, items, key, project, wrappedText, member, updated, done, open);
  } else if (heights == Heights::Given) {
    view.columns[0].width = view.columns[1].width = SizeRule::fit();
    bindTable(table, items, key, rowHeights(givenHeight), project, wrappedText, member, updated, done, open);
  } else {
    bindTable(table, items, key, project, subject, member, updated, done, open);
  }
}

Screen buildScreen(flecs::entity root, int rows, Rows kind, Heights heights) {
  flecs::world world = root.world();
  Screen screen;
  screen.layoutRoot = world.entity().child_of(root).set<LayoutContainer>({.direction = LayoutDirection::Row, .align = LayoutAlign::Stretch}).set<LayoutItem>({.width = SizeRule::fixed(static_cast<float>(windowWidth)), .height = SizeRule::fixed(static_cast<float>(windowHeight))}).set<BoxVisual>({}).set<Themed>({.box = ThemeColor::Window});

  // Sidebar.
  const flecs::entity sidebar = column(screen.layoutRoot, {.width = SizeRule::fixed(200)}, 4.0F, {12, 12, 12, 12});
  sidebar.set<BoxVisual>({}).set<Themed>({.box = ThemeColor::Surface});
  makeLabel(sidebar, "Workspace", 18.0F);
  for (const char* name : {"Inbox", "Today", "Upcoming", "Projects", "Reports", "Archive", "Team", "Calendar",
                           "Files", "Integrations", "Billing", "Settings"}) {
    makeButton(sidebar, name, {.role = ThemeColor::Surface, .padding = {10, 6, 10, 6}, .justify = LayoutJustify::Start});
  }

  // Main column: toolbar and content.
  const flecs::entity main = column(screen.layoutRoot, {.width = SizeRule::grow()}, 12.0F, {16, 12, 16, 16});
  const flecs::entity toolbar = row(main, {.width = SizeRule::grow()});
  makeLabel(toolbar, "Projects", 22.0F);
  spacer(toolbar);
  screen.clock = makeLabel(toolbar, "", 14.0F, ThemeColor::TextDim);
  screen.clock.get_mut<TextVisual>().features = "tnum";
  world.entity().child_of(toolbar).set<Dropdown>({.options = {"All", "Active", "Done", "Archived"}, .selected = 0});
  world.entity().child_of(toolbar).set<TextField>({.placeholder = "Search projects"})
      .set<LayoutItem>({.width = SizeRule::fixed(220)});
  makeButton(toolbar, "Export");
  makeButton(toolbar, "New project", {.role = ThemeColor::Accent});

  const flecs::entity content = row(main, {.width = SizeRule::grow(), .height = SizeRule::grow()}, 16.0F);
  content.get_mut<LayoutContainer>().align = LayoutAlign::Stretch;

  // The list.
  const auto numbers = [rows] {
    std::vector<int> all(static_cast<std::size_t>(rows));
    std::iota(all.begin(), all.end(), 0);
    return all;
  };
  if (kind == Rows::Table) {
    buildTable(content, numbers(), screen.list, heights);
  } else {
    screen.list = column(content, {.width = SizeRule::grow(), .height = SizeRule::grow()}, 2.0F, {4, 4, 4, 4})
                      .set<ScrollContainer>({})
                      .set<BoxVisual>({})
                      .set<Themed>({.box = ThemeColor::Surface, .radius = ThemeRadius::Window});
  }
  if (kind == Rows::List) {
    screen.list.set<ListView>({.selection = {.mode = SelectionMode::Multiple}, .fitRows = heights == Heights::Fit});
    const auto makeRow = [heights](flecs::entity list, const State<int>& number) {
      flecs::entity status;
      return buildListRow(list, number.peek(), status, heights == Heights::Fit ? wrappedText(number.peek()) : std::string{});
    };
    if (heights == Heights::Given) {
      bindList(screen.list, State<std::vector<int>>{numbers()}, [](int i) { return i; }, rowHeights(givenHeight), makeRow);
    } else {
      bindList(screen.list, State<std::vector<int>>{numbers()}, [](int i) { return i; }, makeRow);
    }
  }
  for (int i = 0; i < rows && kind == Rows::All; ++i) {
    flecs::entity status;
    const flecs::entity made = buildListRow(screen.list, i, status);
    screen.firstRow = i == 0 ? made : screen.firstRow;
    screen.rows.push_back(made);
    if (i == std::min(5, rows - 1)) {
      screen.rowStatus = status;
    }
  }

  // Settings column.
  const flecs::entity settings = column(content, {.width = SizeRule::fixed(320)}, 10.0F, {14, 12, 14, 14})
                                     .set<BoxVisual>({})
                                     .set<Themed>({.box = ThemeColor::Surface, .radius = ThemeRadius::Window});
  makeLabel(settings, "Details", 18.0F);
  for (const char* caption : {"Name", "Owner", "Client", "Budget", "Due date", "Tags"}) {
    const flecs::entity form = row(settings, {.width = SizeRule::grow()});
    makeLabel(form, caption, 14.0F, ThemeColor::TextDim).set<LayoutItem>({.width = SizeRule::fixed(70)});
    world.entity().child_of(form).set<TextField>({.placeholder = caption}).set<LayoutItem>({.width = SizeRule::grow()});
  }
  for (const char* label : {"Notify the team", "Public link", "Track time", "Require review"}) {
    world.entity().child_of(settings).set<Checkbox>({.checked = label[0] == 'N', .label = label});
  }
  for (const char* label : {"Dark mode", "Compact rows", "Auto-archive"}) {
    world.entity().child_of(settings).set<ToggleSwitch>({.on = label[0] == 'D', .label = label});
  }
  world.entity().child_of(settings).set<RadioGroup>({.options = {"Low", "Normal", "High"}, .selected = 1, .direction = LayoutDirection::Row});
  world.entity().child_of(settings).set<Slider>({.value = 0.4F}).set<LayoutItem>({.width = SizeRule::grow(), .height = SizeRule::fixed(20)});
  screen.paragraph = world.entity().child_of(settings).set<TextVisual>(
      {.text = "Changes are saved automatically and shared with everyone on the project. Archived projects stay "
               "searchable for a year before they are removed.",
       .size = 13.0F,
       .wrap = true}).set<Themed>({.text = ThemeColor::TextDim}).set<LayoutItem>({.width = SizeRule::grow()});
  const flecs::entity buttons = row(settings, {.width = SizeRule::grow()});
  spacer(buttons);
  makeButton(buttons, "Cancel");
  makeButton(buttons, "Save", {.role = ThemeColor::Accent});
  return screen;
}

enum Phase : std::uint8_t { kUi,
                            kAnimations,
                            kScroll,
                            kDetect,
                            kLayout,
                            kWidgets,
                            kTransforms,
                            kPointer,
                            kFocus,
                            kTextFields,
                            kSubmit,
                            kEndFrame,
                            kPhases };
constexpr const char* kPhaseNames[kPhases] = {"UiSystem::update", "animations", "scroll", "layout changes", "layout", "widgets",    "world transforms",
                                              "pointer",    "focus",     "text fields", "submit (draw list)", "endFrame (vsync)"};

double percentile(std::vector<double> values, double p) {
  std::sort(values.begin(), values.end());
  const auto index = static_cast<std::size_t>(std::lround(p * static_cast<double>(values.size() - 1)));
  return values[index];
}

// Expands every item of the Inspector's entity tree that has children (one level deeper
// per frame, as the tree lists the children of expanded entities in the next update).
void expandEntityTree(UiSystem& ui) {
  const flecs::entity tree = dev::entityTree(ui);
  if (!tree.is_valid()) {
    return;
  }
  TreeView& view = tree.ensure<TreeView>();
  bool more = false;
  for (std::size_t i = 0; i < view.items.size(); ++i) {
    const bool parent = view.items[i].hasChildren ||
                        (i + 1 < view.items.size() && view.items[i + 1].depth > view.items[i].depth);
    if (parent && !treeExpanded(view, view.items[i].key)) {
      view.expanded.push_back(view.items[i].key);
      more = true;
    }
  }
  if (more) {
    tree.modified<TreeView>();
  }
}

}  // namespace

int main(int argc, char** argv) {
  try {
    const int rows = argc > 1 ? std::max(1, std::atoi(argv[1])) : 200;
    const int frames = argc > 2 ? std::max(10, std::atoi(argv[2])) : 600;
    bool still = false;
    bool viaUi = false;  // "ui": UiSystem::update instead of the steps one by one
    bool inspector = false;
    bool redraw = false;
    std::string_view cover;  // "box", "material"
    Rows kind = Rows::All;  // "list", "table"
    Heights heights = Heights::Uniform;  // "fit", "heights"
    // What changes every frame (one of): "clock" (default), "row", "paragraph", "scroll", "far".
    std::string_view change = "clock";
    for (int i = 3; i < argc; ++i) {
      still = still || std::string_view{argv[i]} == "static";
      viaUi = viaUi || std::string_view{argv[i]} == "ui";
      inspector = inspector || std::string_view{argv[i]} == "inspector";
      redraw = redraw || std::string_view{argv[i]} == "redraw";
      if (std::string_view{argv[i]}.starts_with("size=") &&
          (std::sscanf(argv[i], "size=%dx%d", &windowWidth, &windowHeight) != 2 || windowWidth < 1 || windowHeight < 1)) {
        std::fprintf(stderr, "ui_bench: \"%s\" is not size=<width>x<height>\n", argv[i]);
        return EXIT_FAILURE;
      }
      if (std::string_view{argv[i]}.starts_with("cover=")) {
        cover = std::string_view{argv[i]}.substr(6);
      }
      kind = std::string_view{argv[i]} == "list" ? Rows::List : std::string_view{argv[i]} == "table" ? Rows::Table
                                                                                                     : kind;
      heights = std::string_view{argv[i]} == "fit" ? Heights::Fit : std::string_view{argv[i]} == "heights" ? Heights::Given
                                                                                                           : heights;
      for (const std::string_view name : {"row", "paragraph", "scroll", "far", "clock", "moves", "transition", "resizes", "growth"}) {
        change = argv[i] == name ? name : change;
      }
    }
    const bool moves = change == "moves" || change == "transition";
    const bool resizes = change == "resizes" || change == "growth";
    if (kind != Rows::All && (change == "row" || moves || resizes)) {
      std::fprintf(stderr, "ui_bench: \"%s\" changes a row that a \"list\" or \"table\" may not have\n", std::string{change}.c_str());
      return EXIT_FAILURE;
    }
    if (kind == Rows::All && heights != Heights::Uniform) {
      std::fprintf(stderr, "ui_bench: \"fit\" and \"heights\" are for a \"list\" or a \"table\"\n");
      return EXIT_FAILURE;
    }
    if (inspector && !dev::kAvailable) {
      std::fprintf(stderr, "ui_bench: \"inspector\" needs a build with PLUM_DEV_TOOLS=ON\n");
      return EXIT_FAILURE;
    }
    viaUi = viaUi || inspector || kind != Rows::All;  // bindings run in UiSystem::update
    fruit::Injector<IRenderer, IWindow, IImageCache, IFontCache> injector(getComponent);
    IWindow& window = *injector.get<IWindow*>();
    IRenderer& renderer = *injector.get<IRenderer*>();
    IFontCache& fonts = *injector.get<IFontCache*>();

    flecs::world world;
    std::optional<UiSystem> ui;
    if (viaUi) {
      ui.emplace(world);  // registers everything itself
    } else {
      registerSceneComponents(world);
      registerInteractionComponents(world);
      registerLayoutComponents(world);
      registerFocusComponents(world);
      registerTextFieldComponents(world, nullptr);
      registerScrollComponents(world);
      registerWidgetComponents(world);
      registerAnimationComponents(world);
    }
    registerImageAssets(world, *injector.get<IImageCache*>());
    registerFontAssets(world, fonts, "fonts/Inter-Regular.ttf");
    const FontHandle font = fonts.load("fonts/Inter-Regular.ttf");

    const flecs::entity root = world.entity().set<Transform2D>({});
    const Screen screen = buildScreen(root, rows, kind, heights);
    if (!cover.empty()) {
      registerMaterials(world, renderer, ui_bench_shaders());
      const flecs::entity over = world.entity().child_of(root).set<Transform2D>({}).set<DrawOrder>({.layer = 200}).set<BoxVisual>({.size = {windowWidth, windowHeight}, .color = {0.2F, 0.4F, 0.9F, 0.1F}, .pivot = {0, 0}});
      if (cover == "material") {
        over.set<MaterialVisual>({.material = "tint"});
      }
    }
    if (change == "transition" || change == "growth") {
      screen.list.set<LayoutTransition>({});
    }
    // What scrolls: a table makes that part in its first update.
    flecs::entity scrolls = screen.list;
    if (inspector) {
      dev::setEnabled(*ui, true);
    }

    PointerInteraction interaction;
    FocusManager focus;
    ScrollInteraction scrolling;
    std::vector<std::vector<double>> times(kPhases);
    std::vector<double> cpuTotal;
    std::vector<double> gpuTimes;
    RenderStats stats{};
    std::uint32_t maxDrawCalls = 0;
    const auto start = Clock::now();

    for (int frame = 0; frame < kWarmupFrames + frames; ++frame) {
      if (frame == kWarmupFrames) {
        font.font()->resetShapeCacheStats();
      }
      window.pollEvents();
      if (redraw) {
        renderer.setPartialRedraw(true);  // forgets the last frame
      }
      renderer.beginFrame(window.framebufferSize(), window.contentScale());
      const double seconds = std::chrono::duration<double>(Clock::now() - start).count();
      // Live activity: the pointer sweeps down the list, a wheel step every 30 frames, a clock.
      PointerState pointer{.position = {500.0F, 80.0F + static_cast<float>((frame * 3) % 600)}, .inside = true};
      if (frame % 30 == 29 && !still && change == "clock") {
        pointer.wheel.y = (frame / 30) % 8 < 4 ? -1.0F : 1.0F;
      }
      char clockText[32];
      std::snprintf(clockText, sizeof clockText, "%.2f s", static_cast<double>(seconds));
      if (kind == Rows::Table && scrolls == screen.list && tableHeader(screen.list, 0).is_valid()) {
        screen.list.children([&](flecs::entity part) {
          const ScrollContainer* scroll = part.try_get<ScrollContainer>();
          scrolls = scroll != nullptr && scroll->vertical ? part : scrolls;
        });
      }
      if (!still && change == "clock") {
        screen.clock.get_mut<TextVisual>().text = clockText;
      } else if (!still && change == "row") {
        screen.rowStatus.get_mut<TextVisual>().text = std::to_string(frame % 1000) + "%";
      } else if (!still && change == "paragraph") {
        screen.paragraph.get_mut<TextVisual>().text =
            "Saved " + std::to_string(frame % 1000) + " changes automatically and shared them with everyone on the project. "
            "Archived projects stay searchable for a year before they are removed.";
      } else if (!still && moves && frame % 10 == 0) {
        screen.firstRow.get_mut<LayoutItem>().height = SizeRule::fixed(frame % 20 == 0 ? 50.0F : 90.0F);
      } else if (!still && resizes && frame % 10 == 0) {
        for (const flecs::entity each : screen.rows) {
          each.get_mut<LayoutItem>().height = SizeRule::fixed(frame % 20 == 0 ? 50.0F : 90.0F);
        }
      } else if (!still && change == "scroll" && scrolls.has<ScrollContainer>()) {
        ScrollState& view = scrolls.get_mut<ScrollState>();
        view.offset.y = view.target.y = static_cast<float>((frame * 3) % 1500);
      } else if (!still && change == "far" && scrolls.has<ScrollContainer>()) {
        ScrollState& view = scrolls.get_mut<ScrollState>();
        view.offset.y = view.target.y = view.offset.y + 40.0F;
      }

      double phase[kPhases]{};
      auto mark = Clock::now();
      const auto lap = [&](Phase p) {
        const auto now = Clock::now();
        phase[p] = std::chrono::duration<double, std::milli>(now - mark).count();
        mark = now;
      };
      if (inspector && frame < kWarmupFrames) {
        expandEntityTree(*ui);
      }
      if (ui) {
        ui->update(root, {.pointer = pointer, .events = window.inputEvents(), .seconds = seconds}, renderer);
        lap(kUi);
        ui->draw(root, renderer);
        lap(kSubmit);
        renderer.endFrame();
        lap(kEndFrame);
      } else {
      updateAnimations(world, seconds);
      lap(kAnimations);
      scrolling.update(root, pointer, focus.focused(), window.inputEvents(), seconds);
      lap(kScroll);
      detectLayoutChanges(world);  // UiSystem::update runs it three times per frame
      lap(kDetect);
      updateLayoutIfChanged(screen.layoutRoot, glm::vec2{0.0F}, renderer);
      lap(kLayout);
      updateWidgets(world, renderer);
      lap(kWidgets);
      updateLayoutTransitions(world, renderer);
      updateWorldTransforms(root);
      updateSnapAttachments(world);
      lap(kTransforms);
      interaction.update(root, pointer);
      lap(kPointer);
      focus.update(root, window.inputEvents(), &interaction);
      lap(kFocus);
      updateTextFields(world, interaction, pointer, seconds, renderer);
      lap(kTextFields);
      submitDrawables(root, renderer);
      lap(kSubmit);
      renderer.endFrame();
      lap(kEndFrame);
      }

      if (frame >= kWarmupFrames) {
        double cpu = 0.0;
        for (int p = 0; p < kPhases; ++p) {
          times[static_cast<std::size_t>(p)].push_back(phase[p]);
          cpu += p == kEndFrame ? 0.0 : phase[p];
        }
        cpuTotal.push_back(cpu);
        stats = renderer.stats();
        gpuTimes.push_back(stats.gpuMilliseconds);
        maxDrawCalls = std::max(maxDrawCalls, stats.drawCalls);
      }
    }

    int entities = 0;
    world.each([&](flecs::entity e, const Transform2D&) {
      (void)e;
      ++entities;
    });
    const ShapeCacheStats shaping = font.font()->shapeCacheStats();
    const double shapes = static_cast<double>(shaping.hits + shaping.misses);

    std::printf("ui_bench: %d list rows, %d entities with a transform, %d frames (after %d warm-up)\n", rows, entities,
                frames, kWarmupFrames);
    const FramebufferSize pixels = window.framebufferSize();
    std::printf("framebuffer %dx%d, %s blending%s\n", pixels.width, pixels.height,
                renderer.stats().blending == ColorBlending::Linear ? "linear" : "sRGB", redraw ? ", every frame drawn whole" : "");
    std::printf("%-20s %9s %9s %9s\n", "phase (ms)", "mean", "median", "p95");
    for (int p = 0; p < kPhases; ++p) {
      const auto& t = times[static_cast<std::size_t>(p)];
      std::printf("%-20s %9.3f %9.3f %9.3f\n", kPhaseNames[p], std::accumulate(t.begin(), t.end(), 0.0) / static_cast<double>(t.size()),
                  percentile(t, 0.5), percentile(t, 0.95));
    }
    std::printf("%-20s %9.3f %9.3f %9.3f\n", "CPU total", std::accumulate(cpuTotal.begin(), cpuTotal.end(), 0.0) / static_cast<double>(cpuTotal.size()),
                percentile(cpuTotal, 0.5), percentile(cpuTotal, 0.95));
    std::printf("%-20s %9.3f %9.3f %9.3f\n", "GPU (bgfx timer)",
                std::accumulate(gpuTimes.begin(), gpuTimes.end(), 0.0) / static_cast<double>(gpuTimes.size()),
                percentile(gpuTimes, 0.5), percentile(gpuTimes, 0.95));
    std::printf("draw calls %u (max %u), quads %u, atlas pages %u, GPU %.3f ms (last frame)\n", stats.drawCalls,
                maxDrawCalls, stats.quads, stats.imagePages, static_cast<double>(stats.gpuMilliseconds));
    const ScrollState& scroll = scrolls.get<ScrollState>();
    std::printf("list viewport %.0f x %.0f, content %.0f x %.0f\n", static_cast<double>(scroll.viewport.x),
                static_cast<double>(scroll.viewport.y), static_cast<double>(scroll.content.x), static_cast<double>(scroll.content.y));
    if (inspector) {
      const flecs::entity tree = dev::entityTree(*ui);
      std::printf("Inspector entity tree: %zu items, all expanded\n",
                  tree.is_valid() ? tree.get<TreeView>().items.size() : std::size_t{0});
    }
    std::printf("shaped runs: %.1f per frame, %.2f%% cache hits, %zu cached strings\n", shapes / frames,
                shapes > 0 ? 100.0 * static_cast<double>(shaping.hits) / shapes : 0.0, shaping.entries);
    return EXIT_SUCCESS;
  } catch (const std::exception& error) {
    std::fprintf(stderr, "ui_bench: %s\n", error.what());
    return EXIT_FAILURE;
  }
}
