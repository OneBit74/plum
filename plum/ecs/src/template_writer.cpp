// SPDX-License-Identifier: MPL-2.0
// Writing templates as files: see template_file.hpp. The types' values are walked in
// memory through the reflection, not through JSON.
#include "plum/ecs/template_file.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "clone_detail.hpp"
#include "entity_tree_walk.hpp"
#include "plum/core/profiling.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/template_groups.hpp"
#include "template_nodes.hpp"
#include "template_source.hpp"
#include "template_apply.hpp"
#include "template_types.hpp"
#include "template_versions.hpp"
#include "templates_detail.hpp"
#include "value_json.hpp"

namespace plum {
namespace {

using detail::cppName;
using detail::eachMember;
using detail::isInstanceRoot;
using detail::nodeOf;

// Puts `name` before the path of names it leads to.
void putBefore(std::string& path, const std::string& name) { path.insert(0, path.empty() ? name : name + "."); }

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

  // For values alone.
  explicit Writer(const flecs::world& world) : world_{world} {}

  [[nodiscard]] std::string spelled(flecs::entity type, const void* value) { return valueOf(type, value, false).flat(); }

  TemplateText write() {
    findPlaced(root_);
    nameReferences(root_);
    Doc doc{.head = call("node", root_.name().c_str()), .items = {}, .tail = ")", .continued = true};
    if (const flecs::entity base = baseOf(root_); base.is_valid()) {
      doc.head = call("variant", root_.name().c_str()) + ", " + literal(base.name().c_str());
      wholeInstance(root_, doc);
    } else {
      nodeItems(root_, doc);
    }
    if (const std::vector<flecs::entity> groups = groupsOfTemplate(root_); !groups.empty()) {
      std::string names;
      for (const flecs::entity group : groups) {
        names += (names.empty() ? "" : ", ") + literal(group.name().c_str());
      }
      doc.items.insert(doc.items.begin(), Doc{.head = "groups(" + names + ")"});
    }
    std::string text = detail::kTemplateFileHeader + std::to_string(detail::kTemplateFileVersion) + "\n";
    doc.print(text, 0, 0, 0);
    text += "\n";
    return {.text = std::move(text), .lost = std::move(lost_), .unnamed = std::move(unnamed_)};
  }

 private:
  void lose(const std::string& what) {
    if (!std::ranges::contains(lost_, what)) {
      lost_.push_back(what);
    }
  }

  // --- Entities ---

