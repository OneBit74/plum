// SPDX-License-Identifier: MPL-2.0
#include "plum/ecs/interaction.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <tuple>
#include <utility>

#include "text_spans.hpp"
#include "plum/core/file.hpp"
#include "plum/core/profiling.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/after_events.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/links.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/text_field.hpp"
#include "ascii.hpp"
#include "clipping.hpp"
#include "entity_tree_walk.hpp"
#include "layout_transition.hpp"
#include "pointer_shape.hpp"
#include "snap.hpp"
#include "stacking.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/render/path.hpp"
#include "plum/text/text_editor.hpp"

namespace plum {
namespace {

struct Candidate {
  flecs::entity entity;
  std::uint8_t layer{};
  std::uint16_t stack{};
  float z{};
  std::uint32_t sequence{};  // depth-first scene order
  bool accepted{};           // what the pick looks for (not just a blocking window)

  [[nodiscard]] bool drawnAfter(const Candidate& other) const {
    return std::tie(layer, stack, z, sequence) > std::tie(other.layer, other.stack, other.z, other.sequence);
  }
};

// A stroke takes the pointer at least this many window pixels across, however thin it is.
constexpr float kStrokeGrabWidth = 6.0F;

// Local-space rectangle an Interactive entity can be hit in: its box, else its image.
// Rounded ones leave their cut-off corners out. Without one its text and path count
// (onText, onPath). `moving`: what is on its way (may be null), for the rectangle that is seen.
using HitArea = VisualArea;
using Moving = const detail::LayoutTransitions*;

std::optional<VisualArea> laidOutArea(flecs::entity entity, Moving moving) {
  const LayoutRect* rect = entity.try_get<LayoutRect>();
  if (rect == nullptr) {
    return std::nullopt;
  }
  const detail::LayoutTransitions::Offset* offset = detail::resizing(moving, entity);
  const glm::vec2 size = offset != nullptr ? offset->seen(rect->size) : rect->size;
  return VisualArea{size * 0.5F, size, cornerRadiiOf(entity)};
}

std::optional<HitArea> hitArea(flecs::entity entity, Moving moving) {
  const BoxVisual* box = entity.try_get<BoxVisual>();
  if (const std::optional<VisualArea> area = laidOutArea(entity, moving)) {
    return area;  // layouted: the whole rectangle
  }
  if (box != nullptr) {
    return HitArea{localCenter(*box), box->size, cornerRadiiOf(entity)};
  }
  if (const ImageVisual* image = entity.try_get<ImageVisual>()) {
    return HitArea{localCenter(*image), image->size, image->cornerRadii};
  }
  return std::nullopt;
}

bool contains(const HitArea& area, const glm::mat3& world, glm::vec2 point) {
  const std::optional<glm::vec2> local = detail::toLocal(world, point);
  if (!local) {
    return false;  // scale 0: no area to hit
  }
  const glm::vec2 offset = *local - area.center;
  const glm::vec2 half = glm::abs(area.size) * 0.5F;
  if (std::abs(offset.x) > half.x || std::abs(offset.y) > half.y) {
    return false;
  }
  if (area.radii == CornerRadii{0.0F}) {
    return true;
  }
  return roundedBoxDistance(offset, half, fitCornerRadii(area.size, area.radii)) <= 0.0F;
}

// The rectangle the entity draws in: its layout's, else its box, image, gradient or border.
std::optional<VisualArea> rectangleOf(flecs::entity entity, Moving moving) {
  if (const std::optional<VisualArea> area = laidOutArea(entity, moving)) {
    return area;
  }
  if (const BoxVisual* box = entity.try_get<BoxVisual>(); box != nullptr && box->size != glm::vec2{0.0F}) {
    return VisualArea{localCenter(*box), box->size, cornerRadiiOf(entity)};
  }
  if (const ImageVisual* image = entity.try_get<ImageVisual>(); image != nullptr && image->size != glm::vec2{0.0F}) {
    return VisualArea{localCenter(*image), image->size, image->cornerRadii};
  }
  // Gradients and borders without a layout: `size` from the origin.
  if (const GradientVisual* gradient = entity.try_get<GradientVisual>(); gradient != nullptr && gradient->size != glm::vec2{0.0F}) {
    return VisualArea{gradient->size * 0.5F, gradient->size, cornerRadiiOf(entity)};
  }
  if (const BorderVisual* border = entity.try_get<BorderVisual>(); border != nullptr && border->size != glm::vec2{0.0F}) {
    return VisualArea{border->size * 0.5F, border->size, cornerRadiiOf(entity)};
  }
  return std::nullopt;
}

// The bounds of the entity's path: its control points, widened by half its stroke.
std::optional<VisualArea> pathArea(flecs::entity entity) {
  const PathVisual* path = entity.try_get<PathVisual>();
  if (path == nullptr || path->path.empty()) {
    return std::nullopt;
  }
  auto [lo, hi] = path->path.controlBounds();
  const float pad = path->stroke ? widestWidth(*path->stroke) * 0.5F : 0.0F;
  lo -= pad;
  hi += pad;
  return VisualArea{(lo + hi) * 0.5F, hi - lo, {}};
}

// Whether the point is on what the entity draws of its path: fill, stroke, the image bent
// along it, the band its chain's images lie in.
bool onPath(flecs::entity entity, const glm::mat3& world, glm::vec2 point) {
  const PathVisual* path = entity.try_get<PathVisual>();
  if (path == nullptr || path->path.empty()) {
    return false;
  }
  const std::optional<glm::vec2> local = detail::toLocal(world, point);
  if (!local) {
    return false;
  }
  if (hitsPath(path->path, path->fill.has_value(), path->stroke ? &*path->stroke : nullptr, *local, kStrokeGrabWidth, world)) {
    return true;
  }
  const PathImageVisual* image = entity.try_get<PathImageVisual>();
  const ChainVisual* chain = entity.try_get<ChainVisual>();
  if (image == nullptr && chain == nullptr) {
    return false;
  }
  const Stroke band{.width = std::max(image != nullptr ? image->width : 0.0F, chain != nullptr ? chain->size.y : 0.0F)};
  return hitsPath(path->path, false, &band, *local, kStrokeGrabWidth, world);
}

// The font of a text or one of its parts: the renderer's where tools pass one, else the handle's.
struct FontOf {
  const IRenderer* renderer;
  std::shared_ptr<SlugFont> operator()(const FontHandle& handle) const {
    return renderer != nullptr ? renderer->font(handle.id()) : handle.font();
  }
};

// A text that is not laid out: the block of its lines, from the baseline of the first (as the
// scene draws it), aligned around the origin. `level`: only if the block is level with this y.
std::optional<VisualArea> textArea(flecs::entity entity, const FontOf& fontOf, std::optional<float> level = {}) {
  const TextVisual* text = entity.try_get<TextVisual>();
  if (text == nullptr || text->text.empty()) {
    return std::nullopt;
  }
  const std::shared_ptr<SlugFont> font = fontOf(text->font);
  if (font == nullptr) {
    return std::nullopt;
  }
  const std::vector<FontRange> fonts = detail::spanFonts(*text, fontOf);
  const FontMetrics m = lineMetrics(*font, fonts);
  const float lineHeight = (m.ascender - m.descender + m.lineGap) * text->size;
  const float top = -m.ascender * text->size;
  const float bottom = (static_cast<float>(std::ranges::count(text->text, '\n')) * lineHeight) - (m.descender * text->size);
  if (level && (*level < top || *level > bottom)) {
    return std::nullopt;  // told without looking at the lines
  }
  float left = std::numeric_limits<float>::max();
  float right = std::numeric_limits<float>::lowest();
  for (const TextLine& line : wrapLines(*font, text->text, text->size, 0.0F, text->features, fonts, text->direction)) {
    const float start = alignedLineStart(text->align, line.rtl, 0.0F, line.width);
    left = std::min(left, start);
    right = std::max(right, start + line.width);
  }
  return VisualArea{.center = {(left + right) * 0.5F, (top + bottom) * 0.5F}, .size = {right - left, bottom - top}, .radii = {}};
}

std::optional<VisualArea> textOrPathArea(flecs::entity entity, const IRenderer* renderer) {
  const std::optional<VisualArea> text = textArea(entity, {renderer});
  return text ? text : pathArea(entity);
}

bool onText(flecs::entity entity, const glm::mat3& world, glm::vec2 point, const IRenderer* renderer) {
  if (!entity.has<TextVisual>()) {
    return false;
  }
  const std::optional<glm::vec2> local = detail::toLocal(world, point);
  const std::optional<VisualArea> area = local ? textArea(entity, {renderer}, local->y) : std::nullopt;
  return area && contains(*area, world, point);
}

bool takesFile(const FileDropTarget& target, const std::filesystem::path& file) {
  if (target.extensions.empty()) {
    return true;
  }
  const std::string name = detail::lowerAscii(pathText(file.filename()));
  return std::ranges::any_of(target.extensions, [&name](const std::string& extension) {
    const std::string end = (extension.starts_with('.') ? "" : ".") + detail::lowerAscii(extension);
    return name.size() > end.size() && name.ends_with(end);  // longer: ".png" is a name without extension
  });
}

// What a pick looks for: Interactive entities, or DropTargets accepting `kind`, or
// FileDropTargets taking `files`, or (for tools) anything drawn.
struct PickFilter {
  bool visuals{false};
  const IRenderer* renderer{nullptr};  // visuals: has the fonts of text that is not laid out
  bool dropTargets{false};
  std::string_view kind{};
  std::span<const std::filesystem::path> files{};  // not empty: FileDropTargets that take any of them
  flecs::entity skip{};  // subtree left out (the dragged entity)
  // Nothing drawn below this (layer, stack) can be hit: the active modal's (see Modal).
  std::optional<std::pair<std::uint8_t, std::uint16_t>> floor{};
  Moving moving{nullptr};  // pickBelow() sets it

