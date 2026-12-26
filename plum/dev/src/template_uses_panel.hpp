// SPDX-License-Identifier: MPL-2.0
#pragma once

// Part of the Inspector's detail panel: for a template, foldable lists of its variants, the
// templates that use it and its instances in the application. A click on a variant or a template
// (or Enter) selects it. An instance is only pointed out in the application by a click or the
// arrow keys, so one can look through them with the template at hand; a double click or Enter
// selects it.

#include <array>
#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <flecs.h>

#include "plum/core/state.hpp"
#include "panel_parts.hpp"
#include "template_uses.hpp"

namespace plum::dev {

class TemplateUsesPanel {
 public:
  /// Builds the lists as a child of `parent` (in the Inspector's world), hidden at first.
  /// `select` is called with an entity of the application, `pointOut` when an instance was chosen.
  TemplateUsesPanel(flecs::entity parent, float textSize, std::function<void(flecs::entity)> select,
                    std::function<void()> pointOut);
  TemplateUsesPanel(const TemplateUsesPanel&) = delete;
  TemplateUsesPanel& operator=(const TemplateUsesPanel&) = delete;
  TemplateUsesPanel(TemplateUsesPanel&&) = delete;
  TemplateUsesPanel& operator=(TemplateUsesPanel&&) = delete;
  ~TemplateUsesPanel() = default;  // the entities are `parent`'s

  /// Shows where `entity` is used as it is now; nothing unless it is a template's root.
  void refresh(flecs::entity entity);

  /// The instance chosen in the list of them while that shows; invalid: none.
  [[nodiscard]] flecs::entity pointedOut() const;

  [[nodiscard]] flecs::entity root() const { return root_; }
  /// How often the user folded or unfolded a list.
  [[nodiscard]] int folds() const { return folds_; }

 private:
  enum Kind : std::uint8_t { Variants,
                             Nested,
                             Instances,
                             KindCount };
  struct List {
    Foldable parts;
    flecs::entity area;  // scrolls
    flecs::entity rows;  // the ListView
    State<std::vector<TemplateUse>> uses{std::vector<TemplateUse>{}};
  };

  void build(Kind kind);
  void show(Kind kind, std::vector<TemplateUse> uses);
  flecs::entity makeRow(flecs::entity parent, Kind kind, const TemplateUse& use) const;
  // What a row says: what it is, and the dimmed text after it.
  [[nodiscard]] std::pair<std::string, std::string> describe(Kind kind, const TemplateUse& use) const;
  void go(flecs::entity_t entity) const;

  float size_;
  std::function<void(flecs::entity)> select_;
  std::function<void()> pointOut_;
  flecs::entity root_;
  std::array<List, KindCount> lists_;
  std::set<flecs::entity_t> folded_{Instances};  // Kinds; there may be many instances
  int folds_{0};
  flecs::entity shown_;  // the template, in the application's world
};

}  // namespace plum::dev
