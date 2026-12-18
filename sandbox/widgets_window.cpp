// The Widgets window: tabs with number fields, progress bars (one filled by a worker
// thread through UiPoster) and dropdown variants.
#include "sandbox.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "engine/core/state.hpp"
#include "engine/ecs/animation.hpp"
#include "engine/ecs/bindings.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/modal.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/theme.hpp"
#include "engine/ecs/ui_thread.hpp"
#include "engine/ecs/widgets.hpp"

namespace sandbox {

// The newer widgets on three tabs: number fields driving a progress bar, a filling and an
// indeterminate progress bar, a dropdown with groups and a disabled option, a multi-select.
// Changes are reported, for tools/web-interaction-test.mjs.
flecs::entity buildWidgets(flecs::entity root) {
  const flecs::entity window = makeWindow(root, {.position = {250.0F, 355.0F}, .width = SizeRule::fixed(215.0F),
                                                 .gap = 8, .layer = 3, .title = "Widgets"});
  const flecs::entity tabs =
      child(window)
          .set<Tabs>({.labels = {"Numbers", "Progress", "Lists"},
                      .size = 14.0F,
                      .reorderable = true,
                      .detachable = true,
                      .group = "widgets"})
          .set<Anchor>({"WidgetTabs"})
          .set<Persist>({"widgets/tabs"})  // order and selection kept between runs
          .set<Tooltip>({.text = "Click a tab, or focus one and use Left/Right; drag tabs to reorder, or out "
                                 "into a window of their own"});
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
  const auto page = [&tabs] {
    return child(tabs).set<LayoutContainer>(
        {.direction = LayoutDirection::Column, .gap = 8, .align = LayoutAlign::Stretch});
  };

  // Numbers: an integer and a decimal field; the copies (a State) fill the bar.
  const State<float> copies{1.0F};
  const flecs::entity numbers = page();
  const flecs::entity fill = child(numbers).set<ProgressBar>({});
  bindWith<ProgressBar>(fill, [copies](ProgressBar& bar) { bar.value = copies.get() / 20.0F; });
  const flecs::entity copiesField = child(captioned(numbers, "Copies"))
      .set<NumberField>({.min = 1, .max = 20, .width = 48, .size = 14.0F})
      .set<Anchor>({"CopiesField"})
      .set<Tooltip>({.text = "1 to 20: type, use Up/Down, or the buttons"});
  bind(copiesField, &NumberField::value, copies);
  copiesField.observe<ValueChanged>([](ValueChanged& changed) {
    report("copies %.0f", static_cast<double>(changed.value));
  });
  const flecs::entity scaleRow = captioned(numbers, "Scale");
  child(scaleRow)
      .set<NumberField>({.value = 1, .min = 0.25F, .max = 4, .step = 0.25F, .decimals = 2, .width = 56, .size = 14.0F})
      .set<Tooltip>({.text = "Steps of 0.25 between 0.25 and 4"})
      .observe<ValueChanged>([](ValueChanged& changed) { report("scale %.2f", static_cast<double>(changed.value)); });
  placeAfter(fill, scaleRow);  // made first (Copies drives it), shown below the fields

  // Progress: one that fills and starts over, and one whose progress is unknown.
  const flecs::entity progress = page();
  const flecs::entity percent = makeLabel(progress, "Download 0 %", 14.0F, ThemeColor::TextDim);
  percent.ensure<TextVisual>().features = "tnum";
  child(progress)
      .set<ProgressBar>({})
      .set<Animated>({[percent](flecs::entity self, const AnimationTime& time) {
        const float value = std::fmod(time.seconds / 6.0F, 1.0F);
        self.ensure<ProgressBar>().value = value;
        percent.ensure<TextVisual>().text = "Download " + std::to_string(static_cast<int>(value * 100.0F)) + " %";
      }});
  makeLabel(progress, "Waiting for the server", 14.0F, ThemeColor::TextDim);
  child(progress).set<ProgressBar>({.indeterminate = true});
#if !defined(__EMSCRIPTEN__)  // the web build has no threads
  // Work on another thread: it posts each step to the UI thread (UiPoster), where it sets
  // a State that the bar, the label and the button follow.
  const State<int> work{-1};  // -1: not started; 0-100 while running and when done
  const flecs::entity workLabel = makeLabel(progress, "", 14.0F, ThemeColor::TextDim);
  workLabel.ensure<TextVisual>().features = "tnum";
  bindText(workLabel, [work] {
    return work.get() < 0 ? std::string{"Background work"} : "Background work " + std::to_string(work.get()) + " %";
  });
  const flecs::entity workBar = child(progress).set<ProgressBar>({});
  bindWith<ProgressBar>(workBar, [work](ProgressBar& bar) { bar.value = static_cast<float>(std::max(work.get(), 0)) / 100.0F; });
  const flecs::entity start = makeButton(progress, "Start").set<Anchor>({"WorkButton"});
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
#endif

  // Lists: groups and a disabled option; a multi-select.
  const flecs::entity lists = page();
  child(captioned(lists, "Format"))
      .set<Dropdown>({.options = {"PNG", "JPEG", "WebP", "AVIF", "TIFF"}, .selected = 0, .disabled = {3},
                      .groups = {{"Common", 0}, {"Modern", 2}, {"Archive", 4}}, .size = 14.0F})
      .set<LayoutItem>({SizeRule::fixed(110), SizeRule::fit()})
      .set<Tooltip>({.text = "AVIF is not supported yet"})
      .observe<SelectionChanged>([](flecs::entity self, SelectionChanged& changed) {
        report("format %s", self.get<Dropdown>().options[static_cast<std::size_t>(changed.index)].c_str());
      });
  child(captioned(lists, "Channels"))
      .set<Dropdown>({.options = {"Red", "Green", "Blue", "Alpha"}, .multiple = true, .chosen = {0, 1, 2},
                      .placeholder = "None", .size = 14.0F})
      .set<LayoutItem>({SizeRule::fixed(110), SizeRule::fit()})
      .set<Tooltip>({.text = "Pick any number of channels"})
      .observe<SelectionChanged>([](flecs::entity self, SelectionChanged&) {
        std::string names;
        const Dropdown& d = self.get<Dropdown>();
        for (const int i : d.chosen) {
          names += (names.empty() ? "" : ",") + d.options[static_cast<std::size_t>(i)];
        }
        report("channels %s", names.empty() ? "none" : names.c_str());
      });
  return remembered(window, "widgets");
}

}  // namespace sandbox
