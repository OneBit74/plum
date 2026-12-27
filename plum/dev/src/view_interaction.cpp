// SPDX-License-Identifier: MPL-2.0
#include "view_interaction.hpp"

#include <algorithm>
#include <cmath>

#include "plum/ecs/focus.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/render/affine2d.hpp"
#include "entity_tree_walk.hpp"
#include "panel_parts.hpp"
#include "tree_edit.hpp"

namespace plum::dev {
namespace {

constexpr float kClickReach = 3.0F;  // pixels: a handle press released this close is a click
constexpr float kWheelZoom = 1.25F;  // the zoom per wheel step
constexpr float kWheelPan = 48.0F;   // pixels panned per wheel step (a list's wheelStep)

}  // namespace

ViewInteraction::ViewInteraction(InspectorState& state, const AppSelection& app, TemplatePreview& preview,
                                 const flecs::world& inspectorWorld, flecs::entity pinned)
    : state_(state),
      app_(app),
      preview_(preview),
      world_(inspectorWorld),
      pinned_(pinned),
      handles_(inspectorWorld, themeOf(inspectorWorld).smallTextSize),
      hover_(inspectorWorld, themeOf(inspectorWorld).smallTextSize) {}

void ViewInteraction::open(flecs::entity page, float textSize, const PinButton& pin) {
  view_ = std::make_unique<RenderView>(page, textSize, pin);
  view_->panel().set<PointerCursor>({});
  view_->panel().observe<PointerHeld>([this](PointerHeld& held) { onPointer(held); });
  view_->panel().observe<WheelTurned>([this](WheelTurned& wheel) { onWheel(wheel); });
  view_->panel().observe<KeyInput>([this](KeyInput& input) { onKey(input); });
  view_->panel().observe<FocusLost>([this] { space_ = false; });
}

void ViewInteraction::endDrags() {
  if (drag_ && drag_->ofTemplate()) {
    cancelDrag();
    ++state_.writes;
    requestFrame(state_.appRoot.world());  // the instances go back too
  }
  endDrag();
  held_ = false;
  space_ = false;
  spacePan_.reset();
  middlePan_.reset();
  handles_.hide();
  hover_.hide();
}

void ViewInteraction::close() {
  shown_ = {};
  view_.reset();
}

void ViewInteraction::discard() {
  close();
  for (const flecs::entity overlay : {handles_.root(), hover_.root()}) {
    if (overlay.is_alive()) {
      overlay.destruct();
    }
  }
}

// The pinned entity (what stands for it), and the selection where that is in it.
void ViewInteraction::showPinned(UiSystem& ui) {
  const bool there = pinned_.is_alive() && !isSetAside(pinned_);
  const flecs::entity root = there ? preview_.standInFor(ui, pinned_) : flecs::entity{};
  view_->showPinned(root);
  const Selection selected = state_.selectedAll();
  const flecs::entity target = selected.current;
  shown_ = {};
  shownWith_.clear();
  if (root.is_valid() && target.is_valid() && templateHolding(target) == templateHolding(pinned_)) {
    const flecs::entity standIn = preview_.standInFor(ui, target);
    shown_ = detail::isWithin(standIn, root) ? standIn : flecs::entity{};
    if (selected.several()) {
      shownWith_ = templateHolding(target).is_valid() ? preview_.standInsFor(target, selected.others) : selected.others;
    }
  }
}

void ViewInteraction::showSelection(UiSystem& ui) {
  if (pinned_.is_valid()) {
    showPinned(ui);
    return;
  }
  const Selection selected = state_.selectedAll();
  const flecs::entity target = selected.current;
  shownWith_.clear();
  shown_ = preview_.standInFor(ui, target);
  const bool ofTemplate = templateHolding(target).is_valid();
  if (selected.several()) {
    shownWith_ = ofTemplate ? preview_.standInsFor(target, selected.others) : selected.others;
  }
  if (!ofTemplate) {
    return;
  }
  if (!detail::isWithin(shown_, view_->root())) {
    view_->showOnly(preview_.root(templateHolding(target)));  // the whole template, with the selection in it
    view_->fitAgain();                 // not as another one was zoomed or panned by hand
  }
  view_->pickedInView(shown_);
}

flecs::entity ViewInteraction::toShow() const {
  if (shownWith_.empty() || pinned_.is_valid() || !shown_.is_alive() || isPreview(shown_)) {
    return shown_;
  }
  flecs::entity around = shown_;
  for (const flecs::entity other : shownWith_) {
    while (around.parent().id() != 0 && other.is_alive() && !detail::isWithin(other, around)) {
      around = around.parent();
    }
  }
  return around;
}

std::vector<flecs::entity> ViewInteraction::shownHere() const {
  std::vector<flecs::entity> found;
  const flecs::entity root = view_ ? view_->root() : flecs::entity{};
  const auto add = [&](flecs::entity e) {
    if (e.is_alive() && detail::isWithin(e, root)) {
      found.push_back(e);
    }
  };
  add(shown_);
  std::ranges::for_each(shownWith_, add);
  return found;
}

// A press, hold or release on the render view's panel (in the Inspector's update): a
// press on a handle of the selection drags it (the view's fit stays as it is until the
// release), anywhere else it selects what is drawn there in the view's root, as select
// mode does in the application's windows (again on the same place: the parent).
void ViewInteraction::onPointer(const PointerHeld& held) {
  const std::optional<glm::mat3> view = transform();
  if (!held_) {
    held_ = true;
    if (space_ && !app_.dragging()) {
      spacePan_ = held.position;
      return;
    }
    const Handle handle = handles_.target().is_valid() ? handles_.hit(held.position) : Handle::None;
    if (handle != Handle::None && !app_.dragging()) {
      if (handles_.group()) {
        drag_.emplace(handles_, handle, held.position, state_.appRoot, [this](flecs::entity e) { return preview_.standsFor(e); });
      } else {
        drag_.emplace(handles_, handle, held.position, held.modifiers, preview_.standsFor(handles_.target()));
      }
      view_->freeze(true);
    } else if (view) {
      selectAt(held.position, *view);
    }
  } else if (spacePan_) {
    pan(*spacePan_, held.position);
  } else if (drag_) {
    drag_->update(held.position, held.modifiers);
    ++state_.writes;  // laid out after the Inspector's update, drawn in this frame
  }
  if (held.released) {
    held_ = false;
    spacePan_.reset();
    releasedAt_ = held.position;
    endDrag();
  }
}

// Keys while the render view has the focus (a click in it gives it): arrows move the
// selected entity, Space held turns a drag into panning.
void ViewInteraction::onKey(KeyInput& input) {
  const KeyEvent& key = input.event;
  if (key.key == Key::Space) {
    space_ = key.action != KeyAction::Release;
    input.handled = true;
  } else if (key.key == Key::Escape && held_) {
    input.handled = true;  // it canceled the drag: the focus stays
  } else if (!dragging() && !app_.dragging() && shown_.is_alive()) {
    std::vector<Nudged> moved;
    for (const flecs::entity entity : movable(shownWith_.empty() ? std::vector{shown_} : shownHere(), state_.appRoot)) {
      moved.push_back({.entity = preview_.edited(entity), .shown = entity});
    }
    if (!moved.empty() && nudgeKey(state_, key, moved)) {
      input.handled = true;
    }
  }
}

// Panning by a drag: the view follows the pointer from `last`.
void ViewInteraction::pan(glm::vec2& last, glm::vec2 now) {
  if (now != last) {
    view_->pan(now - last);
    last = now;
    picker_.forget();
  }
}

void ViewInteraction::updateMiddlePan(const PointerState& pointer) {
  if (!view_) {
    return;
  }
  modifiers_ = pointer.modifiers;
  if (!pointer.middleDown || drag_) {
    middlePan_.reset();
  } else if (middlePan_) {
    pan(*middlePan_, pointer.position);
  } else if (!middleWasDown_ && pointer.inside && !held_ && isOnPanel(view_->panel(), pointer.position)) {
    middlePan_ = pointer.position;
  }
  middleWasDown_ = pointer.middleDown;
}

// The wheel over the render view's panel: pans it; with Ctrl (a pinch in browsers) or the
// platform's primary modifier, zooms it about the pointer. Not while a handle is dragged.
void ViewInteraction::onWheel(const WheelTurned& wheel) {
  if (!view_ || drag_) {
    return;
  }
  const ShortcutStyle style = shortcutStyleOf(world_);
  if (wheel.modifiers.control || primaryModifier(wheel.modifiers, style)) {
    view_->zoomAt(wheel.position, std::pow(kWheelZoom, wheel.steps.y));
  } else {
    view_->pan(wheel.steps * kWheelPan);
  }
  picker_.forget();  // the same place in the view is now another place
}

// The entity under the pointer in the render view, outlined there as select mode does in
// the application's windows (not over a handle, not while the view is pressed).
void ViewInteraction::updateHover(flecs::entity dropTarget, const IRenderer& renderer) {
  flecs::entity target;
  Handle handle = Handle::None;
  const std::optional<glm::mat3> view = transform();
  const PointerPosition* pointer = world_.try_get<PointerPosition>();
  if (view && pointer != nullptr && pointer->inside && view_->panel().has<Hovered>() && !held_ &&
      !drag_ && !middlePan_) {
    handle = handles_.hit(pointer->position);
    if (handle == Handle::None || handle == Handle::Move) {
      target = pickVisual(view_->root(), transformPoint(glm::inverse(*view), pointer->position), &renderer);
    }
  }
  showPointerShape(handle);
  if (dropTarget.is_valid()) {
    target = dropTarget.is_alive() ? dropTarget : flecs::entity{};  // where a dragged file would go
  }
  if (target != hover_.target()) {
    requestFrame(state_.appRoot.world());  // drawn where the pointer is now
  }
  if (view) {
    hover_.show(target, view_->area(), renderer, *view);
  } else {
    hover_.hide();
  }
}

// The panel's shape: the dragged handle's, else that of the one `under` the pointer.
void ViewInteraction::showPointerShape(Handle under) {
  const PointerShape shape = drag_                   ? drag_->pointerShape()
                             : under != Handle::None ? handles_.pointerShape(under, modifiers_.alt)
                                                     : PointerShape::Arrow;
  if (view_->panel().get<PointerCursor>().shape != shape) {
    view_->panel().set<PointerCursor>({shape});
    requestFrame(world_);  // the next update shows it
  }
}

void ViewInteraction::endDrag() {
  if (!drag_) {
    return;
  }
  const bool moved = drag_->finish(state_.history);
  ++state_.writes;
  const Handle handle = drag_->handle();
  const glm::vec2 at = drag_->startPoint();
  const glm::mat3 view = handles_.view();
  drag_.reset();
  if (view_) {
    view_->freeze(false);
  }
  // A press on the move area that did not move is a click there; so is one on another
  // handle over the entity released where it went down (on a small entity the handles
  // cover it, and clicks must still reach it).
  const bool still = glm::distance(releasedAt_, at) < kClickReach;
  if ((handle == Handle::Move && !moved) || (handle != Handle::Move && handle != Handle::Rotate && still)) {
    selectAt(at, view);
  } else {
    picker_.forget();  // the next click on the same place selects, it does not step up
  }
}

// What a click at `at` in the view (Inspector window pixels) selects, as select mode in
// the application's windows: the topmost visual of the view's root there, and on the
// same place again the selection's parent, up to the view's root (the entity the view
// shows, which it keeps showing).
void ViewInteraction::selectAt(glm::vec2 at, const glm::mat3& view) {
  const flecs::entity root = view_ ? view_->root() : flecs::entity{};
  const std::optional<glm::vec2> inApplication = detail::toLocal(view, at);
  if (!root.is_valid() || !inApplication) {
    return;
  }
  if (!shownWith_.empty()) {
    picker_.forget();  // one of several, not its parent
  }
  const flecs::entity hit = picker_.click(root, *inApplication, shown_, state_.renderer);
  const flecs::entity chosen = detail::isWithin(hit, root) ? hit : root;  // nothing there, or stepped past the root
  view_->pickedInView(chosen);
  shown_ = chosen;
  shownWith_.clear();
  state_.select(preview_.edited(chosen));
}

void ViewInteraction::cancelDrag() {
  if (!drag_) {
    return;
  }
  drag_->cancel();
  drag_.reset();
  picker_.forget();
  if (view_) {
    view_->freeze(false);
  }
}

bool ViewInteraction::showHandles(const IRenderer& renderer) {
  const std::optional<glm::mat3> view = transform();
  if (view && !shownWith_.empty()) {
    const std::vector<flecs::entity> here = shownHere();
    handles_.showGroup(here, state_.selectedAll().size() - std::min(state_.selectedAll().size(), here.size()), state_.appRoot, renderer, *view);
    return handles_.target().is_valid();
  }
  if (!view || !detail::isWithin(shown_, view_->root())) {
    handles_.hide();
    return false;
  }
  handles_.show(shown_, state_.appRoot, renderer, *view);
  return true;
}

void ViewInteraction::setPivot(glm::vec2 local, const IRenderer& renderer) {
  if (handles_.group()) {
    return;
  }
  handles_.setPivot(local);
  showHandles(renderer);
}

void ViewInteraction::showReadout(const IRenderer& renderer) {
  if (handles_.target().is_valid()) {
    handles_.showReadout(drag_ ? drag_->readout() : "", drag_ ? drag_->point() : glm::vec2{0.0F}, view_->area(), renderer);
  }
}

void ViewInteraction::draw(IRenderer& renderer) const {
  view_->draw(renderer);
  EffectiveDrawOrder above = view_->order();
  above.z += kSubtreeDepth;
  if (handles_.target().is_valid()) {  // the selection's handles over the view
    handles_.draw(renderer, view_->area(), above);
  }
  above.z += kSubtreeDepth;
  if (hover_.target().is_valid()) {  // then the hover outline and its label
    hover_.draw(renderer, view_->area(), above);
  }
}

}  // namespace plum::dev