  // The template `entity` is directly an instance of: written use().
  [[nodiscard]] static flecs::entity usedTemplate(flecs::entity entity) {
    const flecs::entity node = nodeOf(entity);
    return node.is_valid() && node.has<Template>() ? node : flecs::entity{};
  }
  // Whether the entity is written by a node() or use() of its own, not part of an instance.
  [[nodiscard]] bool isOwn(flecs::entity entity) const {
    const flecs::entity node = nodeOf(entity);
    return entity != root_ && !placed_.contains(entity.id()) &&
           (!node.is_valid() || node.has<Template>() || node.parent() != nodeOf(entity.parent()) || copies_.contains(entity.id()));
  }
  // The template whose entities an instance written here, or a variant, has; invalid for others.
  [[nodiscard]] flecs::entity templateFor(flecs::entity entity) const {
    return entity == root_ ? baseOf(root_) : usedTemplate(entity);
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
        path.insert(0, partName(above) + ".");
      }
    }
    if (!above.is_valid() || above != scope || (!given && part(scope, path) != entity)) {
      return std::nullopt;
    }
    return path;
  }

  // --- Paths into an instance ---
  // The file changes an instance by the names its template gives: new ones come last. Parts are
  // where the template has them until the file moves them, after everything it adds.

  // The path part() finds the template's entity `node` by from `scope`, one above it there.
  [[nodiscard]] static std::optional<std::string> pathInTemplate(flecs::entity scope, flecs::entity node) {
    std::string path;
    for (flecs::entity n = node; n != scope; n = n.parent()) {
      if (n == node || isInstanceRoot(n)) {
        const Part* named = n.try_get<Part>();
        if (named == nullptr || named->name.empty()) {
          return std::nullopt;
        }
        putBefore(path, named->name);
      }
    }
    return path;
  }
  // The path by which the file finds `entity`, which `scope` has from its template.
  [[nodiscard]] std::optional<std::string> pathInto(flecs::entity scope, flecs::entity entity) {
    if (entity == scope) {
      return "";
    }
    const flecs::entity from = nodeOf(scope);
    std::optional<std::string> path = pathInTemplate(from, nodeOf(entity));
    if (!path || (part(from, *path) == nodeOf(entity) && !isTaken(*path))) {
      return path;
    }
    // Another one has the name too, or had it: this one is the one found if it is now.
    return placed_.empty() && pathFrom(scope, entity) == path ? path : std::nullopt;
  }
  // Whether something the template adds itself has one of the names in `path`.
  [[nodiscard]] bool isTaken(std::string_view path) {
    if (!ownNames_) {
      ownNames_.emplace();
      const auto look = [this](this const auto& self, flecs::entity entity) -> void {
        entity.children([&](flecs::entity child) {
          if (isOwn(child)) {
            ownNames_->insert(partName(child));
          }
          self(child);
        });
      };
      look(root_);
    }
    for (std::size_t start = 0; start <= path.size();) {
      const std::size_t end = std::min(path.find('.', start), path.size());
      if (ownNames_->contains(std::string{path.substr(start, end - start)})) {
        return true;
      }
      start = end + 1;
    }
    return false;
  }
  // Why there is no path to the template's `node`, and what to do about it, for the description
  // of a loss. `entity`: the instance's, if it has one.
  std::string withoutPath(flecs::entity scope, flecs::entity node, flecs::entity entity = {}) {
    std::string templates;
    for (flecs::entity n = node; n.is_valid() && n.id() != 0 && n != scope && n != root_; n = n.parent()) {
      if ((n != node && !isInstanceRoot(n)) || !partName(n).empty()) {
        continue;
      }
      std::string given;  // the name only the instance has for it
      for (flecs::entity e = entity; e.is_valid() && e.id() != 0 && given.empty(); e = e.parent()) {
        given = nodeOf(e) == n ? partName(e) : "";
      }
      // Not the copy in another instance: the entity that all of them are made from.
      flecs::entity origin = n;
      for (flecs::entity above = nodeOf(n); above.is_valid() && !above.has<Template>(); above = nodeOf(above)) {
        origin = above;
      }
      if (!std::ranges::contains(unnamed_, origin, &UnnamedPart::entity)) {
        unnamed_.push_back({.entity = origin, .name = given});
      }
      const std::string name = detail::templateRootOf(origin).name().c_str();
      if (!templates.contains("'" + name + "'")) {
        templates += (templates.empty() ? "the template '" : " or '") + name + "'";
      }
    }
    return templates.empty() ? " (another part has the same name)"
                             : " (" + templates + " has no part name for it: give it a Part there, and save that too)";
  }

  // --- What instances put elsewhere than their templates have it ---

  void findPlaced(flecs::entity entity) {
    if (const flecs::entity templ = templateFor(entity); templ.is_valid()) {
      std::vector<flecs::entity> copies;
      std::vector<flecs::entity> placed = detail::placedParts(entity, templ, &copies);
      std::ranges::for_each(copies, [this](flecs::entity copy) { copies_.insert(copy.id()); });
      for (const flecs::entity one : placed) {
        placed_.insert(one.id());
      }
      if (!placed.empty()) {
        placedIn_.emplace(entity.id(), std::move(placed));
      }
    }
    entity.children([&](flecs::entity child) { findPlaced(child); });
  }
  [[nodiscard]] std::span<const flecs::entity> placedIn(flecs::entity instance) const {
    const auto at = placedIn_.find(instance.id());
    return at != placedIn_.end() ? std::span<const flecs::entity>{at->second} : std::span<const flecs::entity>{};
  }
  // What a placed entity stands before: the next one that is not placed itself, so that it is
  // there already. Invalid: it comes last.
  [[nodiscard]] flecs::entity nextOf(flecs::entity placed) const {
    flecs::entity next;
    bool behind = false;
    placed.parent().children([&](flecs::entity child) {
      if (behind && !next.is_valid() && !placed_.contains(child.id()) && !child.has(flecs::Observer) && !child.has(flecs::System)) {
        next = child;
      }
      behind = behind || child == placed;
    });
    return next;
  }

  // An instance while the file moves parts of it, one after the other. Entities it has from its
  // template are known by the template's, whose names they still have.
  class Moves {
   public:
    Moves(const Writer& writer, flecs::entity instance)
        : writer_{&writer}, instance_{instance}, template_{nodeOf(instance)} {}

    [[nodiscard]] flecs::entity keyOf(flecs::entity entity) const {
      return entity == instance_ || (!writer_->isOwn(entity) && nodeOf(entity).is_valid() && instanceRoot(entity) == instance_)
                 ? nodeOf(entity)
                 : entity;
    }
    // The path to `key` at this moment; nullopt when it has none or another one has the same.
    [[nodiscard]] std::optional<std::string> path(flecs::entity key) const {
      std::optional<std::string> found = pathOf(key);
      if (found && !found->empty()) {
        bool unique = true;
        const auto other = [&](flecs::entity k) {
          unique = unique && (k == key || writer_->partName(k) != writer_->partName(key) || pathOf(k) != found);
        };
        const auto look = [&](this const auto& self, flecs::entity in, bool own) -> void {
          in.children([&](flecs::entity child) {
            if (!own || keyOf(child) == child) {
              other(child);
            }
            self(child, own);
          });
        };
        look(template_, false);
        look(instance_, true);
        found = unique ? found : std::nullopt;
      }
      return found;
    }
    [[nodiscard]] bool isInside(flecs::entity key, flecs::entity of) const {
      for (; key != template_ && key.is_valid() && key.id() != 0; key = parentOf(key)) {
        if (key == of) {
          return true;
        }
      }
      return false;
    }
    void moved(flecs::entity entity) { parents_.insert_or_assign(nodeOf(entity).id(), entity.parent()); }
    void removed(flecs::entity node) { removed_.insert(node.id()); }

   private:
    [[nodiscard]] flecs::entity parentOf(flecs::entity key) const {
      const auto at = parents_.find(key.id());
      return keyOf(at != parents_.end() ? at->second : key.parent());
    }
    [[nodiscard]] std::optional<std::string> pathOf(flecs::entity key) const {
      std::string path;
      for (flecs::entity k = key; k != template_; k = parentOf(k)) {
        if (!k.is_valid() || k.id() == 0 || removed_.contains(k.id())) {
          return std::nullopt;
        }
        if (k == key || isInstanceRoot(k)) {
          const std::string name = writer_->partName(k);
          if (name.empty()) {
            return std::nullopt;
          }
          putBefore(path, name);
        }
      }
      return path;
    }
    const Writer* writer_;
    flecs::entity instance_;
    flecs::entity template_;
    std::unordered_map<flecs::entity_t, flecs::entity> parents_;  // of what was moved, by the template's
    std::unordered_set<flecs::entity_t> removed_;
  };

  // move() and moveBefore() for what the instance put elsewhere, parents first: so nothing goes
  // into itself on the way.
  void writeMoves(flecs::entity instance, Moves& moves, Doc& doc) {
    for (const flecs::entity entity : placedIn(instance)) {
      const flecs::entity node = nodeOf(entity);
      const flecs::entity from = nodeOf(instance);
      const std::optional<std::string> path = moves.path(node);
      if (!path) {
        lose("that " + label(entity) + " of an instance was moved" + withoutPath(from, node, entity));
        continue;
      }
      const auto write = [&](const char* word, const std::string& to) {
        doc.items.push_back({.head = call(word, *path) + ", " + literal(to) + ")"});
        moves.moved(entity);
      };
      if (const flecs::entity next = nextOf(entity); next.is_valid()) {
        const flecs::entity key = moves.keyOf(next);
        if (const std::optional<std::string> to = moves.path(key); to && !moves.isInside(key, node)) {
          write("moveBefore", *to);
          continue;
        }
        lose("the place of " + label(entity) + " of an instance, before " + label(next) + withoutPath(from, key, next));
      }
      const flecs::entity key = moves.keyOf(entity.parent());
      if (const std::optional<std::string> to = moves.path(key); to && !moves.isInside(key, node)) {
        write("move", *to);
      } else {
        lose("that " + label(entity) + " of an instance was moved into " + label(entity.parent()) +
             withoutPath(from, key, entity.parent()));
      }
    }
  }

  // Gives entities that link<>, move() and moveBefore() refer to, and that have no part name, one
  // in the file.
  void nameReferences(flecs::entity entity) {
    if (placed_.contains(entity.id())) {
      nameFor(entity.parent(), "group");
      if (const flecs::entity next = nextOf(entity); next.is_valid()) {
        nameFor(next, "next");
      }
    }
    entity.each([&](flecs::id id) {
      if (id.is_pair() || !detail::isFileComponent(id.entity())) {
        return;
      }
      eachMember(id.entity(), [&](const ecs_member_t& member) {
        for (const flecs::entity target : referencesIn(entity, id.entity(), member)) {
          nameFor(target, member.name);
        }
      });
    });
    entity.children([&](flecs::entity child) { nameReferences(child); });
  }
  void nameFor(flecs::entity target, const std::string& wanted) {
    for (flecs::entity named = target; named.is_valid() && named.is_alive() && named.id() != 0 && named != root_;
         named = named.parent()) {
      if (!pathFrom(root_, target) && partName(named).empty() && isOwn(named)) {
        names_.emplace(named.id(), freeName(wanted));
      }
    }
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
    wholeInstance(entity, doc);
    return doc;
  }

  // What an instance leaves out: written first, while the paths are its template's.
  struct Removed {
    std::vector<Doc> parts;
    std::vector<Doc> components;
    std::vector<flecs::entity> gone{};  // the template's, of `parts`
    // Behind the moves: parts of the template that something was moved out of, and new names.
    std::vector<flecs::entity> left{};
    struct Name {
      flecs::entity entity;
      bool removes{false};  // it has none
    };
    std::vector<Name> names{};
  };
  // An instance (use(), or a variant's root) as its differences from its template.
  void wholeInstance(flecs::entity instance, Doc& doc) {
    Removed removed;
    instanceItems(instance, instance, doc, removed);
    for (const flecs::entity entity : placedIn(instance)) {
      instanceItems(instance, entity, doc, removed);
    }
    std::ranges::move(removed.components, std::back_inserter(removed.parts));
    doc.items.insert(doc.items.begin(), std::make_move_iterator(removed.parts.begin()),
                     std::make_move_iterator(removed.parts.end()));
    if (placedIn(instance).empty() && removed.names.empty()) {
      return;
    }
    Moves moves{*this, instance};
    std::ranges::for_each(removed.gone, [&](flecs::entity gone) { moves.removed(gone); });
    writeMoves(instance, moves, doc);
    for (const flecs::entity gone : removed.left) {
      if (const std::optional<std::string> path = moves.path(gone)) {
        doc.items.push_back({.head = call("without", *path) + ")"});
        moves.removed(gone);
      } else {
        lose("that a child of an instance was removed" + withoutPath(nodeOf(instance), gone));
      }
    }
    std::vector<Removed::Name>& names = removed.names;
    // One that has the new name still gets its own first, and so do those inside: their paths go
    // through the names of what is around them.
    const auto waits = [&](const Removed::Name& name) {
      return std::ranges::any_of(names, [&](const Removed::Name& other) {
        return other.entity != name.entity && (partName(nodeOf(other.entity)) == partName(name.entity) ||
                                               detail::isWithin(other.entity, name.entity));
      });
    };
    while (!names.empty()) {
      const auto next = std::ranges::find_if_not(names, waits);
      if (next == names.end()) {  // names exchanged: neither can go first
        lose("the part name of " + label(names.front().entity) + " of an instance (another part has the same name)");
        names.erase(names.begin());
        continue;
      }
      if (const std::optional<std::string> path =
              placedIn(instance).empty() ? pathInto(instance, next->entity) : moves.path(moves.keyOf(next->entity))) {
        doc.items.push_back({.head = std::string{next->removes ? "without<Part>(" : "with<&Part::name>("} + literal(*path) +
                                     (next->removes ? "" : ", " + literal(partName(next->entity))) + ")"});
      } else {
        lose("the part name of " + label(next->entity) + " of an instance" +
             withoutPath(nodeOf(instance), nodeOf(next->entity), next->entity));
      }
      names.erase(next);
    }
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
      if (!placed_.contains(child.id())) {
        doc.items.push_back(own(child));
      }
    }
  }

  // What `entity`, part of the instance `scope`, has that its template does not give it.
  void instanceItems(flecs::entity scope, flecs::entity entity, Doc& doc, Removed& removed) {
    const flecs::entity node = nodeOf(entity);
    // Looked up when something is written about it: of most entities of an instance nothing is.
    std::optional<std::optional<std::string>> found;
    const auto path = [&]() -> const std::optional<std::string>& {
      return found ? *found : found.emplace(pathInto(scope, entity));
    };
    Doc here{.head = {}, .items = {}, .tail = ")", .continued = true};
    Doc& additions = entity == scope ? doc : here;
    std::vector<Doc> fields;
    const std::vector<flecs::entity> components = componentsOf(entity);
    for (const flecs::entity component : components) {
      if (component == world_.component<Part>() && entity == scope && entity != root_) {
        continue;  // use()'s second argument
      }
      if (component == world_.component<Part>() && node.has(component)) {
        if (isOverridden(entity, component, "name")) {
          removed.names.push_back({.entity = entity});
        }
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
        Doc with{.head = "with<&" + cppName(component) + "::" + member.name + ">(" + literal(path().value_or("")) + ", "};
        Doc written = valueOf(world_.entity(member.type), static_cast<const char*>(value) + member.offset, false);
        written.head = with.head + written.head;
        written.tail += ")";
        fields.push_back(std::move(written));
      });
    }
    for (const flecs::entity component : componentsOf(node)) {
      if (std::ranges::contains(components, component)) {
        continue;
      }
      if (component == world_.component<Part>() && entity != scope) {
        removed.names.push_back({.entity = entity, .removes = true});
      } else if (path()) {
        removed.components.push_back(
            {.head = "without<" + cppName(component) + ">(" + literal(*path()) + ")"});
      } else {
        lose("that " + label(entity) + " of an instance has no " + cppName(component) + withoutPath(nodeOf(scope), node, entity));
      }
    }

    std::vector<flecs::entity> inherited;
    std::vector<Doc> added;  // since the last inherited child
    for (const flecs::entity child : childrenOf(entity)) {
      if (placed_.contains(child.id())) {
        continue;  // move()
      }
      if (isOwn(child)) {
        added.push_back(own(child));
        continue;
      }
      inherited.push_back(child);
      if (added.empty()) {
        continue;
      }
      if (const std::optional<std::string> next = pathInto(entity, child)) {
        additions.items.push_back(
            {.head = call("before", *next), .items = std::exchange(added, {}), .tail = ")", .continued = true});
      } else {
        lose("the place of children added to " + label(entity) + " of an instance, before " + label(child) +
             withoutPath(node, nodeOf(child), child));
        std::ranges::move(std::exchange(added, {}), std::back_inserter(additions.items));
      }
    }
    std::ranges::move(added, std::back_inserter(additions.items));
    checkChildren(scope, entity, inherited, removed);

    if ((!fields.empty() || !here.items.empty()) && !path()) {
      lose("changes to " + label(entity) + " inside an instance" + withoutPath(nodeOf(scope), node, entity));
    } else {
      std::ranges::move(fields, std::back_inserter(doc.items));
      if (!here.items.empty()) {
        here.head = call("at", *path());
        doc.items.push_back(std::move(here));
      }
    }
    for (const flecs::entity child : inherited) {
      instanceItems(scope, child, doc, removed);
    }
  }
  // Children of the template's entity that `entity` lacks (without()).
  void checkChildren(flecs::entity scope, flecs::entity entity, const std::vector<flecs::entity>& inherited,
                     Removed& removed) {
    const std::vector<flecs::entity> wanted = childrenOf(nodeOf(entity));
    if (std::ranges::equal(wanted, inherited, {}, &flecs::entity::id, [](flecs::entity e) { return nodeOf(e).id(); })) {
      return;
    }
    const flecs::entity from = nodeOf(scope);
    for (const flecs::entity gone : removedParts(entity)) {
      if (std::ranges::any_of(placedIn(scope), [&](flecs::entity e) { return detail::isWithin(nodeOf(e), gone); })) {
        removed.left.push_back(gone);
      } else if (const std::optional<std::string> path = pathInTemplate(from, gone); path && part(from, *path) == gone) {
        removed.parts.push_back({.head = call("without", *path) + ")"});
        removed.gone.push_back(gone);
      } else {
        lose("that a child of " + label(entity) + " of an instance was removed" + withoutPath(from, gone));
      }
    }
  }

  // --- Components ---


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

  // {.field = value, ...}: the fields that differ from the type's defaults.
  Doc structure(flecs::entity type, const void* value) {
    Doc doc{.head = "{", .items = {}, .tail = "}", .braces = true};
    const detail::ScratchValue defaults{world_, type};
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
          valueOf(memberType, static_cast<const char*>(defaults.get()) + member.offset, false).flat()) {
        lost_ = lost;
        return;
      }
      written.head = std::string{"."} + member.name + " = " + written.head;
      doc.items.push_back(std::move(written));
    });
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
      const std::string constant = detail::valueToJson(world_, type, value).value_or("");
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
  std::unordered_map<flecs::entity_t, std::vector<flecs::entity>> placedIn_;  // by the instance, in its order
  std::unordered_set<flecs::entity_t> placed_;                                // all of them
  std::unordered_set<flecs::entity_t> copies_;                                // of what an instance has already
  std::optional<std::unordered_set<std::string>> ownNames_;                   // see isTaken()
  std::vector<std::string> lost_;
  std::vector<UnnamedPart> unnamed_;
};

}  // namespace

std::string detail::spelledValue(const flecs::world& world, flecs::entity type, const void* value) {
  return Writer{world}.spelled(type, value);
}

TemplateText writeTemplate(flecs::entity templ) {
  PLUM_ZONE_SCOPED;
  if (!templ.is_valid() || !templ.is_alive() || !templ.has<Template>()) {
    return {.text = {}, .lost = {"not a template"}};
  }
  const flecs::world world = templ.world();
  detail::syncTemplatesExcept(world, {});  // nested instances as they will be
  const detail::RegularTemplates regular{templ};  // not as a group that is shown has them
  return Writer{templ}.write();
}

}  // namespace plum
