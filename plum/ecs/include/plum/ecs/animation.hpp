// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>
#include <type_traits>
#include <typeinfo>
#include <utility>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

namespace plum {

/// The time an Animated callback runs at.
struct AnimationTime {
  /// Exact for years, unlike a float, whose steps show after a day: turn it into a float only
  /// after fmod() or a subtraction, or use phase().
  double seconds{0.0};      // as passed to updateAnimations (a monotonic clock)
  float delta{0.0F};        // seconds since the previous update (0 on the first)
  std::uint64_t frame{0};   // number of earlier updates: 0 on the first

  /// How far into the current one of the cycles of `period` seconds it is, from 0 up to 1: for
  /// motion that repeats, `std::sin(time.phase(2.0F) * 2.0F * std::numbers::pi_v<float>)`.
  [[nodiscard]] float phase(float period) const { return static_cast<float>(std::fmod(seconds / period, 1.0)); }
};

/// Per-frame behavior of one entity: `update(entity, time)` runs in every
/// updateAnimations(), so what moves is described where the entity is built (rotation,
/// pulsing, text that shows live values...). The callback may change any of the entity's
/// components, including its own.
struct Animated {
  std::function<void(flecs::entity, const AnimationTime&)> update;
  /// Paused: not called, and asks for no frames. An Animated that is not paused asks for a
  /// frame every frame (on-demand frames keep coming) unless it is inside a Hidden subtree,
  /// where it is still called when frames come but asks for none.
  bool paused{false};
};

/// The clock updateAnimations() keeps (a world singleton).
struct AnimationClock {
  AnimationTime last{};
  bool started{false};
};

// --- Ready-made animations of fields (no callbacks) ---

/// A value of an animated field: a float, vec2, vec3 or vec4 (the first `size` components
/// of `value`). Made implicitly from any of them.
struct FieldValue {
  glm::vec4 value{0.0F};
  int size{1};

  FieldValue() = default;
  FieldValue(float v) : value{v, 0.0F, 0.0F, 0.0F} {}                        // NOLINT(google-explicit-constructor)
  FieldValue(glm::vec2 v) : value{v, 0.0F, 0.0F}, size{2} {}                 // NOLINT(google-explicit-constructor)
  FieldValue(glm::vec3 v) : value{v, 0.0F}, size{3} {}                       // NOLINT(google-explicit-constructor)
  FieldValue(glm::vec4 v) : value{v}, size{4} {}                             // NOLINT(google-explicit-constructor)
};

namespace detail {

template <typename T>
constexpr int fieldSize() {
  if constexpr (std::is_same_v<T, float>) {
    return 1;
  } else if constexpr (std::is_same_v<T, glm::vec2>) {
    return 2;
  } else if constexpr (std::is_same_v<T, glm::vec3>) {
    return 3;
  } else {
    static_assert(std::is_same_v<T, glm::vec4>, "animated fields are float, glm::vec2, glm::vec3 or glm::vec4");
    return 4;
  }
}

template <typename T>
glm::vec4 toFieldVector(const T& v) {
  return FieldValue{v}.value;
}

template <typename T>
T fromFieldVector(glm::vec4 v) {
  if constexpr (std::is_same_v<T, float>) {
    return v.x;
  } else {
    return T{v};
  }
}

[[nodiscard]] std::uint64_t fieldId(std::size_t type, std::size_t offset);
[[nodiscard]] std::uint64_t fieldId(std::string_view name);

}  // namespace detail

/// Which value of an entity an animation changes: made by field(). Two fields are the same
/// when they name the same member of the same component (or the same name).
class AnimatedField {
 public:
  using Read = std::function<glm::vec4(flecs::entity)>;
  using Write = std::function<void(flecs::entity, glm::vec4)>;

  AnimatedField() = default;
  AnimatedField(std::uint64_t id, int size, Read read, Write write)
      : id_(id), size_(size), read_(std::move(read)), write_(std::move(write)) {}

  [[nodiscard]] std::uint64_t id() const { return id_; }
  [[nodiscard]] int size() const { return size_; }
  [[nodiscard]] bool valid() const { return read_ && write_; }
  [[nodiscard]] glm::vec4 read(flecs::entity e) const { return read_(e); }
  void write(flecs::entity e, glm::vec4 value) const { write_(e, value); }
  [[nodiscard]] bool operator==(const AnimatedField& other) const { return id_ == other.id_; }

