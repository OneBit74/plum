// The sandbox's composition root and frame loop. The scene is built by the other files
// (see sandbox.hpp): one per window, plus the background demo.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <optional>
#include <filesystem>
#include <cstdint>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#elif !defined(__EMSCRIPTEN__)
#include <sys/resource.h>
#endif

#include <flecs.h>
#include <fruit/fruit.h>

#include "plum/accessibility/accessibility_component.hpp"
#include "plum/app/application.hpp"
#include "plum/assets/font_cache.hpp"
#include "plum/assets/image_cache.hpp"
#include "plum/assets/program_directory.hpp"
#include "plum/core/profiling.hpp"
#include "plum/dev/dev_mode.hpp"
#include "plum/dev/template_files.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/template_folder.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/platform/window_component.hpp"
#include "plum/render/renderer_component.hpp"
#include "sandbox.hpp"
#include "sandbox_templates.hpp"

namespace {

using namespace sandbox;  // and through it, plum

std::filesystem::path assetsDir() {
  const char* overridden = std::getenv("PLUM_ASSETS_DIR");
  // An absolute directory, or (Windows) one next to the program.
  return overridden != nullptr ? std::filesystem::path{overridden} : programDirectory() / PLUM_SANDBOX_ASSETS_DIR;
}

// The composition root: the only place that knows which implementations are used.
fruit::Component<Application, IRenderer, IWindow, IWindowSystem, IClipboard,
                 IImageCache, IFontCache, IAccessibility, SettingsStore>
getRootComponent() {
  return fruit::createComponent()
      // The main window opens where and as large as it was left.
      .registerProvider([](SettingsStore* settings) {
        return restoredWindowConfig(*settings, "window/main", {.title = "PLUM sandbox", .width = 1280, .height = 720});
      })
      .registerProvider([] { return AssetConfig{.root = assetsDir()}; })
      // Settings and the layout kept between runs (a file per user; localStorage on the
      // web; PLUM_SETTINGS_PATH=none: a fresh start that saves nothing).
      .registerProvider([] { return SettingsConfig{.saveBetweenRuns = true, .application = "PLUM sandbox"}; })
      .install(getSettingsComponent)
      .install(getWindowComponent)
      .install(getRendererComponent)
      .install(getImageCacheComponent)
      .install(getFontCacheComponent)
      .install(getAccessibilityComponent);  // screen readers (AccessKit on macOS)
}

}  // namespace

// The process's CPU use (user + system time, as a share of one core) and the frames
// drawn per second, measured each second by a thread of its own (it keeps measuring while
// the main loop sleeps). Shown in the stats line; SANDBOX_REPORT_CPU=1 also prints them.
std::atomic<std::uint64_t> framesDrawn{0};
std::atomic<float> cpuPercent{0.0F};
std::atomic<float> framesPerSecond{0.0F};

void startCpuMeasurement() {
#if !defined(__EMSCRIPTEN__)
  const char* value = std::getenv("SANDBOX_REPORT_CPU");
  const bool print = value != nullptr && std::string_view{value} == "1";
  std::thread([print] {
    PLUM_THREAD_NAME("CPU measurement");
    const auto cpuSeconds = [] {
#if defined(_WIN32)
      FILETIME created{}, exited{}, kernel{}, user{};
      GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
      const auto seconds = [](FILETIME t) {  // counted in 100 ns
        return ((static_cast<double>(t.dwHighDateTime) * 4294967296.0) + static_cast<double>(t.dwLowDateTime)) / 1e7;
      };
      return seconds(kernel) + seconds(user);
#else
      rusage usage{};
      getrusage(RUSAGE_SELF, &usage);
      const auto seconds = [](timeval t) { return static_cast<double>(t.tv_sec) + (static_cast<double>(t.tv_usec) / 1e6); };
      return seconds(usage.ru_utime) + seconds(usage.ru_stime);
#endif
    };
    double lastCpu = cpuSeconds();
    std::uint64_t lastFrames = framesDrawn.load();
    for (;;) {
      std::this_thread::sleep_for(std::chrono::seconds(1));
      const double cpu = cpuSeconds();
      const std::uint64_t frames = framesDrawn.load();
      cpuPercent = static_cast<float>((cpu - lastCpu) * 100.0);
      framesPerSecond = static_cast<float>(frames - lastFrames);
      PLUM_PLOT("Sandbox CPU %", static_cast<double>(cpuPercent.load()));
      PLUM_PLOT("Sandbox frames/s", static_cast<double>(framesPerSecond.load()));
      if (print) {
        report("cpu %.1f%% of a core, %.0f frames/s", static_cast<double>(cpuPercent.load()),
               static_cast<double>(framesPerSecond.load()));
      }
      lastCpu = cpu;
      lastFrames = frames;
    }
  }).detach();
#endif
}

