// SPDX-License-Identifier: MPL-2.0
#pragma once

// Details and render views that stay on an entity while the selection goes elsewhere, each a
// tab of the Inspector's dock beside the panels that follow the selection. There is still one
// selection: a pinned panel does not have its own, it only keeps showing its entity.

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>

#include "plum/dev/inspector_parts.hpp"
#include "app_selection.hpp"
#include "detail_panel.hpp"
#include "inspector_state.hpp"
#include "template_preview.hpp"
#include "tree_edit.hpp"
#include "view_interaction.hpp"

namespace plum::dev {

/// Lives as long as the Inspector; its panels as long as the Inspector's window.
class PinnedPanels {
 public:
  struct Pin {
    PinKind kind{};
    flecs::entity entity;  // of the application; a render view of a template's entity: the template
    std::string key;       // of its tab
    flecs::entity page;    // the tab's, in the Inspector's world; invalid while there is none
    std::unique_ptr<DetailPanel> details;   // one of these while there is a page
    std::unique_ptr<ViewInteraction> view;
  };

  PinnedPanels(InspectorState& state, const AppSelection& app, TemplatePreview& preview, StructureEditor& editor)
      : state_(state), app_(app), preview_(preview), editor_(editor) {}
  PinnedPanels(const PinnedPanels&) = delete;  // its panels' handlers point here
  PinnedPanels& operator=(const PinnedPanels&) = delete;

  /// Asks for a panel, or for its end. Done in update(): both are asked for inside events.
  void pin(flecs::entity entity, PinKind kind);
  void unpin(std::string_view key);
  void unpin(flecs::entity entity, PinKind kind);
  [[nodiscard]] bool isPin(std::string_view key) const;

  /// The Inspector's window opens: tabs for the pins there are, in the stacks `details` and
  /// `render` (the saved layout then puts them where they were). `pointOut`: see DetailActions.
  void open(const flecs::world& inspectorWorld, flecs::entity details, flecs::entity render, float textSize,
            std::function<void(const DetailPanel*)> pointOut);
  /// Before the window's entities go; then close().
  void endDrags();
  void close();

  /// Outside events: does what was asked for. `details`, `render`: the pages of the panels that
  /// follow the selection. Returns whether something changed.
  bool update(flecs::entity details, flecs::entity render);
  /// Before the Inspector's update: the details show their entities as they are now.
  void refresh(double seconds);

  [[nodiscard]] const std::vector<Pin>& pins() const { return pins_; }
  /// The pin's entity while it is there: not deleted.
  [[nodiscard]] static flecs::entity shown(const Pin& pin);

 private:
  struct Request {
    flecs::entity entity;
    PinKind kind{};
    std::string unpin;  // the key of a pin that ends; empty: `entity` is pinned
  };

  void add(flecs::entity entity, PinKind kind, flecs::entity beside);
  void remove(std::string_view key);
  [[nodiscard]] std::vector<flecs::entity> rowOf(flecs::entity stack, PinKind kind) const;
  // A tab of `stack`, its last, with the pin's panel.
  void build(Pin& pin, flecs::entity stack);
  [[nodiscard]] std::vector<Pin>::iterator find(flecs::entity entity, PinKind kind);

  InspectorState& state_;
  const AppSelection& app_;
  TemplatePreview& preview_;
  StructureEditor& editor_;
  std::function<void(const DetailPanel*)> pointOut_;
  const flecs::world* world_{nullptr};  // the Inspector's
  float size_{0.0F};
  std::vector<Pin> pins_;
  std::vector<Request> asked_;
  int made_{0};  // pins so far, for their keys
};

}  // namespace plum::dev
