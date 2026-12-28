// SPDX-License-Identifier: MPL-2.0
#pragma once

// Template files: a template (templates.hpp) written as text in a small subset of C++, so
// the same file can be compiled into an application or read at run time (design:
// docs/design/dev-mode-and-templates.md, part L):
//
//   // PLUM template 1
//   node("Card",                                          // the template's name
//     LayoutContainer{.padding = glm::vec4{8}, .gap = 4.5F},
//     node("title", TextVisual{.text = "Title"}),         // a child, Part{"title"}
//     node(LayoutItem{.width = SizeRule::grow()}),        // a child without a part name
//     use("Button", "save",                               // an instance of another template
//       LayoutItem{.pushToEnd = true},                    // a component on its root
//       with<&TextVisual::text>("label", "Save"),         // a part's field: an override
//       at("label", Hidden{})),                           // more on a part inside it
//     node("grip", Draggable{}, link<&Draggable::target>("title")))  // refers to a part
//
// A file can also make a variant (makeVariant): what it says is done to a copy of the base.
//
//   variant("DangerButton", "Button",                    // its name, its base's
//     without("icon"),                                   // a part it leaves out
//     without<Tooltip>("label"),                         // a component of a part; "": of the root
//     with<&Themed::box>("", ThemeColor::Danger),        // a field, as in use()
//     before("label", node("mark", TextVisual{.text = "!"})),  // more children, before a part
//     node("badge", BoxVisual{}),                        // more children, at the end
//     move("hint", "badge"),                             // a part to another parent, as its last child
//     moveBefore("value", "label"))                      // a part beside another one, before it
//
// without(), before(), move() and moveBefore() also work inside use() and at(). A file does what
// it says in its order: a path names the part where, and as what, it is by then.
//
// A template can be another version of the one of its name, for template groups
// (template_groups.hpp): it names them, and is shown while one of them is enabled. `use` and
// `variant` name the regular templates.
//
//   variant("Button", "Button", groups("Fantasy", "Medieval"), ...)
//
// Compiled in: no parsing and no file at run time; misspelled fields and wrong types are
// compiler errors in the file:
//
//   using namespace plum;
//   using namespace plum::template_file;
//   defineTemplate(world,
//   #include "card.plum"
//   );
//
// Read at run time: readTemplate(world, text). It takes components described to the
// reflection (engine components, reflect<C>()) and only this: node, use, variant, at, with,
// without, before, move, moveBefore, link, groups;
// components with designated initializers, in declaration order; literals, enumerators,
// infinity, braced values and lists, SizeRule::grow() and its siblings; comments. Other
// C++ (expressions, helpers such as surface()) compiles but is refused here.
//
// What the entities do is code: a file names it with Behaviors{.names = {"..."}}
// (behaviors.hpp).
//
// Paths ("label", "save.label") are those of part(); "" is the instance itself in with(),
// at() and without<>(), the template's root in link().

#include <cstddef>
#include <expected>
#include <limits>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include <flecs.h>

#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/linked.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/templates.hpp"

namespace plum {

/// Why a template file made no template.
struct TemplateFileError {
  int line{0};  // 1-based; 0 for compiled files
  std::string message;
};

/// The template a file's `text` describes, made in `world`. The templates it uses must
/// exist. On an error nothing is made. Not from event handlers (see afterEvents()).
std::expected<flecs::entity, TemplateFileError> readTemplate(const flecs::world& world, std::string_view text);

/// Makes `templ` what a file's `text` describes, in place: the entities the text still
/// describes stay the same ones (found by their Part, else by their contents or their
/// place), so instances follow in the next syncTemplates() and keep their overrides and
/// state. What the text does not describe goes, also what code added to the template; its
/// event handlers and components a file cannot hold stay. The name must stay the same. On an
/// error nothing changes. Not from event handlers.
std::expected<void, TemplateFileError> updateTemplate(flecs::entity templ, std::string_view text);

/// An entity of a template that a file of another one would have to name, and cannot: it has
/// no Part.
struct UnnamedPart {
  flecs::entity entity;  // where it comes from: the template that has it, not an instance
  std::string name;      // what an instance calls it; mostly empty
};

/// A template as a file, and what the file does not hold.
struct TemplateText {
  std::string text;
  /// What was left out, one sentence each: undescribed components, event handlers, entity
  /// names, things removed from nested instances... Empty: the file makes the same template.
  /// Members of described components that have no description themselves (callbacks,
  /// PathVisual::path) cannot be seen and are not listed.
  std::vector<std::string> lost;
  /// Entities without a part name in the templates this one uses, for which some of `lost` is
  /// lost: with a Part there it is written.
  std::vector<UnnamedPart> unnamed{};
};

/// Writes `templ` as a template file: fields that differ from their defaults, in a stable
/// order. Entities that others refer to and that have no Part get a part name in the file.
/// Templates in it are written as the regular ones, also while a group's (template_groups.hpp)
/// are shown. Not from event handlers.
[[nodiscard]] TemplateText writeTemplate(flecs::entity templ);

// --- Implementation -------------------------------------------------------------------------

namespace detail {

// Makes a template from the steps of a file, compiled or parsed. The first error stops it:
// later steps do nothing and entities it returns are invalid.
class TemplateBuilder {
 public:
  /// `replaces`: the template the new one is to become (see updateTemplate): made under
  /// another name, and refused if it used `replaces`.
  explicit TemplateBuilder(const flecs::world& world, flecs::entity replaces = {}) : world_{world}, replaces_{replaces} {}

