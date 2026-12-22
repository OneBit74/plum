// Writing templates as files: see template_file.hpp. The types' values are walked in
// memory through the reflection, not through JSON.
#include "plum/ecs/template_file.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "clone_detail.hpp"
#include "plum/core/profiling.hpp"
#include "plum/ecs/reflection.hpp"
#include "template_types.hpp"

namespace plum {
namespace {

using detail::cppName;

// A piece of the file: `head`, items in between, `tail`. On one line when it fits, else
// one item per line.
struct Doc {
  std::string head;
  std::vector<Doc> items{};
  std::string tail{};
  bool braces{false};  // {...}: a comma after the last item when broken

  // A call whose head already holds an argument (node("title") puts a comma before items.
  bool continued{false};

  [[nodiscard]] std::string flat() const {
    std::string text = head;
    for (std::size_t i = 0; i < items.size(); ++i) {
      text += i > 0 || continued ? ", " : "";
      text += items[i].flat();
    }
    return text + tail;
  }
  void print(std::string& out, std::size_t indent, std::size_t column, std::size_t after) const {
    constexpr std::size_t kWidth = 100;
    if (std::string line = flat(); items.empty() || column + line.size() + after <= kWidth) {
      out += line;
      return;
    }
    out += head;
    for (std::size_t i = 0; i < items.size(); ++i) {
      out += i > 0 || continued ? ",\n" : "\n";
      out.append(indent + 2, ' ');
      items[i].print(out, indent + 2, indent + 2, 1);
    }
    if (braces) {
      out += ",\n";
      out.append(indent, ' ');
    }
    out += tail;
  }
};

std::string literal(std::string_view text) {
  std::string out = "\"";
  for (const char c : text) {
    const auto byte = static_cast<unsigned char>(c);
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\t': out += "\\t"; break;
      case '\r': out += "\\r"; break;
      default:
        if (byte < 0x20 || byte == 0x7F) {
          // Octal: three digits at most, so a digit after it is not taken in (as with \x).
          out += '\\';
          out += static_cast<char>('0' + (byte >> 6U));
          out += static_cast<char>('0' + ((byte >> 3U) & 7U));
          out += static_cast<char>('0' + (byte & 7U));
        } else {
          out += c;
        }
    }
  }
  return out + "\"";
}

std::string call(std::string_view name, const std::string& argument) {
  return std::string{name} + "(" + literal(argument);
}

class Writer {
 public:
  explicit Writer(flecs::entity root) : world_{root.world()}, root_{root} {}

  TemplateText write() {
    nameReferences(root_);
    Doc doc{.head = call("node", root_.name().c_str()), .items = {}, .tail = ")", .continued = true};
    nodeItems(root_, doc);
    std::string text = detail::kTemplateFileHeader + std::to_string(detail::kTemplateFileVersion) + "\n";
    doc.print(text, 0, 0, 0);
    text += "\n";
    return {.text = std::move(text), .lost = std::move(lost_)};
  }

 private:
  void lose(const std::string& what) {
    if (!std::ranges::contains(lost_, what)) {
      lost_.push_back(what);
    }
  }

  // --- Entities ---

  [[nodiscard]] static flecs::entity nodeOf(flecs::entity entity) {
    const InstanceOf* of = entity.try_get<InstanceOf>();
    if (of == nullptr || of->node == 0) {
      return {};
    }
    const flecs::entity node = entity.world().entity(of->node);
    return node.is_alive() ? node : flecs::entity{};
  }
  // Whether `entity` is the root of an instance (of a template, or of one nested in it).
  [[nodiscard]] static bool isInstanceRoot(flecs::entity entity) {
    int guard = 0;
    for (flecs::entity node = nodeOf(entity); node.is_valid() && guard < 64; node = nodeOf(node), ++guard) {
      if (node.has<Template>()) {
        return true;
      }
    }
    return false;
  }
  // The template `entity` is directly an instance of: written use().
  [[nodiscard]] static flecs::entity usedTemplate(flecs::entity entity) {
    const flecs::entity node = nodeOf(entity);
    return node.is_valid() && node.has<Template>() ? node : flecs::entity{};
  }
  // Whether the entity is written by a node() or use() of its own, not part of an instance.
  [[nodiscard]] bool isOwn(flecs::entity entity) const {
    const flecs::entity node = nodeOf(entity);
    return entity != root_ &&
           (!node.is_valid() || node.has<Template>() || node.parent() != nodeOf(entity.parent()));
  }

