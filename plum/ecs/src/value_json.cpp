// SPDX-License-Identifier: MPL-2.0
#include "value_json.hpp"

#include <charconv>
#include <cmath>
#include <cstdint>
#include <system_error>
#include <utility>

namespace plum::detail {

namespace {

// The shortest text that reads back as the same number; JSON has no infinities (quoted, as
// flecs reads them).
template <typename T>
std::string numberText(T value) {
  if (std::isnan(value)) {
    return R"("NaN")";
  }
  if (std::isinf(value)) {
    return value < 0 ? R"("-Inf")" : R"("Inf")";
  }
  char text[32];
  // flecs reads long digits without a point as an int64: large numbers with an exponent.
  const std::to_chars_result result = std::abs(value) >= T{1e15}
                                          ? std::to_chars(text, text + sizeof text, value, std::chars_format::scientific)
                                          : std::to_chars(text, text + sizeof text, value);
  return {text, result.ptr};
}

bool append(std::string& out, const flecs::world& world, flecs::entity_t type, const void* value);

// "[a, b]" from `count` elements; `at(i)` is where element i lies.
template <typename At>
bool appendList(std::string& out, const flecs::world& world, flecs::entity_t type, std::size_t count, const At& at) {
  out += '[';
  for (std::size_t i = 0; i < count; ++i) {
    out += i > 0 ? ", " : "";
    if (!append(out, world, type, at(i))) {
      return false;
    }
  }
  out += ']';
  return true;
}

bool appendArray(std::string& out, const flecs::world& world, flecs::entity_t type, std::size_t count, const void* first) {
  const ecs_type_info_t* info = ecs_get_type_info(world, type);
  return info != nullptr && appendList(out, world, type, count, [&](std::size_t i) {
    return static_cast<const char*>(first) + (i * static_cast<std::size_t>(info->size));
  });
}

// Walks the types that can hold numbers and writes those itself: flecs keeps ten decimals
// (tiny numbers become 0) and drops the sign of -infinity. The rest is flecs' to write.
bool append(std::string& out, const flecs::world& world, flecs::entity_t type, const void* value) {
  const flecs::entity described = world.entity(type);
  if (const EcsPrimitive* primitive = described.try_get<EcsPrimitive>();
      primitive != nullptr && (primitive->kind == EcsF32 || primitive->kind == EcsF64)) {
    out += primitive->kind == EcsF32 ? numberText(*static_cast<const float*>(value))
                                     : numberText(*static_cast<const double*>(value));
    return true;
  }
  if (const EcsOpaque* opaque = described.try_get<EcsOpaque>()) {
    const EcsVector* list = world.entity(opaque->as_type).try_get<EcsVector>();
    if (list != nullptr && opaque->count != nullptr && opaque->ensure_element != nullptr) {
      return appendList(out, world, list->type, opaque->count(value), [&](std::size_t i) {
        return opaque->ensure_element(const_cast<void*>(value), i);  // it exists: nothing changes
      });
    }
  } else if (const EcsArray* array = described.try_get<EcsArray>()) {
    return appendArray(out, world, array->type, static_cast<std::size_t>(array->count), value);
  } else if (const EcsStruct* description = described.try_get<EcsStruct>()) {
    const auto* members = static_cast<const ecs_member_t*>(description->members.array);
    out += '{';
    for (std::int32_t i = 0; i < description->members.count; ++i) {
      const ecs_member_t& member = members[i];
      const void* at = static_cast<const char*>(value) + member.offset;
      out += i > 0 ? ", \"" : "\"";
      out += member.name;
      out += "\":";
      if (!(member.count > 0 ? appendArray(out, world, member.type, static_cast<std::size_t>(member.count), at)
                             : append(out, world, member.type, at))) {
        return false;
      }
    }
    out += '}';
    return true;
  }
  char* json = ecs_ptr_to_json(world, type, value);
  if (json == nullptr) {
    return false;
  }
  out += json;
  ecs_os_free(json);
  return true;
}

// The entity an opaque type that stands for one (flecs::entity) holds, as it tells flecs.
flecs::entity_t opaqueEntity(const flecs::world& world, const EcsOpaque& opaque, const void* value) {
  flecs::entity_t entity = 0;
  ecs_serializer_t reader{};
  reader.value_ = [](const ecs_serializer_t* self, ecs_entity_t type, const void* read) {
    if (type == flecs::Entity) {
      *static_cast<flecs::entity_t*>(self->ctx) = *static_cast<const flecs::entity_t*>(read);
    }
    return 0;
  };
  reader.member_ = [](const ecs_serializer_t*, const char*) { return 0; };
  reader.world = world;
  reader.ctx = &entity;
  opaque.serialize(&reader, value);
  return entity;
}

void appendUtf8(std::string& out, std::uint32_t code) {
  if (code < 0x80) {
    out += static_cast<char>(code);
  } else if (code < 0x800) {
    out += static_cast<char>(0xC0U | (code >> 6U));
    out += static_cast<char>(0x80U | (code & 0x3FU));
  } else if (code < 0x10000) {
    out += static_cast<char>(0xE0U | (code >> 12U));
    out += static_cast<char>(0x80U | ((code >> 6U) & 0x3FU));
    out += static_cast<char>(0x80U | (code & 0x3FU));
  } else {
    out += static_cast<char>(0xF0U | (code >> 18U));
    out += static_cast<char>(0x80U | ((code >> 12U) & 0x3FU));
    out += static_cast<char>(0x80U | ((code >> 6U) & 0x3FU));
    out += static_cast<char>(0x80U | (code & 0x3FU));
  }
}

// The four hex digits at `at`; nullopt when they are not there.
std::optional<std::uint32_t> hexAt(std::string_view json, std::size_t at) {
  std::uint32_t code = 0;
  if (at + 4 > json.size()) {
    return std::nullopt;
  }
  const char* end = json.data() + at + 4;
  const std::from_chars_result result = std::from_chars(json.data() + at, end, code, 16);
  return result.ec == std::errc{} && result.ptr == end ? std::optional{code} : std::nullopt;
}

// The same JSON in the part of it that flecs reads: it knows no \u escapes (which it writes
// itself for control characters) and no plus sign in an exponent. What is no JSON stays as
// it is, for flecs to refuse.
std::string forFlecs(std::string_view json) {
  std::string out;
  out.reserve(json.size() + 1);
  bool inString = false;
  for (std::size_t i = 0; i < json.size(); ++i) {
    const char c = json[i];
    if (!inString) {
      inString = c == '"';
      const bool plusOfExponent = c == '+' && i > 0 && (json[i - 1] == 'e' || json[i - 1] == 'E');
      out += plusOfExponent ? "" : std::string_view{&c, 1};
      continue;
    }
    if (c != '\\' || i + 1 == json.size()) {
      inString = c != '"';
      out += c;
      continue;
    }
    const char escaped = json[++i];
    std::optional<std::uint32_t> code = escaped == 'u' ? hexAt(json, i + 1) : std::nullopt;
    if (!code || *code == 0) {  // zero would end the text
      out += escaped == '/' ? "" : "\\";
      out += escaped;
      continue;
    }
    i += 4;
    if (*code >= 0xD800 && *code < 0xDC00 && json.substr(i + 1, 2) == "\\u") {  // the first half of a pair
      if (const std::optional<std::uint32_t> low = hexAt(json, i + 3); low && *low >= 0xDC00 && *low < 0xE000) {
        code = 0x10000 + ((*code - 0xD800) << 10U) + (*low - 0xDC00);
        i += 6;
      }
    }
    if (*code == '"' || *code == '\\') {
      out += '\\';
    }
    appendUtf8(out, *code);
  }
  return out;
}

}  // namespace

std::optional<std::string> valueToJson(const flecs::world& world, flecs::entity_t type, const void* value) {
  std::string text;
  return append(text, world, type, value) ? std::optional{std::move(text)} : std::nullopt;
}

bool valueFromJson(const flecs::world& world, flecs::entity_t type, void* into, std::string_view json) {
  const std::string text = forFlecs(json);  // ends with the zero flecs needs
  const char* end = ecs_ptr_from_json(world, type, into, text.c_str(), nullptr);
  return end != nullptr && *end == '\0';
}

std::optional<ValueLocation> valueOf(flecs::entity entity, flecs::entity component, std::string_view field) {
  const flecs::world world = entity.world();
  const ecs_type_info_t* info = ecs_get_type_info(world, component);
  if (info == nullptr || info->size == 0 || !entity.has(component)) {
    return std::nullopt;
  }
  void* value = ecs_get_mut_id(world, entity, component);
  if (field.empty()) {
    return ValueLocation{.pointer = value, .type = component.id()};
  }
  return locateMember(world, component, value, field);
}

bool redirectEntities(const flecs::world& world, flecs::entity_t type, void* value,
                      const std::function<flecs::entity_t(flecs::entity_t)>& redirect) {
  const flecs::entity described = world.entity(type);
  bool changed = false;
  const auto elements = [&](flecs::entity_t element, std::size_t count, void* first) {
    const ecs_type_info_t* info = ecs_get_type_info(world, element);
    for (std::size_t i = 0; info != nullptr && i < count; ++i) {
      void* at = static_cast<char*>(first) + (i * static_cast<std::size_t>(info->size));
      changed = redirectEntities(world, element, at, redirect) || changed;
    }
  };
  if (const EcsPrimitive* primitive = described.try_get<EcsPrimitive>()) {
    if (primitive->kind == EcsEntity || primitive->kind == EcsId) {
      auto& entity = *static_cast<flecs::entity_t*>(value);
      const flecs::entity_t to = redirect(entity);
      changed = to != entity;
      entity = to;
    }
  } else if (const EcsOpaque* opaque = described.try_get<EcsOpaque>()) {
    const EcsVector* list = world.entity(opaque->as_type).try_get<EcsVector>();
    if (opaque->as_type == flecs::Entity && opaque->serialize != nullptr && opaque->assign_entity != nullptr) {
      const flecs::entity_t from = opaqueEntity(world, *opaque, value);
      if (const flecs::entity_t to = redirect(from); to != from) {
        opaque->assign_entity(value, world, to);
        changed = true;
      }
    } else if (list != nullptr && opaque->count != nullptr && opaque->ensure_element != nullptr) {
      const std::size_t count = opaque->count(value);
      for (std::size_t i = 0; i < count; ++i) {
        changed = redirectEntities(world, list->type, opaque->ensure_element(value, i), redirect) || changed;
      }
    }
  } else if (const EcsArray* array = described.try_get<EcsArray>()) {
    elements(array->type, static_cast<std::size_t>(array->count), value);
  } else if (const EcsVector* vector = described.try_get<EcsVector>()) {
    const auto* list = static_cast<const ecs_vec_t*>(value);
    elements(vector->type, static_cast<std::size_t>(ecs_vec_count(list)), ecs_vec_first(list));
  } else if (const EcsStruct* description = described.try_get<EcsStruct>()) {
    const auto* members = static_cast<const ecs_member_t*>(description->members.array);
    for (std::int32_t i = 0; i < description->members.count; ++i) {
      const ecs_member_t& member = members[i];
      elements(member.type, member.count > 0 ? static_cast<std::size_t>(member.count) : 1,
               static_cast<char*>(value) + member.offset);
    }
  }
  return changed;
}

std::string numberJson(float value) { return numberText(value); }
std::string numberJson(double value) { return numberText(value); }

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