  /// The template groups the file names, before root() or variant().
  void inGroups(std::vector<std::string> names) { groups_ = std::move(names); }
  flecs::entity root(const std::string& name);
  flecs::entity variant(const std::string& name, const std::string& base);
  flecs::entity node(flecs::entity parent, const std::string& part);
  flecs::entity use(flecs::entity parent, const std::string& templ, const std::string& part);
  flecs::entity at(flecs::entity instance, const std::string& path);
  /// Removes the template's entity at `path` from the instance `instance`.
  void without(flecs::entity instance, const std::string& path);
  /// Removes `component` from the entity at `path`.
  void without(flecs::entity instance, const std::string& path, flecs::entity component);
  /// Children to come before `sibling`: make them under `parent`, then call place().
  struct Place {
    flecs::entity parent;
    flecs::entity sibling;
    std::size_t count{0};  // the children there before
  };
  Place before(flecs::entity instance, const std::string& path);
  void place(const Place& place);
  /// Puts the part at `path`, which the instance has from its template, into the one at `parent`
  /// ("": `instance` itself), at the end.
  void move(flecs::entity instance, const std::string& path, const std::string& parent);
  /// Puts it beside the part at `sibling`, before it.
  void moveBefore(flecs::entity instance, const std::string& path, const std::string& sibling);
  /// Whether `entity` has `component`; an error otherwise.
  bool hasComponent(flecs::entity entity, flecs::entity component);
  /// Records the field at `offset` as the instance's own, if `entity` is one's.
  void ownField(flecs::entity entity, flecs::entity component, std::size_t offset);
  /// Points the flecs::entity (or, `list`, the vector of them) at `offset` of `component`
  /// at parts of the template, once all of it is made.
  void link(flecs::entity entity, flecs::entity component, std::size_t offset, bool list,
            std::vector<std::string> paths);

  std::expected<flecs::entity, TemplateFileError> finish();

  /// groups() on `entity`: only the template itself can have it.
  void groupsAt(flecs::entity entity);

  void setLine(int line) { line_ = line; }
  void fail(std::string message);
  [[nodiscard]] bool failed() const { return failed_; }

 private:
  void moveInto(const std::string& path, flecs::entity entity, flecs::entity parent, flecs::entity next);
  struct Link {
    flecs::entity entity;
    flecs::entity component;
    std::size_t offset;
    bool list;
    std::vector<std::string> paths;
    int line;
  };
  // The name the template is made under; empty after an error.
  std::string nameToMake(const std::string& name);
  // Finds or makes the groups of the template `name`; false after an error.
  bool findGroups(const std::string& name);
  // Whether the new template goes into its first group, or is to replace one.
  [[nodiscard]] flecs::entity groupToMakeIn() const;
  void setGroups();

