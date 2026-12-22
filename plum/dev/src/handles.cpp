// The Inspector's selection overlay and handle drags (handles.hpp).
#include "handles.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <numbers>
#include <utility>

#include "plum/ecs/layout.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/undo.hpp"
#include "plum/render/affine2d.hpp"
#include "entity_tree.hpp"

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
constexpr float kPivotReach = 5.0F;      // smaller: it lies on the move area
constexpr float kPivotSnap = 6.0F;       // pixels: a dragged pivot snaps to a handle or the center
constexpr float kTurnStep = std::numbers::pi_v<float> / 12.0F;  // Shift: 15 degrees
constexpr float kSmallestFactor = 0.01F;
// Drawn in front of the application (the dev layer) and of the hover outline's box, behind
// its label (select_mode.cpp).
constexpr float kZ = 4.0F;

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

std::string number(float value) {
  char text[32];
  std::snprintf(text, sizeof text, "%.9g", static_cast<double>(value));
  return text;
}

std::string vec2Json(glm::vec2 v) { return R"({"x":)" + number(v.x) + R"(, "y":)" + number(v.y) + "}"; }

// A size rule of the same kind with another value (only fixed and percent rules are resized).
std::string ruleJson(const SizeRule& rule, float value) {
  const char* kind = rule.kind == SizeRule::Kind::Percent ? "Percent" : "Fixed";
  return std::string{R"({"kind":")"} + kind + R"(", "value":)" + number(value) + "}";
}

[[nodiscard]] bool isSize(const SizeRule& rule) {
  return rule.kind == SizeRule::Kind::Fixed || rule.kind == SizeRule::Kind::Percent;
}

}  // namespace

HandleRules handleRules(flecs::entity entity, flecs::entity appRoot) {
  if (!entity.is_alive() || entity == appRoot || entity.has<NativeWindow>() || !entity.has<Transform2D>()) {
    return {};
  }
  const flecs::entity parent = entity.parent();
  const bool laidOut = parent.is_valid() && parent.has<LayoutContainer>() && isLayoutItem(entity);
  HandleRules rules{.move = !laidOut, .turn = true, .resize = entity.has<LayoutRect>()};
  if (const LayoutItem* item = entity.try_get<LayoutItem>(); rules.resize && item != nullptr) {
    rules.resizable = {isSize(item->width), isSize(item->height)};
  }
  return rules;
}

