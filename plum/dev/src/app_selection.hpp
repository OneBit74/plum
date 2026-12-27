// SPDX-License-Identifier: MPL-2.0
#pragma once

// Selecting in the application's own windows (select mode, Alt+click), with the hover
// outline, and the selection's handles there (design note, parts D and H): what of a
// window's pointer the Inspector takes, and what is drawn over the application.

#include <map>
#include <memory>
#include <optional>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/ecs/ui.hpp"
#include "plum/platform/input.hpp"
#include "plum/render/renderer.hpp"
#include "handles.hpp"
#include "inspector_state.hpp"
#include "select_mode.hpp"

namespace plum::dev {

class AppSelection {
 public:
  /// What the pointer of one of the application's windows did.
  struct PointerUse {
    bool wasDown{false};
    bool devHolds{false};  // a press that selected is held: the application sees nothing of it
    bool inside{false};
    glm::vec2 position{0.0F};
    KeyModifiers modifiers{};
    std::vector<InputEvent> events{};  // the window's, without what the Inspector took (this frame's)
  };

  explicit AppSelection(InspectorState& state) : state_(state) {}
  /// The outlines and handles are small scenes in the Inspector's world: once it exists.
  void makeOverlays(const flecs::world& inspectorWorld, float textSize);

  [[nodiscard]] PointerUse& mainPointer() { return main_; }
  [[nodiscard]] PointerUse& nativePointer(flecs::entity window) { return natives_[window.id()]; }
  void forgetNatives() { natives_.clear(); }

  void setSelectMode(bool on);
  [[nodiscard]] bool selectMode() const { return selectMode_; }

  /// What the application's window whose scene is `windowRoot` gets of `pointer`.
  PointerState takePointer(flecs::entity windowRoot, const PointerState& pointer, PointerUse& use);
  /// The pointer's shape in the application's window whose scene is `windowRoot` while the
  /// pointer is the Inspector's there; nullopt: the application says it.
  [[nodiscard]] std::optional<PointerShape> pointerShape(flecs::entity windowRoot) const;
  [[nodiscard]] bool dragging() const { return drag_.has_value(); }
  /// Everything is as it was before the drag. The button is still down: its release does
  /// nothing then, and the application still sees nothing of the press.
  void cancelDrag();
  /// The Inspector closes: what was dragged so far stays, as an undo step.
  void close();

  // After the application's update, in this order.
  /// Outlines what is under the pointer in select mode.
  void updateHover(UiSystem& ui, const IRenderer& renderer);
  /// Outlines the selection with its handles.
  void showHandles(UiSystem& ui, const IRenderer& renderer);
  /// The turning point given by a drag of it elsewhere (the render view).
  void setPivot(glm::vec2 local, const IRenderer& renderer);
  /// What a drag has made of the selection so far, beside the pointer.
  void showReadout(const IRenderer& renderer);
  /// The selection's handles, then the hover outline, each into the window that shows its
  /// entity; the main window's surface is current.
  void draw(const UiSystem& ui, IRenderer& renderer) const;

  /// Null before makeOverlays().
  [[nodiscard]] const SelectionOverlay* handles() const { return handles_.get(); }
  [[nodiscard]] const HoverOverlay* hover() const { return hover_.get(); }

 private:
  void endDrag(flecs::entity windowRoot);
  void selectAt(flecs::entity windowRoot, glm::vec2 point);
  [[nodiscard]] Handle handleAt(flecs::entity windowRoot, glm::vec2 point) const;
  [[nodiscard]] bool onHandle(flecs::entity windowRoot, glm::vec2 point) const;

  InspectorState& state_;
  bool selectMode_{true};
  PointerUse main_;
  std::map<flecs::entity_t, PointerUse> natives_;  // the application's native windows
  ClickPicker picker_;
  std::unique_ptr<HoverOverlay> hover_;
  flecs::entity hoverWindow_;  // the window root the hover outline is drawn in
  std::unique_ptr<SelectionOverlay> handles_;
  flecs::entity selectionWindow_;  // the window root that shows the selection
  flecs::entity shownSelection_;
  std::vector<flecs::entity> shownMembers_;  // of several
  std::optional<HandleDrag> drag_;  // a handle being dragged
  flecs::entity_t dragWindow_{0};   // ... in this window
};

}  // namespace plum::dev
