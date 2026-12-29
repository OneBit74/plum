// SPDX-License-Identifier: MIT-0
// The sandbox's composition root and frame loop. The scene is in scene.hpp, built by the
// other files (see sandbox.hpp): one per window, plus the background demo.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <memory>
#include <cstdint>
#include <string>
#include <string_view>
#include <thread>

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
#include "plum/ecs/ui.hpp"
#include "plum/platform/window_component.hpp"
#include "plum/render/renderer_component.hpp"
#include "own_textures.hpp"
#include "sandbox.hpp"
#include "scene.hpp"

namespace {

using namespace sandbox;  // and through it, plum

std::filesystem::path assetsDir() {
  const char* overridden = std::getenv("PLUM_ASSETS_DIR");
  // An absolute directory, or (Windows) one next to the program.
  return overridden != nullptr ? std::filesystem::path{overridden} : programDirectory() / PLUM_APP_ASSETS_DIR;
}

// The composition root: the only place that knows which implementations are used.
fruit::Component<Application, IRenderer, IWindow, IWindowSystem, IClipboard, IFileDialogs, ISystemMenu, IUrlOpener, IPageAddress,
                 IImageCache, IFontCache, IAccessibility, SettingsStore>
getRootComponent() {
  return fruit::createComponent()
      // The main window opens where and as large as it was left.
      .registerProvider([](SettingsStore* settings) {
        return restoredWindowConfig(*settings, "window/main",
                                    {.title = "PLUM sandbox", .width = 1280, .height = 720, .applicationId = PLUM_APP_ID});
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
    fruit::Injector<Application, IRenderer, IWindow, IWindowSystem, IClipboard, IFileDialogs, ISystemMenu, IUrlOpener, IPageAddress,
                    IImageCache, IFontCache, IAccessibility, SettingsStore>
        injector(getRootComponent);
    IWindow* window = injector.get<IWindow*>();
    IImageCache* images = injector.get<IImageCache*>();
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
    mainWindow = window;
    colorBlending = injector.get<IRenderer*>()->stats().blending;
    for (const Monitor& monitor : windows->monitors()) {
      report("monitor %s%s %.0fx%.0f at %.0f,%.0f, work %.0fx%.0f at %.0f,%.0f, scale %.1f", monitor.primary ? "(primary) " : "",
             monitor.name.c_str(), static_cast<double>(monitor.size.x), static_cast<double>(monitor.size.y),
             static_cast<double>(monitor.position.x), static_cast<double>(monitor.position.y),
             static_cast<double>(monitor.workSize.x), static_cast<double>(monitor.workSize.y),
             static_cast<double>(monitor.workPosition.x), static_cast<double>(monitor.workPosition.y),
             static_cast<double>(monitor.contentScale));
    }
    ui.setWindowSystem(windows, injector.get<IWindow*>());
    ui.setFileDialogs(injector.get<IFileDialogs*>());  // the Files window
    ui.setSystemMenu(injector.get<ISystemMenu*>());  // the menu bar (menu_bar.cpp)
    ui.setUrlOpener(injector.get<IUrlOpener*>());    // links (the Gallery's Text page)
    // Persistent States (and view state, see Persist) are saved as they change.
    SettingsStore* settings = injector.get<SettingsStore*>();
    ui.setSettings(settings, "window/main");  // and the main window's place and size
    report("settings in %s", settings->location().empty() ? "memory only" : settings->location().c_str());
    // The Picture window's textures, made with bgfx by the sandbox itself.
    const std::unique_ptr<IOwnTextures> ownTextures = makeOwnTextures(*injector.get<IRenderer*>());
    // Everything on the screen (scene.cpp). After the window system, settings and screen
    // readers are set: the Inspector shares them.
    Scene scene{world, ui, {.images = images, .fonts = injector.get<IFontCache*>(), .settings = settings, .access = access, .clipboard = injector.get<IClipboard*>(), .renderer = injector.get<IRenderer*>(), .address = injector.get<IPageAddress*>(), .ownTextures = ownTextures.get()}};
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
      const double seconds = app->seconds();
      scene.update(*window, seconds, target);
      PLUM_ZONE_SCOPED_N("Sandbox stats and draw");
      // Statistics of the previous frame, the CPU use and the frame rate (web: no CPU figure).
      const RenderStats stats = target.stats();
      char line[160];
      std::snprintf(line, sizeof line, "last frame: %u draw calls, %u quads", stats.drawCalls, stats.quads);
      statsLine.ensure<TextVisual>().text = line;
#if defined(__EMSCRIPTEN__)
      // No CPU figure in a browser; frames per second counted here.
      static int counted = 0;
      static double countStart = seconds;
      ++counted;
      if (seconds - countStart >= 1.0) {
        framesPerSecond = static_cast<float>(counted / (seconds - countStart));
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
      ui.draw(scene.root(), target);  // focus ring included (an entity)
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