SelectionOverlay::SelectionOverlay(flecs::world& world) {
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
    sizes_[i].set<Transform2D>({.position = transformPoint(world_, pointOn(area_, kFractions[i])),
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
  const glm::vec2 top = transformPoint(world_, pointOn(area_, {0.5F, 0.0F}));
  const glm::vec2 down = transformPoint(world_, pointOn(area_, {0.5F, 1.0F})) - top;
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
  if (rules_.move && within(pivotDot_, point, kPivotReach)) {  // only a free target's pivot moves
    return Handle::Pivot;
  }
  // Corners before edge middles: on a small entity they come close.
  for (const Handle handle : {Handle::TopLeft, Handle::TopRight, Handle::BottomRight, Handle::BottomLeft, Handle::Top,
                              Handle::Right, Handle::Bottom, Handle::Left}) {
    if (within(sizes_.at(sizeIndex(handle)), point, kHandleReach)) {
      return handle;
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

HandleDrag::HandleDrag(SelectionOverlay& overlay, Handle handle, glm::vec2 point, KeyModifiers modifiers)
    : overlay_(&overlay), entity_(overlay.target()), handle_(handle), start_(point), area_(overlay.area()) {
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
    // percent rules), anything else scales; Alt scales always.
    mode_ = rules.resize && !modifiers.alt ? Mode::Resize : Mode::Scale;
    resizable_ = rules.resizable;
  }
  transform_ = entity_.get<Transform2D>();
  world_ = overlay.view() * entity_.get<WorldTransform2D>().matrix;
  const glm::mat3 local = affine2D(transform_.position, transform_.rotation, transform_.scale);
  parent_ = invertible(local) ? world_ * glm::inverse(local) : glm::mat3{1.0F};
  if (const LayoutRect* rect = entity_.try_get<LayoutRect>(); rect != nullptr) {
    rectSize_ = rect->size;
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
  for (const flecs::entity component :
       {flecs::entity{entity_.world().component<Transform2D>()}, flecs::entity{entity_.world().component<LayoutItem>()}}) {
    for (const FieldInfo& field : fieldsOf(component)) {
      if (std::optional<std::string> json = readField(entity_, component, field.name)) {
        fieldsBefore_.push_back({.component = component, .name = field.name, .json = std::move(*json)});
      }
    }
  }
  started_ = mode_ != Mode::Move;
}

void HandleDrag::update(glm::vec2 point, KeyModifiers modifiers) {
  if (!entity_.is_alive() || !invertible(world_) || !invertible(parent_)) {
    return;
  }
  if (!started_) {
    if (glm::distance(point, start_) < kMoveThreshold) {
      return;
    }
    started_ = true;
  }
  const glm::mat3 toParent = glm::inverse(parent_);
  Transform2D next = transform_;
  switch (mode_) {
    case Mode::Move: {
      next.position += transformPoint(toParent, point) - transformPoint(toParent, start_);
      writeTransform(next);
      return;
    }
    case Mode::Pivot: {
      // Where the pointer is, in the entity's own coordinates; near a handle or the
      // center (on screen), there.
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
      return;
    }
    case Mode::Turn: {
      // The pointer's angle about the pivot in the parent's coordinates, followed
      // continuously so that it can go round more than once. The pivot stays where it is:
      // position = pivot - R * (S * pivot').
      const glm::vec2 center = pivotInParent();
      const glm::vec2 at = transformPoint(toParent, point) - center;
      if (glm::length(at) > 1.0e-3F) {
        const float angle = std::atan2(at.y, at.x);
        turned_ += wrapAngle(angle - lastAngle_);
        lastAngle_ = angle;
      }
      next.rotation = transform_.rotation + turned_;
      if (modifiers.shift) {
        next.rotation = std::round(next.rotation / kTurnStep) * kTurnStep;
      }
      if (free_) {
        next.position = center - turn(transform_.scale * pivot_, next.rotation);
      }
      writeTransform(next);
      return;
    }
    case Mode::Scale:
    case Mode::Resize:
      break;
  }
  // Scale and resize keep the opposite handle where it is: in the entity's coordinates at
  // the start, the pointer `q` is where the dragged handle should come to lie.
  const glm::vec2 fraction = fractionOf(handle_);
  const glm::vec2 anchorFraction = glm::vec2{1.0F} - fraction;
  const glm::bvec2 along{fraction.x != 0.5F, fraction.y != 0.5F};  // the axes the handle changes
  const glm::mat3 toLocal = glm::inverse(world_);
  const glm::vec2 q = transformPoint(toLocal, point);
  const glm::vec2 pivotInParent = transform_.position;
  const auto keepAnchor = [&](glm::vec2 anchorBefore, glm::vec2 anchorAfter, glm::vec2 scale) {
    // The anchor's place in the parent stays: position = anchor - R * (S * anchor').
    const glm::vec2 anchorInParent = pivotInParent + turn(transform_.scale * anchorBefore, transform_.rotation);
    next.position = anchorInParent - turn(scale * anchorAfter, transform_.rotation);
  };

  if (mode_ == Mode::Scale) {
    const glm::vec2 anchor = pointOn(area_, anchorFraction);
    const glm::vec2 handle = pointOn(area_, fraction);
    const glm::vec2 span = handle - anchor;
    glm::vec2 factor{1.0F};
    for (int axis = 0; axis < 2; ++axis) {
      if (along[axis] && std::abs(span[axis]) > 1.0e-4F) {
        factor[axis] = (q[axis] - anchor[axis]) / span[axis];
      }
    }
    if (modifiers.shift) {  // the same factor both ways
      const float uniform = along.x && along.y ? glm::dot(q - anchor, span) / glm::dot(span, span)
                            : along.x          ? factor.x
                                               : factor.y;
      factor = glm::vec2{uniform};
    }
    factor = glm::max(factor, glm::vec2{kSmallestFactor});
    next.scale = transform_.scale * factor;
    if (free_) {
      keepAnchor(anchor, anchor, next.scale);
    }
    writeTransform(next);
    return;
  }

  // Resize: the LayoutRect grows by how far the pointer went along the handle's axes whose
  // rule is a size; fit and grow axes stay as they are.
  const glm::bvec2 changes{along.x && resizable_.x, along.y && resizable_.y};
  if (!changes.x && !changes.y) {
    return;
  }
  const glm::vec2 moved = q - transformPoint(toLocal, start_);
  glm::vec2 size = rectSize_;
  glm::bvec2 written = changes;
  if (modifiers.shift && resizable_.x && resizable_.y && rectSize_.x > 0.0F && rectSize_.y > 0.0F) {
    // The proportions stay: one factor for both axes, from how far the dragged handle went
    // from its anchor (a corner: along the diagonal; an edge: along its axis, the other axis
    // growing from its middle).
    const glm::vec2 anchor = anchorFraction * rectSize_;
    const glm::vec2 span = (fraction * rectSize_) - anchor;
    const glm::vec2 reach = q - anchor;
    const float factor = along.x && along.y ? glm::dot(reach, span) / glm::dot(span, span)
                         : along.x          ? reach.x / span.x
                                            : reach.y / span.y;
    size = glm::max(glm::round(rectSize_ * factor), glm::vec2{0.0F});
    written = glm::bvec2{true, true};
  } else {
    for (int axis = 0; axis < 2; ++axis) {
      if (changes[axis]) {
        const float sign = fraction[axis] > 0.5F ? 1.0F : -1.0F;
        size[axis] = std::max(std::round(rectSize_[axis] + (sign * moved[axis])), 0.0F);
      }
    }
  }
  writeSize(size, written);
  if (free_) {
    keepAnchor(anchorFraction * rectSize_, anchorFraction * size, transform_.scale);
    writeTransform(next);
  }
}

glm::vec2 HandleDrag::pivotInParent() const {
  return transform_.position + turn(transform_.scale * pivot_, transform_.rotation);
}

void HandleDrag::writeTransform(const Transform2D& transform) const {
  const std::string json = R"({"position":)" + vec2Json(transform.position) + R"(, "rotation":)" +
                           number(transform.rotation) + R"(, "scale":)" + vec2Json(transform.scale) + "}";
  writeField<Transform2D>(entity_, "", json);
}

void HandleDrag::writeSize(glm::vec2 size, glm::bvec2 axes) const {
  // A rule keeps its kind: fixed gets the new pixels, percent the share that gives the new
  // size (scaled from the size it gave at the start).
  const auto value = [&](const SizeRule& rule, int axis) {
    if (rule.kind == SizeRule::Kind::Percent) {
      return rectSize_[axis] > 0.0F ? rule.value * size[axis] / rectSize_[axis] : rule.value;
    }
    return size[axis];
  };
  std::string json = "{";
  if (axes.x) {
    json += R"("width":)" + ruleJson(item_.width, value(item_.width, 0));
  }
  if (axes.y) {
    json += std::string{json.size() > 1 ? ", " : ""} + R"("height":)" + ruleJson(item_.height, value(item_.height, 1));
  }
  writeField<LayoutItem>(entity_, "", json + "}");
}

bool HandleDrag::finish(UndoStack& history, flecs::entity instead) {
  if (!started_ || !entity_.is_alive()) {
    return started_;
  }
  if (mode_ == Mode::Pivot) {
    return true;  // the Inspector's own state, not a change of the entity
  }
  const char* verb = mode_ == Mode::Move ? "Move" : mode_ == Mode::Turn ? "Turn" : mode_ == Mode::Scale ? "Scale" : "Resize";
  const std::string label = std::string{verb} + " " + entityShortLabel(entity_);
  const flecs::world world = entity_.world();
  history.beginGroup(label);
  if (instead.is_valid() && instead.is_alive()) {
    for (const FieldBefore& before : fieldsBefore_) {
      const std::optional<std::string> after = readField(entity_, before.component, before.name);
      if (after && *after != before.json) {
        (void)writeField(entity_, before.component, before.name, before.json);
        (void)writeField(history, label, instead, before.component, before.name, *after);
      }
    }
    history.endGroup();
    return true;
  }
  const auto record = [&](flecs::entity component, const std::optional<std::string>& before) {
    const std::optional<std::string> after = readField(entity_, component, "");
    if (before && after && *before != *after) {
      history.push(label, std::make_unique<FieldChange>(entity_, component, "", *before, *after));
    }
  };
  record(world.component<Transform2D>(), transformBefore_);
  if (layoutBefore_) {
    record(world.component<LayoutItem>(), layoutBefore_);
  }
  history.endGroup();
  return true;
}

}  // namespace plum::dev
