// SPDX-License-Identifier: MPL-2.0
#pragma once

// A file dragged out of the Inspector's Assets panel: onto the details, the selection uses it
// (its image, its text's font); onto the render view, what is drawn there does, or an image
// becomes a new child.

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "asset_browser.hpp"
#include "detail_panel.hpp"
#include "inspector_state.hpp"
#include "template_preview.hpp"
#include "tree_edit.hpp"
#include "view_interaction.hpp"

namespace plum::dev {

/// The panels files can be dropped on: those that follow the selection first, then the pinned ones.
struct DropPanels {
  std::vector<const DetailPanel*> details;
  std::vector<ViewInteraction*> views;
};

/// Exists while the Inspector's window is open.
class AssetDrag {
 public:
  AssetDrag(InspectorState& state, AssetBrowser& assets, std::function<DropPanels()> panels,
            const TemplatePreview& preview, StructureEditor& editor)
      : state_(state), assets_(assets), panels_(std::move(panels)), preview_(preview), editor_(editor) {}

  /// After the Inspector's update, outside its events: a label at the pointer says what
  /// letting the file go there does, and the release does it.
  void update();
  /// Where the file would go in `view` (outlined there); invalid: nowhere.
  [[nodiscard]] flecs::entity target(const ViewInteraction& view) const { return &view == over_ ? target_ : flecs::entity{}; }

 private:
  // What letting the file go would do, and in the application which entity it concerns.
  struct Drop {
    std::string says;
    flecs::entity entity{};     // gets the image or font, or the new child; invalid: nothing happens
    bool child{false};          // a new image in it
    glm::vec2 position{0.0F};   // ... there, in its coordinates
    std::vector<flecs::entity> others{};  // get it too
    flecs::entity outlined{};   // in the render view
    ViewInteraction* view{nullptr};  // which one
  };

  [[nodiscard]] Drop dropAt(const std::string& path, AssetKind kind, glm::vec2 at) const;
  void showLabel(const std::string& text, glm::vec2 at);
  void hideLabel();

  InspectorState& state_;
  AssetBrowser& assets_;
  std::function<DropPanels()> panels_;
  const TemplatePreview& preview_;
  StructureEditor& editor_;
  flecs::entity label_;
  flecs::entity target_;  // in the application's world
  const ViewInteraction* over_{nullptr};  // the view it is outlined in; only compared
};

}  // namespace plum::dev
