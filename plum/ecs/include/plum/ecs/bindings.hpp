// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <concepts>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#include <flecs.h>

#include "plum/core/state.hpp"

namespace plum {

/// Bindings connect State values (core/state.hpp) to components. They run in
/// updateBindings(), which UiSystem::update calls before layout and again after the
/// frame's events, so a change shows in the frame it was made:
///
///     State<bool> sound{true};
///     bind(checkbox, &Checkbox::checked, sound);   // the checkbox shows it; clicks write it
///     bindText(label, [=] { return sound.get() ? "Sound on" : "Sound off"; });
///     bindShown(volume, [=] { return sound.get(); });
///     sound.set(false);   // from anywhere on the UI thread: all three follow
///
/// Bindings live on their entity (the Bindings component) and go away with it. Create them
/// where the entity is built (not while an event is delivered: the first binding adds a
/// component). Computed bindings (effect, bindText, bindShown, bindWith) record which
/// States they read on each run and run again only when one of those changed.

namespace detail {

class Binding {
 public:
  Binding() = default;
  Binding(const Binding&) = delete;
  Binding& operator=(const Binding&) = delete;
  Binding(Binding&&) = delete;
  Binding& operator=(Binding&&) = delete;
  virtual ~Binding() = default;
  /// Brings `entity` and the States up to date; returns whether it ran or wrote anything.
  virtual bool update(flecs::entity entity) = 0;
  /// The binding is taken off its living entity (a behavior is detached, see behaviors.hpp).
  virtual void ended() {}
};

/// Runs `fn` when a State it read last time changed (and on the first update).
class ComputedBinding final : public Binding {
 public:
  explicit ComputedBinding(std::function<void(flecs::entity)> fn) : fn_(std::move(fn)) {}
  bool update(flecs::entity entity) override;

 private:
  std::function<void(flecs::entity)> fn_;
  std::vector<StateRead> reads_;
  bool ran_{false};
};

/// A component field and a State kept equal; see bind().
template <typename C, typename T>
class FieldBinding final : public Binding {
 public:
  FieldBinding(T C::* field, State<T> state) : field_(field), state_(std::move(state)) {}

  bool update(flecs::entity entity) override {
    const C* component = entity.try_get<C>();
    if (component == nullptr) {
      return false;
    }
    const T& current = component->*field_;
    // The State changed (or this is the first update): the field follows. When the user
    // changed the field in the same frame, the State still wins (code decides).
    if (!written_ || state_.version() != seen_) {
      seen_ = state_.version();
      written_ = state_.peek();
      if (current == *written_) {
        return false;
      }
      entity.ensure<C>().*field_ = *written_;
      entity.modified<C>();
      return true;
    }
    // The field changed since it was written (the user clicked, typed, dragged): the State
    // follows.
    if (!(current == *written_)) {
      written_ = current;
      state_.set(current);
      seen_ = state_.version();
      return true;
    }
    return false;
  }

 private:
  T C::* field_;
  State<T> state_;
  std::optional<T> written_;  // what the field held after the last update
  std::uint64_t seen_{0};     // the State's version then
};

void addBinding(flecs::entity entity, std::shared_ptr<Binding> binding);

/// Runs the bindings of `entity` and of what is in it until they are done: for entities made
/// after this frame's updateBindings() (rows a widget makes for a new scroll offset), which
/// would be laid out and drawn empty otherwise. What they change elsewhere follows in the
/// next updateBindings().
void runBindingsIn(flecs::entity entity);

/// Puts `rows` (children of `container`) in this order as one run among the container's
/// other children, where the first of `rows` or `removed` was; deletes `removed` (rows no
/// longer listed). Marks the layout dirty when the order changed.
void placeRows(flecs::entity container, std::span<const flecs::entity> rows, std::span<const flecs::entity> removed);

/// Before placeRows() deletes `removed`: if one of them has the focus and `container` has
/// FocusMovesToNextRow, asks for the focus for the row next to it in `before` (the rows there
/// were, in their order).
void moveFocusToNextRow(flecs::entity container, std::span<const flecs::entity> before, std::span<const flecs::entity> removed);

/// The rows of a list (see bindEach()), matched to its items by key.
template <typename T, typename K>
class EachBinding final : public Binding {
 public:
  using KeyFn = std::function<K(const T&)>;
  using MakeRow = std::function<flecs::entity(flecs::entity, State<T>, State<std::size_t>)>;

  EachBinding(State<std::vector<T>> items, KeyFn key, MakeRow make)
      : items_(std::move(items)), key_(std::move(key)), make_(std::move(make)) {}