 private:
  std::uint64_t id_{0};
  int size_{1};
  Read read_;
  Write write_;
};

/// A member of a component, e.g. `field(&Transform2D::rotation)` or
/// `field(&BoxVisual::color)`: read from the entity's component (a default one when it has
/// none), written with ensure + modified, so layout and widgets see the change.
template <typename C, typename T>
AnimatedField field(T C::* member) {
  static const C probe{};
  const auto offset = static_cast<std::size_t>(reinterpret_cast<const char*>(&(probe.*member)) -
                                               reinterpret_cast<const char*>(&probe));
  return {detail::fieldId(typeid(C).hash_code(), offset), detail::fieldSize<T>(),
          [member](flecs::entity e) {
            const C* c = e.try_get<C>();
            return detail::toFieldVector<T>(c != nullptr ? c->*member : probe.*member);
          },
          [member](flecs::entity e, glm::vec4 value) {
            e.ensure<C>().*member = detail::fromFieldVector<T>(value);
            e.modified<C>();
          }};
}

/// Any other value (one component of a vector, a value computed from several): `name`
/// identifies it, `read` and `write` get and set it, e.g.
/// `field<float>("x", [](flecs::entity e) { ... }, [](flecs::entity e, float x) { ... })`.
template <typename T>
AnimatedField field(std::string_view name, std::function<T(flecs::entity)> read,
                    std::function<void(flecs::entity, T)> write) {
  return {detail::fieldId(name), detail::fieldSize<T>(),
          [read = std::move(read)](flecs::entity e) { return detail::toFieldVector<T>(read(e)); },
          [write = std::move(write)](flecs::entity e, glm::vec4 value) { write(e, detail::fromFieldVector<T>(value)); }};
}

/// An easing curve: progress 0..1 in, eased progress out (0 at 0, 1 at 1; may overshoot).
using Easing = std::function<float(float)>;

namespace ease {
[[nodiscard]] float linear(float t);
[[nodiscard]] float inQuad(float t);
[[nodiscard]] float outQuad(float t);
[[nodiscard]] float inOutQuad(float t);
[[nodiscard]] float inCubic(float t);
[[nodiscard]] float outCubic(float t);
[[nodiscard]] float inOutCubic(float t);
[[nodiscard]] float inOutSine(float t);
[[nodiscard]] float outBack(float t);  // overshoots a little, then settles
/// CSS's cubic-bezier(x1, y1, x2, y2); x1 and x2 in [0, 1].
[[nodiscard]] Easing cubicBezier(float x1, float y1, float x2, float y2);
}  // namespace ease

/// From `from` (default: the field's value when the tween is added) to `to` in `seconds`,
/// after `delay`, shaped by `ease`. `repeat` more runs (-1: forever); `yoyo`: every other
/// run goes back. Emits AnimationFinished at the end (not when it runs forever).
struct Tween {
  AnimatedField field{};
  FieldValue to{};
  std::optional<FieldValue> from{};
  float seconds{0.25F};
  float delay{0.0F};
  Easing ease{ease::inOutCubic};
  int repeat{0};
  bool yoyo{false};
};

/// One value on the way of a Keyframes animation.
struct Keyframe {
  /// When it is reached, as a fraction of Keyframes::seconds: 0 at the start, 1 at the end.
  float at{0.0F};
  FieldValue value{};
  /// Shapes the way to this frame from the one before it. A constant 0 holds the earlier value and
  /// jumps at the end.
  Easing ease{ease::inOutCubic};
};

/// Through several values in `seconds`, after `delay`: a shake, a pulse with a rest, a path with
/// corners. The frames may come in any order (sorted by `at`, which is kept within 0 and 1; of two at the
/// same time the later in the list counts from then on, so the value jumps). Without a frame at 0 it
/// starts at the field's value when it is added; without one at 1 the last value is held until the end.
/// `repeat`, `yoyo` and AnimationFinished are a Tween's. Without any frames nothing is started.
struct Keyframes {
  AnimatedField field{};
  std::vector<Keyframe> frames{};
  float seconds{1.0F};
  float delay{0.0F};
  int repeat{0};
  bool yoyo{false};
};

/// Changes the field by `perSecond` every second, for as long as it runs.
struct Rate {
  AnimatedField field{};
  FieldValue perSecond{};
};

/// Turns the entity (Transform2D::rotation) at `radiansPerSecond`.
[[nodiscard]] Rate spin(float radiansPerSecond);

/// Follows changes: when code sets the field (directly, in a handler, through a binding),
/// it moves from where it was to the new value in `seconds`, shaped by `ease`, instead of
/// jumping. A change during the move starts over from where it is.
struct Transition {
  AnimatedField field{};
  float seconds{0.25F};
  Easing ease{ease::outCubic};
};

/// Follows changes like Transition, moved by a damped spring: it keeps its speed when the
/// target changes and comes to rest when within `precision` of it (value and speed).
/// Stiffer springs are faster, more damping overshoots less (critical: 2 * sqrt(stiffness
/// * mass)).
struct Spring {
  AnimatedField field{};
  float stiffness{170.0F};
  float damping{26.0F};
  float mass{1.0F};
  float precision{0.001F};
};

/// On a LayoutContainer: children that layout moves (one was added, removed, shown, hidden, reordered
/// or got another size, the gap or the direction changed) ease to their new places and sizes in
/// `seconds`, shaped by `ease`, instead of jumping. A change during the move starts over from where
/// and how large they are seen.
///
/// Transform2D::position and LayoutRect::size are the new ones from the start; what is on the way is
/// what is drawn, hit by the pointer and read by screen readers (WorldTransform2D, seenSize()). The
/// content of a child is laid out for its new size at once; one that grows uncovers it.
///
/// Not eased: the first place of a child (new, shown again, come from another container), scrolling,
/// a child while it is dragged (let go, it eases to its place), and what a new size of the window or
/// of the container itself moves, or the drag of a ResizeHandle or a SplitPane's divider. Needs the
/// clock given to updateAnimations() (UiInput::seconds).
struct LayoutTransition {
  float seconds{0.25F};
  Easing ease{ease::outCubic};
  bool sizes{true};  // false: only places ease, a new size is there at once
};

/// What the next layout changes is in its place at once, in all containers with a LayoutTransition.
/// Call it with a size you set from a drag, so that it stays under the pointer (ResizeHandle and
/// SplitPane do).
void skipLayoutTransitions(const flecs::world& world);

/// Event on the entity: a Tween or Keyframes ended, or a Transition or Spring arrived. Not emitted for
/// animations that are stopped or replaced.
struct AnimationFinished {
  std::uint64_t field{0};
  [[nodiscard]] bool is(const AnimatedField& f) const { return field == f.id(); }
};

/// Starts animating `e`'s field; an animation of the same field on `e` is replaced (the
/// value stays where it is). Safe in event handlers. A Tween with an explicit `from` writes
/// it at once; it starts moving with the next updateAnimations. So do Keyframes with a frame at 0.
void animate(flecs::entity e, Tween tween);
void animate(flecs::entity e, Keyframes keyframes);
void animate(flecs::entity e, Rate rate);
void animate(flecs::entity e, Transition transition);
void animate(flecs::entity e, Spring spring);

/// Stops the animation of `field` on `e` (the value stays where it is), or all of them.
void stopAnimation(flecs::entity e, const AnimatedField& field);
void stopAnimations(flecs::entity e);

/// Pauses or resumes all of `e`'s animations: paused ones do not change and ask for no
/// frames; when resumed they continue where they were.
void pauseAnimations(flecs::entity e, bool paused);

/// Whether `field` on `e` is moving: a Tween, Keyframes or Rate runs, a Transition or Spring has not
/// arrived yet.
[[nodiscard]] bool animating(flecs::entity e, const AnimatedField& field);

/// Where `field` on `e` is heading: a Tween's end value, the last one of Keyframes, a Transition's or Spring's target.
/// Code that changes a followed value relative to itself reads this, not the field, which
/// shows the value on its way. Empty without such an animation.
[[nodiscard]] std::optional<glm::vec4> animationTarget(flecs::entity e, const AnimatedField& field);

}  // namespace plum