  [[nodiscard]] std::string partName(flecs::entity entity) const {
    if (const auto given = names_.find(entity.id()); given != names_.end()) {
      return given->second;
    }
    const Part* named = entity.try_get<Part>();
    return named != nullptr ? named->name : "";
  }
  // How the description of a loss calls an entity.
  [[nodiscard]] std::string label(flecs::entity entity) const {
    const std::string name = partName(entity);
    if (entity == root_) {
      return "the root";
    }
    return name.empty() ? "an entity without a Part" : "'" + name + "'";
  }

  // The path part() finds `entity` by from `scope`; nullopt when there is none.
  [[nodiscard]] std::optional<std::string> pathFrom(flecs::entity scope, flecs::entity entity) const {
    if (entity == scope) {
      return "";
    }
    std::string path = partName(entity);
    bool given = names_.contains(entity.id());
    if (path.empty()) {
      return std::nullopt;
    }
    flecs::entity above = entity.parent();
    for (; above.is_valid() && above.id() != 0 && above != scope; above = above.parent()) {
      if (isInstanceRoot(above)) {
        given = given || names_.contains(above.id());
        path = partName(above) + "." + path;
      }
    }
    if (!above.is_valid() || above != scope || (!given && part(scope, path) != entity)) {
      return std::nullopt;
    }
    return path;
  }

  // Gives entities that link<> refers to, and that have no part name, one in the file.
  void nameReferences(flecs::entity entity) {
    entity.each([&](flecs::id id) {
      if (id.is_pair() || !detail::isFileComponent(id.entity())) {
        return;
      }
      eachMember(id.entity(), [&](const ecs_member_t& member) {
        for (const flecs::entity target : referencesIn(entity, id.entity(), member)) {
          flecs::entity named = target;
          while (named.is_valid() && named.is_alive() && named.id() != 0 && named != root_) {
            if (!pathFrom(root_, target) && partName(named).empty() && isOwn(named)) {
              names_.emplace(named.id(), freeName(member.name));
            }
            named = named.parent();
          }
        }
      });
    });
    entity.children([&](flecs::entity child) { nameReferences(child); });
  }
  [[nodiscard]] std::string freeName(const std::string& wanted) const {
    std::string name = wanted;
    const auto taken = [&] {
      return part(root_, name).is_valid() ||
             std::ranges::any_of(names_, [&](const auto& given) { return given.second == name; });
    };
    for (int i = 2; taken(); ++i) {
      name = wanted + std::to_string(i);
    }
    return name;
  }

  // The components of `entity` a file holds, in a stable order: by group, then name.
  std::vector<flecs::entity> componentsOf(flecs::entity entity) {
    std::vector<std::pair<std::size_t, flecs::entity>> found;
    entity.each([&](flecs::id id) {
      if (id.is_pair()) {
        const std::string relation = id.first().path(".", "").c_str();
        if (!relation.starts_with("flecs.")) {
          lose("the relationship " + relation + " of " + label(entity));
        }
        return;
      }
      const flecs::entity component = id.entity();
      if (!detail::isCopiedComponent(component) || component == world_.component<InstanceOf>() ||
          component == world_.component<TemplateOverrides>() || component == world_.component<Template>()) {
        return;
      }
      if (!detail::isFileComponent(component)) {
        if (componentRole(component) != ComponentRole::Computed) {
          lose("the component " + cppName(component) + " (not described, see reflect())");
        }
        return;
      }
      const std::span<const std::string_view> groups = engineComponentGroups();
      const std::string group = componentGroup(component);
      found.emplace_back(static_cast<std::size_t>(std::ranges::find(groups, group) - groups.begin()), component);
    });
    std::ranges::sort(found, {}, [](const auto& c) { return std::pair{c.first, cppName(c.second)}; });
    std::vector<flecs::entity> components;
    for (const auto& [group, component] : found) {
      components.push_back(component);
    }
    return components;
  }

