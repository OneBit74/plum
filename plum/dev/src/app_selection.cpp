// SPDX-License-Identifier: MPL-2.0
#include "app_selection.hpp"

#include <string>

#include "plum/ecs/frames.hpp"
#include "plum/ecs/native_window.hpp"

namespace plum::dev {

void AppSelection::makeOverlays(const flecs::world& inspectorWorld, float textSize) {
  hover_ = std::make_unique<HoverOverlay>(inspectorWorld, textSize);
  handles_ = std::make_unique<SelectionOverlay>(inspectorWorld, textSize);
}

void AppSelection::setSelectMode(bool on) {
  selectMode_ = on;
  if (!on && hover_) {
    hover_->hide();
  }
}

// What the application's window whose scene is `windowRoot` gets of `pointer`: in select
// mode nothing (the pointer over nothing, no buttons or wheel), and a press selects what
// is drawn there (ClickPicker); outside it a press with Alt held does the same, and the
// application sees nothing of that press until its release.
//
// A press on a handle of the selection (in select mode or not) drags it instead. In select
// mode the pivot moves too, and the area inside the selection's outline moves the entity,
// once the pointer has gone a few pixels; released before, the press counts as a click
// there.
PointerState AppSelection::takePointer(flecs::entity windowRoot, const PointerState& pointer, PointerUse& use) {
  use.position = pointer.position;
  use.inside = pointer.inside;
  use.modifiers = pointer.modifiers;
  for (const PointerButtonEvent& change : buttonTransitions(pointer, use.wasDown)) {
    if (!change.down) {
      if (drag_ && dragWindow_ == windowRoot.id()) {
        drag_->update(change.position, pointer.modifiers);
        endDrag(windowRoot);
      }
      continue;
    }
    if (const Handle handle = handleAt(windowRoot, change.position); handle != Handle::None && !drag_) {
      use.devHolds = true;
      if (handles_->group()) {
        drag_.emplace(*handles_, handle, change.position, state_.appRoot, nullptr);
      } else {
        drag_.emplace(*handles_, handle, change.position, pointer.modifiers);
      }
      dragWindow_ = windowRoot.id();
    } else if (selectMode_ || pointer.modifiers.alt) {
      use.devHolds = true;
      selectAt(windowRoot, change.position);
    }
  }
  if (drag_ && dragWindow_ == windowRoot.id()) {
    drag_->update(pointer.position, pointer.modifiers);
  }
  use.wasDown = pointer.primaryDown;
  const bool take = selectMode_ || use.devHolds;
  if (!pointer.primaryDown) {
    use.devHolds = false;  // released (this frame's release is still taken)
  }
  return take ? PointerState{.position = glm::vec2{-1.0e6F}} : pointer;
}

// A drag of a handle ended: one undo step. A press on the move area that did not move is
// a click there (what a click selects, see ClickPicker).
void AppSelection::endDrag(flecs::entity windowRoot) {
  const bool moved = drag_->finish(state_.history);
  const Handle handle = drag_->handle();
  const glm::vec2 at = drag_->startPoint();
  drag_.reset();
  if (handle == Handle::Move && !moved) {
    selectAt(windowRoot, at);
  } else {
    picker_.forget();  // the next click on the same place selects, it does not step up
  }
}

void AppSelection::selectAt(flecs::entity windowRoot, glm::vec2 point) {
  if (state_.selectedAll().several()) {
    picker_.forget();  // one of them, not its parent
  }
  state_.select(picker_.click(windowRoot, point, state_.selection(), state_.renderer));
}

// The handle of the selection that a press at `point` in the window whose scene is
// `windowRoot` would drag. The move area and the pivot lie inside the entity: outside select
// mode they are the application's.
Handle AppSelection::handleAt(flecs::entity windowRoot, glm::vec2 point) const {
  const Handle handle = handles_ && selectionWindow_ == windowRoot ? handles_->hit(point) : Handle::None;
  return (handle == Handle::Move || handle == Handle::Pivot) && !selectMode_ ? Handle::None : handle;
}

std::optional<PointerShape> AppSelection::pointerShape(flecs::entity windowRoot) const {
  if (drag_ && dragWindow_ == windowRoot.id()) {
    return drag_->pointerShape();
  }
  const auto native = natives_.find(windowRoot.id());
  if (native == natives_.end() && windowRoot != state_.appRoot) {
    return std::nullopt;  // the scene of a texture
  }
  const PointerUse& use = native != natives_.end() ? native->second : main_;
  const bool kept = selectMode_ || use.devHolds;
  if (!use.inside || (use.wasDown && !kept)) {
    return std::nullopt;  // elsewhere, or the application's press is held
  }
  const Handle handle = use.wasDown ? Handle::None : handleAt(windowRoot, use.position);
  if (handle != Handle::None) {
    return handles_->pointerShape(handle, use.modifiers.alt);
  }
  return kept ? std::optional{PointerShape::Arrow} : std::nullopt;
}

// Whether `point` in the window whose scene is `windowRoot` is on a handle of the
// selection (the hover outline leaves the handles alone), or a drag goes on.
bool AppSelection::onHandle(flecs::entity windowRoot, glm::vec2 point) const {
  if (drag_) {
    return true;
  }
  const Handle handle = handleAt(windowRoot, point);
  return handle != Handle::None && handle != Handle::Move;
}

// The entity under the pointer in select mode, outlined: in the main window or the
// application's native window the pointer is in.
void AppSelection::updateHover(UiSystem& ui, const IRenderer& renderer) {
  const flecs::entity root = state_.appRoot;
  flecs::entity target;
  hoverWindow_ = {};
  glm::vec2 size{0.0F};
  if (selectMode_ && main_.inside && !onHandle(root, main_.position)) {
    target = pickVisual(root, main_.position, &renderer);
    hoverWindow_ = root;
    const WindowViewport* viewport = root.try_get<WindowViewport>();
    size = viewport != nullptr ? viewport->size : renderer.viewportSize();
  }
  for (auto it = natives_.begin(); it != natives_.end();) {
    const flecs::entity window{root.world().c_ptr(), it->first};
    if (!window.is_alive() || ui.nativeWindow(window) == nullptr) {
      it = natives_.erase(it);
      continue;
    }
    if (selectMode_ && !hoverWindow_.is_valid() && it->second.inside && !onHandle(window, it->second.position)) {
      target = pickVisual(window, it->second.position, &renderer);
      hoverWindow_ = window;
      const WindowViewport* viewport = window.try_get<WindowViewport>();
      size = viewport != nullptr ? viewport->size : glm::vec2{0.0F};
    }
    ++it;
  }
  if (target != hover_->target()) {
    requestFrame(root.world());  // drawn where the pointer is now
  }
  hover_->show(target, ClipRect{glm::vec2{0.0F}, size}, renderer);
}

// The window is the one that shows the selection (none for an entity outside every window).
void AppSelection::showHandles(UiSystem& ui, const IRenderer& renderer) {
  const Selection selected = state_.allInApplication();
  const auto windowOf = [&](flecs::entity entity) {
    for (flecs::entity e = entity; e.id() != 0; e = e.parent()) {
      if (e == state_.appRoot || (e.has<NativeWindow>() && ui.nativeWindow(e) != nullptr)) {
        return e;
      }
    }
    return flecs::entity{};
  };
  selectionWindow_ = windowOf(selected.current);
  if (selected.several()) {  // those in one window: the current one's, else the first there is
    std::vector<flecs::entity> there;
    for (const flecs::entity entity : selected.all()) {
      const flecs::entity window = windowOf(entity);
      selectionWindow_ = selectionWindow_.is_valid() ? selectionWindow_ : window;
      if (window.is_valid() && window == selectionWindow_) {
        there.push_back(entity);
      }
    }
    handles_->showGroup(there, selected.size() - there.size(), state_.appRoot, renderer);
  } else if (selectionWindow_.is_valid()) {
    handles_->show(selected.current, state_.appRoot, renderer);
  } else {
    handles_->hide();
  }
  if (handles_->target() != shownSelection_ || handles_->members() != shownMembers_) {
    shownSelection_ = handles_->target();
    shownMembers_ = handles_->members();
    requestFrame(state_.appRoot.world());  // drawn (or gone) in the next frame
  }
}

void AppSelection::setPivot(glm::vec2 local, const IRenderer& renderer) {
  handles_->setPivot(local);
  if (handles_->target().is_valid() && !handles_->group()) {
    handles_->show(handles_->target(), state_.appRoot, renderer);
  }
}

void AppSelection::showReadout(const IRenderer& renderer) {
  if (!handles_->target().is_valid()) {
    return;
  }
  const WindowViewport* viewport = selectionWindow_.try_get<WindowViewport>();
  const glm::vec2 size = viewport != nullptr ? viewport->size : renderer.viewportSize();
  handles_->showReadout(drag_ ? drag_->readout() : "", drag_ ? drag_->point() : glm::vec2{0.0F},
                        ClipRect{glm::vec2{0.0F}, size}, renderer);
}

void AppSelection::cancelDrag() {
  if (drag_) {
    drag_->cancel();
    drag_.reset();
    picker_.forget();
  }
}

void AppSelection::close() {
  if (drag_) {
    drag_->finish(state_.history);
    drag_.reset();
  }
  if (handles_) {
    handles_->hide();
  }
}

void AppSelection::draw(const UiSystem& ui, IRenderer& renderer) const {
  const auto drawIn = [&](flecs::entity window, const auto& overlay) {
    if (window == state_.appRoot) {
      overlay.draw(renderer);  // the main window's surface is current
    } else if (window.is_alive()) {
      drawInOsWindow(ui, window, renderer, [&overlay](IRenderer& r) { overlay.draw(r); });
    }
  };
  if (handles_ && handles_->target().is_valid()) {
    drawIn(selectionWindow_, *handles_);
  }
  if (hover_ && hover_->target().is_valid()) {
    drawIn(hoverWindow_, *hover_);
  }
}

}  // namespace plum::dev
