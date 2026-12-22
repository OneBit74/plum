// SPDX-License-Identifier: MPL-2.0
// Internal: values of types described to flecs meta as JSON and back, and where a described
// member lies in one. Every reader and writer of such JSON (fields, copies, template files,
// the Inspector) goes through here. Also used by plum/dev.
#pragma once

#include <optional>
#include <string>
#include <string_view>

#include <flecs.h>

namespace plum::detail {

/// `value` (a `type`) as JSON; nullopt when flecs cannot write it.
[[nodiscard]] std::optional<std::string> valueToJson(const flecs::world& world, flecs::entity_t type, const void* value);

/// Parses `json` into the `type` at `into`. False unless the whole text fit; members before
/// the mistake are then written already: parse into a ScratchValue to keep a value whole.
[[nodiscard]] bool valueFromJson(const flecs::world& world, flecs::entity_t type, void* into, std::string_view json);

/// The same for a type known here (described in `world`).
template <typename T>
[[nodiscard]] std::optional<T> parseJson(const flecs::world& world, std::string_view json) {
  T value{};
  return valueFromJson(world, world.component<T>(), &value, json) ? std::optional{value} : std::nullopt;
}

/// A JSON number that reads back as the same float (infinities and NaN: "Inf", "-Inf",
/// "NaN" in quotes).
[[nodiscard]] std::string numberJson(float value);

/// Where a value or a part of it lies, and its type.
struct ValueLocation {
  void* pointer{nullptr};
  flecs::entity_t type{0};
};

/// The member at the dotted `path` of `value` (a `type`; "": the value itself); nullopt when
/// the type does not describe one.
[[nodiscard]] std::optional<ValueLocation> locateMember(const flecs::world& world, flecs::entity_t type, void* value,
                                                        std::string_view path);

/// A value of a described type that exists only for the time being, e.g. to parse into.
class ScratchValue {
 public:
  /// Default-constructed.
  ScratchValue(const flecs::world& world, flecs::entity_t type);
  /// A copy of `source`: members that are not described come along.
  ScratchValue(const flecs::world& world, const ValueLocation& source);
  ScratchValue(const ScratchValue&) = delete;
  ScratchValue& operator=(const ScratchValue&) = delete;
  ScratchValue(ScratchValue&&) = delete;
  ScratchValue& operator=(ScratchValue&&) = delete;
  ~ScratchValue();

  /// False for a type that has no values.
  [[nodiscard]] bool valid() const { return value_.ptr != nullptr; }
  [[nodiscard]] bool parse(std::string_view json) {
    return valid() && valueFromJson(world_, value_.type, value_.ptr, json);
  }
  /// Copies the value to `target`, a value of the same type.
  void copyTo(void* target) const;
  [[nodiscard]] void* get() const { return value_.ptr; }

 private:
  flecs::world world_;
  ecs_value_t value_;
};

}  // namespace plum::detail