  // The children worth writing.
  std::vector<flecs::entity> childrenOf(flecs::entity entity) {
    std::vector<flecs::entity> children;
    entity.children([&](flecs::entity child) {
      if (child.has(flecs::Observer) || child.has(flecs::System)) {
        lose("the event handlers of " + label(entity));
        return;
      }
      children.push_back(child);
    });
    return children;
  }

  Doc own(flecs::entity entity) {
    const flecs::entity templ = usedTemplate(entity);
    const std::string part = partName(entity);
    if (!templ.is_valid()) {
      Doc doc{.head = part.empty() ? "node(" : call("node", part), .items = {}, .tail = ")",
              .continued = !part.empty()};
      nodeItems(entity, doc);
      return doc;
    }
    const Part* inherited = templ.try_get<Part>();
    const bool same = inherited != nullptr && inherited->name == part;
    Doc doc{.head = call("use", templ.name().c_str()) + ", " + literal(same ? "" : part), .items = {}, .tail = ")",
            .continued = true};
    entityName(entity);
    instanceItems(entity, entity, doc);
    return doc;
  }

  void entityName(flecs::entity entity) {
    if (entity != root_ && entity.name().length() > 0 && partName(entity) != entity.name().c_str()) {
      lose("the entity name '" + std::string{entity.name().c_str()} + "' (a Part's name is kept)");
    }
  }

  void nodeItems(flecs::entity entity, Doc& doc) {
    entityName(entity);
    for (const flecs::entity component : componentsOf(entity)) {
      if (component == world_.component<Part>() && entity != root_) {
        continue;  // the node's name
      }
      whole(entity, component, doc);
    }
    for (const flecs::entity child : childrenOf(entity)) {
      doc.items.push_back(own(child));
    }
  }

  // What `entity`, part of the instance `scope`, has that its template does not give it.
  void instanceItems(flecs::entity scope, flecs::entity entity, Doc& doc) {
    const flecs::entity node = nodeOf(entity);
    const std::optional<std::string> path = pathFrom(scope, entity);
    Doc here{.head = call("at", path.value_or("")), .items = {}, .tail = ")", .continued = true};
    Doc& additions = entity == scope ? doc : here;
    std::vector<Doc> fields;
    const std::vector<flecs::entity> components = componentsOf(entity);
    for (const flecs::entity component : components) {
      if (component == world_.component<Part>() && entity == scope) {
        continue;
      }
      if (!node.has(component)) {
        whole(entity, component, additions);
        continue;
      }
      const void* value = ecs_get_id(world_, entity, component);  // null for tags: no members
      eachMember(component, [&](const ecs_member_t& member) {
        if (!isOverridden(entity, component, member.name)) {
          return;
        }
        if (std::optional<Doc> reference = linkOf(entity, component, member)) {
          if (!reference->items.empty() || member.type == world_.component<std::vector<flecs::entity>>()) {
            additions.items.push_back(std::move(*reference));
          }
          return;
        }
        Doc with{.head = "with<&" + cppName(component) + "::" + member.name + ">(" + literal(path.value_or("")) + ", "};
        Doc written = valueOf(world_.entity(member.type), static_cast<const char*>(value) + member.offset, false);
        written.head = with.head + written.head;
        written.tail += ")";
        fields.push_back(std::move(written));
      });
    }
    for (const flecs::entity component : componentsOf(node)) {
      if (!std::ranges::contains(components, component)) {
        lose("that " + label(entity) + " of an instance has no " + cppName(component));
      }
    }

    std::vector<flecs::entity> inherited;
    std::vector<flecs::entity> added;
    const std::vector<flecs::entity> children = childrenOf(entity);
    for (const flecs::entity child : children) {
      (isOwn(child) ? added : inherited).push_back(child);
    }
    for (const flecs::entity child : added) {
      additions.items.push_back(own(child));
    }
    checkChildren(entity, node, children, inherited);

    if (!path && (!fields.empty() || !here.items.empty())) {
      lose("changes to " + label(entity) + " inside an instance (parts are found by their Part)");
    } else {
      std::ranges::move(fields, std::back_inserter(doc.items));
      if (!here.items.empty()) {
        doc.items.push_back(std::move(here));
      }
    }
    for (const flecs::entity child : inherited) {
      instanceItems(scope, child, doc);
    }
  }
  // Removed and moved children of an instance: files have no words for them.
  void checkChildren(flecs::entity entity, flecs::entity node, const std::vector<flecs::entity>& children,
                     const std::vector<flecs::entity>& inherited) {
    std::vector<flecs::entity_t> wanted;
    for (const flecs::entity child : childrenOf(node)) {
      wanted.push_back(child.id());
    }
    std::vector<flecs::entity_t> there;
    for (const flecs::entity child : inherited) {
      there.push_back(child.get<InstanceOf>().node);
    }
    if (wanted == there) {
      if (!std::ranges::equal(std::span{children}.first(inherited.size()), inherited)) {
        lose("the place of children added to " + label(entity) + " of an instance (they come last)");
      }
      return;
    }
    lose("that children of " + label(entity) + " of an instance were removed or moved");
  }