  bool update(flecs::entity container) override {
    bool any = writeBack();
    bool rowGone = false;
    for (const Row& row : rows_) {
      rowGone = rowGone || (row.made && !row.entity.is_alive());  // deleted by someone else
    }
    if (reconciled_ && items_.version() == seen_ && !rowGone) {
      return any;
    }
    return reconcile(container) || any;
  }

  /// The rows go with their list.
  void ended() override {
    for (const Row& row : rows_) {
      if (row.made && row.entity.is_alive()) {
        row.entity.destruct();
      }
    }
    rows_.clear();
  }

 private:
  struct Row {
    K key;
    flecs::entity entity;
    State<T> item;
    State<std::size_t> index;
    std::uint64_t given{0};  // the item State's version after the list last wrote it
    bool made{true};         // makeRow returned an entity (else the item has no row)
  };

  [[nodiscard]] static bool present(const Row& row) { return !row.made || row.entity.is_alive(); }

  // A row changed its item State (a handler in the row): the change goes into the list,
  // unless the list itself changed since (then the list wins, as code does in bind()).
  bool writeBack() {
    if (!reconciled_ || items_.version() != seen_) {
      return false;
    }
    bool wrote = false;
    for (Row& row : rows_) {
      if (row.item.version() != row.given) {
        row.given = row.item.version();
        if (row.index.peek() < items_.peek().size()) {
          const std::size_t at = row.index.peek();
          items_.mutate([&](std::vector<T>& v) { v[at] = row.item.peek(); });
          wrote = true;
        }
      }
    }
    return wrote;
  }

  bool reconcile(flecs::entity container) {
    const std::vector<T>& items = items_.peek();
    // Old rows by key, in their order (equal keys are matched first to first).
    std::unordered_map<K, std::vector<std::size_t>> byKey;
    std::vector<flecs::entity> before;
    for (std::size_t i = 0; i < rows_.size(); ++i) {
      if (present(rows_[i])) {
        byKey[rows_[i].key].push_back(i);
        if (rows_[i].made) {
          before.push_back(rows_[i].entity);
        }
      }
    }
    std::unordered_map<K, std::size_t> taken;
    std::vector<bool> kept(rows_.size(), false);
    std::vector<Row> rows;
    rows.reserve(items.size());
    bool changed = !reconciled_ || rows_.size() != items.size();
    for (std::size_t i = 0; i < items.size(); ++i) {
      K key = key_(items[i]);
      const auto found = byKey.find(key);
      std::size_t& next = taken[key];
      if (found != byKey.end() && next < found->second.size()) {
        const std::size_t old = found->second[next++];
        kept[old] = true;
        Row row = std::move(rows_[old]);
        changed = changed || old != i;
        assign(row.item, items[i]);
        row.index.set(i);
        row.given = row.item.version();
        rows.push_back(std::move(row));
        continue;
      }
      State<T> item{items[i]};
      State<std::size_t> index{i};
      flecs::entity entity = make_(container, item, index);
      const bool made = entity.id() != 0 && entity.is_alive();
      if (made && entity.parent() != container) {
        entity.child_of(container);
      }
      rows.push_back({.key = std::move(key),
                      .entity = entity,
                      .item = item,
                      .index = index,
                      .given = item.version(),
                      .made = made});
      changed = true;
    }
    std::vector<flecs::entity> removed;
    for (std::size_t i = 0; i < rows_.size(); ++i) {
      if (!kept[i] && rows_[i].made && rows_[i].entity.is_alive()) {
        removed.push_back(rows_[i].entity);
      }
    }
    changed = changed || !removed.empty();
    std::vector<flecs::entity> entities;
    entities.reserve(rows.size());
    for (const Row& row : rows) {
      if (row.made) {
        entities.push_back(row.entity);
      }
    }
    if (changed) {
      moveFocusToNextRow(container, before, removed);
      placeRows(container, entities, removed);
    }
    rows_ = std::move(rows);
    seen_ = items_.version();
    reconciled_ = true;
    return changed;
  }

  static void assign(const State<T>& state, const T& value) {
    if constexpr (std::equality_comparable<T>) {
      state.set(value);  // unchanged items wake nothing in their row
    } else {
      state.mutate([&](T& v) { v = value; });
    }
  }

