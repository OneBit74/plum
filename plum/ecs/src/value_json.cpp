#include "value_json.hpp"

#include <charconv>

namespace plum::detail {

std::optional<std::string> valueToJson(const flecs::world& world, flecs::entity_t type, const void* value) {
  char* json = ecs_ptr_to_json(world, type, value);
  if (json == nullptr) {
    return std::nullopt;
  }
  std::string text{json};
  ecs_os_free(json);
  return text;
}

bool valueFromJson(const flecs::world& world, flecs::entity_t type, void* into, std::string_view json) {
  const std::string text{json};  // ends with the zero flecs needs
  const char* end = ecs_ptr_from_json(world, type, into, text.c_str(), nullptr);
  return end != nullptr && *end == '\0';
}

std::string numberJson(float value) {
  char text[32];
  const std::to_chars_result result = std::to_chars(text, text + sizeof text, value);
  return {text, result.ptr};
}

std::optional<ValueLocation> locateMember(const flecs::world& world, flecs::entity_t type, void* value,
                                          std::string_view path) {
  if (path.empty()) {
    return ValueLocation{.pointer = value, .type = type};
  }
  if (!world.entity(type).has<EcsStruct>()) {
    return std::nullopt;
  }
  ecs_meta_cursor_t cursor = ecs_meta_cursor(world, type, value);
  if (ecs_meta_push(&cursor) != 0) {
    return std::nullopt;
  }
  const std::string dotted{path};
  if (ecs_meta_try_dotmember(&cursor, dotted.c_str()) != 0) {
    return std::nullopt;
  }
  return ValueLocation{.pointer = ecs_meta_get_ptr(&cursor), .type = ecs_meta_get_type(&cursor)};
}

ScratchValue::ScratchValue(const flecs::world& world, flecs::entity_t type)
    : world_(world), value_(ecs_value_new(world, type)) {}

ScratchValue::ScratchValue(const flecs::world& world, const ValueLocation& source)
    : world_(world), value_(ecs_value_init(world, source.type, source.pointer)) {}

ScratchValue::~ScratchValue() {
  if (value_.ptr != nullptr) {
    ecs_value_fini(world_, &value_);
  }
}

void ScratchValue::copyTo(void* target) const {
  ecs_value_t to{.type = value_.type, .ptr = target};
  ecs_value_copy(world_, &to, &value_);
}

}  // namespace plum::detail
