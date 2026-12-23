// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal: a text field's text as screen readers read it, character by character
// (docs/ALGORITHMS.md, "Accessibility tree"): AccessText from what the field shows, and the
// selection between the field and it.

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <flecs.h>

#include "plum/accessibility/accessibility.hpp"
#include "plum/ecs/text_field.hpp"

namespace plum::detail {

/// The runs of what `field` shows: at least one per visual line, a new one where the writing
/// direction changes. Together their texts are the text shown; a password's are its bullets.
/// A run that `before` has at the same place is taken from it. Null before the field's first
/// update.
[[nodiscard]] std::shared_ptr<const AccessText> makeAccessText(const TextField& field, const AccessText* before);

/// The field's caret and selection (while an input method composes: its caret) in `text`,
/// which was made from the field as it is.
[[nodiscard]] AccessTextSelection accessSelection(const TextField& field, const AccessText& text);

/// Selects in the field what a screen reader asks for. Nothing while an input method composes.
void selectAsAsked(TextField& field, const AccessText& text, const AccessTextSelection& selection);

/// World singleton: the texts of the fields a screen reader is told about, made again only when
/// a field shows something else.
class AccessTexts {
 public:
  /// Null when the field has not been updated yet.
  const std::shared_ptr<const AccessText>& of(flecs::entity entity, const TextField& field);
  /// Forgets the fields that are gone.
  void prune(const flecs::world& world);

 private:
  struct Kept {
    std::string shown;
    std::vector<TextLine> lines;
    std::shared_ptr<SlugFont> font;
    float size{};
    float wrapWidth{};
    std::string features;
    TextAlign align{};
    std::shared_ptr<const AccessText> text;
  };
  std::unordered_map<flecs::entity_t, Kept> kept_;
};

}  // namespace plum::detail