int main() {
  PLUM_THREAD_NAME("Main");
  PLUM_PLOT_PERCENT("Sandbox CPU %");
  try {
    fruit::Injector<Application, IRenderer, IWindow, IWindowSystem, IClipboard,
                    IImageCache, IFontCache, IAccessibility, SettingsStore>
        injector(getRootComponent);
    const IWindow* window = injector.get<IWindow*>();
    IImageCache* images = injector.get<IImageCache*>();
    // The font starts with ASCII; other characters get glyphs when text first uses them.
    const FontHandle fontHandle =
        injector.get<IFontCache*>()->load("fonts/Inter-Regular.ttf");
    // Hebrew and Arabic come from fallback fonts (Inter has neither). The handle keeps
    // them loaded; the scene's default font is the same cached font, so it gets them too.
    fontHandle.setFallbacks({injector.get<IFontCache*>()->load("fonts/NotoSansHebrew-Regular.ttf"),
                             injector.get<IFontCache*>()->load("fonts/NotoSansArabic-Regular.ttf")});
    const ImageHandle icon = images->load("images/icon-128.png");
    int frame = 0;

    flecs::world world;
    // Every UI component, and the per-frame steps in their order (see the loop below).
    UiSystem ui(world, injector.get<IClipboard*>());
    // Work posted from other threads (UiPoster) wakes the loop when it sleeps.
    IWindow* wakeable = injector.get<IWindow*>();
    setUiWakeup(world, [wakeable] { wakeable->wake(); });
    IAccessibility* access = injector.get<IAccessibility*>();
    ui.setAccessibility(access);
    // Native windows (the Settings window's Mirror, the Inspector) get OS windows of their own.
    IWindowSystem* windows = injector.get<IWindowSystem*>();
    windowSystem = windows;
    mainWindow = injector.get<IWindow*>();
    for (const Monitor& monitor : windows->monitors()) {
      report("monitor %s%s %.0fx%.0f at %.0f,%.0f, work %.0fx%.0f at %.0f,%.0f, scale %.1f", monitor.primary ? "(primary) " : "",
             monitor.name.c_str(), static_cast<double>(monitor.size.x), static_cast<double>(monitor.size.y),
             static_cast<double>(monitor.position.x), static_cast<double>(monitor.position.y),
             static_cast<double>(monitor.workSize.x), static_cast<double>(monitor.workSize.y),
             static_cast<double>(monitor.workPosition.x), static_cast<double>(monitor.workPosition.y),
             static_cast<double>(monitor.contentScale));
    }
    ui.setWindowSystem(windows, injector.get<IWindow*>());
    // Persistent States (and view state, see Persist) are saved as they change.
    SettingsStore* settings = injector.get<SettingsStore*>();
    ui.setSettings(settings, "window/main");  // and the main window's place and size
    report("settings in %s", settings->location().empty() ? "memory only" : settings->location().c_str());
    // Dev mode: F12 (or Settings > Dev mode) opens the Inspector. After the window system,
    // settings and screen readers are set: the Inspector shares them. Nothing in builds
    // without dev tools.
    dev::install(ui, {.clipboard = injector.get<IClipboard*>()});
    // The sandbox's own component for the Inspector: edited there, and listed under
    // "Sandbox" in its Add component list.
    reflect<ClickCounter>(world, ComponentRole::Editable, "Sandbox").member(&ClickCounter::clicks, "clicks");
    // The template files of sandbox/templates, compiled in. With dev tools the running
    // sandbox follows the files in the source tree: change gallery_card.plum and the
    // Gallery's cards change.
    for (const TemplateProblem& problem : defineTemplates(world, sandbox_templates())) {
      report("template file %s: %s", problem.file.c_str(), problem.message.c_str());
    }
    dev::watchTemplates(world, sandbox_templates(), {.reloaded = [](const dev::TemplateReload& reload) {
      report("template file %s %s", reload.file.c_str(),
             reload.error.empty() ? "taken" : ("line " + std::to_string(reload.line) + ": " + reload.error).c_str());
    }});
    uiSystem = &ui;
    registerImageAssets(world, *images);
    // Text in the scene without a font of its own uses this one.
    registerFontAssets(world, *injector.get<IFontCache*>(), "fonts/Inter-Regular.ttf");
    const flecs::entity root = world.entity("scene").set<Transform2D>({});
    // First, so its entities draw before the windows' where layer and z are equal.
    buildDemo(root, icon, *images);
    if (debugAtlasEnabled()) {
      buildAtlasDebug(root);
    }
    remembered(buildCard(root), "card");
    const flecs::entity panel = buildLayoutPanel(root);
    // Resize grip (the engine widget): drag it to change the panel's width; its rows and
    // fields shrink with it, down to what their content needs.
    spawn(panel, DrawOrder{.z = 1.0F}, ResizeHandle{.max = {640.0F, 0.0F}}, Persist{"layout panel/grip"});
    buildScrollList(root, *settings);
    buildAccentPicker(root);
    buildSettings(root, *settings);
    buildWidgets(root);
    buildGallery(root);
    // A global shortcut: keys nobody focused handled reach the root. F5 puts the dragged
    // panel, card and list back where they started (their Home).
    root.observe<KeyInput>([](flecs::entity self, KeyInput& input) {
      if (input.event.key == Key::F5 && input.event.action == KeyAction::Press) {
        self.world().each([](const Home& home, Transform2D& transform) { transform.position = home.position; });
        input.handled = true;
      }
    });

    startCpuMeasurement();
    // Frames only when something changes (input, motion, a blinking caret...);
    // SANDBOX_CONTINUOUS=1 draws every display refresh instead.
    Application* app = injector.get<Application*>();
    app->setWindowSystem(windows);  // input in any window wakes the loop
    const char* continuous = std::getenv("SANDBOX_CONTINUOUS");
    app->setOnDemand(continuous == nullptr || std::string_view{continuous} != "1");
    app->run([&](IRenderer& target) {
      // The application's clock stops while it is paused (minimized, a hidden page), so
      // animations continue where they were.
      const auto seconds = static_cast<float>(app->seconds());
      ++frame;
      updateAccessView(root, *access, target.contentScale());  // the Gallery's screen-reader page
      // The Full screen switch shows the window's state, whoever changed it.
      if (const ToggleSwitch* toggle = fullscreenSwitch.try_get<ToggleSwitch>();
          toggle != nullptr && toggle->on != window->isFullscreen()) {
        fullscreenSwitch.ensure<ToggleSwitch>().on = window->isFullscreen();
        fullscreenSwitch.modified<ToggleSwitch>();
      }
      ui.update(root, uiInput(*window, seconds), target);  // animations, layout, input, widgets
      // The Dev mode switch shows whether dev mode is on, whoever changed it (F12, the
      // Inspector's close button); shown from the next frame.
      if (const ToggleSwitch* toggle = devModeSwitch.try_get<ToggleSwitch>();
          toggle != nullptr && toggle->on != dev::isEnabled(ui)) {
        devModeSwitch.ensure<ToggleSwitch>().on = dev::isEnabled(ui);
        devModeSwitch.modified<ToggleSwitch>();
        report("dev mode %s", dev::isEnabled(ui) ? "on" : "off");
      }
      // In a browser the Inspector is a window inside the page: its title and close button
      // are reported like the sandbox's anchors, for the browser test.
      static flecs::entity anchoredInspector;
      if (const flecs::entity inspector = dev::inspectorWindow(ui);
          inspector.is_valid() && inspector != anchoredInspector && inspector.has<InCanvasWindow>()) {
        anchoredInspector = inspector;
        const InCanvasWindow inPage = inspector.get<InCanvasWindow>();  // a copy: set() below may move it
        inPage.title.set<Anchor>({"InspectorTitle"});
        inPage.close.set<Anchor>({"InspectorClose"});
        logAnchorsWhenLaidOut(inspector);
      }
      // The entity tree's first row (the sandbox's root), once the Inspector made it.
      static flecs::entity anchoredRow;
      if (const flecs::entity inspector = dev::inspectorWindow(ui);
          inspector.is_valid() && inspector.has<InCanvasWindow>()) {  // dev mode on, in the page
        const flecs::entity row = treeRow(dev::entityTree(ui), root.id());
        // Only once laid out (its tab in front): the Inspector's anchors are logged together.
        if (row.is_valid() && row != anchoredRow && row.has<LayoutRect>()) {
          anchoredRow = row;
          row.set<Anchor>({"InspectorRoot"});
          logAnchorsWhenLaidOut(row);
        }
      }
      // The detail panel's editor of the root's x position, once the root is selected (the
      // browser test steps it), and the Inspector's undo steps.
      static flecs::entity anchoredX;
      if (const flecs::entity inspector = dev::inspectorWindow(ui);
          inspector.is_valid() && inspector.has<InCanvasWindow>() && dev::selected(ui) == root) {
        const flecs::entity x = dev::detailEditor(ui, world.component<Transform2D>(), "position.x");
        if (x.is_valid() && x != anchoredX && x.get<NumberField>().field.is_valid()) {
          anchoredX = x;
          x.get<NumberField>().field.set<Anchor>({"InspectorPositionX"});
          logAnchorsWhenLaidOut(x);
        }
      }
      // Its Templates tab, the Gallery's card in there and that template's gap (the browser
      // test edits it), and whether the cards follow the template.
      if (const flecs::entity inspector = dev::inspectorWindow(ui);
          inspector.is_valid() && inspector.has<InCanvasWindow>()) {
        const auto anchorOnce = [](flecs::entity& known, flecs::entity e, const char* name) {
          for (flecs::entity p = e; p.is_valid() && p.id() != 0; p = p.parent()) {
            if (p.has<Hidden>()) {
              return;  // on a tab in the background
            }
          }
          if (e.is_valid() && e != known) {
            known = e;
            e.set<Anchor>({name});
            logAnchorsWhenLaidOut(e);
          }
        };
        static flecs::entity anchoredTab;
        inspector.world().each([&](flecs::entity tab, const Tab&) {
          tab.children([&](flecs::entity label) {
            if (const TextVisual* text = label.try_get<TextVisual>(); text != nullptr && text->text == "Templates") {
              anchorOnce(anchoredTab, tab, "InspectorTemplates");
            }
          });
        });
        const flecs::entity card = findTemplate(world, "GalleryCard");
        static flecs::entity anchoredCard;
        static flecs::entity anchoredGap;
        if (card.is_valid()) {
          anchorOnce(anchoredCard, treeRow(dev::templateTree(ui), card.id()), "InspectorCard");
          if (const flecs::entity gap = dev::detailEditor(ui, world.component<LayoutContainer>(), "gap");
              gap.is_valid() && dev::selected(ui) == card && gap.get<NumberField>().field.is_valid()) {
            const flecs::entity field = gap.get<NumberField>().field;
            anchorOnce(anchoredGap, field, "InspectorGap");
            // Again when the detail panel scrolls: it starts below the panel's edge.
            static glm::vec2 reportedAt{0.0F};
            if (const WorldTransform2D* placed = field.try_get<WorldTransform2D>();
                placed != nullptr && glm::vec2{placed->matrix[2]} != reportedAt) {
              reportedAt = glm::vec2{placed->matrix[2]};
              logAnchorsWhenLaidOut(field);
            }
          }
        }
      }
      static std::optional<float> reportedGap;
      if (const flecs::entity card = findTemplate(world, "GalleryCard"); card.is_valid() && dev::isEnabled(ui)) {
        const float gap = card.get<LayoutContainer>().gap;
        if (reportedGap && gap != *reportedGap) {
          const std::vector<flecs::entity> cards = instancesOf(card);
          const auto following = std::ranges::count_if(
              cards, [gap](flecs::entity c) { return c.get<LayoutContainer>().gap == gap; });
          report("template GalleryCard gap %.0f, %d of %d cards follow", static_cast<double>(gap),
                 static_cast<int>(following), static_cast<int>(cards.size()));
        }
        reportedGap = gap;
      }
      static std::string reportedUndo;
      if (const UndoStack* history = dev::undoStack(ui);
          history != nullptr && history->undoLabel().get() != reportedUndo) {
        reportedUndo = history->undoLabel().get();
        report("inspector can undo %s", reportedUndo.empty() ? "nothing" : reportedUndo.c_str());
      }
      static bool reportedSelectMode = false;
      if (dev::selectMode(ui) != reportedSelectMode) {
        reportedSelectMode = dev::selectMode(ui);
        report("inspector select mode %s", reportedSelectMode ? "on" : "off");
      }
      // What the Inspector selects (its entity tree, or a click in select mode).
      static flecs::entity reportedSelection;
      if (const flecs::entity selected = dev::selected(ui); selected != reportedSelection) {
        reportedSelection = selected;
        report("inspector selected %s", selected.is_valid() ? (std::string{selected.name().c_str()} + " #" +
                                                               std::to_string(static_cast<std::uint32_t>(selected.id())))
                                                                  .c_str()
                                                            : "nothing");
      }
      // The selection's handles, whenever the selection or the Inspector's last undo step
      // changes: the browser test turns, moves, resizes and scales the selection with them.
      static flecs::entity reportedHandles;
      static std::string reportedHandlesStep;
      if (const flecs::entity selected = dev::selected(ui);
          selected != reportedHandles || (dev::undoStack(ui) != nullptr && dev::undoStack(ui)->undoLabel().get() != reportedHandlesStep)) {
        if (const std::optional<glm::vec2> rotate = dev::handlePosition(ui, dev::Handle::Rotate); rotate) {
          reportedHandles = selected;
          reportedHandlesStep = dev::undoStack(ui)->undoLabel().get();
          for (const auto& [name, which] : {std::pair{"Rotate", dev::Handle::Rotate}, std::pair{"Pivot", dev::Handle::Pivot},
                                            std::pair{"Move", dev::Handle::Move}, std::pair{"Right", dev::Handle::Right},
                                            std::pair{"BottomRight", dev::Handle::BottomRight}}) {
            const glm::vec2 at = dev::handlePosition(ui, which).value_or(glm::vec2{-1.0F});  // -1: none
            report("anchor Inspector%s %.1f %.1f 8 8", name, static_cast<double>(at.x), static_cast<double>(at.y));
          }
        }
      }
      // What the label at the pointer says while a handle is dragged.
      static std::string reportedReadout;
      if (std::string readout = dev::handleReadout(ui); readout != reportedReadout) {
        reportedReadout = std::move(readout);
        report("inspector drag %s", reportedReadout.empty() ? "over" : reportedReadout.c_str());
      }
      // The render view: its zoom and the selection's handles in it whenever they move (a
      // new selection, an undo step, a zoom or pan), and what is under the pointer in it.
      static std::optional<glm::mat3> reportedView;
      static flecs::entity reportedViewSelection;
      static std::string reportedViewStep;
      if (const std::optional<glm::mat3> view = dev::renderViewTransform(ui);
          view != reportedView || dev::selected(ui) != reportedViewSelection ||
          (dev::undoStack(ui) != nullptr && dev::undoStack(ui)->undoLabel().get() != reportedViewStep)) {
        reportedView = view;
        reportedViewSelection = dev::selected(ui);
        reportedViewStep = dev::undoStack(ui) != nullptr ? dev::undoStack(ui)->undoLabel().get() : std::string{};
        if (view) {
          report("inspector view zoom %.0f%%", static_cast<double>(glm::length(glm::vec2{(*view)[0]}) * 100.0F));
          for (const auto& [name, which] : {std::pair{"Move", dev::Handle::Move}, std::pair{"Right", dev::Handle::Right}}) {
            const glm::vec2 at = dev::renderViewHandlePosition(ui, which).value_or(glm::vec2{-1.0F});  // -1: none
            report("anchor InspectorView%s %.1f %.1f 8 8", name, static_cast<double>(at.x), static_cast<double>(at.y));
          }
        }
      }
      static flecs::entity reportedViewHover;
      if (const flecs::entity hovered = dev::renderViewHovered(ui); hovered != reportedViewHover) {
        reportedViewHover = hovered;
        if (hovered.is_valid()) {
          report("inspector view hovers #%u", static_cast<std::uint32_t>(hovered.id()));
        }
      }
      // The Assets panel: what is selected there, and (in the page) its tab and first row.
      static std::string reportedAsset;
      if (std::string asset = dev::selectedAsset(ui); asset != reportedAsset) {
        reportedAsset = std::move(asset);
        report("inspector asset %s", reportedAsset.empty() ? "nothing" : reportedAsset.c_str());
      }
      static flecs::entity anchoredAssetsTab;
      static flecs::entity anchoredAsset;
      // The Theme tab and its New button.
      static flecs::entity anchoredThemeTab;
      static flecs::entity anchoredNewTheme;
      if (const flecs::entity inspector = dev::inspectorWindow(ui);
          inspector.is_valid() && inspector.has<InCanvasWindow>()) {
        const auto anchorAs = [](flecs::entity& known, flecs::entity e, const char* name) {
          known = e;
          e.set<Anchor>({name});
          logAnchorsWhenLaidOut(e);
        };
        if (!anchoredThemeTab.is_alive()) {
          flecs::entity found;
          inspector.world().each([&](flecs::entity tab, const Tab&) {
            tab.children([&](flecs::entity label) {
              const TextVisual* text = label.try_get<TextVisual>();
              found = text != nullptr && text->text == "Theme" ? tab : found;
            });
          });
          if (found.is_valid()) {
            anchorAs(anchoredThemeTab, found, "InspectorThemeTab");
          }
        }
        const flecs::entity page = dev::themeList(ui).parent();
        if (!anchoredNewTheme.is_alive() && !page.has<Hidden>()) {
          flecs::entity found;
          inspector.world().each([&](flecs::entity e, const Button& button) {
            const bool isNew = button.label.is_alive() && button.label.get<TextVisual>().text == "New";
            found = isNew && e.parent().parent() == page ? e : found;
          });
          if (found.is_valid()) {
            anchorAs(anchoredNewTheme, found, "InspectorNewTheme");
          }
        }
      }
      if (const flecs::entity inspector = dev::inspectorWindow(ui);
          inspector.is_valid() && inspector.has<InCanvasWindow>()) {
        if (!anchoredAssetsTab.is_alive()) {
          inspector.world().each([&](flecs::entity tab, const Tab&) {
            tab.children([&](flecs::entity label) {
              const TextVisual* text = label.try_get<TextVisual>();
              if (text != nullptr && text->text == "Assets") {
                anchoredAssetsTab = tab;
              }
            });
          });
          if (anchoredAssetsTab.is_alive()) {
            anchoredAssetsTab.set<Anchor>({"InspectorAssetsTab"});
            logAnchorsWhenLaidOut(anchoredAssetsTab);
          }
        }
        const std::vector<TreeItem>& items = dev::assetTree(ui).get<TreeView>().items;
        const flecs::entity row = items.empty() ? flecs::entity{} : treeRow(dev::assetTree(ui), items.front().key);
        if (row.is_valid() && row != anchoredAsset && row.has<LayoutRect>()) {
          anchoredAsset = row;
          row.set<Anchor>({"InspectorAsset"});
          logAnchorsWhenLaidOut(row);
        }
        // The selected image's row: the browser test drags it onto the render view.
        static flecs::entity anchoredImage;
        const std::optional<std::uint64_t>& chosen = dev::assetTree(ui).get<TreeView>().selected;
        if (const flecs::entity image = chosen ? treeRow(dev::assetTree(ui), *chosen) : flecs::entity{};
            reportedAsset.ends_with(".png") && image.is_valid() && image != anchoredImage && image.has<LayoutRect>()) {
          anchoredImage = image;
          image.set<Anchor>({"InspectorAssetImage"});
          logAnchorsWhenLaidOut(image);
        }
      }
      // The Inspector's Undo button (in the page), for the browser test.
      static flecs::entity anchoredUndo;
      if (const flecs::entity inspector = dev::inspectorWindow(ui);
          inspector.is_valid() && inspector.has<InCanvasWindow>() && !anchoredUndo.is_alive()) {
        inspector.world().each([&](flecs::entity button, const Button& b) {
          const TextVisual* text = b.label.is_alive() ? b.label.try_get<TextVisual>() : nullptr;
          if (text != nullptr && text->text == "Undo" && !anchoredUndo.is_alive()) {
            anchoredUndo = button;
            button.set<Anchor>({"InspectorUndo"});
            logAnchorsWhenLaidOut(button);
          }
        });
      }
      PLUM_ZONE_SCOPED_N("Sandbox stats and draw");
      if (frame == 2) {  // after the first full layout (the frame counter counts from 0)
        logAnchors(world);
      }
      // Statistics of the previous frame, the CPU use and the frame rate (web: no CPU figure).
      const RenderStats stats = target.stats();
      char line[160];
      std::snprintf(line, sizeof line, "last frame: %u draw calls, %u quads", stats.drawCalls, stats.quads);
      statsLine.ensure<TextVisual>().text = line;
#if defined(__EMSCRIPTEN__)
      // No CPU figure in a browser; frames per second counted here.
      static int counted = 0;
      static float countStart = seconds;
      ++counted;
      if (seconds - countStart >= 1.0F) {
        framesPerSecond = static_cast<float>(counted) / (seconds - countStart);
        counted = 0;
        countStart = seconds;
      }
      std::snprintf(line, sizeof line, "%.0f frames/s", static_cast<double>(framesPerSecond.load()));
#else
      std::snprintf(line, sizeof line, "CPU %.0f %% \xC2\xB7 GPU %.1f ms \xC2\xB7 %.0f/s",
                    static_cast<double>(cpuPercent.load()), static_cast<double>(stats.gpuMilliseconds),
                    static_cast<double>(framesPerSecond.load()));
#endif
      cpuLine.ensure<TextVisual>().text = line;
      ui.draw(root, target);  // focus ring included (an entity)
      ++framesDrawn;
      // On-demand frames: the next one when the UI needs it, and at least once a second so
      // the stats line stays current.
      app->requestFrameIn(std::min(static_cast<double>(UiSystem::nextFrameIn(world)), 1.0));
    });
  } catch (const std::exception& error) {
    std::fprintf(stderr, "fatal: %s\n", error.what());
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}