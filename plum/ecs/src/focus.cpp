// SPDX-License-Identifier: MPL-2.0
#include "plum/ecs/focus.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

#include "plum/core/profiling.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/links.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "entity_tree_walk.hpp"
#include "focus_search.hpp"
#include "key_fallbacks.hpp"
#include "stacking.hpp"

namespace plum {
namespace {

bool alive(flecs::entity entity) { return entity.id() != 0 && entity.is_alive(); }

bool keepsFocus(flecs::entity entity) {
  for (flecs::entity e = entity; alive(e); e = e.parent()) {
    if (e.has<KeepsFocus>() || e.has<ScrollbarTrack>()) {
      return true;
    }
  }
  return false;
}

// What a press at `at` (window pixels) that hits `pressed` gives the focus to (invalid: nothing has
// it then).
flecs::entity focusedByPress(flecs::entity pressed, glm::vec2 at) {
  flecs::entity target = alive(pressed) && pressed.has<FocusesParent>() ? pressed.parent() : pressed;
  if (const auto* focuses = alive(target) ? target.try_get<detail::PressFocuses>() : nullptr) {
    target = focuses->at(target, at);
  }
  return alive(target) && target.has<Focusable>() ? target : flecs::entity{};
}

}  // namespace

TextInputKind detail::textInputAt(flecs::entity root, glm::vec2 at) {
  if (!alive(root)) {
    return TextInputKind::None;
  }
  const flecs::entity target = focusedByPress(pick(root, at), at);
  if (!alive(target) || !target.has<AcceptsText>() || keepsFocus(pickTopmost(root, at))) {
    return TextInputKind::None;
  }
  const TextField* field = target.try_get<TextField>();
  return field != nullptr && field->password ? TextInputKind::Password : TextInputKind::Text;
}

namespace {

using detail::collectFocusable;

std::optional<FocusDirection> directionOf(Key key) {
  switch (key) {
    case Key::Left:
      return FocusDirection::Left;
    case Key::Right:
      return FocusDirection::Right;
    case Key::Up:
      return FocusDirection::Up;
    case Key::Down:
      return FocusDirection::Down;
    default:
      return std::nullopt;
  }
}

std::optional<FocusDirection> directionOf(GamepadButton button) {
  switch (button) {
    case GamepadButton::Left:
      return FocusDirection::Left;
    case GamepadButton::Right:
      return FocusDirection::Right;
    case GamepadButton::Up:
      return FocusDirection::Up;
    case GamepadButton::Down:
      return FocusDirection::Down;
    default:
      return std::nullopt;
  }
}

bool gamepadsMoveFocus(const flecs::world& world) {
  const FocusNavigation* navigation = world.try_get<FocusNavigation>();
  return navigation != nullptr ? navigation->gamepad : FocusNavigation{}.gamepad;
}

// The direction a key nobody used moves the focus in.
std::optional<FocusDirection> arrowDirection(const flecs::world& world, const KeyEvent& key) {
  const FocusNavigation* navigation = world.try_get<FocusNavigation>();
  const bool on = navigation != nullptr && navigation->arrowKeys;
  return on && key.action != KeyAction::Release && key.modifiers == KeyModifiers{} ? directionOf(key.key) : std::nullopt;
}

// Whether one of the functions built on this used the key.
bool runKeyFallbacks(const detail::DeliveredKey& key) {
  const detail::KeyFallbacks* fallbacks = key.root.is_alive() ? key.root.world().try_get<detail::KeyFallbacks>() : nullptr;
  return fallbacks != nullptr && std::ranges::any_of(fallbacks->functions, [&key](const auto& f) { return f(key); });
}

// Whether one of the functions built on this used the input before anybody got it.
bool runInputPreviews(detail::ComingInput& input) {
  const detail::InputPreviews* previews = input.root.is_alive() ? input.root.world().try_get<detail::InputPreviews>() : nullptr;
  return previews != nullptr && std::ranges::any_of(previews->functions, [&input](const auto& f) { return f(input); });
}

}  // namespace

void detail::addInputPreview(const flecs::world& world, bool (*preview)(ComingInput& input)) {
  std::vector<bool (*)(ComingInput&)>& functions = world.ensure<InputPreviews>().functions;
  if (!std::ranges::contains(functions, preview)) {
    functions.push_back(preview);
  }
}

void detail::addKeyFallback(const flecs::world& world, bool (*fallback)(const DeliveredKey& key)) {
  std::vector<bool (*)(const DeliveredKey&)>& functions = world.ensure<KeyFallbacks>().functions;
  if (!std::ranges::contains(functions, fallback)) {
    functions.push_back(fallback);
  }
}

ShortcutStyle shortcutStyleOf(const flecs::world& world) {
  const KeyboardShortcuts* shortcuts = world.try_get<KeyboardShortcuts>();
  return shortcuts != nullptr ? shortcuts->style : hostShortcutStyle();
}

void setShortcutStyle(const flecs::world& world, ShortcutStyle style) {
  world.set<KeyboardShortcuts>({style});
}

void requestFocus(const flecs::world& world, flecs::entity target) {
  // The singleton exists from registration on: only its data changes (no structural
  // change while an event is delivered).
  const flecs::world real = world.get_world();
  // What a handler hands in belongs to its stage, which must not be kept: tags added through it
  // later would never arrive.
  const flecs::entity kept = target.is_valid() ? flecs::entity{real, target.id()} : flecs::entity{};
  real.ensure<FocusRequest>() = {kept, true};
}

std::optional<LocalArrow> localArrow(flecs::entity control, Key key) {
  const bool sideways = key == Key::Left || key == Key::Right;
  if (!sideways && key != Key::Up && key != Key::Down) {
    return std::nullopt;
  }
  const int along = sideways ? 0 : 1;
  const float way = key == Key::Right || key == Key::Down ? 1.0F : -1.0F;
  const WorldTransform2D* world = control.try_get<WorldTransform2D>();
  if (world == nullptr) {
    return LocalArrow{.axis = along, .sign = way};
  }
  // How much of each of its axes points along the arrow; turned by 45 degrees both do, and it
  // counts as not turned.
  const auto part = [&](int axis) {
    const glm::vec2 direction{world->matrix[axis]};
    const float length = glm::length(direction);
    return length > 0.0F ? direction[along] / length : 0.0F;
  };
  const float own = part(along);
  const float other = part(1 - along);
  const bool turned = std::abs(other) > std::abs(own) + 1e-3F;
  return LocalArrow{.axis = turned ? 1 - along : along, .sign = (turned ? other : own) < 0.0F ? -way : way};
}

void registerFocusComponents(const flecs::world& world) {
  world.component<Adjustable>();
  world.component<NoFocusRing>();
  world.component<detail::NotActivated>();
  world.component<FocusesParent>();
  world.component<detail::FocusRingMargin>();
  world.component<detail::HoldsTabStops>();
  world.component<detail::PressFocuses>();
  world.component<FocusRequest>();
  if (!world.has<FocusRequest>()) {
    world.set<FocusRequest>({});
  }
  world.component<KeyboardShortcuts>();
  world.component<FocusNavigation>();
  world.component<detail::KeyFallbacks>();
  if (!world.has<detail::KeyFallbacks>()) {
    world.set<detail::KeyFallbacks>({});
  }
  world.component<detail::InputPreviews>();
  if (!world.has<detail::InputPreviews>()) {
    world.set<detail::InputPreviews>({});
  }
  world.component<KeepsFocus>();
  world.component<FocusMovesToNextRow>();
  world.component<FocusRingStyle>();
  world.component<FocusRing>();
  world.component<Focusable>();
  world.component<OutOfTabOrder>();
  world.component<Focused>();
  world.component<AcceptsText>();
  world.component<FocusGained>();
  world.component<FocusLost>();
  world.component<KeyInput>();
  world.component<GamepadInput>();
  world.component<TextInput>();
  world.component<TextComposition>();
}

void FocusManager::focus(flecs::entity entity) {
  if (entity == focused_) {
    return;
  }
  if (alive(focused_)) {
    focused_.remove<Focused>();
    focused_.emit<FocusLost>();
  }
  focused_ = alive(entity) ? entity : flecs::entity{};
  wasFocusable_ = focused_.is_valid() && focused_.has<Focusable>();
  if (focused_.is_valid()) {
    focused_.add<Focused>();
    // The windows around it come to the front (no change when they are already there).
    for (flecs::entity c = nearestStackingContext(focused_); alive(c); c = detail::parentContext(c)) {
      if (c.get<StackingContext>().raiseOnPress) {
        detail::raiseAmongSiblings(c);
      }
    }
    focused_.emit<FocusGained>();
  }
}

void FocusManager::followModals(flecs::entity modal) {
  // Modals that closed (deleted, hidden, no longer modal): focus goes back to what was
  // focused when the earliest of them opened.
  std::optional<flecs::entity> back;
  while (!modals_.empty()) {
    const flecs::entity top = modals_.back().first;
    if (top == modal || (alive(top) && top.has<Modal>() && !detail::hiddenInTree(top))) {
      break;  // still shown (maybe under a newer one)
    }
    back = modals_.back().second;
    modals_.pop_back();
  }
  if (modal.is_valid() && (modals_.empty() || modals_.back().first != modal)) {
    modals_.emplace_back(modal, focused_);  // before focus moves into it
  }
  if (back && !alive(focused_) && alive(*back) && !detail::hiddenInTree(*back) &&
      (!modal.is_valid() || detail::isWithin(*back, modal))) {
    focus(*back);
  }
}

bool FocusManager::moveFocus(flecs::entity root, FocusDirection direction) {
  const flecs::entity modal = activeModal(root);
  const flecs::entity top = modal.is_valid() ? modal : root;
  if (!alive(focused_) || !detail::isWithin(focused_, top)) {
    const flecs::entity first = detail::firstVisibleFocusable(top);
    focus(first);
    return first.is_valid();
  }
  const detail::FocusStep step = detail::stepFocus(top, focused_, direction);
  if (step.target.is_valid()) {
    focus(step.target);
    requestFrame(root.world());  // it scrolls into view
  }
  return step.target.is_valid() || step.scrolled;
}

void FocusManager::moveInTabOrder(flecs::entity root, bool backwards) {
  std::vector<flecs::entity> order;
  collectFocusable(root, order);
  const auto stop = [this](flecs::entity e) { return detail::isTabStop(e, focused_); };
  if (std::ranges::none_of(order, stop)) {
    focus({});
    return;
  }
  // Step from the focused entity (which may itself be out of the Tab order) to the next
  // entity that is a Tab stop, wrapping.
  const auto current = std::ranges::find(order, focused_);
  const auto count = static_cast<std::ptrdiff_t>(order.size());
  std::ptrdiff_t index = current == order.end() ? (backwards ? 0 : count - 1) : current - order.begin();
  do {
    index = (index + (backwards ? count - 1 : 1)) % count;
  } while (!stop(order[static_cast<std::size_t>(index)]));
  focus(order[static_cast<std::size_t>(index)]);
}

void FocusManager::update(flecs::entity root, std::span<const InputEvent> events,
                          const PointerInteraction* pointer, const GamepadsNow& gamepads) {
  PLUM_ZONE_SCOPED_N("FocusManager::update");
  movedByHeld_ = false;
  // Entities that were deleted, hidden or are no longer Focusable cannot keep focus.
  if (focused_.is_valid() && (!alive(focused_) || detail::hiddenInTree(focused_) ||
                              (wasFocusable_ && !focused_.has<Focusable>()))) {
    focus({});
  }

  // Modals that opened or closed since the last frame: remember the focus, or give it back.
  const flecs::entity modal = activeModal(root);
  followModals(modal);

  // Focus asked for by code without a FocusManager (widgets: a menu taking the keyboard).
  const flecs::world world = root.world();
  // With several windows each has a FocusManager: the one whose window holds the target
  // takes the request.
  if (const FocusRequest* request = world.try_get<FocusRequest>();
      request != nullptr && request->pending && (!alive(request->target) || detail::isWithin(request->target, root))) {
    const flecs::entity target = request->target;
    world.ensure<FocusRequest>() = {};
    focus(alive(target) && !detail::hiddenInTree(target) ? target : flecs::entity{});
  }

  // A modal keeps focus inside it: focus moves to its first focusable when it opens (or
  // when code focused something behind it), and nothing outside can take it.
  if (modal.is_valid() && !(alive(focused_) && detail::isWithin(focused_, modal))) {
    std::vector<flecs::entity> inside;
    collectFocusable(modal, inside);
    focus(inside.empty() ? flecs::entity{} : inside.front());
  }

  // Presses on KeepsFocus entities (scrollbars, popup lists) leave focus where it is, and
  // so do presses a modal blocks (nothing was hit).
  const bool blocked = modal.is_valid() && pointer != nullptr && !alive(pointer->pressTopmost());
  if (pointer != nullptr && pointer->pressedThisFrame() && !blocked && !keepsFocus(pointer->pressTopmost())) {
    focus(focusedByPress(pointer->pressTarget(), pointer->pressPosition()));
  }

  altHeld_ = altHeld_ && (pointer == nullptr || !pointer->pressedThisFrame());
  for (const InputEvent& event : events) {
    if (const auto* key = std::get_if<KeyEvent>(&event)) {
      deliverKey(root, modal, *key);
    } else if (const auto* text = std::get_if<TextEvent>(&event)) {
      detail::ComingInput coming{.root = root, .modal = modal, .focused = focused_, .text = text};
      if (runInputPreviews(coming)) {
        continue;
      }
      TextInput input{text->codepoint};
      bubble(alive(focused_) ? focused_ : (modal.is_valid() ? modal : root), input, modal);
    } else if (const auto* composed = std::get_if<CompositionEvent>(&event); composed != nullptr && alive(focused_)) {
      TextComposition composition{.text = composed->text,
                                  .caret = composed->caret,
                                  .clauseStart = composed->clauseStart,
                                  .clauseEnd = composed->clauseEnd};
      bubble(focused_, composition, modal);
    } else if (const auto* button = std::get_if<GamepadEvent>(&event)) {
      deliverGamepad(root, modal, *button);
    }
  }
  followStick(root, modal, gamepads.gamepads);
  repeatHeldGamepad(root, modal, gamepads.seconds);
  updateRing(root.world());
}

void FocusManager::deliverKey(flecs::entity root, flecs::entity modal, const KeyEvent& key, bool fromGamepad) {
  KeyEvent pressedKey = key;
  if (pressedKey.place == Key::Unknown) {
    pressedKey.place = key.key;  // an event made by hand
  }
  const bool pressed = key.action != KeyAction::Release;
  const bool altTapped = altHeld_ && key.key == Key::LeftAlt && !pressed;
  altHeld_ = key.key == Key::LeftAlt && (altHeld_ ? pressed : key.action == KeyAction::Press);
  detail::ComingInput coming{.root = root, .modal = modal, .focused = focused_, .key = &pressedKey};
  if (runInputPreviews(coming)) {
    return;
  }
  if (alive(coming.instead)) {
    KeyInput input{pressedKey};
    const bool used = bubble(coming.instead, input, modal);
    (void)runKeyFallbacks({.root = root, .modal = modal, .event = pressedKey, .handled = used, .altTapped = altTapped});
    return;
  }
  if (key.key == Key::Tab && pressed) {
    moveInTabOrder(modal.is_valid() ? modal : root, key.modifiers.shift);
    return;
  }
  // Keys go to the focused entity and bubble up; with nothing focused they go to the
  // modal, else the root. They never pass a modal.
  KeyInput input{pressedKey};
  const flecs::entity top = modal.is_valid() ? modal : root;
  // A key press is a user action of its own; a held key's repeats and typing into a
  // text field are continuous input.
  if (!fromGamepad && key.action == KeyAction::Press && !(alive(focused_) && focused_.has<AcceptsText>())) {
    emitUserAction(alive(focused_) ? focused_ : top);
  }
  const bool used = bubble(alive(focused_) ? focused_ : top, input, modal);
  const bool handled = runKeyFallbacks({.root = root, .modal = modal, .event = pressedKey, .handled = used, .altTapped = altTapped}) || used;
  if (!handled && modal.is_valid() && key.key == Key::Escape && key.action == KeyAction::Press) {
    if (alive(modal) && modal.get<Modal>().closeOnEscape) {
      modal.emit<CloseRequested>({CloseReason::Escape});
    }
    return;  // focus stays inside the modal
  }
  if (const auto direction = handled || (alive(focused_) && focused_.has<AcceptsText>())
                                 ? std::nullopt
                                 : (fromGamepad ? directionOf(key.key) : arrowDirection(root.world(), pressedKey))) {
    moveFocus(root, *direction);
    return;
  }
  if (!alive(focused_)) {
    return;
  }
  if (!handled && key.key == Key::Escape && key.action == KeyAction::Press) {
    focus({});  // Escape that nobody needed: leave the focused control
    return;
  }
  // Shift+F10 or the Menu key: a context menu for the focused entity, at its bottom left.
  if (!handled && key.action == KeyAction::Press &&
      (key.key == Key::Menu || (key.key == Key::F10 && key.modifiers.shift))) {
    glm::vec2 at{0.0F};
    if (const WorldTransform2D* placement = focused_.try_get<WorldTransform2D>()) {
      const LayoutRect* rect = focused_.try_get<LayoutRect>();
      at = glm::vec2{placement->matrix * glm::vec3{0.0F, rect != nullptr ? rect->size.y : 0.0F, 1.0F}};
    }
    ContextRequested request{at};
    bubble(focused_, request, modal);
    return;
  }
  const bool activates = key.action == KeyAction::Press &&
                         (key.key == Key::Enter || key.key == Key::Space) &&
                         focused_.has<Interactive>() && !focused_.has<AcceptsText>() &&
                         !focused_.has<Adjustable>() && !focused_.has<detail::NotActivated>();
  if (activates && !handled && alive(focused_)) {  // a handler that used the key wins
    Click click{.modifiers = key.modifiers};
    detail::sendClick(focused_, click, modal);
  }
}

// The focused entity hears of the button first; what it left goes on as the key it stands for.
void FocusManager::deliverGamepad(flecs::entity root, flecs::entity modal, const GamepadEvent& event) {
  const flecs::entity top = modal.is_valid() ? modal : root;
  if (event.action == GamepadAction::Pressed) {
    emitUserAction(alive(focused_) ? focused_ : top);
  }
  const std::optional<FocusDirection> direction = directionOf(event.button);
  const bool button = event.action == GamepadAction::Pressed || event.action == GamepadAction::Released;
  if (button && direction && padHeld_ && !padHeld_->stick && padHeld_->direction == *direction) {
    padHeld_.reset();
  }
  GamepadInput input{event};
  if (bubble(alive(focused_) ? focused_ : top, input, modal) || !button || !gamepadsMoveFocus(root.world())) {
    return;
  }
  const bool pressed = event.action == GamepadAction::Pressed;
  if (direction) {
    if (pressed) {
      padHeld_ = PadHeld{.direction = *direction};
      moveByGamepad(root, modal, *direction, KeyAction::Press);
    }
    return;
  }
  const bool typing = alive(focused_) && focused_.has<AcceptsText>();
  const KeyAction action = pressed ? KeyAction::Press : KeyAction::Release;
  switch (event.button) {
    case GamepadButton::A:
      if (!typing) {  // no line breaks in a text
        deliverKey(root, modal, {.key = Key::Enter, .action = action}, true);
      }
      break;
    case GamepadButton::B:
      deliverKey(root, modal, {.key = Key::Escape, .action = action}, true);
      break;
    case GamepadButton::LeftBumper:
    case GamepadButton::RightBumper:
      if (pressed) {
        moveInTabOrder(top, event.button == GamepadButton::LeftBumper);
      }
      break;
    default:
      break;
  }
}

// An arrow key for the focused control, which moves the focus if nobody uses it. In a text
// field at once: a gamepad types nothing, so it need not move a caret, but has to get out.
void FocusManager::moveByGamepad(flecs::entity root, flecs::entity modal, FocusDirection direction, KeyAction action) {
  if (alive(focused_) && (focused_.has<AcceptsText>() || focused_.has<TextField>())) {
    moveFocus(root, direction);
    return;
  }
  constexpr std::array<Key, 4> kArrows{Key::Left, Key::Right, Key::Up, Key::Down};  // as FocusDirection
  deliverKey(root, modal, {.key = kArrows.at(static_cast<std::size_t>(direction)), .action = action}, true);
}

void FocusManager::followStick(flecs::entity root, flecs::entity modal, std::span<const Gamepad> gamepads) {
  constexpr float kPushed = 0.5F;
  constexpr float kBack = 0.35F;  // so that a stick held at the limit does not flicker
  glm::vec2 most{0.0F};
  for (const Gamepad& pad : gamepads) {
    most = glm::length(pad.leftStick) > glm::length(most) ? pad.leftStick : most;
  }
  std::optional<FocusDirection> pushed;
  if (glm::length(most) >= (stick_ ? kBack : kPushed)) {
    // The larger part decides; near a diagonal the direction it had stays.
    const bool hadSideways = stick_ == FocusDirection::Left || stick_ == FocusDirection::Right;
    const float favour = stick_ ? (hadSideways ? 1.3F : 1.0F / 1.3F) : 1.0F;
    if (std::abs(most.x) * favour > std::abs(most.y)) {
      pushed = most.x > 0.0F ? FocusDirection::Right : FocusDirection::Left;
    } else {
      pushed = most.y > 0.0F ? FocusDirection::Down : FocusDirection::Up;
    }
  }
  if (pushed == stick_) {
    return;
  }
  stick_ = pushed;
  if (padHeld_ && padHeld_->stick) {
    padHeld_.reset();
  }
  if (pushed && gamepadsMoveFocus(root.world())) {
    padHeld_ = PadHeld{.direction = *pushed, .stick = true};
    movedByHeld_ = true;
    emitUserAction(alive(focused_) ? focused_ : (modal.is_valid() ? modal : root));
    moveByGamepad(root, modal, *pushed, KeyAction::Press);
  }
}

void FocusManager::repeatHeldGamepad(flecs::entity root, flecs::entity modal, double seconds) {
  constexpr float kDelay = 0.4F;      // s until the first repeat
  constexpr float kInterval = 0.11F;  // s between two
  if (!padHeld_ || std::isnan(seconds)) {
    return;
  }
  if (!gamepadsMoveFocus(root.world())) {
    padHeld_.reset();  // turned off meanwhile: held on, it does nothing later either
    return;
  }
  if (std::isnan(padHeld_->next)) {
    padHeld_->next = seconds + kDelay;
  } else if (seconds >= padHeld_->next) {
    padHeld_->next = seconds + kInterval;
    movedByHeld_ = true;
    moveByGamepad(root, modal, padHeld_->direction, KeyAction::Repeat);
  }
  requestFrame(root.world(), static_cast<float>(padHeld_->next - seconds));
}

void FocusManager::updateRing(const flecs::world& world) {
  const FocusRingStyle style = world.has<FocusRingStyle>() ? world.get<FocusRingStyle>() : FocusRingStyle{};
  // The ring is a child of the focused entity, so it is deleted with it: make a new one.
  if (!alive(ring_)) {
    ring_ = world.entity().add<FocusRing>().add<WidgetPart>().add<Floating>().set<Transform2D>({}).set<BorderVisual>({}).add<Hidden>();
  }
  // Where the focused entity is drawn: its laid-out rect, else its box or image.
  std::optional<glm::vec4> area;  // top-left x, y, width, height in its local space
  CornerRadii radii{0.0F};        // of the focused entity's box, fitted to its area
  if (alive(focused_)) {
    area = detail::focusArea(focused_);
    if (area) {
      radii = fitCornerRadii(glm::vec2{area->z, area->w}, cornerRadiiOf(focused_));
      if (const auto* margin = focused_.try_get<detail::FocusRingMargin>()) {
        *area += glm::vec4{-margin->size, margin->size * 2.0F};
        radii = glm::mix(radii, radii + std::min(margin->size.x, margin->size.y), glm::greaterThan(radii, CornerRadii{0.0F}));
      }
    }
  }
  if (!style.enabled || !area || focused_.has<NoFocusRing>()) {
    if (!ring_.has<Hidden>()) {
      ring_.add<Hidden>();
    }
    return;
  }
  if (ring_.parent() != focused_) {
    ring_.child_of(focused_);
  }
  const float out = style.gap + style.width;
  const DrawOrder order = focused_.has<DrawOrder>() ? focused_.get<DrawOrder>() : DrawOrder{};
  ring_.set<Transform2D>({.position = glm::vec2{area->x, area->y} - out});
  // Rounded corners stay parallel to the entity's: radius + distance; square ones stay square.
  const CornerRadii ringRadii = glm::mix(CornerRadii{0.0F}, radii + out, glm::greaterThan(radii, CornerRadii{0.0F}));
  ring_.set<BorderVisual>({.size = glm::vec2{area->z, area->w} + (2.0F * out), .width = style.width,
                           .color = style.color.value_or(themeOf(world)[ThemeColor::Focus]),
                           .cornerRadii = ringRadii});
  ring_.set<DrawOrder>({.layer = order.layer, .z = order.z + style.zOffset});
  if (ring_.has<Hidden>()) {
    ring_.remove<Hidden>();
  }
  // World transforms ran before this update: place the ring for this frame's drawing.
  if (const WorldTransform2D* placement = focused_.try_get<WorldTransform2D>()) {
    updateWorldTransforms(ring_, placement->matrix);
  }
}

}  // namespace plum
