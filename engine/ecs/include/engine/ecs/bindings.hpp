#pragma once

#include <concepts>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <flecs.h>

#include "engine/core/state.hpp"

namespace engine {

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

/// Runs every binding that has something to do: fields follow changed States, States
/// follow changed fields, computed bindings whose States changed run again; repeated
/// while bindings change States (at most 8 rounds). Returns whether any binding ran or
/// wrote. UiSystem::update calls it; call it yourself when you run the frame by hand.
bool updateBindings(flecs::world world);

/// Whether any State changed since the last updateBindings() (UiSystem::nextFrameIn asks
/// for a frame then).
[[nodiscard]] bool statesChangedSinceBindings(flecs::world world);

/// Registers Bindings (UiSystem does).
void registerBindingComponents(flecs::world& world);

}  // namespace engine
