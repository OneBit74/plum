// SPDX-License-Identifier: MPL-2.0
#pragma once

// Templates: named entity trees from which instances are made. A change to a template
// reaches its instances (design: docs/design/dev-mode-and-templates.md, part J):
//
//   const flecs::entity card = plum::makeTemplate(world, "Card", LayoutContainer{...}, surface(...));
//   spawn(card, TextVisual{.text = "Title"}, Part{"title"});
//   const flecs::entity first = plum::instantiate(list, card);           // plain entities
//   plum::part(first, "title").set<TextVisual>({.text = "First"});       // an override
//   plum::writeField<BoxVisual>(card, "color", "{...}");                 // every card follows
//
// A template is a hidden tree of flecs prefabs (under the scope `plum.templates`): the
// engine's systems, layout and widgets never run on it, so it holds a widget's component
// (Checkbox{...}) and not the parts the widget makes. instantiate() copies it with the
// rules of cloneSubtree (clone.hpp) into ordinary entities, each marked InstanceOf{node}
// with the template entity it was made from.
//
// Changes reach instances when the template is synced: UiSystem::update does it at the
// start of the frame and after the event handlers, for templates marked changed. writeField
// on a template entity marks it (the Inspector's edits and their undo go through it), as do
// placeBefore and placeAfter; after changing a template's entities in code (set<C>, spawn,
// destruct), call templateChanged(entity). Then, per template entity and instance:
//
// - a field (a described member of an editable component) the template changed is written
//   into instances whose value is still the template's old one; an instance with another
//   value keeps it, and the field is recorded as overridden (TemplateOverrides). Components
//   nobody described are copied when added but their values do not follow.
// - components added to or removed from a template entity are added to (with its value) or
//   removed from the instances' entities;
// - template entities added, removed, moved or reordered are added to, removed from, moved
//   or reordered in each instance. Entities the application added to an instance stay, and so
//   does an entity of the template that the instance has moved to another parent or among its
//   siblings: that place is its own, whatever the template does with it.
//
// Templates nest: instantiate() into a template's entity puts an instance of another
// template into it. Changes then travel on: the inner template's change updates the instance
// inside the outer template, which counts as the outer template's change. A template cannot
// contain itself, also not through others: such an instantiate() is refused.
//
// A template can be a variant of another one: makeVariant(world, "DangerButton", button)
// follows its base except for what it changes, adds or removes. A variant is a complete
// template (a prefab tree of its own) whose root is also an instance of the base, so an
// instance of it is made and used like any other: the base plays no part in that. Children
// a template adds to an instance inside it (a variant's own, too) keep their place before
// the inherited sibling that follows them.
//
// Code behind a template (what its buttons do) is a behavior, which the template names:
// see behaviors.hpp.

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <flecs.h>

#include "plum/ecs/linked.hpp"
#include "plum/ecs/spawn.hpp"

