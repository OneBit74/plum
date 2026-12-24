// SPDX-License-Identifier: MPL-2.0
// What the widgets add to a UiSystem and to registerReflection() (ui_steps.hpp).
#include "../in_page_windows.hpp"
#include "menu_bar.hpp"
#include "plum/ecs/advanced.hpp"
#include "ui_steps.hpp"
#include "widget_parts.hpp"

namespace plum::detail {
namespace {

constexpr WidgetSteps kSteps{.registerComponents = registerWidgetComponents,
                             .describe = describeWidgets,
                             .syncInPageWindows = syncInPageWindows,
                             .placeMenuBars = placeMenuBars,
                             .tooltipShown = tooltipShown,
                             .hideTooltip = hideTooltip,
                             .update = updateWidgets,
                             .takeChanged = takeWidgetsChanged,
                             .applySystemMenuChoices = applySystemMenuChoices,
                             .sendSystemMenu = sendSystemMenu,
                             .takeQuitChosen = takeQuitChosen,
                             .windowClosing = requestClosingDetachedTabs};

}  // namespace

bool linkWidgets() noexcept {
  setLinked(kSteps);
  return true;
}

}  // namespace plum::detail
