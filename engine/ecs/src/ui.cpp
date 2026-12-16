#include "engine/ecs/ui.hpp"

#include "engine/core/profiling.hpp"
#include "engine/ecs/after_events.hpp"
#include "engine/ecs/animation.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/modal.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/ecs/text_field.hpp"
#include "engine/ecs/widgets.hpp"

namespace engine {
namespace {

// Whether `entity` is `root` or below it.
bool within(flecs::entity entity, flecs::entity root) {
  for (flecs::entity e = entity; e.is_valid(); e = e.parent()) {
    if (e == root) {
      return true;
    }
  }
  return false;
}

bool isLayoutRoot(flecs::entity container) {
  if (container.has<Hidden>()) {
    return false;
  }
  const flecs::entity parent = container.parent();
  return !parent.is_valid() || !parent.has<LayoutContainer>() || container.has<Floating>();
}

template <typename Query>
std::vector<flecs::entity> collectRoots(const Query& containers, flecs::entity root) {
  std::vector<flecs::entity> roots;
  containers.each([&](flecs::entity e, const LayoutContainer&) {
    if (isLayoutRoot(e) && within(e, root)) {
      roots.push_back(e);
    }
  });
  return roots;
}

}  // namespace

UiInput uiInput(const IWindow& window, float seconds) {
  return {.pointer = window.pointer(), .events = window.inputEvents(), .seconds = seconds};
}

std::vector<flecs::entity> layoutRoots(flecs::entity root) {
  return collectRoots(root.world().query<const LayoutContainer>(), root);
}

UiSystem::UiSystem(flecs::world& world, IClipboard* clipboard) {
  registerSceneComponents(world);
  registerInteractionComponents(world);
  registerLayoutComponents(world);
  registerFocusComponents(world);
  registerTextFieldComponents(world, clipboard);
  registerScrollComponents(world);
  registerWidgetComponents(world);
  registerAnimationComponents(world);
  containers_ = world.query_builder<const LayoutContainer>().cached().build();
}

void UiSystem::update(flecs::entity root, const UiInput& input, IRenderer& renderer) {
  ENGINE_ZONE_SCOPED_N("UiSystem::update");
  flecs::world world = root.world();
  updateAnimations(world, input.seconds);
  updateModals(world);  // modals onto the top layer, before anything picks
  // Ctrl+click on a Mac is a right click: before anything sees the buttons.
  const PointerState pointer = contextClicks_.filter(input.pointer, shortcutStyleOf(world));
  // Scrolling first, so new offsets show in this frame's layout.
  scrolling_.update(root, pointer, focus_.focused(), input.events, input.seconds);
  // Lay out the roots whose inputs changed; the others keep their last layout.
  [[maybe_unused]] const int laidOut = layOutChangedRoots(root, renderer);
  ENGINE_PLOT("Layout roots laid out", static_cast<std::int64_t>(laidOut));
  updateWidgets(world, renderer);  // after layout: places knobs, grips, popups
  updateWorldTransforms(root);
  pointer_.update(root, pointer);
  focus_.update(root, input.events, &pointer_);
  updateTextFields(world, pointer_, pointer, input.seconds, renderer);
  runAfterEvents(world);  // what handlers queued with afterEvents()
  // Handlers may have changed what layout reads (a tab shows another page, a click
  // changes a label): lay those roots out again now, or this frame would draw the old
  // layout (a page never shown before: all its content at its origin) for one frame.
  if (layOutChangedRoots(root, renderer) > 0) {
    ENGINE_ZONE_SCOPED_N("Layout after events");
    updateWidgets(world, renderer);
    updateWorldTransforms(root);
  }
  ENGINE_PLOT("Scene entities", static_cast<std::int64_t>(world.count<Transform2D>()));
}

int UiSystem::layOutChangedRoots(flecs::entity root, IRenderer& renderer) {
  ENGINE_ZONE_SCOPED_N("Layout roots");
  flecs::world world = root.world();
  const glm::vec2 viewport = renderer.viewportSize();
  detectLayoutChanges(world);
  const std::vector<flecs::entity> roots = collectRoots(containers_, root);
  int laidOut = 0;
  for (const flecs::entity layoutRoot : roots) {
    laidOut += updateLayoutIfChanged(layoutRoot, viewport, renderer) ? 1 : 0;
  }
  ENGINE_ZONE_VALUE(laidOut);
  ENGINE_PLOT("Layout roots", static_cast<std::int64_t>(roots.size()));
  return laidOut;
}

void UiSystem::draw(flecs::entity root, IRenderer& renderer) {
  ENGINE_ZONE_SCOPED_N("UiSystem::draw");
  submitDrawables(root, renderer);
}

}  // namespace engine
