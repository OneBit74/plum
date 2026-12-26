// SPDX-License-Identifier: MIT-0
#pragma once

// For the browser test (tools/web-interaction-test.mjs), not something an application needs:
// reports what the Inspector does ("sandbox: inspector ..." lines) and where its controls are
// (anchors, see sandbox.hpp). The Inspector's parts are found through the plum::dev functions
// or by the text they show.

#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <string>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/ecs/ui.hpp"

namespace sandbox {

class InspectorReporter {
 public:
  /// Reports on the Inspector of `ui`; `root` is the application's scene.
  InspectorReporter(plum::UiSystem& ui, flecs::entity root) : ui_(&ui), root_(root) {}

  /// Once per frame, after UiSystem::update.
  void update();

 private:
  // Anchors, only where the Inspector is a window inside the page (a browser). Each is set
  // once per entity.
  void anchorPanels(flecs::entity inspector);
  void anchorTemplatePanel(flecs::entity inspector);
  void anchorThemePanel(flecs::entity inspector);
  void anchorAssetsPanel(flecs::entity inspector);
  void anchor(const std::string& name, flecs::entity e);
  // Logged again whenever it is somewhere else (the detail panel scrolls).
  void anchorMoving(const std::string& name, flecs::entity e);
  // Looks for the entity only while the one anchored last is gone.
  void anchorFound(const std::string& name, const std::function<flecs::entity()>& find);

  // Lines about changes since the last frame.
  void reportTemplateGap();
  void reportVariant();
  void reportState();
  void reportHandles();
  void reportView();

  plum::UiSystem* ui_;
  flecs::entity root_;
  std::map<std::string, flecs::entity> anchored_;  // by the anchor's name
  flecs::entity window_;
  std::map<std::string, glm::vec2> movedTo_;  // where anchorMoving() last logged them
  std::optional<float> gap_;
  glm::vec2 size_{0.0F};  // the window's in the page, as reported
  std::string variant_;  // what was reported of the selected one
  std::size_t pinned_{0};  // how many panels
  std::string undo_;
  bool selectMode_{false};
  flecs::entity selection_;
  flecs::entity handlesOf_;
  std::string handlesStep_;
  std::string readout_;
  std::optional<glm::mat3> view_;
  flecs::entity viewSelection_;
  std::string viewStep_;
  flecs::entity viewHover_;
  std::string asset_;
};

}  // namespace sandbox