  State<std::vector<T>> items_;
  KeyFn key_;
  MakeRow make_;
  std::vector<Row> rows_;
  std::uint64_t seen_{0};
  bool reconciled_{false};
};

}  // namespace detail

/// The bindings of an entity (added by the bind functions). Removing it, or deleting the
/// entity, ends them.
struct Bindings {
  std::vector<std::shared_ptr<detail::Binding>> list;
};

/// Two-way: `entity`'s component `C` shows `state` in `field`, and what the user changes
/// in the field (a click on a checkbox, a dragged slider, typed text) is written to
/// `state`. The State is applied first, when the binding is created. When code sets the
/// State and the user changes the widget in the same frame, the State wins. Event handlers
/// of the widget (Toggled, ValueChanged...) run before the State follows: read the event
/// there, or react to the State with effect().
///
///     bind(e, &Checkbox::checked, sound);  bind(e, &Slider::value, volume);
///     bind(e, &RadioGroup::selected, detail);  // any field whose type has ==
template <typename C, typename T>
  requires std::equality_comparable<T>
void bind(flecs::entity entity, T C::* field, State<T> state) {
  detail::addBinding(entity, std::make_shared<detail::FieldBinding<C, T>>(field, std::move(state)));
}

/// The children of `container` follow the list in `items`: one row per item, made by
/// `makeRow`, matched to its item by `key(item)` (an id, a name: anything hashable with ==).
/// When the list changes, rows of new items are made, rows of items that are gone are
/// deleted, and the rest are reordered; kept rows are not rebuilt, so their state (focus,
/// a scroll position, a half-typed text) stays.
///
///     State<std::vector<Task>> tasks;
///     bindEach(list, tasks, [](const Task& t) { return t.id; },
///              [](flecs::entity list, State<Task> task) {
///                flecs::entity row = makeButton(list, "", {.justify = LayoutJustify::Start});
///                bindText(row, [=] { return task.get().title; });  // follows its item
///                return row;
///              });
///
/// `makeRow(container, item)` or `makeRow(container, item, index)` creates the row (made a
/// child of `container` if it is not one) and returns it. `item` is a State holding the
/// row's item, set when the item changes; `index` holds its position. A row that changes
/// its `item` (`task.mutate(...)` in a click handler) writes the change into the list,
/// unless the list itself changed since the last update (then the list wins, as in bind()).
/// The rows stay together where the first of them was among the container's other
/// children (a header before them stays before them). Equal keys are allowed: they are
/// matched in order. Changing an item's key makes a new row for it. With FocusMovesToNextRow on
/// the container, the focus of a removed row goes to the row next to it.
template <typename T, typename KeyFn, typename MakeRow>
  requires std::invocable<KeyFn, const T&> &&
           (std::invocable<MakeRow, flecs::entity, State<T>> ||
            std::invocable<MakeRow, flecs::entity, State<T>, State<std::size_t>>)
void bindEach(flecs::entity container, State<std::vector<T>> items, KeyFn key, MakeRow makeRow) {
  using K = std::decay_t<std::invoke_result_t<KeyFn, const T&>>;
  typename detail::EachBinding<T, K>::MakeRow make;
  if constexpr (std::invocable<MakeRow, flecs::entity, State<T>, State<std::size_t>>) {
    make = std::move(makeRow);
  } else {
    make = [makeRow = std::move(makeRow)](flecs::entity c, State<T> item, const State<std::size_t>&) {
      return makeRow(c, std::move(item));
    };
  }
  detail::addBinding(container,
                     std::make_shared<detail::EachBinding<T, K>>(std::move(items), std::move(key), std::move(make)));
}

/// Runs `fn(entity)` now (at the next updateBindings) and again whenever a State it read
/// changed. For anything a State should drive: several components at once, a report, a
/// saved setting. `fn` may set other States (their bindings run in the same update).
void effect(flecs::entity entity, std::function<void(flecs::entity)> fn);

/// The entity's text follows `text()`: its TextVisual, or for a button made by
/// makeButton() its label's.
void bindText(flecs::entity entity, std::function<std::string()> text);

/// The entity is shown while `shown()` is true and Hidden otherwise.
void bindShown(flecs::entity entity, std::function<bool()> shown);

/// `fn` updates the entity's component `C` (added if missing) whenever a State it read
/// changed; the component is then marked modified. For fields bind() cannot reach, e.g.
/// `bindWith<ContextMenu>(e, [=](ContextMenu& m) { m.items[0].checked = sound.get(); })`.
template <typename C>
void bindWith(flecs::entity entity, std::function<void(C&)> fn) {
  effect(entity, [fn = std::move(fn)](flecs::entity e) {
    fn(e.ensure<C>());
    e.modified<C>();
  });
}

/// Whether any State changed since the last updateBindings() (UiSystem::nextFrameIn asks
/// for a frame then).
[[nodiscard]] bool statesChangedSinceBindings(const flecs::world& world);

}  // namespace plum