  // --- Components ---

  template <class F>
  void eachMember(flecs::entity type, const F& visit) const {
    const EcsStruct* description = type.try_get<EcsStruct>();
    if (description == nullptr) {
      return;
    }
    const auto* members = static_cast<const ecs_member_t*>(description->members.array);
    for (std::int32_t i = 0; i < description->members.count; ++i) {
      visit(members[i]);
    }
  }

  // The entities a member refers to; empty when it is no reference.
  [[nodiscard]] std::vector<flecs::entity> referencesIn(flecs::entity entity, flecs::entity component,
                                                        const ecs_member_t& member) const {
    bool list = false;
    if (!detail::isEntityField(world_.entity(member.type), list)) {
      return {};
    }
    const char* field = static_cast<const char*>(entity.get(component)) + member.offset;
    if (list) {
      return *reinterpret_cast<const std::vector<flecs::entity>*>(field);
    }
    const flecs::entity target = *reinterpret_cast<const flecs::entity*>(field);
    return target.id() != 0 ? std::vector{target} : std::vector<flecs::entity>{};
  }

  // link<> for a member that refers to entities; an empty Doc when there is nothing to
  // write, nullopt when the member is no reference.
  std::optional<Doc> linkOf(flecs::entity entity, flecs::entity component, const ecs_member_t& member) {
    bool list = false;
    if (!detail::isEntityField(world_.entity(member.type), list)) {
      return std::nullopt;
    }
    Doc doc{.head = "link<&" + cppName(component) + "::" + member.name + ">(", .items = {}, .tail = ")"};
    const std::string what =
        "the reference " + cppName(component) + "::" + member.name + " of " + label(entity);
    for (const flecs::entity target : referencesIn(entity, component, member)) {
      const std::optional<std::string> path =
          target.is_valid() && target.is_alive() ? pathFrom(root_, target) : std::nullopt;
      if (path) {
        doc.items.push_back({.head = literal(*path)});
      } else {
        lose(what + " (not a part of the template)");
      }
    }
    if (doc.items.empty() && !list) {
      lose(what + " (cleared)");
    }
    return doc;
  }

  // The component with every field that differs from the default, then its references.
  void whole(flecs::entity entity, flecs::entity component, Doc& into) {
    if (!component.has<EcsStruct>()) {
      const flecs::Component* info = component.try_get<flecs::Component>();
      if (info != nullptr && info->size > 0) {
        lose("the value of " + cppName(component) + " (its fields are not described)");
      }
      into.items.push_back({.head = cppName(component) + "{}"});
      return;
    }
    Doc doc = structure(component, entity.get(component));
    doc.head = cppName(component) + doc.head;
    into.items.push_back(std::move(doc));
    eachMember(component, [&](const ecs_member_t& member) {
      if (!referencesIn(entity, component, member).empty()) {
        if (std::optional<Doc> reference = linkOf(entity, component, member); !reference->items.empty()) {
          into.items.push_back(std::move(*reference));
        }
      }
    });
  }

