// SPDX-License-Identifier: MPL-2.0
// The Inspector's selection overlay and handle drags (handles.hpp).
#include "handles.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <numbers>
#include <utility>

#include "plum/ecs/layout.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/undo.hpp"
#include "plum/render/affine2d.hpp"
#include "entity_tree.hpp"
#include "pointer_shape.hpp"
#include "value_json.hpp"

namespace plum::dev {
namespace {

constexpr glm::vec4 kOutline{0.30F, 0.62F, 1.0F, 1.0F};
constexpr glm::vec4 kHandleFill{1.0F, 1.0F, 1.0F, 1.0F};
// A size handle whose axes cannot be resized (fit or grow rules): only Alt (scale) works.
constexpr glm::vec4 kHollowFill{0.12F, 0.13F, 0.16F, 1.0F};
constexpr float kHandleSize = 8.0F;      // pixels on screen, drawn
constexpr float kHandleReach = 7.0F;     // half the hit square: a little larger than drawn
constexpr float kRotateDistance = 24.0F; // from the top edge to the rotate handle's center
constexpr float kMoveThreshold = 3.0F;   // pixels before a press on the move area moves
// The size handles' least distance from corner to corner: below it they would lie on each
// other and on what they belong to, and are put around it.
constexpr float kHandleSpan = 44.0F;
constexpr float kPivotSpan = 20.0F;      // a target smaller than this is only moved: no presses on its pivot
constexpr float kPivotReach = 5.0F;      // smaller: it lies on the move area
constexpr float kPivotSnap = 6.0F;       // pixels: a dragged pivot snaps to a handle or the center
constexpr float kTurnStep = std::numbers::pi_v<float> / 12.0F;  // Shift: 15 degrees
constexpr float kSmallestFactor = 0.01F;
// Drawn in front of the application (the dev layer) and of the hover outline's box, behind
// its label (select_mode.cpp).
constexpr float kZ = 4.0F;
constexpr glm::vec4 kReadoutBox{0.10F, 0.11F, 0.14F, 0.94F};
constexpr glm::vec4 kReadoutText{0.92F, 0.94F, 0.98F, 1.0F};
constexpr glm::vec2 kReadoutOffset{16.0F, 14.0F};  // from the pointer, clear of its arrow

// Where each size handle sits on the area, as a fraction of its size (Handle order from
// TopLeft).
constexpr std::array<glm::vec2, 8> kFractions{
    glm::vec2{0.0F, 0.0F}, glm::vec2{0.5F, 0.0F}, glm::vec2{1.0F, 0.0F}, glm::vec2{1.0F, 0.5F},
    glm::vec2{1.0F, 1.0F}, glm::vec2{0.5F, 1.0F}, glm::vec2{0.0F, 1.0F}, glm::vec2{0.0F, 0.5F},
};

[[nodiscard]] bool isSizeHandle(Handle handle) { return handle >= Handle::TopLeft && handle <= Handle::Left; }
[[nodiscard]] std::size_t sizeIndex(Handle handle) {
  return static_cast<std::size_t>(handle) - static_cast<std::size_t>(Handle::TopLeft);
}
[[nodiscard]] glm::vec2 fractionOf(Handle handle) { return kFractions.at(sizeIndex(handle)); }
[[nodiscard]] glm::vec2 pointOn(const VisualArea& area, glm::vec2 fraction) {
  return area.center - (area.size * 0.5F) + (fraction * area.size);
}
// How long the sides of `area` are on screen, through `world`.
[[nodiscard]] glm::vec2 sidesOnScreen(const VisualArea& area, const glm::mat3& world) {
  return area.size * glm::vec2{glm::length(glm::vec2{world[0]}), glm::length(glm::vec2{world[1]})};
}
// `area` with each side at least kHandleSpan long on screen, about the same center.
[[nodiscard]] VisualArea widened(VisualArea area, const glm::mat3& world) {
  const glm::vec2 scale{glm::length(glm::vec2{world[0]}), glm::length(glm::vec2{world[1]})};
  area.size = glm::max(area.size, kHandleSpan / scale);
  return area;
}
[[nodiscard]] glm::vec2 turn(glm::vec2 v, float angle) {
  const float c = std::cos(angle);
  const float s = std::sin(angle);
  return {(c * v.x) - (s * v.y), (s * v.x) + (c * v.y)};
}
[[nodiscard]] float wrapAngle(float angle) {
  constexpr float pi = std::numbers::pi_v<float>;
  return std::remainder(angle, 2.0F * pi);
}
[[nodiscard]] bool invertible(const glm::mat3& m) { return std::abs(glm::determinant(glm::mat2{m})) > 1.0e-8F; }

// A point inside a square of `reach` around the origin of `handle`'s own coordinates.
[[nodiscard]] bool within(flecs::entity handle, glm::vec2 point, float reach) {
  if (handle.has<Hidden>()) {
    return false;
  }
  const glm::mat3& m = handle.get<WorldTransform2D>().matrix;
  if (!invertible(m)) {
    return false;
  }
  const glm::vec2 local = transformPoint(glm::inverse(m), point);
  return std::abs(local.x) <= reach && std::abs(local.y) <= reach;
}

void setShown(flecs::entity e, bool shown) {
  if (shown) {
    e.remove<Hidden>();
  } else {
    e.add<Hidden>();
  }
}

// At most one decimal: "12", "12.5".
std::string shortNumber(float value) {
  const float rounded = std::round(value * 10.0F) / 10.0F;
  char text[32];
  std::snprintf(text, sizeof text, rounded == std::round(rounded) ? "%.0f" : "%.1f",
                static_cast<double>(rounded == 0.0F ? 0.0F : rounded));  // no "-0"
  return text;
}

std::string vec2Json(glm::vec2 v) { return R"({"x":)" + detail::numberJson(v.x) + R"(, "y":)" + detail::numberJson(v.y) + "}"; }

// A size rule of the same kind with another value (only fixed and percent rules are resized).
std::string ruleJson(const SizeRule& rule, float value) {
  const char* kind = rule.kind == SizeRule::Kind::Percent ? "Percent" : "Fixed";
  return std::string{R"({"kind":")"} + kind + R"(", "value":)" + detail::numberJson(value) + "}";
}

[[nodiscard]] bool isSize(const SizeRule& rule) {
  return rule.kind == SizeRule::Kind::Fixed || rule.kind == SizeRule::Kind::Percent;
}

// The axes on which `parent` makes a fit item as large as its line or cell.
[[nodiscard]] glm::bvec2 stretchedBy(const LayoutContainer& parent, const LayoutItem& item) {
  if (item.alignSelf.value_or(parent.align) != LayoutAlign::Stretch) {
    return glm::bvec2{false};
  }
  if (!parent.columns.empty()) {
    return glm::bvec2{true};
  }
  const bool row = parent.direction == LayoutDirection::Row;
  return {!row, row};
}

}  // namespace

HandleRules handleRules(flecs::entity entity, flecs::entity appRoot) {
  if (!entity.is_alive() || entity == appRoot || entity.has<NativeWindow>() || !entity.has<Transform2D>()) {
    return {};
  }
  const flecs::entity parent = entity.parent();
  const bool laidOut = parent.is_valid() && parent.has<LayoutContainer>() && isLayoutItem(entity);
  HandleRules rules{.move = !laidOut, .turn = true, .resize = entity.has<LayoutRect>()};
  const ImageVisual* image = entity.try_get<ImageVisual>();
  if (image != nullptr && image->size == glm::vec2{0.0F}) {
    image = nullptr;  // not loaded: it draws nothing
  }
  if (!rules.resize) {
    // Without a layout an image has its own size (a box behind it hides its area: scaled).
    if (const BoxVisual* box = entity.try_get<BoxVisual>();
        image != nullptr && (box == nullptr || box->size == glm::vec2{0.0F})) {
      rules.resize = true;
      rules.resizable = rules.image = glm::bvec2{true};
    }
    return rules;
  }
  const LayoutItem* own = entity.try_get<LayoutItem>();
  const LayoutItem item = own != nullptr ? *own : LayoutItem{};
  const glm::vec2 size = entity.get<LayoutRect>().size;
  const glm::bvec2 stretched = laidOut ? stretchedBy(parent.get<LayoutContainer>(), item) : glm::bvec2{false};
  for (int axis = 0; axis < 2; ++axis) {
    const SizeRule& rule = axis == 0 ? item.width : item.height;
    // Stretched beyond its own size, an image's size does not show.
    rules.image[axis] = image != nullptr && rule.kind == SizeRule::Kind::Fit &&
                        !(stretched[axis] && size[axis] > image->size[axis] + 0.5F);
    rules.resizable[axis] = isSize(rule) || rules.image[axis];
  }
  return rules;
}

SelectionOverlay::SelectionOverlay(const flecs::world& world, float textSize) {
  const auto on = [](float z) { return DrawOrder{.layer = kDevLayer, .z = kZ + z}; };
  root_ = world.entity().set<Transform2D>({});
  frame_ = spawn(root_, Transform2D{});
  border_ = spawn(frame_, Transform2D{}, BorderVisual{.color = kOutline}, on(0.0F));
  stem_ = spawn(root_, Transform2D{}, BoxVisual{.size = {1.5F, kRotateDistance}, .color = kOutline}, on(1.0F));
  const auto handle = [&](float radius) {
    const flecs::entity e = spawn(root_, Transform2D{},
                                  BoxVisual{.size = glm::vec2{kHandleSize}, .color = kHandleFill,
                                            .cornerRadii = CornerRadii{radius}},
                                  on(2.0F));
    spawn(e, Transform2D{.position = glm::vec2{-kHandleSize * 0.5F}},  // a border starts at its origin
          BorderVisual{.size = glm::vec2{kHandleSize}, .width = 1.0F, .color = kOutline,
                       .cornerRadii = CornerRadii{radius}},
          on(3.0F));
    return e;
  };
  for (flecs::entity& e : sizes_) {
    e = handle(1.0F);
  }
  rotate_ = handle(kHandleSize * 0.5F);
  // The pivot: a ring, so what lies under it stays visible.
  pivotDot_ = spawn(root_, Transform2D{},
                    BoxVisual{.size = glm::vec2{8.0F}, .color = kHandleFill, .cornerRadii = CornerRadii{4.0F}}, on(2.0F));
  spawn(pivotDot_, Transform2D{.position = glm::vec2{-4.0F}},
        BorderVisual{.size = glm::vec2{8.0F}, .width = 2.0F, .color = kOutline, .cornerRadii = CornerRadii{4.0F}},
        on(3.0F));
  readout_ = spawn(root_, Transform2D{}, BoxVisual{.color = kReadoutBox, .cornerRadii = CornerRadii{4.0F}},
                   LayoutContainer{.direction = LayoutDirection::Row, .padding = {6, 3, 6, 3}},
                   LayoutItem{SizeRule::fit(), SizeRule::fit()}, Hidden{}, on(10.0F));
  readoutText_ = spawn(readout_, TextVisual{.size = textSize, .color = kReadoutText, .features = "tnum"}, on(11.0F));
}

void SelectionOverlay::showReadout(const std::string& text, glm::vec2 at, const ClipRect& within,
                                   const IRenderer& renderer) {
  setShown(readout_, !text.empty());
  if (text.empty()) {
    return;
  }
  if (readoutText_.get<TextVisual>().text != text) {
    readoutText_.ensure<TextVisual>().text = text;
    readoutText_.modified<TextVisual>();
  }
  updateLayout(readout_, within.max - within.min, renderer);
  const glm::vec2 size = readout_.get<LayoutRect>().size;
  // Beside the pointer; on its other side where there is no room.
  glm::vec2 place = at + kReadoutOffset;
  for (int axis = 0; axis < 2; ++axis) {
    if (place[axis] + size[axis] > within.max[axis]) {
      place[axis] = at[axis] - kReadoutOffset[axis] - size[axis];
    }
  }
  place = glm::clamp(place, within.min, glm::max(within.max - size, within.min));
  readout_.set<Transform2D>({.position = glm::round(place)});
  updateWorldTransforms(root_);
}

std::string SelectionOverlay::readout() const {
  return target_.is_alive() && !readout_.has<Hidden>() ? readoutText_.get<TextVisual>().text : std::string{};
}

void SelectionOverlay::show(flecs::entity target, flecs::entity appRoot, const IRenderer& renderer,
                            const glm::mat3& view) {
  const WorldTransform2D* world = target.is_alive() ? target.try_get<WorldTransform2D>() : nullptr;
  const std::optional<VisualArea> area = world != nullptr ? visualArea(target, &renderer) : std::nullopt;
  if (!area || !invertible(view * world->matrix)) {
    target_ = {};
    return;
  }
  target_ = target;
  area_ = *area;
  view_ = view;
  world_ = view * world->matrix;
  handleArea_ = widened(area_, world_);
  const glm::vec2 sides = sidesOnScreen(area_, world_);
  pivotCovers_ = std::min(sides.x, sides.y) < kPivotSpan;
  rules_ = handleRules(target, appRoot);
  if (!rules_.move) {
    pivot_ = glm::vec2{0.0F};  // turned about its origin: layout owns its position
    pivotFor_ = target;
  } else if (pivotFor_ != target) {
    pivot_ = area_.center;  // a new selection: its center
    pivotFor_ = target;
  }
  const Affine2DParts parts = decomposeAffine2D(world_);
  frame_.set<Transform2D>({.position = parts.translation, .rotation = parts.rotation, .scale = parts.scale});
  const float onScreen = std::max(std::sqrt(std::abs(parts.scale.x * parts.scale.y)), 1.0e-3F);
  border_.set<Transform2D>({.position = area_.center - (area_.size * 0.5F)});
  border_.set<BorderVisual>(
      {.size = area_.size, .width = 1.5F / onScreen, .color = kOutline, .cornerRadii = area_.radii});

  // The handles are as large on screen however the target is scaled, turned with it.
  for (std::size_t i = 0; i < sizes_.size(); ++i) {
    sizes_[i].set<Transform2D>({.position = transformPoint(world_, pointOn(handleArea_, kFractions[i])),
                                .rotation = parts.rotation});
    setShown(sizes_[i], rules_.turn);
    // Hollow where a drag would resize nothing (its axes fit or grow).
    const glm::bvec2 along{kFractions[i].x != 0.5F, kFractions[i].y != 0.5F};
    const bool resizes = (along.x && rules_.resizable.x) || (along.y && rules_.resizable.y);
    const glm::vec4 fill = rules_.resize && !resizes ? kHollowFill : kHandleFill;
    if (sizes_[i].get<BoxVisual>().color != fill) {
      sizes_[i].ensure<BoxVisual>().color = fill;
      sizes_[i].modified<BoxVisual>();
    }
  }
  // The rotate handle above the middle of the top edge, as "up" is drawn on screen.
  const glm::vec2 top = transformPoint(world_, pointOn(handleArea_, {0.5F, 0.0F}));
  const glm::vec2 down = transformPoint(world_, pointOn(handleArea_, {0.5F, 1.0F})) - top;
  const glm::vec2 up = glm::length(down) > 1.0e-4F ? -glm::normalize(down) : turn({0.0F, -1.0F}, parts.rotation);
  const float upAngle = std::atan2(up.y, up.x) + (std::numbers::pi_v<float> * 0.5F);
  rotate_.set<Transform2D>({.position = top + (up * kRotateDistance), .rotation = upAngle});
  stem_.set<Transform2D>({.position = top + (up * (kRotateDistance * 0.5F)), .rotation = upAngle});
  setShown(rotate_, rules_.turn);
  setShown(stem_, rules_.turn);
  pivotDot_.set<Transform2D>({.position = transformPoint(world_, pivot_)});
  setShown(pivotDot_, rules_.turn);
  updateWorldTransforms(root_);
}

void SelectionOverlay::draw(IRenderer& renderer) const {
  if (target_.is_alive()) {
    submitDrawables(root_, renderer);
  }
}

void SelectionOverlay::draw(IRenderer& renderer, const ClipRect& clip, const EffectiveDrawOrder& order) const {
  if (target_.is_alive()) {
    drawSubtree(root_, renderer, {.clip = clip, .order = order});
  }
}

Handle SelectionOverlay::hit(glm::vec2 point) const {
  if (!target_.is_alive()) {
    return Handle::None;
  }
  if (within(rotate_, point, kHandleReach)) {
    return Handle::Rotate;
  }
  if (rules_.move && !pivotCovers_ && within(pivotDot_, point, kPivotReach)) {  // only a free target's pivot moves
    return Handle::Pivot;
  }
  // Corners before edge middles, and of each the nearest: on a small entity they overlap.
  for (const auto& handles : {std::array{Handle::TopLeft, Handle::TopRight, Handle::BottomRight, Handle::BottomLeft},
                              std::array{Handle::Top, Handle::Right, Handle::Bottom, Handle::Left}}) {
    Handle nearest = Handle::None;
    float least = 0.0F;
    for (const Handle handle : handles) {
      const flecs::entity shown = sizes_.at(sizeIndex(handle));
      const float distance = glm::distance(shown.get<Transform2D>().position, point);
      if (within(shown, point, kHandleReach) && (nearest == Handle::None || distance < least)) {
        nearest = handle;
        least = distance;
      }
    }
    if (nearest != Handle::None) {
      return nearest;
    }
  }
  if (rules_.move) {
    const glm::vec2 local = transformPoint(glm::inverse(world_), point);
    const glm::vec2 offset = glm::abs(local - area_.center);
    if (offset.x <= area_.size.x * 0.5F && offset.y <= area_.size.y * 0.5F) {
      return Handle::Move;
    }
  }
  return Handle::None;
}

PointerShape SelectionOverlay::pointerShape(Handle handle, bool scales) const {
  if (handle == Handle::Move || handle == Handle::Pivot) {
    return PointerShape::Move;
  }
  if (handle == Handle::Rotate) {
    return PointerShape::Crosshair;  // no system has a shape for turning
  }
  if (!isSizeHandle(handle)) {
    return PointerShape::Arrow;
  }
  const glm::vec2 fraction = fractionOf(handle);
  glm::bvec2 along{fraction.x != 0.5F, fraction.y != 0.5F};
  if (rules_.resize && !scales) {
    along = {along.x && rules_.resizable.x, along.y && rules_.resizable.y};
  }
  if (!along.x && !along.y) {
    return PointerShape::NotAllowed;  // drawn hollow
  }
  const PointerShape shape = !along.y                   ? PointerShape::ResizeHorizontal
                             : !along.x                 ? PointerShape::ResizeVertical
                             : fraction.x == fraction.y ? PointerShape::ResizeDownRight
                                                        : PointerShape::ResizeDownLeft;
  // Turned and mirrored as the target is, but not stretched: a corner stays a corner.
  glm::mat3 axes{1.0F};
  for (int axis = 0; axis < 2; ++axis) {
    const glm::vec2 side{world_[axis]};
    axes[axis] = glm::vec3{side / glm::length(side), 0.0F};  // invertible (show()): no length is 0
  }
  return detail::turnedShape(shape, axes);
}

std::optional<glm::vec2> SelectionOverlay::position(Handle handle) const {
  if (!target_.is_alive()) {
    return std::nullopt;
  }
  if (handle == Handle::Move) {
    return rules_.move ? std::optional{transformPoint(world_, area_.center)} : std::nullopt;
  }
  if (!rules_.turn) {
    return std::nullopt;
  }
  if (handle == Handle::Rotate) {
    return rotate_.get<Transform2D>().position;
  }
  if (handle == Handle::Pivot) {
    return pivotDot_.get<Transform2D>().position;
  }
  if (isSizeHandle(handle)) {
    return sizes_.at(sizeIndex(handle)).get<Transform2D>().position;
  }
  return std::nullopt;
}

HandleDrag::HandleDrag(SelectionOverlay& overlay, Handle handle, glm::vec2 point, KeyModifiers modifiers,
                       flecs::entity instead)
    : overlay_(&overlay), entity_(overlay.target()), instead_(instead), handle_(handle), start_(point), point_(point), area_(overlay.area()) {
  const HandleRules rules = overlay.rules();
  free_ = rules.move;
  if (handle == Handle::Move) {
    mode_ = Mode::Move;
  } else if (handle == Handle::Rotate) {
    mode_ = Mode::Turn;
  } else if (handle == Handle::Pivot) {
    mode_ = Mode::Pivot;
  } else {
    // An entity with a layout size resizes (the values of its LayoutItem's fixed and
    // percent rules, an image's own size), and so does an image without one; anything else
    // scales; Alt scales always.
    mode_ = rules.resize && !modifiers.alt ? Mode::Resize : Mode::Scale;
    resizable_ = rules.resizable;
    imageAxes_ = rules.image;
    beside_ = pointOn(overlay.handleArea(), fractionOf(handle)) - pointOn(area_, fractionOf(handle));
  }
  transform_ = entity_.get<Transform2D>();
  world_ = overlay.view() * entity_.get<WorldTransform2D>().matrix;
  const glm::mat3 local = affine2D(transform_.position, transform_.rotation, transform_.scale);
  parent_ = invertible(local) ? world_ * glm::inverse(local) : glm::mat3{1.0F};
  if (const LayoutRect* rect = entity_.try_get<LayoutRect>(); rect != nullptr) {
    rectSize_ = rect->size;
  } else if (const ImageVisual* image = entity_.try_get<ImageVisual>(); image != nullptr) {
    rectSize_ = image->size;
    rectOrigin_ = image->pivot;
  }
  pivot_ = overlay.pivot();
  if (mode_ == Mode::Turn && invertible(parent_)) {
    const glm::vec2 at = transformPoint(glm::inverse(parent_), point) - pivotInParent();
    lastAngle_ = std::atan2(at.y, at.x);
  }
  transformBefore_ = readField<Transform2D>(entity_, "");
  if (const LayoutItem* item = entity_.try_get<LayoutItem>(); mode_ == Mode::Resize && item != nullptr) {
    item_ = *item;
    layoutBefore_ = readField<LayoutItem>(entity_, "");
  }
  if (const ImageVisual* image = entity_.try_get<ImageVisual>(); mode_ == Mode::Resize && image != nullptr) {
    imageSize_ = image->size;
    imageBefore_ = readField<ImageVisual>(entity_, "size");
  }
  if (ofTemplate()) {
    const auto keep = [this](flecs::entity component, const char* field) {
      if (std::optional<std::string> json = readField(instead_, component, field)) {
        templateFields_.push_back({.component = component, .name = field, .before = *json, .written = *json});
      }
    };
    const flecs::world world = entity_.world();
    for (const char* field : {"position", "rotation", "scale"}) {
      keep(world.component<Transform2D>(), field);
    }
    if (mode_ == Mode::Resize) {
      keep(world.component<LayoutItem>(), "width");
      keep(world.component<LayoutItem>(), "height");
      keep(world.component<ImageVisual>(), "size");
    }
  }
  started_ = mode_ != Mode::Move;
}

void HandleDrag::update(glm::vec2 point, KeyModifiers modifiers) {
  if (ofTemplate() && point == start_ && point_ == start_) {
    return;  // only pressed so far: rounding is no change of a template
  }
  point_ = point;
  if (!entity_.is_alive() || !invertible(world_) || !invertible(parent_)) {
    return;
  }
  if (!started_) {
    if (glm::distance(point, start_) < kMoveThreshold) {
      return;
    }
    started_ = true;
  }
  switch (mode_) {
    case Mode::Move: move(point); break;
    case Mode::Pivot: movePivot(point); break;
    case Mode::Turn: turnTo(point, modifiers.shift); break;
    case Mode::Scale: scaleTo(point, modifiers.shift); break;
    case Mode::Resize: resizeTo(point, modifiers.shift); break;
  }
}

void HandleDrag::move(glm::vec2 point) {
  const glm::mat3 toParent = glm::inverse(parent_);
  Transform2D next = transform_;
  next.position += transformPoint(toParent, point) - transformPoint(toParent, start_);
  writeTransform(next);
}

// Where the pointer is, in the entity's own coordinates; near a handle or the center (on
// screen), there.
void HandleDrag::movePivot(glm::vec2 point) const {
  glm::vec2 local = transformPoint(glm::inverse(world_), point);
  float nearest = kPivotSnap;
  for (const glm::vec2 fraction : {kFractions[0], kFractions[1], kFractions[2], kFractions[3], kFractions[4],
                                   kFractions[5], kFractions[6], kFractions[7], glm::vec2{0.5F}}) {
    const glm::vec2 candidate = pointOn(area_, fraction);
    const float distance = glm::distance(transformPoint(world_, candidate), point);
    if (distance <= nearest) {
      nearest = distance;
      local = candidate;
    }
  }
  overlay_->setPivot(local);
}

// The pointer's angle about the pivot in the parent's coordinates, followed continuously so
// that it can go round more than once. The pivot stays where it is:
// position = pivot - R * (S * pivot').
void HandleDrag::turnTo(glm::vec2 point, bool inSteps) {
  const glm::vec2 center = pivotInParent();
  const glm::vec2 at = transformPoint(glm::inverse(parent_), point) - center;
  if (glm::length(at) > 1.0e-3F) {
    const float angle = std::atan2(at.y, at.x);
    turned_ += wrapAngle(angle - lastAngle_);
    lastAngle_ = angle;
  }
  Transform2D next = transform_;
  next.rotation = transform_.rotation + turned_;
  if (inSteps) {
    next.rotation = std::round(next.rotation / kTurnStep) * kTurnStep;
  }
  if (free_) {
    next.position = center - turn(transform_.scale * pivot_, next.rotation);
  }
  writeTransform(next);
}

// Scale and resize keep the opposite handle, the anchor, where it is in the parent:
// position = anchor - R * (S * anchor'). `before` and `after`: the anchor in the entity's
// own coordinates.
glm::vec2 HandleDrag::keepingAnchor(glm::vec2 before, glm::vec2 after, glm::vec2 scale) const {
  const glm::vec2 anchorInParent = transform_.position + turn(transform_.scale * before, transform_.rotation);
  return anchorInParent - turn(scale * after, transform_.rotation);
}

void HandleDrag::scaleTo(glm::vec2 point, bool proportional) {
  const glm::vec2 fraction = fractionOf(handle_);
  const glm::bvec2 along{fraction.x != 0.5F, fraction.y != 0.5F};  // the axes the handle changes
  const glm::vec2 anchor = pointOn(area_, glm::vec2{1.0F} - fraction);
  const glm::vec2 span = pointOn(area_, fraction) - anchor;
  // Where the dragged handle should come to lie, in the entity's coordinates at the start.
  const glm::vec2 reach = transformPoint(glm::inverse(world_), point) - beside_ - anchor;
  glm::vec2 factor{1.0F};
  for (int axis = 0; axis < 2; ++axis) {
    if (along[axis] && std::abs(span[axis]) > 1.0e-4F) {
      factor[axis] = reach[axis] / span[axis];
    }
  }
  if (proportional) {  // the same factor both ways
    factor = glm::vec2{along.x && along.y ? glm::dot(reach, span) / glm::dot(span, span)
                       : along.x          ? factor.x
                                          : factor.y};
  }
  Transform2D next = transform_;
  next.scale = transform_.scale * glm::max(factor, glm::vec2{kSmallestFactor});
  if (free_) {
    next.position = keepingAnchor(anchor, anchor, next.scale);
  }
  writeTransform(next);
}

// The LayoutRect (an image without one: the image) grows by how far the pointer went along
// the handle's axes that are `resizable_`; the others stay as they are.
void HandleDrag::resizeTo(glm::vec2 point, bool proportional) {
  const glm::vec2 fraction = fractionOf(handle_);
  const glm::vec2 anchorFraction = glm::vec2{1.0F} - fraction;
  const glm::bvec2 along{fraction.x != 0.5F, fraction.y != 0.5F};  // the axes the handle changes
  const glm::bvec2 changes{along.x && resizable_.x, along.y && resizable_.y};
  if (!changes.x && !changes.y) {
    return;
  }
  const glm::mat3 toLocal = glm::inverse(world_);
  const glm::vec2 local = transformPoint(toLocal, point);
  glm::vec2 size = rectSize_;
  glm::bvec2 written = changes;
  if (proportional && resizable_.x && resizable_.y && rectSize_.x > 0.0F && rectSize_.y > 0.0F) {
    // The proportions stay: one factor for both axes, from how far the dragged handle went
    // from its anchor (a corner: along the diagonal; an edge: along its axis, the other axis
    // growing from its middle).
    const glm::vec2 anchor = (anchorFraction - rectOrigin_) * rectSize_;
    const glm::vec2 span = (fraction - anchorFraction) * rectSize_;
    const glm::vec2 reach = local - beside_ - anchor;
    const float factor = along.x && along.y ? glm::dot(reach, span) / glm::dot(span, span)
                         : along.x          ? reach.x / span.x
                                            : reach.y / span.y;
    size = glm::max(glm::round(rectSize_ * factor), glm::vec2{0.0F});
    written = glm::bvec2{true, true};
  } else {
    const glm::vec2 moved = local - transformPoint(toLocal, start_);
    for (int axis = 0; axis < 2; ++axis) {
      if (changes[axis]) {
        const float sign = fraction[axis] > 0.5F ? 1.0F : -1.0F;
        size[axis] = std::max(std::round(rectSize_[axis] + (sign * moved[axis])), 0.0F);
      }
    }
  }
  for (int axis = 0; axis < 2; ++axis) {
    if (written[axis] && imageAxes_[axis]) {
      size[axis] = std::max(size[axis], 1.0F);  // 0 x 0 would mean the image's pixel size
    }
  }
  if (imageSize_) {
    writeImageSize(size, written);
  }
  writeSize(size, {written.x && !imageAxes_.x, written.y && !imageAxes_.y});
  if (free_) {
    Transform2D next = transform_;
    next.position = keepingAnchor((anchorFraction - rectOrigin_) * rectSize_, (anchorFraction - rectOrigin_) * size,
                                  transform_.scale);
    writeTransform(next);
  }
}

glm::vec2 HandleDrag::pivotInParent() const {
  return transform_.position + turn(transform_.scale * pivot_, transform_.rotation);
}

void HandleDrag::passOn(flecs::entity component, const char* field, std::string json, bool atStart) {
  const auto at = std::ranges::find_if(
      templateFields_, [&](const TemplateField& f) { return f.component == component && f.name == field; });
  if (at == templateFields_.end()) {
    return;  // the template's entity has none (a widget gave it to the instance)
  }
  std::string wanted = atStart ? at->before : std::move(json);
  if (wanted != at->written && writeField(instead_, component, field, wanted)) {
    at->written = std::move(wanted);
  }
}

void HandleDrag::writeTransform(const Transform2D& transform) {
  if (ofTemplate()) {
    const flecs::entity component = entity_.world().component<Transform2D>();
    if (free_) {  // else layout's
      passOn(component, "position", vec2Json(transform.position), transform.position == transform_.position);
    }
    passOn(component, "rotation", detail::numberJson(transform.rotation), transform.rotation == transform_.rotation);
    passOn(component, "scale", vec2Json(transform.scale), transform.scale == transform_.scale);
    return;
  }
  const std::string json = R"({"position":)" + vec2Json(transform.position) + R"(, "rotation":)" +
                           detail::numberJson(transform.rotation) + R"(, "scale":)" + vec2Json(transform.scale) + "}";
  writeField<Transform2D>(entity_, "", json);
}

void HandleDrag::writeImageSize(glm::vec2 size, glm::bvec2 axes) {
  // Where a LayoutItem rule decides, layout still makes the image no smaller than its own
  // size: that gives way when the rule gets below it.
  glm::vec2 image = *imageSize_;
  for (int axis = 0; axis < 2; ++axis) {
    if (axes[axis]) {
      image[axis] = imageAxes_[axis] ? size[axis] : std::max(std::min(image[axis], size[axis]), 1.0F);
    }
  }
  if (ofTemplate()) {
    passOn(entity_.world().component<ImageVisual>(), "size", vec2Json(image), image == *imageSize_);
  } else if (image != entity_.get<ImageVisual>().size) {
    writeField<ImageVisual>(entity_, "size", vec2Json(image));
  }
}

void HandleDrag::writeSize(glm::vec2 size, glm::bvec2 axes) {
  if (!axes.x && !axes.y) {
    return;
  }
  // A rule keeps its kind: fixed gets the new pixels, percent the share that gives the new
  // size (scaled from the size it gave at the start).
  const auto value = [&](const SizeRule& rule, int axis) {
    if (rule.kind == SizeRule::Kind::Percent) {
      return rectSize_[axis] > 0.0F ? rule.value * size[axis] / rectSize_[axis] : rule.value;
    }
    return size[axis];
  };
  if (ofTemplate()) {
    const flecs::entity component = entity_.world().component<LayoutItem>();
    if (axes.x) {
      passOn(component, "width", ruleJson(item_.width, value(item_.width, 0)), size.x == rectSize_.x);
    }
    if (axes.y) {
      passOn(component, "height", ruleJson(item_.height, value(item_.height, 1)), size.y == rectSize_.y);
    }
    return;
  }
  std::string json = "{";
  if (axes.x) {
    json += R"("width":)" + ruleJson(item_.width, value(item_.width, 0));
  }
  if (axes.y) {
    json += std::string{json.size() > 1 ? ", " : ""} + R"("height":)" + ruleJson(item_.height, value(item_.height, 1));
  }
  writeField<LayoutItem>(entity_, "", json + "}");
}

void HandleDrag::cancel() {
  for (TemplateField& field : templateFields_) {
    passOn(field.component, field.name.c_str(), {}, true);
  }
  if (!entity_.is_alive()) {
    return;
  }
  if (mode_ == Mode::Pivot) {
    overlay_->setPivot(pivot_);
    return;
  }
  if (!started_ || ofTemplate()) {
    return;
  }
  if (entity_.has<Transform2D>()) {
    entity_.set<Transform2D>(transform_);
  }
  if (layoutBefore_ && entity_.has<LayoutItem>()) {
    entity_.set<LayoutItem>(item_);
  }
  if (imageSize_ && entity_.has<ImageVisual>()) {
    entity_.ensure<ImageVisual>().size = *imageSize_;
    entity_.modified<ImageVisual>();
  }
}

std::string HandleDrag::readout() const {
  if (!started_ || !entity_.is_alive()) {
    return {};
  }
  const Transform2D& now = entity_.get<Transform2D>();
  switch (mode_) {
    case Mode::Pivot: return {};
    case Mode::Move: return shortNumber(now.position.x) + ", " + shortNumber(now.position.y);
    case Mode::Turn:
      return shortNumber(std::remainder(now.rotation * 180.0F / std::numbers::pi_v<float>, 360.0F)) + "\xC2\xB0";
    case Mode::Scale: {
      const std::string x = shortNumber(now.scale.x * 100.0F) + "%";
      const std::string y = shortNumber(now.scale.y * 100.0F) + "%";
      return x == y ? x : x + " \xC3\x97 " + y;
    }
    case Mode::Resize: {
      const LayoutRect* rect = entity_.try_get<LayoutRect>();
      const ImageVisual* image = entity_.try_get<ImageVisual>();
      if (rect == nullptr && image == nullptr) {
        return {};
      }
      const glm::vec2 size = rect != nullptr ? rect->size : image->size;
      return shortNumber(size.x) + " \xC3\x97 " + shortNumber(size.y);
    }
  }
  return {};
}

bool HandleDrag::finish(UndoStack& history) {
  // A template keeps its changes, also when its preview is gone.
  const flecs::entity named = entity_.is_alive() ? entity_ : instead_;
  if (!started_ || !named.is_valid() || !named.is_alive()) {
    return started_;
  }
  if (mode_ == Mode::Pivot) {
    return true;  // the Inspector's own state, not a change of the entity
  }
  const char* verb = mode_ == Mode::Move ? "Move" : mode_ == Mode::Turn ? "Turn" : mode_ == Mode::Scale ? "Scale" : "Resize";
  const std::string label = std::string{verb} + " " + entityShortLabel(named);
  history.beginGroup(label);
  if (ofTemplate()) {
    for (const TemplateField& field : templateFields_) {
      const std::optional<std::string> after = readField(instead_, field.component, field.name);
      if (after && *after != field.before) {
        history.push(label, std::make_unique<FieldChange>(instead_, field.component, field.name, field.before, *after));
      }
    }
    history.endGroup();
    return true;
  }
  const flecs::world world = entity_.world();
  const auto record = [&](flecs::entity component, const std::optional<std::string>& before, const char* field = "") {
    const std::optional<std::string> after = readField(entity_, component, field);
    if (before && after && *before != *after) {
      history.push(label, std::make_unique<FieldChange>(entity_, component, field, *before, *after));
    }
  };
  record(world.component<Transform2D>(), transformBefore_);
  if (layoutBefore_) {
    record(world.component<LayoutItem>(), layoutBefore_);
  }
  if (imageBefore_) {
    record(world.component<ImageVisual>(), imageBefore_, "size");
  }
  history.endGroup();
  return true;
}

bool nudge(UndoStack& history, flecs::entity entity, flecs::entity shown, glm::vec2 by) {
  if (!entity.is_alive() || !entity.has<Transform2D>() || !shown.is_alive() || !shown.has<Transform2D>()) {
    return false;
  }
  const WorldTransform2D* world = shown.try_get<WorldTransform2D>();
  const Transform2D& own = shown.get<Transform2D>();
  const glm::mat3 local = affine2D(own.position, own.rotation, own.scale);
  if (world == nullptr || !invertible(world->matrix) || !invertible(local)) {
    return false;
  }
  const glm::mat2 parent{world->matrix * glm::inverse(local)};
  const glm::vec2 position = entity.get<Transform2D>().position + (glm::inverse(parent) * by);
  return writeField<Transform2D>(history, "Move " + entityShortLabel(entity), entity, "position", vec2Json(position), true);
}

}  // namespace plum::dev
