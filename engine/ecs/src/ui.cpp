#include "engine/ecs/ui.hpp"

#include <algorithm>
#include <variant>
#include <vector>

#include "engine/core/profiling.hpp"
#include "engine/ecs/after_events.hpp"
#include "engine/ecs/animation.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/modal.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/ecs/text_field.hpp"
#include "engine/ecs/widgets.hpp"
#include "widgets/widget_parts.hpp"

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
  registerBindingComponents(world);
  registerAccessibilityComponents(world);
  registerUiThreadComponents(world);
  containers_ = world.query_builder<const LayoutContainer>().cached().build();
}

void UiSystem::update(flecs::entity root, const UiInput& input, IRenderer& renderer) {
  ENGINE_ZONE_SCOPED_N("UiSystem::update");
  flecs::world world = root.world();
  runPosted(world);  // what other threads handed over (UiPoster)
  updateAnimations(world, input.seconds);
  updateBindings(world);  // States changed by code, posts and animations reach their widgets
  updateModals(world);  // modals onto the top layer, before anything picks
  // Ctrl+click on a Mac is a right click: before anything sees the buttons.
  const PointerState pointer = contextClicks_.filter(input.pointer, shortcutStyleOf(world));
  // Escape while a tooltip is shown hides it and does nothing else.
  std::span<const InputEvent> events = input.events;
  std::vector<InputEvent> withoutEscape;
  if (tooltipShown(world)) {
    const auto escape = std::ranges::find_if(events, [](const InputEvent& event) {
      const auto* key = std::get_if<KeyEvent>(&event);
      return key != nullptr && key->key == Key::Escape && key->action == KeyAction::Press;
    });
    if (escape != events.end()) {
      hideTooltip(world);
      withoutEscape.assign(events.begin(), escape);
      withoutEscape.insert(withoutEscape.end(), escape + 1, events.end());
      events = withoutEscape;
    }
  }
  // Scrolling first, so new offsets show in this frame's layout.
  scrolling_.update(root, pointer, focus_.focused(), events, input.seconds);
  // Lay out the roots whose inputs changed (the others keep their last layout), then the
  // widgets: they place knobs, grips and popups from it.
  layOutAndPlaceWidgets(root, renderer, true);
  (void)detail::takeWidgetsChanged(world);  // from here on: what event handlers change
  // Screen-reader requests act like the frame's input (clicks, focus, values).
  const bool accessed = access_ != nullptr && applyAccessActions(root, access_->takeActions());
  pointer_.update(root, pointer);
  focus_.update(root, events, &pointer_);
  updateTextFields(world, pointer_, pointer, input.seconds, renderer);
  const bool queued = !world.get<AfterEventsQueue>().actions.empty();
  runAfterEvents(world);  // what handlers queued with afterEvents()
  // The user changed bound widgets (States follow) or handlers set States (widgets follow).
  const bool bound = updateBindings(world);
  // Handlers may have changed what layout reads (a tab shows another page, a click
  // changes a label, a tab is closed): lay out and place widgets again now, or this frame
  // would draw the old layout (a page never shown before: all its content at its origin)
  // for one frame. Only input runs such handlers: frames with pointer motion alone, or
  // only animations, skip the check.
  const bool buttons = !pointer.buttonEvents.empty() || pointer.primaryDown || primaryWasDown_ ||
                       !pointer.secondaryPresses.empty();
  primaryWasDown_ = pointer.primaryDown;
  // A handler changed a widget's state (opened a menu, toggled a switch): run the widgets
  // again, or its popup or parts would follow one frame late.
  const bool widgets = detail::takeWidgetsChanged(world);
  if (widgets || queued || bound || accessed || buttons || !input.events.empty() || pointer.wheel != glm::vec2{0.0F}) {
    ENGINE_ZONE_SCOPED_N("Layout after events");
    layOutAndPlaceWidgets(root, renderer, widgets || bound);
  }
  if (access_ != nullptr && access_->active()) {
    accessTree_.send(root, *access_, renderer.contentScale(), focus_.focused());
  }
  ENGINE_PLOT("Scene entities", static_cast<std::int64_t>(world.count<Transform2D>()));
}

float UiSystem::nextFrameIn(flecs::world world) {
  const float in = takeFrameDemand(world);
  return statesChangedSinceBindings(world) ? 0.0F : in;
}

void UiSystem::layOutAndPlaceWidgets(flecs::entity root, IRenderer& renderer, bool always) {
  flecs::world world = root.world();
  int laidOut = layOutChangedRoots(root, renderer, true);
  ENGINE_PLOT("Layout roots laid out", static_cast<std::int64_t>(laidOut));
  if (laidOut == 0 && !always) {
    return;  // nothing changed: widgets and transforms are current
  }
  // Widgets may create parts (a rebuilt tab bar, a radio group's new rows) or change
  // sizes, which need layout before they are drawn: repeat until layout is stable.
  constexpr int kMaxRounds = 4;
  for (int round = 0; round < kMaxRounds; ++round) {
    updateWidgets(world, renderer);
    if (layOutChangedRoots(root, renderer, false) == 0) {
      break;
    }
  }
  updateWorldTransforms(root);
}

int UiSystem::layOutChangedRoots(flecs::entity root, IRenderer& renderer, bool detect) {
  ENGINE_ZONE_SCOPED_N("Layout roots");
  flecs::world world = root.world();
  const glm::vec2 viewport = renderer.viewportSize();
  if (detect) {
    detectLayoutChanges(world);
  }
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
