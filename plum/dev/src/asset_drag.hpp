// SPDX-License-Identifier: MPL-2.0
#pragma once

// A file dragged out of the Inspector's Assets panel: onto the details, the selection uses it
// (its image, its text's font); onto the render view, what is drawn there does, or an image
// becomes a new child.

#include <optional>
#include <string>

#include <flecs.h>
#include <glm/glm.hpp>

#include "asset_browser.hpp"
#include "detail_panel.hpp"
#include "inspector_state.hpp"
#include "template_preview.hpp"
#include "tree_edit.hpp"
#include "view_interaction.hpp"

namespace plum::dev {

/// Exists while the Inspector's window is open.
class AssetDrag {
 public:
  AssetDrag(InspectorState& state, AssetBrowser& assets, const DetailPanel& details, ViewInteraction& view,
            const TemplatePreview& preview, StructureEditor& editor)
      : state_(state), assets_(assets), details_(details), view_(view), preview_(preview), editor_(editor) {}

  /// After the Inspector's update, outside its events: a label at the pointer says what
  /// letting the file go there does, and the release does it.
  void update();
  /// Where the file would go in the render view (outlined there); invalid: nowhere.
  [[nodiscard]] flecs::entity target() const { return target_; }

 private:
  // What letting the file go would do, and in the application which entity it concerns.
  struct Drop {
    std::string says;
    flecs::entity entity{};     // gets the image or font, or the new child; invalid: nothing happens
    bool child{false};          // a new image in it
    glm::vec2 position{0.0F};   // ... there, in its coordinates
    flecs::entity outlined{};   // in the render view
  };

  [[nodiscard]] Drop dropAt(const std::string& path, AssetKind kind, glm::vec2 at) const;
  void showLabel(const std::string& text, glm::vec2 at);
  void hideLabel();

  InspectorState& state_;
  AssetBrowser& assets_;
  const DetailPanel& details_;
  ViewInteraction& view_;
  const TemplatePreview& preview_;
  StructureEditor& editor_;
  flecs::entity label_;
  flecs::entity target_;  // in the application's world
};

}  // namespace plum::dev