  [[nodiscard]] std::string jsonOf(flecs::entity type, const void* value) const {
    char* json = ecs_ptr_to_json(world_, type, value);
    std::string text = json != nullptr ? json : "";
    ecs_os_free(json);
    return text;
  }

  // {.field = value, ...}: the fields that differ from the type's defaults.
  Doc structure(flecs::entity type, const void* value) {
    Doc doc{.head = "{", .items = {}, .tail = "}", .braces = true};
    ecs_value_t defaults = ecs_value_new(world_, type);
    eachMember(type, [&](const ecs_member_t& member) {
      const flecs::entity memberType = world_.entity(member.type);
      const char* now = static_cast<const char*>(value) + member.offset;
      if (bool list = false; detail::isEntityField(memberType, list)) {
        return;
      }
      // Compared as written: JSON would not tell close numbers apart.
      const std::vector<std::string> lost = lost_;
      Doc written = valueOf(memberType, now, false);
      if (written.flat() ==
          valueOf(memberType, static_cast<const char*>(defaults.ptr) + member.offset, false).flat()) {
        lost_ = lost;
        return;
      }
      written.head = std::string{"."} + member.name + " = " + written.head;
      doc.items.push_back(std::move(written));
    });
    ecs_value_fini(world_, &defaults);
    return doc;
  }

  // `named`: with the type's name before a struct's brace, where C++ needs it.
  Doc valueOf(flecs::entity type, const void* value, bool named) {
    if (const OptionalType* optional = type.try_get<OptionalType>()) {
      const EcsOpaque& opaque = type.get<EcsOpaque>();
      if (opaque.count(value) == 0) {
        return {.head = "std::nullopt"};
      }
      return valueOf(world_.entity(optional->value), element(opaque, value, 0), true);
    }
    if (const EcsArray* array = type.try_get<EcsArray>()) {
      const flecs::entity of = world_.entity(array->type);
      const auto size = static_cast<std::size_t>(ecs_get_type_info(world_, of)->size);
      Doc doc{.head = "{", .items = {}, .tail = "}", .braces = true};
      for (std::size_t i = 0; i < static_cast<std::size_t>(array->count); ++i) {
        doc.items.push_back(valueOf(of, static_cast<const char*>(value) + (i * size), true));
      }
      return doc;
    }
    if (const EcsOpaque* opaque = type.try_get<EcsOpaque>()) {
      if (type == world_.component<std::string>()) {
        return {.head = literal(*static_cast<const std::string*>(value))};
      }
      if (const EcsVector* vector = world_.entity(opaque->as_type).try_get<EcsVector>()) {
        const flecs::entity of = world_.entity(vector->type);
        Doc doc{.head = "{", .items = {}, .tail = "}", .braces = true};
        for (std::size_t i = 0; i < opaque->count(value); ++i) {
          doc.items.push_back(valueOf(of, element(*opaque, value, i), detail::isVector(of)));
        }
        return doc;
      }
    }
    if (type.has<EcsEnum>()) {
      const std::string constant = jsonOf(type, value);
      if (constant.size() > 2 && constant.front() == '"') {
        return {.head = cppName(type) + "::" + constant.substr(1, constant.size() - 2)};
      }
    }
    if (type.has<EcsStruct>()) {
      Doc doc = type == world_.component<SizeRule>() ? sizeRule(*static_cast<const SizeRule*>(value))
                : detail::isVector(type)             ? vectorValue(type, value)
                                                     : structure(type, value);
      if (named && doc.head == "{") {
        doc.head = cppName(type) + "{";
      }
      return doc;
    }
    if (const EcsPrimitive* primitive = type.try_get<EcsPrimitive>()) {
      if (std::string text = scalar(primitive->kind, value); !text.empty()) {
        return {.head = std::move(text)};
      }
    }
    lose("a value of type " + cppName(type) + " (files cannot hold it)");
    return {.head = "{}"};
  }