  flecs::world world_;
  flecs::entity replaces_;
  flecs::entity root_;
  std::vector<Link> links_;
  std::vector<std::string> groups_;
  std::vector<flecs::entity> found_;       // the groups
  std::vector<flecs::entity> madeGroups_;  // those of them that are new
  TemplateFileError error_;
  int line_{0};
  bool failed_{false};
};

template <auto Member>
struct MemberOf;
template <class C, class T, T C::* Member>
struct MemberOf<Member> {
  using Component = C;
  using Value = T;
};

}  // namespace detail

/// The words of a template file, for compiled ones.
namespace template_file {

inline constexpr float infinity = std::numeric_limits<float>::infinity();

template <class... Items>
struct Node {
  std::string part;
  std::tuple<Items...> items;
};
template <class... Items>
struct Use {
  std::string templ;
  std::string part;
  std::tuple<Items...> items;
};
template <class... Items>
struct Variant {
  std::string name;
  std::string base;
  std::tuple<Items...> items;
};
struct WithoutPart {
  std::string path;
};
template <class C>
struct WithoutComponent {
  std::string path;
};
template <class... Items>
struct Before {
  std::string path;
  std::tuple<Items...> items;
};
template <class... Items>
struct At {
  std::string path;
  std::tuple<Items...> items;
};
struct Move {
  std::string path;
  std::string parent;
};
struct MoveBefore {
  std::string path;
  std::string sibling;
};
struct Groups {
  std::vector<std::string> names;
};
template <auto Member>
struct With {
  std::string path;
  typename detail::MemberOf<Member>::Value value;
};
template <auto Member>
struct Link {
  std::vector<std::string> paths;
};

template <class... Items>
[[nodiscard]] Node<std::remove_cvref_t<Items>...> node(const char* part, Items&&... items) {
  return {part, {std::forward<Items>(items)...}};
}
[[nodiscard]] inline Node<> node() { return {}; }
template <class First, class... Items>
  requires(!std::is_convertible_v<First, const char*>)
[[nodiscard]] Node<std::remove_cvref_t<First>, std::remove_cvref_t<Items>...> node(First&& first, Items&&... items) {
  return {"", {std::forward<First>(first), std::forward<Items>(items)...}};
}
/// An instance of the template `templ`, as Part{part} unless `part` is empty.
template <class... Items>
[[nodiscard]] Use<std::remove_cvref_t<Items>...> use(const char* templ, const char* part, Items&&... items) {
  return {templ, part, {std::forward<Items>(items)...}};
}
/// The file's template `name`, a variant of the template `base`.
template <class... Items>
[[nodiscard]] Variant<std::remove_cvref_t<Items>...> variant(const char* name, const char* base, Items&&... items) {
  return {name, base, {std::forward<Items>(items)...}};
}
/// The template groups the file's template is a version for.
template <class... Names>
  requires(sizeof...(Names) > 0)
[[nodiscard]] Groups groups(Names... names) {
  return {{std::string{names}...}};
}
/// Leaves out a part of the instance.
[[nodiscard]] inline WithoutPart without(const char* path) { return {path}; }
/// Leaves out the component C of a part of the instance.
template <class C>
[[nodiscard]] WithoutComponent<C> without(const char* path) {
  return {path};
}
template <class T>
inline constexpr bool isChild = false;
template <class... Items>
inline constexpr bool isChild<Node<Items...>> = true;
template <class... Items>
inline constexpr bool isChild<Use<Items...>> = true;
/// Children (node(), use()) before the part `path`, beside it.
template <class... Items>
[[nodiscard]] Before<std::remove_cvref_t<Items>...> before(const char* path, Items&&... items) {
  static_assert(sizeof...(Items) > 0 && (isChild<std::remove_cvref_t<Items>> && ...), "before() takes node() and use()");
  return {path, {std::forward<Items>(items)...}};
}
/// The part `path` of the instance goes into its part `parent` ("": the instance itself), as the
/// last child. It stays there whatever the template does with it.
[[nodiscard]] inline Move move(const char* path, const char* parent) { return {path, parent}; }
/// The part `path` of the instance goes beside its part `sibling`, before it.
[[nodiscard]] inline MoveBefore moveBefore(const char* path, const char* sibling) { return {path, sibling}; }
template <class... Items>
[[nodiscard]] At<std::remove_cvref_t<Items>...> at(const char* path, Items&&... items) {
  return {path, {std::forward<Items>(items)...}};
}
// The parameter has the member's type, so literals and braces convert as in an initializer.
template <auto Member>
[[nodiscard]] With<Member> with(const char* path, typename detail::MemberOf<Member>::Value value) {
  return {path, std::move(value)};
}
template <auto Member, class... Paths>
[[nodiscard]] Link<Member> link(Paths... paths) {
  using Value = detail::MemberOf<Member>::Value;
  static_assert(std::is_same_v<Value, std::vector<flecs::entity>> ||
                    (std::is_same_v<Value, flecs::entity> && sizeof...(Paths) == 1),
                "link<> takes a flecs::entity member and one part, or a list of entities and any number");
  return {{std::string{paths}...}};
}

}  // namespace template_file

namespace detail {

template <class C, class T>
std::size_t memberOffset(const C& component, T C::* member) {
  return static_cast<std::size_t>(reinterpret_cast<const char*>(&(component.*member)) -
                                  reinterpret_cast<const char*>(&component));
}

template <class C>
void applyItem(TemplateBuilder& builder, flecs::entity entity, const C& component) {
  static_cast<void>(builder);
  compose(entity, component);
}
template <class... Items>
void applyItem(TemplateBuilder& builder, flecs::entity parent, const template_file::Node<Items...>& node);
template <class... Items>
void applyItem(TemplateBuilder& builder, flecs::entity parent, const template_file::Use<Items...>& use);
template <class... Items>
void applyItem(TemplateBuilder& builder, flecs::entity instance, const template_file::At<Items...>& at);
template <class... Items>
void applyItem(TemplateBuilder& builder, flecs::entity instance, const template_file::Before<Items...>& before);
inline void applyItem(TemplateBuilder& builder, flecs::entity entity, const template_file::Groups& /*groups*/) {
  builder.groupsAt(entity);  // taken before the template was made (groupsIn())
}
inline void applyItem(TemplateBuilder& builder, flecs::entity instance, const template_file::WithoutPart& without) {
  builder.without(instance, without.path);
}
inline void applyItem(TemplateBuilder& builder, flecs::entity instance, const template_file::Move& move) {
  builder.move(instance, move.path, move.parent);
}
inline void applyItem(TemplateBuilder& builder, flecs::entity instance, const template_file::MoveBefore& move) {
  builder.moveBefore(instance, move.path, move.sibling);
}
template <class C>
void applyItem(TemplateBuilder& builder, flecs::entity instance, const template_file::WithoutComponent<C>& without) {
  builder.without(instance, without.path, instance.world().component<C>());
}
template <auto Member>
void applyItem(TemplateBuilder& builder, flecs::entity instance, const template_file::With<Member>& with) {
  using C = MemberOf<Member>::Component;
  const flecs::entity target = builder.at(instance, with.path);
  const flecs::entity type = instance.world().component<C>();
  if (!builder.hasComponent(target, type)) {
    return;
  }
  C& component = target.get_mut<C>();
  component.*Member = with.value;
  const std::size_t offset = memberOffset(component, Member);
  target.modified<C>();
  builder.ownField(target, type, offset);
}
template <auto Member>
void applyItem(TemplateBuilder& builder, flecs::entity entity, const template_file::Link<Member>& link) {
  using C = MemberOf<Member>::Component;
  const flecs::entity type = entity.world().component<C>();
  if (builder.hasComponent(entity, type)) {
    builder.link(entity, type, memberOffset(entity.get<C>(), Member),
                 !std::is_same_v<typename MemberOf<Member>::Value, flecs::entity>, link.paths);
  }
}

template <class... Items>
void applyItems(TemplateBuilder& builder, flecs::entity entity, const std::tuple<Items...>& items) {
  const auto one = [&](const auto& item) {
    if (!builder.failed()) {
      applyItem(builder, entity, item);
    }
  };
  std::apply([&](const Items&... item) { (one(item), ...); }, items);
}
template <class... Items>
void applyItem(TemplateBuilder& builder, flecs::entity parent, const template_file::Node<Items...>& node) {
  applyItems(builder, builder.node(parent, node.part), node.items);
}
template <class... Items>
void applyItem(TemplateBuilder& builder, flecs::entity parent, const template_file::Use<Items...>& use) {
  applyItems(builder, builder.use(parent, use.templ, use.part), use.items);
}
template <class... Items>
void applyItem(TemplateBuilder& builder, flecs::entity instance, const template_file::At<Items...>& at) {
  applyItems(builder, builder.at(instance, at.path), at.items);
}
template <class... Items>
void applyItem(TemplateBuilder& builder, flecs::entity instance, const template_file::Before<Items...>& before) {
  const TemplateBuilder::Place place = builder.before(instance, before.path);
  applyItems(builder, place.parent, before.items);
  builder.place(place);
}

// The groups named among the items of a file's template.
template <class... Items>
[[nodiscard]] std::vector<std::string> groupsIn(const std::tuple<Items...>& items) {
  static_assert((0 + ... + (std::is_same_v<Items, template_file::Groups> ? 1 : 0)) <= 1, "groups() twice on one template");
  std::vector<std::string> names;
  const auto one = [&](const auto& item) {
    if constexpr (std::is_same_v<std::remove_cvref_t<decltype(item)>, template_file::Groups>) {
      names = item.names;
    }
  };
  std::apply([&](const Items&... item) { (one(item), ...); }, items);
  return names;
}

}  // namespace detail

/// Makes the template a compiled template file describes (see the top of this header). The
/// errors left to run time: a taken name, a missing template or part. Not from event handlers.
template <class... Items>
std::expected<flecs::entity, TemplateFileError> defineTemplate(const flecs::world& world,
                                                               const template_file::Node<Items...>& node) {
  detail::TemplateBuilder builder{world};
  builder.inGroups(detail::groupsIn(node.items));
  detail::applyItems(builder, builder.root(node.part), node.items);
  return builder.finish();
}
template <class... Items>
std::expected<flecs::entity, TemplateFileError> defineTemplate(const flecs::world& world,
                                                               const template_file::Variant<Items...>& variant) {
  detail::TemplateBuilder builder{world};
  builder.inGroups(detail::groupsIn(variant.items));
  detail::applyItems(builder, builder.variant(variant.name, variant.base), variant.items);
  return builder.finish();
}

}  // namespace plum
