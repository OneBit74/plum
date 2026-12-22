// SPDX-License-Identifier: MPL-2.0
// Internal: which components are widgets, for code that treats them alike (plum/dev names
// entities by them). Set by registerWidget() (widgets/widgets.cpp).
#pragma once

#include <optional>
#include <string>

#include <flecs.h>

namespace plum::detail {

/// On a component's entity: entities with that component are this widget (a Slider, a
/// SplitPane), not something else that has a widget attached (a ContextMenu).
struct WidgetKind {};

/// The name of the widget `entity` is ("Slider"); nullopt when it is none.
[[nodiscard]] inline std::optional<std::string> widgetNameOf(flecs::entity entity) {
  std::optional<std::string> name;
  entity.each([&name](flecs::id id) {
    if (!name && !id.is_pair() && id.entity().has<WidgetKind>()) {
      name = id.entity().name().c_str();
    }
  });
  return name;
}

}  // namespace plum::detail