  // An element of a described list. ensure_element only adds elements past the end, so the
  // value is not changed.
  static const void* element(const EcsOpaque& opaque, const void* value, std::size_t index) {
    return opaque.ensure_element(const_cast<void*>(value), index);
  }

  Doc vectorValue(flecs::entity type, const void* value) {
    Doc doc{.head = "{", .items = {}, .tail = "}", .braces = true};
    eachMember(type, [&](const ecs_member_t& member) {
      doc.items.push_back(valueOf(world_.entity(member.type), static_cast<const char*>(value) + member.offset, false));
    });
    // One line whatever its length.
    return {.head = "{", .items = {{.head = doc.flat().substr(1, doc.flat().size() - 2)}}, .tail = "}"};
  }

  Doc sizeRule(const SizeRule& rule) {
    switch (rule.kind) {
      case SizeRule::Kind::Fit:
        if (rule.value != 0.0F) {
          break;  // no fit(value): written with its fields
        }
        return {.head = "SizeRule::fit()"};
      case SizeRule::Kind::Fixed: return {.head = "SizeRule::fixed(" + real(rule.value) + ")"};
      case SizeRule::Kind::Grow:
        return {.head = rule.value == 1.0F ? "SizeRule::grow()" : "SizeRule::grow(" + real(rule.value) + ")"};
      case SizeRule::Kind::Percent: return {.head = "SizeRule::percent(" + real(rule.value) + ")"};
    }
    return structure(world_.component<SizeRule>(), &rule);
  }

  // The shortest text that reads back as the same number.
  template <class T>
  std::string real(T value) {
    if (std::isnan(value)) {
      lose("a value that is not a number (written as 0)");
      return "0";
    }
    if (std::isinf(value)) {
      return value < 0 ? "-infinity" : "infinity";
    }
    std::array<char, 64> out{};
    const auto end = std::to_chars(out.data(), out.data() + out.size(), value);
    std::string text{out.data(), end.ptr};
    if (value == T{0} && std::signbit(value)) {
      text = "-0.0";
    }
    if constexpr (std::is_same_v<T, float>) {
      text += text.find_first_of(".e") != std::string::npos ? "F" : "";
    }
    return text;
  }
  template <class T>
  static T as(const void* value) {
    return *static_cast<const T*>(value);
  }
  std::string scalar(ecs_primitive_kind_t kind, const void* value) {
    switch (kind) {
      case EcsBool: return as<bool>(value) ? "true" : "false";
      case EcsF32: return real(as<float>(value));
      case EcsF64: return real(as<double>(value));
      case EcsByte:
      case EcsU8: return std::to_string(as<std::uint8_t>(value));
      case EcsU16: return std::to_string(as<std::uint16_t>(value));
      case EcsU32: return std::to_string(as<std::uint32_t>(value)) + "U";
      case EcsU64: return std::to_string(as<std::uint64_t>(value)) + "U";
      case EcsI8: return std::to_string(as<std::int8_t>(value));
      case EcsI16: return std::to_string(as<std::int16_t>(value));
      case EcsI32: return std::to_string(as<std::int32_t>(value));
      case EcsI64: return std::to_string(as<std::int64_t>(value));
      default: return {};
    }
  }

  flecs::world world_;
  flecs::entity root_;
  std::unordered_map<flecs::entity_t, std::string> names_;  // part names given in the file
  std::vector<std::string> lost_;
};

}  // namespace

TemplateText writeTemplate(flecs::entity templ) {
  PLUM_ZONE_SCOPED;
  if (!templ.is_valid() || !templ.is_alive() || !templ.has<Template>()) {
    return {.text = {}, .lost = {"not a template"}};
  }
  flecs::world world = templ.world();
  syncTemplates(world);  // nested instances as they will be
  return Writer{templ}.write();
}

}  // namespace plum
