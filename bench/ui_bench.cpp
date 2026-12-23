// SPDX-License-Identifier: MPL-2.0
// Measures a realistic application screen: per-phase CPU time of the frame loop, draw calls,
// quads and shaped-run cache hits. Needs a GPU (the window stays hidden), like guide_images:
//
//   ./build/release/bench/ui_bench [rows] [frames] [static|clock|row|paragraph|scroll] [ui] [list] [inspector]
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
// scroll offset. They show what a small change costs in re-layout.
//
// endFrame() waits for vsync, so its time is reported apart from the CPU phases.
//
// "list" (implies "ui") makes the list a ListView: rows only for what is in view, so 10000
// and 100000 rows should cost about the same.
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
#include "plum/assets/image_cache.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/list_view.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/selection.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/platform/window_component.hpp"
#include "plum/render/renderer_component.hpp"
#include "plum/text/slug_font_data.hpp"

namespace {

using namespace plum;
using Clock = std::chrono::steady_clock;

constexpr int kWidth = 1280;
constexpr int kHeight = 800;
constexpr int kWarmupFrames = 30;

fruit::Component<IRenderer, IWindow, IImageCache, IFontCache> getComponent() {
  return fruit::createComponent()
      .registerProvider([] { return WindowConfig{.title = "ui bench", .width = kWidth, .height = kHeight, .visible = false}; })
      .registerProvider([] { return AssetConfig{.root = PLUM_BENCH_ASSETS_DIR}; })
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
  flecs::entity rowStatus;  // a label in the middle of the visible rows
  flecs::entity paragraph;
  int entities{};
};

flecs::entity buildListRow(flecs::entity list, int i, flecs::entity& status) {
  const flecs::entity item = row(list, {.width = SizeRule::grow()}, 12.0F, {10, 6, 10, 6})
                                 .set<BoxVisual>({})
                                 .set<Themed>({.box = ThemeColor::Surface, .interactive = true, .radius = ThemeRadius::Control})
                                 .add<Interactive>()
                                 .add<Focusable>();
  const flecs::entity text = column(item, {.width = SizeRule::grow()}, 2.0F);
  makeLabel(text, "Project " + std::to_string(i + 1) + ": " + (i % 3 == 0 ? "Website redesign" : i % 3 == 1 ? "Quarterly report"
                                                                                                            : "Mobile app"));
  makeLabel(text, "Updated " + std::to_string((i * 7) % 59 + 1) + " minutes ago by member " + std::to_string(i % 17), 12.0F,
            ThemeColor::TextDim);
  status = makeLabel(item, std::to_string((i * 37) % 100) + "%", 14.0F);
  status.get_mut<TextVisual>().features = "tnum";
  makeButton(item, "Open", {.textSize = 13.0F, .padding = {10, 4, 10, 4}});
  return item;
}

// `virtualized`: the rows are a ListView's, made for what is in view.
Screen buildScreen(flecs::entity root, int rows, bool virtualized) {
  flecs::world world = root.world();
  Screen screen;
  screen.layoutRoot = world.entity().child_of(root)
      .set<LayoutContainer>({.direction = LayoutDirection::Row, .align = LayoutAlign::Stretch})
      .set<LayoutItem>({.width = SizeRule::fixed(kWidth), .height = SizeRule::fixed(kHeight)})
      .set<BoxVisual>({})
      .set<Themed>({.box = ThemeColor::Window});

  // Sidebar.
  const flecs::entity sidebar = column(screen.layoutRoot, {.width = SizeRule::fixed(200)}, 4.0F, {12, 12, 12, 12});
  sidebar.set<BoxVisual>({}).set<Themed>({.box = ThemeColor::Surface});
  makeLabel(sidebar, "Workspace", 18.0F);
  for (const char* name : {"Inbox", "Today", "Upcoming", "Projects", "Reports", "Archive", "Team", "Calendar",
                           "Files", "Integrations", "Billing", "Settings"}) {
    makeButton(sidebar, name, {.role = ThemeColor::Surface, .padding = {10, 6, 10, 6}});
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
  screen.list = column(content, {.width = SizeRule::grow(), .height = SizeRule::grow()}, 2.0F, {4, 4, 4, 4})
                    .set<ScrollContainer>({})
                    .set<BoxVisual>({})
                    .set<Themed>({.box = ThemeColor::Surface, .radius = ThemeRadius::Window});
  if (virtualized) {
    std::vector<int> numbers(static_cast<std::size_t>(rows));
    std::iota(numbers.begin(), numbers.end(), 0);
    screen.list.set<ListView>({.selection = {.mode = SelectionMode::Multiple}});
    const auto makeRow = [](flecs::entity list, const State<int>& number) {
      flecs::entity status;
      return buildListRow(list, number.peek(), status);
    };
    bindList(screen.list, State<std::vector<int>>{std::move(numbers)}, [](int i) { return i; }, makeRow);
  }
  for (int i = 0; i < rows && !virtualized; ++i) {
    flecs::entity status;
    buildListRow(screen.list, i, status);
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
    bool virtualized = false;  // "list": a ListView, which makes rows for what is in view
    // What changes every frame (one of): "clock" (default), "row", "paragraph", "scroll".
    std::string_view change = "clock";
    for (int i = 3; i < argc; ++i) {
      still = still || std::string_view{argv[i]} == "static";
      viaUi = viaUi || std::string_view{argv[i]} == "ui";
      inspector = inspector || std::string_view{argv[i]} == "inspector";
      virtualized = virtualized || std::string_view{argv[i]} == "list";
      for (const std::string_view name : {"row", "paragraph", "scroll", "clock"}) {
        change = argv[i] == name ? name : change;
      }
    }
    if (virtualized && change == "row") {
      std::fprintf(stderr, "ui_bench: \"row\" changes a row that a \"list\" may not have\n");
      return EXIT_FAILURE;
    }
    if (inspector && !dev::kAvailable) {
      std::fprintf(stderr, "ui_bench: \"inspector\" needs a build with PLUM_DEV_TOOLS=ON\n");
      return EXIT_FAILURE;
    }
    viaUi = viaUi || inspector || virtualized;  // bindings run in UiSystem::update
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
    const Screen screen = buildScreen(root, rows, virtualized);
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
      renderer.beginFrame(window.framebufferSize(), window.contentScale());
      const float seconds = std::chrono::duration<float>(Clock::now() - start).count();
      // Live activity: the pointer sweeps down the list, a wheel step every 30 frames, a clock.
      PointerState pointer{.position = {500.0F, 80.0F + static_cast<float>((frame * 3) % 600)}, .inside = true};
      if (frame % 30 == 29 && !still && change == "clock") {
        pointer.wheel.y = (frame / 30) % 8 < 4 ? -1.0F : 1.0F;
      }
      char clockText[32];
      std::snprintf(clockText, sizeof clockText, "%.2f s", static_cast<double>(seconds));
      if (!still && change == "clock") {
        screen.clock.get_mut<TextVisual>().text = clockText;
      } else if (!still && change == "row") {
        screen.rowStatus.get_mut<TextVisual>().text = std::to_string(frame % 1000) + "%";
      } else if (!still && change == "paragraph") {
        screen.paragraph.get_mut<TextVisual>().text =
            "Saved " + std::to_string(frame % 1000) + " changes automatically and shared them with everyone on the project. "
            "Archived projects stay searchable for a year before they are removed.";
      } else if (!still && change == "scroll") {
        ScrollContainer& view = screen.list.get_mut<ScrollContainer>();
        view.offset.y = view.target.y = static_cast<float>((frame * 3) % 1500);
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
    const ScrollContainer& scroll = screen.list.get<ScrollContainer>();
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