namespace plum {

/// Tag on a template's root (made by makeTemplate()).
struct Template {};

/// On every entity made from a template: the template entity it was made from (its node).
struct InstanceOf {
  flecs::entity_t node{0};
};

/// A named part of a template, found in an instance with part(instance, "name").
struct Part {
  std::string name;
};

/// A field of a component (a described member) an instance keeps against its template.
struct OverriddenField {
  flecs::entity_t component{0};
  std::string field;
  bool operator==(const OverriddenField&) const = default;
};

/// On an entity of an instance: its fields recorded as overridden, i.e. that kept their
/// own value when the template's value changed. See isOverridden(). That the entity keeps its
/// place in the tree is recorded as the field "place" of flecs::ChildOf.
struct TemplateOverrides {
  std::vector<OverriddenField> fields;
};

/// On a template's root: the file it came from (template_folder.hpp, dev/template_files.hpp).
struct TemplateSource {
  std::string directory;  // the folder in the source tree; empty: not known to this build
  std::string file;       // relative to it, "card.plum"
};

/// The scope entity that holds the world's templates (`plum.templates`).
[[nodiscard]] flecs::entity templateScope(const flecs::world& world);

/// A new template named `name` with `components` on its root (see compose()); its contents
/// are made with spawn(template, ...) like any entity's. Returns an invalid entity when a
/// template of that name exists.
template <class... Components>
flecs::entity makeTemplate(const flecs::world& world, std::string_view name, Components&&... components);

/// The template named `name`, or an invalid entity.
[[nodiscard]] flecs::entity findTemplate(const flecs::world& world, std::string_view name);

/// The world's templates, in the order they were made.
[[nodiscard]] std::vector<flecs::entity> templatesOf(const flecs::world& world);

/// An instance of `templ` as the last child of `parent`: a copy of the template's entities
/// (as cloneSubtree copies, root without a name), each with InstanceOf. `components` go on
/// the instance's root (compose()), e.g. its place: instantiate(panel, card,
/// floatingAt({20, 20})). Its behaviors run at the end (behaviors.hpp). Into a template's
/// entity it makes a nested instance. Returns an invalid entity when `templ` is no template, `parent` is not alive, or the instance would
/// put a template into itself.
flecs::entity instantiate(flecs::entity parent, flecs::entity templ);
template <class... Components>
flecs::entity instantiate(flecs::entity parent, flecs::entity templ, Components&&... components);

/// A new template named `name` with a copy of `source` and its subtree (an entity of the
/// scene, or a template to duplicate; copied as cloneSubtree copies). The copy of a variant
/// is a variant of the same base. Instances of other
/// templates inside it become nested instances with the values they have now; Persist is
/// left out (every instance would save to the same key). With `makeInstance`, `source` itself
/// becomes the first instance, in place: its handlers and state stay. Returns an invalid
/// entity when the name is empty or taken.
flecs::entity makeTemplateFrom(flecs::entity source, std::string_view name, bool makeInstance = false);
/// A new template that is a variant of `base`: it follows the base's changes as an instance
/// does, except where it was changed. `components` go on its root (compose()); the rest is
/// changed like any template: part(variant, "label").set<...>(), spawn(variant, ...),
/// destruct() on what it leaves out (then templateChanged() when it has instances). A
/// variant can be the base of others. Returns an invalid entity when the name is empty or
/// taken or `base` is no template.
template <class... Components>
flecs::entity makeVariant(const flecs::world& world, std::string_view name, flecs::entity base, Components&&... components);
/// A variant of the template `instance` was made from, with what the instance changed,
/// added and removed; `instance` (its root) becomes the variant's first instance, in place.
/// Its own position and part name stay its own. Returns an invalid entity when the name is
/// empty or taken or `instance` is no instance's root.
flecs::entity makeVariantFrom(flecs::entity instance, std::string_view name);
/// The template `templ` is a variant of, or an invalid entity.
[[nodiscard]] flecs::entity baseOf(flecs::entity templ);
/// The variants of `templ` itself (not the variants of those), in the order they were made.
[[nodiscard]] std::vector<flecs::entity> variantsOf(flecs::entity templ);
/// A copy of `source` (an entity of the scene or of a template) as the last child of
/// `parent`, an entity of a template: instances in it become nested ones, a template becomes
/// a nested instance, and part names the template already has get a number ("title2").
/// Returns an invalid entity when `parent` is in no template or would contain its template.
flecs::entity copyIntoTemplate(flecs::entity source, flecs::entity parent);
/// Gives a template another name; false when it is empty or taken. Instances and templates
/// that use it follow, but code that looks for the old name (findTemplate()) does not.
bool renameTemplate(flecs::entity templ, std::string_view name);
/// Whether `templ` is `other` or contains an instance of it, also through other templates.
[[nodiscard]] bool usesTemplate(flecs::entity templ, flecs::entity other);
/// The roots of the instances of `templ` in the scene (not those inside other templates).
[[nodiscard]] std::vector<flecs::entity> instancesOf(flecs::entity templ);

/// Marks the template that holds `entity` (any of its entities) as changed: the next
/// syncTemplates() brings its instances up to date. No-op for entities in no template.
void templateChanged(flecs::entity entity);

/// Whether `entity` is a template's root or one of its entities.
[[nodiscard]] bool isTemplateEntity(flecs::entity entity);
/// The template whose entity `entity` was made from (InstanceOf), or an invalid entity.
[[nodiscard]] flecs::entity templateOf(flecs::entity entity);
/// The root of the instance `entity` belongs to (an entity made from a template's root), or
/// an invalid entity.
[[nodiscard]] flecs::entity instanceRoot(flecs::entity entity);

/// The entity marked Part{name} in the instance (or template) `instance`; a dotted path goes
/// through nested instances ("save.label": the part "label" of the nested instance that is
/// the part "save"). Parts of nested instances are only found through such a path. Invalid
/// when there is none.
[[nodiscard]] flecs::entity part(flecs::entity instance, std::string_view path);
/// Every path part() finds something by in `instance`, in the order of the tree: "title",
/// "save", "save.label" (a part of the nested instance "save"). For tools.
[[nodiscard]] std::vector<std::string> partPaths(flecs::entity instance);

/// Whether `field` of `component` on the instance's `entity` differs from its template
/// (recorded in TemplateOverrides, or another value now). A position layout wrote is no
/// override.
[[nodiscard]] bool isOverridden(flecs::entity entity, flecs::entity component, std::string_view field);
/// Gives `field` its template's value again and forgets the override. Returns whether the
/// entity belongs to a template's instance.
bool revertOverride(flecs::entity entity, flecs::entity component, std::string_view field);

/// The entities of the template that `entity`, one of an instance (or a variant), lacks among
/// its children: removed there, not moved elsewhere in the instance.
[[nodiscard]] std::vector<flecs::entity> removedParts(flecs::entity entity);
/// Puts a copy of the template's entity `node` back into `instance` (its root), in its place
/// and with what the template has below it. Returns the copy, or an invalid entity when it
/// is there already or its parent is missing.
flecs::entity restorePart(flecs::entity instance, flecs::entity node);

/// Puts `entity`, which an instance (or a variant) has from its template and moved, where the
/// template has it, and forgets that the place was its own: it follows the template again.
/// False when the parent it had is missing here, or is inside of `entity` now.
bool restorePlace(flecs::entity entity);

/// One thing an instance or a variant does differently from its template.
struct TemplateChange {
  enum class Kind : std::uint8_t {
    Field,             // `field` of `component` on `entity` has a value of its own
    ComponentAdded,    // `entity` has a `component` the template's lacks
    ComponentRemoved,  // `entity` lacks a `component` the template's has
    EntityAdded,       // `entity` is not from the template (with all below it)
    EntityRemoved,     // `entity` lacks the template's entity `node` among its children
    EntityMoved,       // `entity`, from the template, has another parent or place among its siblings
  };
  Kind kind{Kind::Field};
  flecs::entity entity;
  flecs::entity component{};
  std::string field{};
  flecs::entity node{};
};
/// Everything `instance` (an instance's root, or a variant) does differently, in the order of
/// its tree. Leaves out what layout and widgets do to it. For tools: compares every field.
[[nodiscard]] std::vector<TemplateChange> changesOf(flecs::entity instance);

/// Passes `change` on to the template ("apply to template"): the entity that `change.entity`
/// was made from (a variant's for an instance of a variant, the base's for a variant) gets
/// the value, component or entity, or loses it. Every other instance follows, except where
/// it has a value of its own, and `change` is none any more; an entity that was added stays
/// what it is, handlers included, and is now the instance's entity of the template's new one.
/// Brings instances up to date before and after, so not from event handlers (afterEvents()).
/// Returns false, with nothing changed, when applyProblem() has a reason. To save the
/// template's file is the caller's decision.
bool applyChange(const TemplateChange& change);
/// Why `change` cannot be applied, as a clause ("it refers to "list", which Card does not
/// have"); empty when it can. An instance's place (Transform2D and Floating on its root), the
/// part name it has where it is used, and Persist stay its own.
[[nodiscard]] std::string applyProblem(const TemplateChange& change);
/// applyChange() for all of changesOf(instance), in an order that lets what was added refer
/// to each other where possible. Returns the changes that could not be applied.
std::vector<TemplateChange> applyChanges(flecs::entity instance);

template <class C>
[[nodiscard]] bool isOverridden(flecs::entity entity, std::string_view field) {
  return isOverridden(entity, entity.world().component<C>(), field);
}
template <class C>
bool revertOverride(flecs::entity entity, std::string_view field) {
  return revertOverride(entity, entity.world().component<C>(), field);
}

// --- Implementation ---

namespace detail {
flecs::entity newTemplate(const flecs::world& world, std::string_view name);
flecs::entity newVariant(const flecs::world& world, std::string_view name, flecs::entity base);
// instantiate() without its behaviors, and these (behaviors.cpp).
flecs::entity copyTemplate(flecs::entity parent, flecs::entity templ);
void runBehaviors(flecs::entity instance);
}  // namespace detail

template <class... Components>
flecs::entity makeTemplate(const flecs::world& world, std::string_view name, Components&&... components) {
  const flecs::entity root = detail::newTemplate(world, name);
  if (!root.is_valid()) {
    return root;
  }
  return compose(root, std::forward<Components>(components)...);
}

template <class... Components>
flecs::entity makeVariant(const flecs::world& world, std::string_view name, flecs::entity base, Components&&... components) {
  const flecs::entity root = detail::newVariant(world, name, base);
  if (!root.is_valid()) {
    return root;
  }
  return compose(root, std::forward<Components>(components)...);
}

template <class... Components>
flecs::entity instantiate(flecs::entity parent, flecs::entity templ, Components&&... components) {
  const flecs::entity made = detail::copyTemplate(parent, templ);
  if (!made.is_valid()) {
    return made;
  }
  compose(made, std::forward<Components>(components)...);
  detail::runBehaviors(made);
  return made;
}

}  // namespace plum
