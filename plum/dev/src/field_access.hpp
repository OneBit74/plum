// SPDX-License-Identifier: MPL-2.0
#pragma once

// Fields of the application's components as the Inspector reads and writes them: their JSON
// (readField(), writeField()), and parts of optional fields, which those do not reach.

#include <optional>
#include <string>
#include <string_view>

#include <flecs.h>

namespace plum::dev {

/// How a field of an application component is reached: the field itself, or a part of an
/// optional field's value.
struct FieldAccess {
  flecs::entity component;
  std::string field;               // dotted path in the component: what an undo step records
  flecs::entity_t optionalOf{0};   // the field is a std::optional of this type
  std::string member;              // optional: a dotted path inside its value ("": the value)
  bool presence{false};            // optional: whether it has a value (JSON true/false)

  /// The value as JSON (an unset optional's value: the type's default); nullopt when the
  /// entity lacks the component or the field is not described.
  [[nodiscard]] std::optional<std::string> read(flecs::entity entity) const;
  /// Writes `json` with writeField() (an optional's part: the whole optional, with this
  /// part changed). Returns whether it was written.
  bool write(flecs::entity entity, std::string_view json) const;
};

// --- What values look like as JSON ---

/// Without the space around it.
[[nodiscard]] std::string_view trimmed(std::string_view text);
/// Without the space and the quotes around it (names and paths, which have no escapes).
[[nodiscard]] std::string_view unquoted(std::string_view json);
/// An optional's value from its JSON ([] or [value]); empty when it has none.
[[nodiscard]] std::string optionalValue(std::string_view json);
/// `member` of a `type` value given as JSON.
[[nodiscard]] std::optional<std::string> memberJson(const flecs::world& world, flecs::entity_t type, std::string_view json,
                                                    std::string_view member);
[[nodiscard]] std::string jsonString(const flecs::world& world, const std::string& text);
[[nodiscard]] std::optional<std::string> stringFromJson(const flecs::world& world, std::string_view json);
/// A JSON number ("Inf" and "NaN" come quoted).
[[nodiscard]] std::optional<double> numberFromJson(std::string_view json);

}  // namespace plum::dev
