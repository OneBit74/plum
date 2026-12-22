// SPDX-License-Identifier: MPL-2.0
#include "field_access.hpp"

#include <cctype>
#include <cstdlib>

#include "plum/ecs/reflection.hpp"
#include "value_json.hpp"

namespace plum::dev {

using namespace detail;  // the ECS module's internal helpers

namespace {

std::string defaultJson(const flecs::world& world, flecs::entity_t type) {
  const ScratchValue value{world, type};
  return value.valid() ? valueToJson(world, type, value.get()).value_or("") : std::string{};
}

// A `type` value given as JSON with `member` set to `memberValue`.
std::optional<std::string> withMember(const flecs::world& world, flecs::entity_t type, std::string_view json,
                                      std::string_view member, std::string_view memberValue) {
  ScratchValue value{world, type};
  if (!value.parse(json)) {
    return std::nullopt;
  }
  const std::optional<ValueLocation> at = locateMember(world, type, value.get(), member);
  if (!at) {
    return std::nullopt;
  }
  ScratchValue part{world, at->type};
  if (!part.parse(memberValue)) {
    return std::nullopt;
  }
  part.copyTo(at->pointer);
  return valueToJson(world, type, value.get());
}

}  // namespace

std::string_view trimmed(std::string_view text) {
  while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0) {
    text.remove_prefix(1);
  }
  while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0) {
    text.remove_suffix(1);
  }
  return text;
}

std::string_view unquoted(std::string_view json) {
  json = trimmed(json);
  return json.size() >= 2 && json.front() == '"' && json.back() == '"' ? json.substr(1, json.size() - 2) : json;
}

std::string optionalValue(std::string_view json) {
  json = trimmed(json);
  if (json.size() < 2 || json.front() != '[' || json.back() != ']') {
    return {};
  }
  return std::string{trimmed(json.substr(1, json.size() - 2))};
}

std::optional<std::string> memberJson(const flecs::world& world, flecs::entity_t type, std::string_view json,
                                      std::string_view member) {
  ScratchValue value{world, type};
  if (!value.parse(json)) {
    return std::nullopt;
  }
  const std::optional<ValueLocation> at = locateMember(world, type, value.get(), member);
  return at ? valueToJson(world, at->type, at->pointer) : std::nullopt;
}

std::string jsonString(const flecs::world& world, const std::string& text) {
  const char* chars = text.c_str();
  return valueToJson(world, flecs::String, static_cast<const void*>(&chars)).value_or("\"\"");
}

std::optional<std::string> stringFromJson(const flecs::world& world, std::string_view json) {
  char* chars = nullptr;
  std::optional<std::string> result;
  if (valueFromJson(world, flecs::String, static_cast<void*>(&chars), json)) {
    result = chars != nullptr ? std::string{chars} : std::string{};
  }
  if (chars != nullptr) {
    ecs_os_free(chars);
  }
  return result;
}

std::optional<double> numberFromJson(std::string_view json) {
  const std::string text{unquoted(json)};
  char* end = nullptr;
  const double value = std::strtod(text.c_str(), &end);
  if (text.empty() || end == nullptr || *end != '\0') {
    return std::nullopt;
  }
  return value;
}

std::optional<std::string> FieldAccess::read(flecs::entity entity) const {
  std::optional<std::string> raw = readField(entity, component, field);
  if (!raw || optionalOf == 0) {
    return raw;
  }
  std::string value = optionalValue(*raw);
  if (presence) {
    return value.empty() ? "false" : "true";
  }
  const flecs::world world = entity.world();
  if (value.empty()) {
    value = defaultJson(world, optionalOf);
  }
  return member.empty() ? std::optional{value} : memberJson(world, optionalOf, value, member);
}

bool FieldAccess::write(flecs::entity entity, std::string_view json) const {
  if (optionalOf == 0) {
    return writeField(entity, component, field, json);
  }
  if (presence && json == "false") {
    return writeField(entity, component, field, "[]");
  }
  const FieldAccess whole{.component = component, .field = field, .optionalOf = optionalOf, .member = {}, .presence = false};
  const std::optional<std::string> value = whole.read(entity);  // the default while unset
  if (!value) {
    return false;
  }
  std::optional<std::string> next{*value};
  if (!presence) {
    next = member.empty() ? std::optional{std::string{json}} : withMember(entity.world(), optionalOf, *value, member, json);
  }
  return next && writeField(entity, component, field, "[" + *next + "]");
}

}  // namespace plum::dev
