// SPDX-License-Identifier: MPL-2.0
#pragma once

// Behaviors: the application's code behind templates (templates.hpp; design:
// docs/design/dev-mode-and-templates.md, part K). Code declares which parts a behavior
// needs and what it does with them; a template names the behaviors it wants:
//
//   struct CounterParts {                       // the contract: the parts the code uses
//     PartRef add{"add"};
//     PartRef value{"value"};
//     PartRef reset{"reset", PartRef::Optional};
//   };
//   behavior<CounterParts>(world, "counter", [](flecs::entity counter, const CounterParts& parts) {
//     const State<int> count{0};
//     bindText(parts.value, [count] { return std::to_string(count.get()); });
//     parts.add->observe<Click>([count](Click&) { count.set(count.peek() + 1); });
//   });
//
//   node("Counter", Behaviors{.names = {"counter"}}, ...)     // in a template file, or
//   makeTemplate(world, "Counter", Behaviors{{"counter"}}, ...);
//
//   instantiate(panel, findTemplate(world, "Counter"));       // counts
//
// A behavior runs once per instance: in instantiate(), after the components given to it are
// set; for instances made in event handlers, and entities that get Behaviors otherwise
// (set<Behaviors>, a copy), in UiSystem::update (updateBehaviors()). Inner instances come
// before those around them. Behaviors never run on templates themselves.
//
// When a needed part is missing the behavior does not run: the entity gets BehaviorErrors
// (shown by the Inspector) and the message is printed to stderr once. It runs as soon as
// the parts are there.
//
// A template whose parts have other names, a variant for instance, is fitted to the code
// with aliases, without renaming anything (the Inspector offers them as lists):
//
//   variant("BigCounter", "Counter", without("value"), node("total", ...),
//     with<&Behaviors::aliases>("", {{.name = "value", .part = "total"}}))
//
// When a template change (a reloaded file, an Inspector edit) gives an instance other
// parts or names, the behaviors concerned are detached and run again. Detaching removes
// what the behavior added below its entity while it ran: event handlers, bindings (with
// the rows of bindEach()) and entities. Components it set stay, and so does anything it
// did elsewhere. State that must outlive this belongs in a component of the instance.

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <flecs.h>

#include "plum/ecs/linked.hpp"

namespace plum {

/// Another name for a part: where a behavior asks for `name`, it gets the part `part`.
struct PartAlias {
  std::string name;  // as in the contract ("value", "save.label")
  std::string part;  // as for part(): "total", "footer.total"; empty: the alias does nothing
  bool operator==(const PartAlias&) const = default;
};

/// The behaviors of an entity, usually a template's root, by the names given to behavior().
/// They find their parts below the entity, by the names their code uses; `aliases` says which
/// part is meant where the template calls it something else.
struct Behaviors {
  std::vector<std::string> names;
  std::vector<PartAlias> aliases{};
};

/// Tag: Behaviors on the entity and below it do not run (a preview of a template, which must
/// look like an instance but not act like one). Set it before they are made.
struct BehaviorsOff {};

/// Written by the engine on an entity some of whose Behaviors cannot run: why, one sentence
/// each. Gone when all of them run.
struct BehaviorErrors {
  std::vector<std::string> messages;
};

/// A part a behavior uses, as a member of its contract: found with behaviorPart(entity, name), so
/// "save.label" reaches into a nested instance. In the behavior it stands for the entity.
struct PartRef {
  enum Need : std::uint8_t { Required, Optional };

  std::string_view name;  // a literal
  Need need{Required};
  flecs::entity entity{};  // set when the behavior runs; invalid: an optional part that is missing

  explicit operator bool() const { return entity.is_valid() && entity.is_alive(); }
  // NOLINTNEXTLINE(google-explicit-constructor): used wherever an entity is
  operator flecs::entity() const { return entity; }
  const flecs::entity* operator->() const { return &entity; }
};

/// A part of a registered behavior's contract, for tools.
struct BehaviorPart {
  std::string name;
  bool optional{false};
};

/// Why a behavior named by an entity's Behaviors cannot run there.
struct BehaviorProblem {
  flecs::entity entity;
  std::string behavior;
  std::string part;  // the missing part; empty: no behavior of that name is registered
  std::string message;
};

/// Registers the behavior `name`: `run(entity, contract)` is called for every entity whose
/// Behaviors name it, with the contract's PartRefs set. `Contract` is an aggregate with only
/// PartRef members, each with its name as the default (an empty struct: no parts needed).
/// Best before instances are made; those already there get it in the next update. Returns
/// false (and prints why) when the name is empty or taken. Not from event handlers.
template <typename Contract, typename Run>
  requires std::is_invocable_v<const Run&, flecs::entity, const Contract&>
bool behavior(const flecs::world& world, std::string_view name, Run run);

/// The names of the registered behaviors, in the order they were registered.
[[nodiscard]] std::vector<std::string> behaviorNames(const flecs::world& world);
/// The parts the behavior `name` uses; empty when there is none of that name.
[[nodiscard]] std::vector<BehaviorPart> behaviorParts(const flecs::world& world, std::string_view name);

/// The part the behaviors of `entity` get for `name`: the one its first alias for `name`
/// stands for, else part(entity, name). An alias wins over a part of that name, also when
/// what it stands for is missing. Invalid when there is none. Works on templates too.
[[nodiscard]] flecs::entity behaviorPart(flecs::entity entity, std::string_view name);

/// What keeps the behaviors of `entity` and the entities below it from running. Works on
/// templates too, so an application or a test can check them without making instances.
[[nodiscard]] std::vector<BehaviorProblem> behaviorProblems(flecs::entity entity);

// --- Implementation ---

namespace detail {

struct BehaviorDefinition {
  std::string name;
  std::vector<BehaviorPart> parts;
  // The parts' entities in the order of `parts`.
  std::function<void(flecs::entity, std::span<const flecs::entity>)> run;
};

bool addBehavior(const flecs::world& world, BehaviorDefinition definition);

// Calls visit(PartRef&) for each member of a contract, in order.
template <typename Contract, typename Visit>
void eachPartRef(Contract& contract, const Visit& visit) {
  static_assert(std::is_aggregate_v<Contract>, "a behavior's contract is a struct of PartRef members");
  if constexpr (!std::is_empty_v<Contract>) {
    auto& [... refs] = contract;
    static_assert((std::is_same_v<std::remove_cvref_t<decltype(refs)>, PartRef> && ...),
                  "a behavior's contract has only PartRef members");
    (visit(refs), ...);
  }
}

}  // namespace detail

template <typename Contract, typename Run>
  requires std::is_invocable_v<const Run&, flecs::entity, const Contract&>
bool behavior(const flecs::world& world, std::string_view name, Run run) {
  detail::BehaviorDefinition definition{.name = std::string{name}, .parts = {}, .run = {}};
  Contract names{};
  detail::eachPartRef(names, [&](const PartRef& ref) {
    definition.parts.push_back({.name = std::string{ref.name}, .optional = ref.need == PartRef::Optional});
  });
  definition.run = [run = std::move(run)](flecs::entity entity, std::span<const flecs::entity> parts) {
    Contract contract{};
    std::size_t next = 0;
    detail::eachPartRef(contract, [&](PartRef& ref) { ref.entity = parts[next++]; });
    run(entity, std::as_const(contract));
  };
  return detail::addBehavior(world, std::move(definition));
}

}  // namespace plum
