// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal: what plum_widgets and plum_templates add to a UiSystem (see plum/ecs/linked.hpp).
// Not a plugin system: one table for each of the two, and UiSystem::update() names every step
// at its place in the frame.

#include <span>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/ecs/linked.hpp"
#include "plum/platform/menu.hpp"
#include "plum/render/renderer.hpp"

namespace plum::detail {

/// In the order of the frame (widgets/widget_steps.cpp).
struct WidgetSteps {
  void (*registerComponents)(const flecs::world& world);
  void (*describe)(const flecs::world& world);  // for registerReflection()
  /// NativeWindow entities where there are no OS windows: windows made of widgets inside the
  /// main one (in_page_windows.hpp).
  void (*syncInPageWindows)(flecs::entity root, glm::vec2 viewport);
  /// The system's menu bar (widgets/menu_bar.hpp).
  void (*placeMenuBars)(const flecs::world& world, bool available, std::span<const flecs::entity> windows,
                        flecs::entity focused);
  bool (*tooltipShown)(const flecs::world& world);
  void (*hideTooltip)(const flecs::world& world);
  /// After each layout. It also keeps the windows in view, at its place among the widgets.
  void (*update)(const flecs::world& world, const IRenderer& renderer);
  /// Whether a widget's component was set since the last call.
  bool (*takeChanged)(const flecs::world& world);
  bool (*applySystemMenuChoices)(const flecs::world& world, ISystemMenu& system, bool blocked);
  void (*sendSystemMenu)(const flecs::world& world, ISystemMenu& system, bool blocked);
  bool (*takeQuitChosen)(const flecs::world& world);
  /// After a window's CloseRequested: tabs torn off into it are asked to close.
  void (*windowClosing)(flecs::entity window);
};

/// In the order of the frame (template_steps.cpp).
struct TemplateSteps {
  void (*registerComponents)(const flecs::world& world);
  void (*describe)(const flecs::world& world);
  void (*fieldWritten)(flecs::entity entity);  // after writeField()
  void (*childrenPlaced)(flecs::entity parent);  // after placeBefore(), placeAfter()
  /// Changes of templates to their instances, then the code behind new and changed ones.
  /// Whether there were any.
  bool (*sync)(const flecs::world& world);
  bool (*updateBehaviors)(const flecs::world& world);
};

/// Tell the core that they are there; again changes nothing. In plum_widgets and plum_templates,
/// called by widgets/widgets_linked.cpp and templates_linked.cpp.
bool linkWidgets() noexcept;
bool linkTemplates() noexcept;

/// For the two above; the tables live as long as the program.
void setLinked(const WidgetSteps& steps) noexcept;
void setLinked(const TemplateSteps& steps) noexcept;

}  // namespace plum::detail