  [[nodiscard]] bool accepts(flecs::entity entity) const {
    if (visuals) {
      return true;  // whatever has an area (see pickSubtree)
    }
    if (!files.empty()) {
      const FileDropTarget* target = entity.try_get<FileDropTarget>();
      return target != nullptr && std::ranges::any_of(files, [&](const auto& file) { return takesFile(*target, file); });
    }
    if (!dropTargets) {
      return entity.has<Interactive>();
    }
    const DropTarget* target = entity.try_get<DropTarget>();
    return target != nullptr && (target->accepts.empty() || target->accepts == kind);
  }
};

// What clips say about the point: whether nothing can be hit there, or nothing that slides under
// the pinned items of a scroll container (PinnedArea).
struct ClippedAway {
  bool all{false};
  bool sliding{false};
};

// Whether the point is on the entity: its rectangle, or without one the block of its
// text or its path as drawn.
bool isAt(flecs::entity entity, const glm::mat3& world, glm::vec2 point, const PickFilter& filter) {
  if (const std::optional<VisualArea> area = filter.visuals ? rectangleOf(entity, filter.moving) : hitArea(entity, filter.moving)) {
    return contains(*area, world, point);
  }
  return onText(entity, world, point, filter.renderer) || onPath(entity, world, point);
}

// Mirrors submitDrawables(): same traversal, so sequence numbers match draw order.
void pickSubtree(flecs::entity entity, const glm::mat3& parent, glm::vec2 point,
                 ClippedAway clipped, std::uint32_t& sequence, Candidate& best,
                 bool& found, const PickFilter& filter, detail::StackScope scope) {
  if (entity.has<Hidden>() || (filter.skip.id() != 0 && entity == filter.skip)) {
    return;
  }
  clipped.all = clipped.all || (clipped.sliding && detail::slidesUnder(entity));
  const bool contextRoot = entity.has<StackingContext>();  // nested ones block too
  scope = detail::enterScope(entity, scope);
  const WorldTransform2D* own = entity.try_get<WorldTransform2D>();
  const glm::mat3& world = own != nullptr ? own->matrix : parent;
  const std::uint32_t mySequence = sequence++;

  // A stacking context's own area blocks the pointer for what lies behind it.
  const bool accepted = filter.accepts(entity);
  if ((accepted || contextRoot) && !clipped.all && isAt(entity, world, point, filter)) {
    const EffectiveDrawOrder order = detail::orderIn(entity, scope);
    const Candidate candidate{entity, order.layer, order.stack, order.z, mySequence, accepted};
    const bool belowModal = filter.floor && std::pair{order.layer, order.stack} < *filter.floor;
    if (!belowModal && (!found || candidate.drawnAfter(best))) {
      best = candidate;
      found = true;
    }
  }
  // Inside a scroll container only its visible part can be hit: every container on the way
  // down must contain the point (rounded corners and rotated containers exactly, as drawn).
  if (const std::optional<glm::vec2> clipSize = clipped.all ? std::nullopt : detail::childClipSize(entity, filter.moving)) {
    clipped.all = !detail::containerClip(world, glm::vec2{0.0F}, *clipSize, cornerRadiiOf(entity)).contains(point);
    clipped.sliding = !clipped.all && entity.has<detail::PinnedArea>() &&
                      !detail::containerClip(world, detail::childClipStart(entity, true), *clipSize).contains(point);
  } else if (!clipped.all) {
    clipped.all = detail::notYetShown(filter.moving, entity, world, point);
  }
  entity.children([&](flecs::entity child) {
    pickSubtree(child, world, point, clipped, sequence, best, found, filter, scope);
  });
}

void pickBelow(flecs::entity root, glm::vec2 point, Candidate& best, bool& found, PickFilter filter) {
  filter.moving = detail::runningTransitions(root.world());
  std::uint32_t sequence = 0;
  pickSubtree(root, glm::mat3{1.0F}, point, {}, sequence, best, found, filter, {});
}

bool alive(flecs::entity entity) { return entity.id() != 0 && entity.is_alive(); }

// What the active modal under `root` leaves pickable: what is drawn with it or in front.
PickFilter modalFloor(flecs::entity root, PickFilter filter) {
  const flecs::entity modal = activeModal(root);
  if (modal.is_valid()) {
    const EffectiveDrawOrder order = effectiveDrawOrder(modal);
    filter.floor = std::pair{order.layer, order.stack};
  }
  return filter;
}

glm::mat3 localMatrix(const Transform2D& t) { return affine2D(t.position, t.rotation, t.scale); }

// The limits of a confined drag: `draggable`'s own, narrowed so that the target's shape,
// turned and scaled as it is now, stays inside its parent's rect. Placement, not input,
// so the upright extent of the turned shape is what counts.
Draggable confinedLimits(flecs::entity target, Draggable draggable) {
  const flecs::entity parent = target.parent();
  if (!draggable.confine || parent.id() == 0) {
    return draggable;
  }
  std::optional<glm::vec2> area;
  if (const LayoutRect* rect = parent.try_get<LayoutRect>()) {
    area = rect->size;
  } else if (const ClipsChildren* clips = parent.try_get<ClipsChildren>()) {
    area = clips->size;
  }
  std::optional<HitArea> shape = hitArea(target, nullptr);
  if (!shape) {
    shape = textOrPathArea(target, nullptr);
  }
  if (!area || !shape) {
    return draggable;
  }
  const Transform2D current = target.get<Transform2D>();
  const glm::mat3 turn = affine2D(glm::vec2{0.0F}, current.rotation, current.scale);
  glm::vec2 lo{std::numeric_limits<float>::infinity()};
  glm::vec2 hi{-std::numeric_limits<float>::infinity()};
  const glm::vec2 half = glm::abs(shape->size) * 0.5F;
  for (const glm::vec2 corner : {glm::vec2{-1, -1}, glm::vec2{1, -1}, glm::vec2{1, 1}, glm::vec2{-1, 1}}) {
    const glm::vec2 at{turn * glm::vec3{shape->center + (corner * half), 1.0F}};
    lo = glm::min(lo, at);
    hi = glm::max(hi, at);
  }
  // The position p keeps the shape inside when 0 <= p + lo and p + hi <= area.
  glm::vec2 low = glm::max(draggable.min, -lo);
  glm::vec2 high = glm::min(draggable.max, *area - hi);
  high = glm::max(high, low);  // larger than the parent: its left and top edges stay inside
  draggable.min = low;
  draggable.max = high;
  return draggable;
}

}  // namespace

void registerInteractionComponents(const flecs::world& world) {
  world.component<Interactive>();
  world.component<Hovered>();
  world.component<Pressed>();
  world.component<StateFrom>();
  world.component<Click>();
  world.component<Draggable>().add(flecs::With, world.component<Interactive>());
  world.component<Dragging>();
  world.component<DragStart>();
  world.component<DragMove>();
  world.component<DragEnd>();
  world.component<BeingDragged>();
  world.component<DropTarget>();
  world.component<FileDropTarget>();
  world.component<FilesDropped>();
  world.component<DropHovered>();
  world.component<DragEnter>();
  world.component<DragLeave>();
  world.component<Drop>();
  world.component<SnapPoint>().add(flecs::With, world.component<Transform2D>());
  world.component<SnapAnchor>();
  if (!world.lookup("WarnForeignSnapAnchor").is_valid()) {
    warnAboutForeignSnapAnchors(world);
  }
  world.component<SnapHovered>();
  world.component<SnappedTo>().add(flecs::Exclusive);
  world.component<CarriedByDrag>();
  world.component<SnapEnter>();
  world.component<SnapLeave>();
  world.component<Snapped>();
  world.component<Unsnapped>();
  world.component<PointerCursor>();
  world.component<TracksPointer>();
  world.component<PointerHeld>();
  world.component<TakesWheel>();
  world.component<WheelTurned>();
  world.component<UserAction>();
  world.component<MiddleClick>();
  world.component<ContextRequested>();
  registerModalComponents(world);
  world.component<AfterEventsQueue>();
  if (!world.has<AfterEventsQueue>()) {
    world.set<AfterEventsQueue>({});
  }
  world.component<PointerPosition>();
  if (!world.has<PointerPosition>()) {
    world.set<PointerPosition>({});  // present from the start: writing it is never structural
  }
}

PointerShape detail::turnedShape(PointerShape shape, const glm::mat3& world) {
  glm::vec2 along{0.0F};
  switch (shape) {
    case PointerShape::ResizeHorizontal:
      along = {1.0F, 0.0F};
      break;
    case PointerShape::ResizeDownRight:
      along = {1.0F, 1.0F};
      break;
    case PointerShape::ResizeVertical:
      along = {0.0F, 1.0F};
      break;
    case PointerShape::ResizeDownLeft:
      along = {-1.0F, 1.0F};
      break;
    default:
      return shape;
  }
  along = glm::mat2{world} * along;
  if (along == glm::vec2{0.0F}) {
    return shape;  // scaled to nothing
  }
  constexpr std::array kByEighths{PointerShape::ResizeHorizontal, PointerShape::ResizeDownRight,
                                  PointerShape::ResizeVertical, PointerShape::ResizeDownLeft};
  const int eighths = static_cast<int>(std::lround(std::atan2(along.y, along.x) / (std::numbers::pi_v<float> / 4.0F)));
  return kByEighths.at(static_cast<std::size_t>((eighths + 8) % 4));  // both ends of a line are one direction
}

PointerShape pointerShapeOf(flecs::entity entity) {
  for (flecs::entity e = entity; e.id() != 0 && e.is_alive(); e = e.parent()) {
    if (const PointerCursor* cursor = e.try_get<PointerCursor>()) {
      const WorldTransform2D* placement = e.try_get<WorldTransform2D>();
      return placement != nullptr ? detail::turnedShape(cursor->shape, placement->matrix) : cursor->shape;
    }
    if (e.has<TextField>()) {
      return PointerShape::Text;
    }
    if (e.has<Link>()) {
      return PointerShape::Hand;
    }
    if (e.has<StackingContext>()) {
      break;  // a popup is not part of what it was opened from
    }
  }
  return PointerShape::Arrow;
}

std::optional<VisualArea> visualArea(flecs::entity entity, const IRenderer* renderer) {
  if (const std::optional<VisualArea> area = rectangleOf(entity, detail::runningTransitions(entity.world()))) {
    return area;
  }
  return textOrPathArea(entity, renderer);
}

namespace {

void addDrawnBounds(flecs::entity entity, const glm::mat3& parent, const IRenderer* renderer,
                    std::optional<ClipRect>& bounds) {
  if (entity.has<Hidden>()) {
    return;
  }
  const WorldTransform2D* own = entity.try_get<WorldTransform2D>();
  const glm::mat3& world = own != nullptr ? own->matrix : parent;
  const auto add = [&bounds](const ClipRect& more) {
    bounds = bounds ? ClipRect{glm::min(bounds->min, more.min), glm::max(bounds->max, more.max)} : more;
  };
  if (const std::optional<VisualArea> area = visualArea(entity, renderer)) {
    add(transformedBounds(world, area->center - (area->size * 0.5F), area->center + (area->size * 0.5F)));
  }
  if (const std::optional<glm::vec2> clip = detail::childClipSize(entity, detail::runningTransitions(entity.world()))) {
    add(transformedBounds(world, glm::vec2{0.0F}, *clip));  // what it holds shows only in there
    return;
  }
  entity.children([&](flecs::entity child) { addDrawnBounds(child, world, renderer, bounds); });
}

}  // namespace

std::optional<ClipRect> drawnBounds(flecs::entity entity, const IRenderer* renderer) {
  std::optional<ClipRect> bounds;
  addDrawnBounds(entity, detail::parentWorld(entity), renderer, bounds);
  return bounds;
}

flecs::entity pickVisual(flecs::entity root, glm::vec2 point, const IRenderer* renderer) {
  PLUM_ZONE_SCOPED;
  Candidate best;
  bool found = false;
  // No modal floor: tools reach what a dialog covers too.
  pickBelow(root, point, best, found, PickFilter{.visuals = true, .renderer = renderer});
  return found && best.accepted ? best.entity : flecs::entity{};
}

flecs::entity pickDropTarget(flecs::entity root, glm::vec2 point, std::string_view kind,
                             flecs::entity skip) {
  PLUM_ZONE_SCOPED;
  Candidate best;
  bool found = false;
  pickBelow(root, point, best, found, modalFloor(root, PickFilter{.dropTargets = true, .kind = kind, .skip = skip}));
  return found && best.accepted ? best.entity : flecs::entity{};
}

flecs::entity pickFileDropTarget(flecs::entity root, glm::vec2 point, std::span<const std::filesystem::path> paths) {
  PLUM_ZONE_SCOPED;
  if (paths.empty()) {
    return {};
  }
  Candidate best;
  bool found = false;
  const PickFilter filter{.files = paths};
  pickBelow(root, point, best, found, modalFloor(root, filter));
  if (found && best.accepted) {
    return best.entity;
  }
  // A window without one, or nothing at all, is there: one around it, inside the modal.
  const flecs::entity modal = activeModal(root);
  if (!found && modal.is_valid()) {
    return {};
  }
  for (flecs::entity e = found ? best.entity : root; alive(e); e = e.parent()) {
    if (filter.accepts(e)) {
      return e;
    }
    if (e == root || (modal.is_valid() && e == modal)) {
      break;
    }
  }
  return {};
}

flecs::entity pick(flecs::entity root, glm::vec2 point) {
  PLUM_ZONE_SCOPED;
  Candidate best;
  bool found = false;
  pickBelow(root, point, best, found, modalFloor(root, {}));
  return found && best.accepted ? best.entity : flecs::entity{};
}

flecs::entity pickTopmost(flecs::entity root, glm::vec2 point) {
  PLUM_ZONE_SCOPED;
  Candidate best;
  bool found = false;
  pickBelow(root, point, best, found, modalFloor(root, {}));
  return found ? best.entity : flecs::entity{};
}

PointerState ContextClicks::filter(const PointerState& pointer, ShortcutStyle style) {
  const std::vector<PointerButtonEvent> events = buttonTransitions(pointer, rawDown_);
  rawDown_ = pointer.primaryDown;
  if (style != ShortcutStyle::Mac || (events.empty() && !held_)) {
    return pointer;
  }
  PointerState out = pointer;
  out.buttonEvents.clear();
  for (const PointerButtonEvent& event : events) {
    if (event.down && event.modifiers.control) {
      out.secondaryPresses.push_back(event.position);
      out.pressPosition.reset();
      held_ = true;
    } else if (!event.down && held_) {
      held_ = false;  // the converted press's release
    } else {
      out.buttonEvents.push_back(event);
    }
  }
  // While the converted press is held the button counts as up, so buttonTransitions()
  // downstream infers no press from it.
  if (held_) {
    out.primaryDown = false;
  }
  return out;
}

void PointerInteraction::update(flecs::entity root, const PointerState& pointer) {
  PLUM_ZONE_SCOPED_N("PointerInteraction::update");
  root_ = root;
  // Several windows: the pointer is in at most one of them; the others leave it alone.
  PointerPosition& position = root.world().ensure<PointerPosition>();
  if (pointer.inside || position.window == 0 || position.window == root.id() || !position.inside) {
    position = {pointer.position, pointer.inside, root.id()};
  }
  // Two fingers point at nothing.
  const flecs::entity target = pointer.inside && !pointer.secondFinger ? pick(root, pointer.position) : flecs::entity{};

  if (target != hovered_) {
    if (alive(hovered_)) {
      hovered_.remove<Hovered>();
    }
    if (alive(target)) {
      target.add<Hovered>();
    }
    hovered_ = target;
  }

  modifiers_ = pointer.modifiers;
  pressedThisFrame_ = false;
  contextHandled_ = false;
  pressTarget_ = flecs::entity{};
  pressTopmost_ = flecs::entity{};
  for (const PointerButtonEvent& event : buttonTransitions(pointer, wasDown_)) {
    if (event.down) {
      if (pointer.inside) {  // presses outside the window do not reach the scene
        press(root, event.position);
      }
    } else {
      release(root, event);
    }
  }
  for (const glm::vec2 at : pointer.inside ? pointer.secondaryPresses : std::vector<glm::vec2>{}) {
    const flecs::entity modal = activeModal(root);
    flecs::entity asked = pick(root, at);
    if (!alive(asked)) {
      asked = pickTopmost(root, at);
    }
    if (!alive(asked) && !modal.is_valid()) {
      asked = root;
    }
    emitUserAction(alive(asked) ? asked : root);
    if (alive(asked)) {
      ContextRequested request{at};
      contextHandled_ = bubble(asked, request, modal) || contextHandled_;
    }
  }
  for (const PointerButtonEvent& event : pointer.middleEvents) {
    const flecs::entity on = pointer.inside ? pick(root, event.position) : flecs::entity{};
    if (event.down) {
      middlePressed_ = on;
      continue;
    }
    if (alive(on) && on == middlePressed_) {
      emitUserAction(on);
      MiddleClick click{event.position};
      bubble(on, click, activeModal(root));
    }
    middlePressed_ = flecs::entity{};
  }
  for (const FileDrop& drop : pointer.fileDrops) {
    dropFiles(root, drop);
  }
  if (alive(dragHandle_) && pointer.primaryDown) {
    updateDrag(pointer.position);
  }
  if (alive(tracking_) && pointer.primaryDown && !pressedThisFrame_) {
    emitHeld(pointer.position, false);
  }
  wasDown_ = pointer.primaryDown;
}

void PointerInteraction::dropFiles(flecs::entity root, const FileDrop& drop) {
  const flecs::entity target = pickFileDropTarget(root, drop.position, drop.paths);
  if (!alive(target)) {
    return;
  }
  FilesDropped dropped{.paths = {},
                       .others = {},
                       .position = drop.position,
                       .local = detail::toLocal(target, drop.position).value_or(drop.position)};
  const FileDropTarget& takes = target.get<FileDropTarget>();
  for (const std::filesystem::path& path : drop.paths) {
    (takesFile(takes, path) ? dropped.paths : dropped.others).push_back(path);
  }
  emitUserAction(target);
  if (alive(target)) {
    target.emit<FilesDropped>(dropped);
  }
}

void PointerInteraction::emitHeld(glm::vec2 at, bool released) {
  const glm::vec2 local = detail::toLocal(tracking_, at).value_or(at);
  const flecs::entity target = tracking_;
  target.emit<PointerHeld>({.position = at, .local = local, .released = released, .modifiers = modifiers_});
}

void emitUserAction(flecs::entity target) {
  for (flecs::entity e = target; e.id() != 0 && e.is_alive(); e = e.parent()) {
    e.emit<UserAction>();
  }
}

// A press acts on what was under the pointer when the button went down.
void PointerInteraction::press(flecs::entity root, glm::vec2 at) {
  if (alive(pressed_)) {
    pressed_.remove<Pressed>();  // a press without a release (lost event): start over
  }
  endDrag();
  pressed_ = flecs::entity{};
  // Pressing inside a stacking context (a window) brings it to the front.
  pressPosition_ = at;
  pressTopmost_ = pickTopmost(root, at);
  // A press outside the active modal: blocked; it may ask the modal to close.
  if (const flecs::entity modal = activeModal(root); modal.is_valid() && !alive(pressTopmost_) &&
                                                    modal.get<Modal>().closeOnOutsideClick) {
    modal.emit<CloseRequested>({CloseReason::OutsideClick});
  }
  // Every context around the press that raises on presses comes to the front of its
  // siblings (a nested window among its siblings, its outer window among the windows).
  for (flecs::entity c = nearestStackingContext(pressTopmost_); alive(c); c = detail::parentContext(c)) {
    if (c.get<StackingContext>().raiseOnPress) {
      detail::raiseAmongSiblings(c);
    }
  }
  const flecs::entity pressedOn = pick(root, at);
  pressedThisFrame_ = true;
  pressTarget_ = pressedOn;
  emitUserAction(alive(pressedOn) ? pressedOn : alive(pressTopmost_) ? pressTopmost_ : root);
  if (!alive(pressedOn)) {
    return;
  }
  pressed_ = pressedOn;
  pressed_.add<Pressed>();
  if (pressedOn.has<TracksPointer>()) {
    tracking_ = pressedOn;
    emitHeld(at, false);
    if (!alive(pressedOn)) {
      return;  // an observer deleted it
    }
  }
  if (const Draggable* draggable = pressedOn.try_get<Draggable>()) {
    const flecs::entity moved = alive(draggable->target) ? draggable->target : pressedOn;
    if (moved.has<Transform2D>()) {
      dragHandle_ = pressedOn;
      dragTarget_ = moved;
      dragActive_ = false;
      dragPressPointer_ = at;
      dragStartPosition_ = moved.get<Transform2D>().position;
      Transform2D shown = moved.get<Transform2D>();
      shown.position += detail::layoutOffset(moved);  // grabbed on its way to its place
      const glm::mat3 targetWorld = detail::parentWorld(moved) * localMatrix(shown);
      if (const std::optional<glm::vec2> grab = detail::toLocal(targetWorld, dragPressPointer_)) {
        dragGrabLocal_ = *grab;
      } else {
        dragHandle_ = flecs::entity{};  // degenerate (scale 0): nothing to grab
        dragTarget_ = flecs::entity{};
      }
    }
  }
}

// A click needs press and release on the same entity; releasing elsewhere or dragging
// the entity cancels it. A drag in progress moves to the release point first. A cancelled
// release ends it all without a click or a drop.
void PointerInteraction::release(flecs::entity root, const PointerButtonEvent& event) {
  const glm::vec2 at = event.position;
  if (alive(tracking_)) {
    emitHeld(at, true);
  }
  tracking_ = flecs::entity{};
  if (alive(dragHandle_)) {
    updateDrag(at);
  }
  const bool dragged = dragActive_;
  if (dragged && alive(dragTarget_)) {
    detail::easeFromHere(dragTarget_);
  }
  // Released on a snap point: the item stays there and follows it from now on.
  flecs::entity snapped;
  if (dragged && !event.cancelled && alive(snapHover_) && alive(dragTarget_)) {
    snapped = snapHover_;
    dragTarget_.add<SnappedTo>(snapped);
    snapped.emit<Snapped>({dragTarget_, dragHandle_});
  }
  flecs::entity dropped;
  if (dragged && !event.cancelled && alive(dropHover_) && alive(dragTarget_)) {
    dropped = dropHover_;
    const glm::vec2 local = detail::toLocal(dropped, at).value_or(at);
    dropped.emit<Drop>({dragTarget_, dragHandle_, at, local});
  } else if (dragged && !alive(snapped) && alive(dragTarget_) && dragTarget_.has<Transform2D>() &&
             alive(dragHandle_) && dragHandle_.has<Draggable>() &&
             dragHandle_.get<Draggable>().returnUnlessDropped) {
    dragTarget_.ensure<Transform2D>().position = dragStartPosition_;
    dragTarget_.modified<Transform2D>();
    updateWorldTransforms(dragTarget_, detail::parentWorld(dragTarget_));
  }
  endDrag(alive(dropped) ? dropped : flecs::entity{}, alive(snapped) ? snapped : flecs::entity{});
  if (alive(pressed_)) {
    pressed_.remove<Pressed>();
    if (!dragged && !event.cancelled && pick(root, at) == pressed_) {
      Click click{.position = at, .modifiers = event.modifiers};
      detail::sendClick(pressed_, click, activeModal(root));  // not past a modal
    }
  }
  pressed_ = flecs::entity{};
}

void PointerInteraction::updateDrag(glm::vec2 pointer) {
  if (!alive(dragHandle_) || !dragHandle_.has<Draggable>() || !alive(dragTarget_) ||
      !dragTarget_.has<Transform2D>()) {
    endDrag();  // component removed or target gone: the drag ends where it is
    return;
  }
  dragPointer_ = pointer;
  // A copy: adding tags or emitting events below moves entities between flecs tables,
  // which invalidates component pointers.
  const Draggable draggable = confinedLimits(dragTarget_, dragHandle_.get<Draggable>());
  const glm::vec2 moved = pointer - dragPressPointer_;
  if (!dragActive_) {
    if (glm::length(moved) < draggable.threshold) {
      return;
    }
    dragActive_ = true;
    dragHandle_.add<Dragging>();
    dragTarget_.add<BeingDragged>();
    detail::stopLayoutTransition(dragTarget_);
    // A snapped item dragged away leaves its point.
    if (const flecs::entity point = dragTarget_.target<SnappedTo>(); point.id() != 0) {
      dragTarget_.remove<SnappedTo>(point);
      if (alive(point)) {
        point.emit<Unsnapped>({dragTarget_, dragHandle_});
      }
    }
    if (!alive(dragTarget_) || !alive(dragHandle_)) {
      endDrag();  // an observer deleted it
      return;
    }
    liftCarried();
    dragHandle_.emit<DragStart>({dragTarget_, dragStartPosition_, dragPressPointer_});
    if (!alive(dragHandle_) || !alive(dragTarget_) || !dragTarget_.has<Transform2D>()) {
      endDrag();  // an observer deleted it
      return;
    }
  }
  // Place the target so the grabbed point is under the pointer, using this frame's parent
  // transform and the target's current rotation and scale:
  //   parent * (position + R*S * grab) = pointer
  const glm::mat3 parent = detail::parentWorld(dragTarget_);
  if (const std::optional<glm::vec2> pointerInParent = detail::toLocal(parent, pointer)) {
    const Transform2D current = dragTarget_.get<Transform2D>();
    const glm::vec2 grabOffset{affine2D(glm::vec2{0.0F}, current.rotation, current.scale) *
                               glm::vec3{dragGrabLocal_, 1.0F}};
    glm::vec2 position = *pointerInParent - grabOffset;
    if (!draggable.horizontal) {
      position.x = dragStartPosition_.x;
    }
    if (!draggable.vertical) {
      position.y = dragStartPosition_.y;
    }
    position = glm::clamp(position, draggable.min, draggable.max);
    // Near a snap point the item's anchor goes onto it instead.
    flecs::entity snap;
    if (alive(root_)) {
      if (const std::optional<detail::SnapChoice> choice =
              detail::findSnap(root_, dragTarget_, draggable, position, parent, dragStartPosition_)) {
        snap = choice->point;
        position = choice->position;
      }
    }
    if (current.position != position) {
      dragTarget_.ensure<Transform2D>().position = position;
      dragTarget_.modified<Transform2D>();
      // Show the move in this frame: world transforms were computed before this update.
      updateWorldTransforms(dragTarget_, parent);
      dragHandle_.emit<DragMove>({dragTarget_, position, pointer, snap});
    }
    setSnapHover(snap);
    if (!alive(dragHandle_) || !alive(dragTarget_)) {
      endDrag();  // an observer deleted it
      return;
    }
  }
  // Drop targets under the pointer (skipping the dragged subtree itself).
  setDropHover(draggable.dropKind.empty() || !alive(root_) || !alive(dragTarget_)
                   ? flecs::entity{}
                   : pickDropTarget(root_, pointer, draggable.dropKind, dragTarget_));
}

void PointerInteraction::setDropHover(flecs::entity target) {
  if (target == dropHover_) {
    return;
  }
  if (alive(dropHover_)) {
    dropHover_.remove<DropHovered>();
    dropHover_.emit<DragLeave>({dragTarget_, dragHandle_});
  }
  dropHover_ = alive(target) ? target : flecs::entity{};
  if (alive(dropHover_)) {
    dropHover_.add<DropHovered>();
    dropHover_.emit<DragEnter>({dragTarget_, dragHandle_});
  }
}

// What the drag carries: items snapped into the dragged subtree, repeated for items
// snapped onto those, then paths running through any of it. Computed once at the start:
// nothing attaches to the dragged subtree while it is being dragged.
void PointerInteraction::liftCarried() {
  dropCarried();
  const flecs::world world = dragTarget_.world();
  const auto within = [](flecs::entity entity, const std::vector<flecs::entity>& roots) {
    for (flecs::entity e = entity; e.id() != 0; e = e.parent()) {
      if (std::ranges::find(roots, e) != roots.end()) {
        return true;
      }
    }
    return false;
  };
  std::vector<std::pair<flecs::entity, flecs::entity>> snapped;
  world.query_builder().with<SnappedTo>(flecs::Wildcard).build().each([&](flecs::entity item) {
    snapped.emplace_back(item, item.target<SnappedTo>());
  });
  std::vector<flecs::entity> roots{dragTarget_};
  for (bool grew = !snapped.empty(); grew;) {
    grew = false;
    for (const auto& [item, point] : snapped) {
      if (!within(item, roots) && within(point, roots)) {
        roots.push_back(item);
        carried_.push_back(item);
        grew = true;
      }
    }
  }
  world.each([&](flecs::entity entity, const PathThrough& through) {
    if (!within(entity, roots) &&
        std::ranges::any_of(through.points, [&](flecs::entity point) { return point.is_alive() && within(point, roots); })) {
      carried_.push_back(entity);
    }
  });
  for (const flecs::entity entity : carried_) {
    entity.add<CarriedByDrag>();
  }
}

void PointerInteraction::dropCarried() {
  for (const flecs::entity entity : carried_) {
    if (alive(entity)) {
      entity.remove<CarriedByDrag>();
    }
  }
  carried_.clear();
}

void PointerInteraction::setSnapHover(flecs::entity point) {
  if (point == snapHover_) {
    return;
  }
  if (alive(snapHover_)) {
    snapHover_.remove<SnapHovered>();
    snapHover_.emit<SnapLeave>({dragTarget_, dragHandle_});
  }
  snapHover_ = alive(point) ? point : flecs::entity{};
  if (alive(snapHover_)) {
    snapHover_.add<SnapHovered>();
    snapHover_.emit<SnapEnter>({dragTarget_, dragHandle_});
  }
}

void PointerInteraction::endDrag(flecs::entity dropTarget, flecs::entity snapPoint) {
  if (alive(snapHover_)) {
    snapHover_.remove<SnapHovered>();
    if (snapHover_ != snapPoint) {
      snapHover_.emit<SnapLeave>({dragTarget_, dragHandle_});
    }
  }
  snapHover_ = flecs::entity{};
  if (alive(dropHover_)) {
    dropHover_.remove<DropHovered>();
    if (dropHover_ != dropTarget) {
      dropHover_.emit<DragLeave>({dragTarget_, dragHandle_});
    }
  }
  dropHover_ = flecs::entity{};
  dropCarried();
  if (alive(dragTarget_)) {
    dragTarget_.remove<BeingDragged>();
  }
  if (dragActive_ && alive(dragHandle_)) {
    dragHandle_.remove<Dragging>();
    const glm::vec2 position =
        alive(dragTarget_) && dragTarget_.has<Transform2D>() ? dragTarget_.get<Transform2D>().position
                                                              : dragStartPosition_;
    dragHandle_.emit<DragEnd>({dragTarget_, position, dropTarget, dragPointer_, snapPoint});
  }
  dragHandle_ = flecs::entity{};
  dragTarget_ = flecs::entity{};
  dragActive_ = false;
}

}  // namespace plum
