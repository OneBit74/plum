// SPDX-License-Identifier: MPL-2.0
#include "plum/ecs/scene.hpp"

#include "entity_tree_walk.hpp"
#include "text_spans.hpp"
#include "plum/core/message.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/frames.hpp"

#include "clipping.hpp"
#include "layout_transition.hpp"
#include "stacking.hpp"
#include "text_field_parts.hpp"
#include "ui_steps.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <exception>
#include <optional>
#include <tuple>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include <limits>

#include "plum/core/profiling.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/linked.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/text/text_editor.hpp"
#include "plum/render/affine2d.hpp"

namespace plum {
namespace detail {

namespace {

std::uint8_t ownLayer(flecs::entity entity) {
  return entity.has<DrawOrder>() ? entity.get<DrawOrder>().layer : std::uint8_t{0};
}

void rebuildRanks(const flecs::world& world, StackRanks& ranks) {
  struct Node {
    flecs::entity entity;
    std::uint16_t order;
    flecs::entity_t parent;
  };
  std::vector<Node> nodes;
  world.each([&](flecs::entity e, const StackingContext& c) {
    nodes.push_back({e, c.order, parentContext(e).id()});
  });
  std::ranges::sort(nodes, [](const Node& x, const Node& y) {
    return std::tie(x.order, x.entity) < std::tie(y.order, y.entity);
  });
  std::unordered_map<flecs::entity_t, std::vector<std::size_t>> children;
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    children[nodes[i].parent].push_back(i);
  }
  ranks.ranks.clear();
  int next = 1;
  // Pre-order: a context, then its nested contexts (each with theirs), then its next sibling.
  const auto visit = [&](const auto& self, flecs::entity_t parent) -> void {
    const auto found = children.find(parent);
    if (found == children.end()) {
      return;
    }
    for (const std::size_t i : found->second) {
      ranks.ranks[nodes[i].entity.id()] = {static_cast<std::uint16_t>(std::min(next++, 0xFFFF)), parent == 0};
      self(self, nodes[i].entity.id());
    }
  };
  visit(visit, 0);
  // Contexts whose parent context is not itself reachable (cannot happen in a tree, but
  // keep every context ranked).
  for (const Node& node : nodes) {
    if (!ranks.ranks.contains(node.entity.id())) {
      ranks.ranks[node.entity.id()] = {static_cast<std::uint16_t>(std::min(next++, 0xFFFF)), true};
    }
  }
  ranks.dirty = false;
}

}  // namespace

flecs::entity parentContext(flecs::entity entity) {
  if (entity.has<Modal>()) {
    return {};
  }
  for (flecs::entity p = entity.parent(); p.id() != 0; p = p.parent()) {
    if (p.has<StackingContext>()) {
      return p;
    }
  }
  return {};
}

StackRank stackRank(flecs::entity context) {
  flecs::world world = context.world().get_world();
  StackRanks* ranks = world.try_get_mut<StackRanks>();
  StackRanks local;
  if (ranks == nullptr) {
    ranks = &local;  // not registered: rank from scratch
  }
  if (ranks->dirty) {
    rebuildRanks(world, *ranks);
  }
  auto found = ranks->ranks.find(context.id());
  if (found == ranks->ranks.end()) {
    rebuildRanks(world, *ranks);  // a change no observer saw
    found = ranks->ranks.find(context.id());
  }
  return found != ranks->ranks.end() ? found->second : StackRank{};
}

// Whether flecs is destroying the world: ecs_fini() sets the quit flag before it deletes
// anything, the fini flag only later.
static bool worldEnding(const flecs::world& world) { return ecs_should_quit(world.get_world().c_ptr()); }

void markStackingChanged(const flecs::world& world) {
  // Not while the world is destroyed (ecs_fini sets the quit flag first): contexts can go
  // after the StackRanks component, and looking it up would register it again, which makes
  // flecs abort.
  if (worldEnding(world)) {
    return;
  }
  if (StackRanks* ranks = world.get_world().try_get_mut<StackRanks>()) {
    ranks->dirty = true;
  }
}

void raiseAmongSiblings(flecs::entity context) {
  if (context.id() == 0 || !context.is_alive() || !context.has<StackingContext>()) {
    return;
  }
  const flecs::world world = context.world();
  const flecs::entity parent = parentContext(context);
  std::vector<std::pair<std::uint16_t, flecs::entity>> siblings;
  world.each([&](flecs::entity e, const StackingContext& c) {
    if (parentContext(e) == parent) {
      siblings.emplace_back(c.order, e);
    }
  });
  std::uint16_t highest = 0;
  for (const auto& [order, e] : siblings) {
    if (e != context) {
      highest = std::max(highest, order);
    }
  }
  if (context.get<StackingContext>().order > highest) {
    return;  // already in front
  }
  if (highest >= 0xFFFE) {
    // Out of orders: renumber the siblings 0, 1, 2... keeping their sequence.
    std::ranges::stable_sort(siblings, {}, &std::pair<std::uint16_t, flecs::entity>::first);
    std::uint16_t next = 0;
    for (const auto& [order, e] : siblings) {
      if (e != context) {
        e.ensure<StackingContext>().order = next++;
      }
    }
    highest = static_cast<std::uint16_t>(next - 1);
  }
  context.ensure<StackingContext>().order = static_cast<std::uint16_t>(highest + 1);
  markStackingChanged(world);
}

StackScope enterScope(flecs::entity entity, StackScope scope) {
  if (entity.has<StackingContext>()) {
    const StackRank rank = stackRank(entity);
    const std::uint8_t layer = !scope.active || rank.root ? ownLayer(entity) : scope.layer;
    scope = {.active = true, .layer = layer, .stack = rank.rank, .zBoost = scope.zBoost};
  }
  if ((entity.has<BeingDragged>() || entity.has<CarriedByDrag>()) && scope.zBoost == 0.0F) {
    scope.zBoost = kDraggedZBoost;
  }
  return scope;
}

EffectiveDrawOrder orderIn(flecs::entity entity, StackScope scope) {
  const DrawOrder own = entity.has<DrawOrder>() ? entity.get<DrawOrder>() : DrawOrder{};
  return scope.active ? EffectiveDrawOrder{scope.layer, scope.stack, own.z + scope.zBoost}
                      : EffectiveDrawOrder{own.layer, 0, own.z + scope.zBoost};
}

}  // namespace detail

namespace {

// World singleton: where ImageVisual paths are loaded from.
struct ImageAssets {
  IImageCache* cache{};
};

// World singleton: where text fonts come from.
struct FontAssets {
  IFontCache* cache{};
  FontHandle defaultFont;
};

// World singleton: what MaterialVisual::material names.
struct Materials {
  struct Entry {
    MaterialHandle handle;
    bool usesTime{false};
    std::array<const void*, 5> code{};  // of its shader: tells it from another of the same name
  };
  std::unordered_map<std::string, Entry> byName;
  std::unordered_set<std::string> missing;  // reported
};

// Path first, then a font given directly, then the world's default.
void resolveFont(flecs::entity entity, const std::string& path, FontHandle& font) {
  const FontAssets* assets = entity.world().try_get<FontAssets>();
  if (!path.empty()) {
    if (assets == nullptr || assets->cache == nullptr) {
      detail::say(MessageLevel::Warning, "ecs", "no font cache registered, cannot load %s", path.c_str());
      font = {};
    } else {
      font = assets->cache->load(path);  // empty if the file cannot be loaded (logged)
    }
  } else if (!font && assets != nullptr) {
    font = assets->defaultFont;
  }
}

// OnSet of ImageVisual: turns its path into a handle and fills in a default size.
void resolveImage(flecs::entity entity, ImageVisual& visual) {
  if (!visual.path.empty()) {
    const ImageAssets* assets = entity.world().try_get<ImageAssets>();
    if (assets == nullptr || assets->cache == nullptr) {
      detail::say(MessageLevel::Warning, "ecs", "no image cache registered, cannot load %s", visual.path.c_str());
      visual.image = {};
    } else {
      visual.image = assets->cache->load(visual.path);  // placeholder if missing
    }
  }
  if (visual.size == glm::vec2{0.0F} && visual.image) {
    visual.size = glm::vec2{visual.image.size()};
  }
}

// An image path through the world's image cache (empty path: keep the handle).
void resolveImagePath(flecs::entity entity, const std::string& path, ImageHandle& image) {
  if (path.empty()) {
    return;
  }
  const ImageAssets* assets = entity.world().try_get<ImageAssets>();
  if (assets == nullptr || assets->cache == nullptr) {
    detail::say(MessageLevel::Warning, "ecs", "no image cache registered, cannot load %s", path.c_str());
    image = {};
  } else {
    image = assets->cache->load(path);  // placeholder if missing
  }
}

// The box of an entity with a material. `box`: placed, with its color, corners and order.
void submitMaterial(flecs::entity entity, const MaterialVisual& visual, const Box& box, IRenderer& renderer) {
  const flecs::world world = entity.world();
  Materials::Entry material;
  // Registered with the scene's components, so this changes no structure.
  Materials& all = world.get_world().ensure<Materials>();
  if (const auto found = all.byName.find(visual.material); found != all.byName.end()) {
    material = found->second;
  } else if (all.missing.insert(visual.material).second) {
    detail::say(MessageLevel::Warning, "ecs", "no material \"%s\" (registerMaterials)", visual.material.c_str());
  }
  float time = 0.0F;
  if (material.usesTime) {
    const AnimationClock* clock = world.try_get<AnimationClock>();
    time = clock != nullptr ? static_cast<float>(std::fmod(clock->last.seconds, double{kMaterialTimePeriod})) : 0.0F;
    // It moves: frames, as long as some of it is in the window and its clips.
    const glm::vec2 half = box.size * 0.5F;
    ClipRect shown = intersect(transformedBounds(box.transform, box.center - half, box.center + half),
                               ClipRect{glm::vec2{0.0F}, renderer.viewportSize()});
    if (box.clip) {
      shown = intersect(shown, *box.clip);
    }
    if (!shown.empty()) {
      requestFrame(world);
    }
  }
  std::optional<ImageId> image;
  if (visual.image) {
    image = visual.image.id(renderer.contentScale());
  }
  renderer.drawMaterial({.material = material.handle, .center = box.center, .size = box.size, .color = box.color, .cornerRadii = box.cornerRadii, .parameters = {visual.p0, visual.p1, visual.p2, visual.p3}, .image = image, .time = time, .layer = box.layer, .z = box.z, .stack = box.stack, .transform = box.transform, .clip = box.clip, .clipId = box.clipId});
}

// The entity's PathVisual, PathImageVisual and ChainVisual in its own coordinates.
void submitPathVisuals(flecs::entity entity, const glm::mat3& world, const EffectiveDrawOrder& order,
                       const detail::SceneClip& clip, IRenderer& renderer) {
  const PathVisual* visual = entity.try_get<PathVisual>();
  if (visual == nullptr) {
    return;
  }
  if (visual->fill || visual->stroke) {
    renderer.drawPath({.path = &visual->path, .fill = visual->fill, .stroke = visual->stroke, .transform = world,
                       .layer = order.layer, .z = order.z, .stack = order.stack, .clip = clip.rect, .clipId = clip.id});
  }
  if (const PathImageVisual* bent = entity.try_get<PathImageVisual>(); bent != nullptr && bent->image) {
    renderer.drawPathImage({.path = &visual->path, .image = bent->image.id(renderer.contentScale()), .width = bent->width, .repeat = bent->repeat, .offset = bent->offset, .tint = bent->tint, .transform = world, .layer = order.layer, .z = order.z, .stack = order.stack, .clip = clip.rect, .clipId = clip.id});
  }
  if (const ChainVisual* chain = entity.try_get<ChainVisual>(); chain != nullptr && chain->image) {
    const ImageId even = chain->image.id(renderer.contentScale());
    const ImageId odd = chain->alternate ? chain->alternate.id(renderer.contentScale()) : even;
    for (const PathPlacement& item : placeAlongPath(visual->path, chain->along)) {
      renderer.drawImage({.image = item.index % 2 != 0 ? odd : even, .center = item.position, .size = chain->size, .rotation = item.rotation, .tint = chain->tint, .layer = order.layer, .z = order.z, .stack = order.stack, .transform = world, .clip = clip.rect, .clipId = clip.id});
    }
  }
}

void updateSubtree(flecs::entity entity, const glm::mat3& parent) {
  glm::mat3 world = parent;
  if (const Transform2D* local = entity.try_get<Transform2D>()) {
    world = parent * affine2D(local->position, local->rotation, local->scale);
    entity.set<WorldTransform2D>({world});
  }
  entity.children([&world](flecs::entity child) { updateSubtree(child, world); });
}

// The same while children are on their way to where layout put them (LayoutTransition). Apart, so
// that no entity is asked for it otherwise.
void updateMovingSubtree(flecs::entity entity, const glm::mat3& parent, const detail::LayoutTransitions& moving) {
  glm::mat3 world = parent;
  if (const Transform2D* local = entity.try_get<Transform2D>()) {
    world = parent * affine2D(local->position + moving.offsetOf(entity.id()), local->rotation, local->scale);
    entity.set<WorldTransform2D>({world});
  }
  entity.children([&](flecs::entity child) { updateMovingSubtree(child, world, moving); });
}

// The parts of a text in other colors, with the theme's looked up.
std::vector<TextColorRange> spanColors(std::span<const TextSpan> spans, const Theme& theme) {
  std::vector<TextColorRange> colors;
  for (const TextSpan& span : spans) {
    if (span.role || span.color) {
      colors.push_back({.begin = span.begin, .end = span.end, .color = span.role ? theme[*span.role] : *span.color});
    }
  }
  return colors;
}

// Those of `colors` on the bytes [begin, end), counted from `begin`.
void colorsWithin(std::span<const TextColorRange> colors, std::size_t begin, std::size_t end, std::vector<TextColorRange>& within) {
  within.clear();
  for (const TextColorRange& range : colors) {
    const std::size_t from = std::max<std::size_t>(range.begin, begin);
    const std::size_t to = std::min<std::size_t>(range.end, end);
    if (from < to) {
      within.push_back({.begin = static_cast<std::uint32_t>(from - begin), .end = static_cast<std::uint32_t>(to - begin), .color = range.color});
    }
  }
}

// The color of the byte at `at`: the last range over it.
glm::vec4 colorAt(std::span<const TextColorRange> colors, std::size_t at, glm::vec4 otherwise) {
  for (const TextColorRange& range : colors) {
    if (at >= range.begin && at < range.end) {
      otherwise = range.color;
    }
  }
  return otherwise;
}

// Lines under the parts of one visual line that ask for them, each stretch of one color as a
// box. `start`: the line's first byte in the text, whose shaped line `run` is; `pen`: where it
// starts on its baseline.
void underlineSpans(std::span<const TextSpan> spans, float size, std::span<const TextColorRange> colors, glm::vec4 color, const ShapedRun& run,
                    std::size_t start, std::size_t length, glm::vec2 pen, const Box& like, IRenderer& renderer) {
  const auto underlined = [&](std::size_t at) {
    return std::ranges::any_of(spans, [at](const TextSpan& s) { return s.underline && at >= s.begin && at < s.end; });
  };
  const float thickness = std::max(1.0F / std::max(renderer.contentScale(), 1.0F), size / 16.0F);
  const float under = pen.y + (size * 0.12F);
  for (std::size_t i = 0; i + 1 < run.boundaries.size() && run.boundaries[i] < length;) {
    const std::size_t from = run.boundaries[i];
    if (!underlined(start + from)) {
      ++i;
      continue;
    }
    const glm::vec4 own = colorAt(colors, start + from, color);
    std::size_t to = i + 1;
    while (to + 1 < run.boundaries.size() && underlined(start + run.boundaries[to]) &&
           colorAt(colors, start + run.boundaries[to], color) == own) {
      ++to;
    }
    for (const glm::vec2 part : run.spans(from, run.boundaries[to])) {
      Box line = like;
      line.center = {pen.x + ((part.x + part.y) * 0.5F * size), under + (thickness * 0.5F)};
      line.size = {(part.y - part.x) * size, thickness};
      line.color = own;
      renderer.drawBox(line);
    }
    i = to;
  }
}

// Selection, text (or placeholder) and caret of a laid-out text field, line by line,
// clipped to the field inside its padding (horizontally only for single-line fields).
void submitTextField(flecs::entity entity, detail::FieldView field, const LayoutRect& rect,
                     const glm::mat3& world, const EffectiveDrawOrder& order,
                     const detail::SceneClip& inherited, IRenderer& renderer) {
  const flecs::world ecs = entity.world();
  const Theme& theme = themeOf(ecs);
  const struct {
    glm::vec4 text, placeholder, selection, caret, scrollbar;
  } colors{field.options.color.value_or(theme[ThemeColor::Text]), field.options.placeholderColor.value_or(theme[ThemeColor::TextDim]),
           field.options.selectionColor.value_or(theme[ThemeColor::Selection]), field.options.caretColor.value_or(theme[ThemeColor::Text]),
           field.options.scrollbarColor.value_or(theme[ThemeColor::Scrollbar])};
  const auto slugFont = renderer.font(field.options.font.id());
  if (slugFont == nullptr || field.state.lines.empty()) {
    return;
  }
  const std::vector<TextLine> lines = detail::textFieldLines(field);
  const SlugFontData* font = &slugFont->data();
  const glm::vec2 clipLo{field.options.padding.x, field.options.multiline ? field.options.padding.y : 0.0F};
  const glm::vec2 clipHi{rect.size.x - field.options.padding.x,
                         field.options.multiline ? rect.size.y - field.options.padding.y : rect.size.y};
  const detail::SceneClip clip = detail::clipInside(inherited, detail::containerClip(world, clipLo, clipHi), renderer);
  const float lineHeight = detail::textFieldLineHeight(field.options, field.size, *font);
  const float ascent = font->metrics.ascender * field.size;
  const float textHeight = (font->metrics.ascender - font->metrics.descender) * field.size;
  const float top = detail::textFieldTextTop(field, *font, rect.size);
  const float left = field.options.padding.x - field.state.scroll.x;
  const std::string_view text = detail::textFieldDisplayText(field);  // bullets in password fields
  const bool focused = entity.has<Focused>();

  if (text.empty()) {
    // Multi-line placeholders wrap like the text.
    const std::vector<TextLine> hint =
        wrapLines(*slugFont, field.options.placeholder, field.size, field.options.multiline ? field.state.wrapWidth : 0.0F,
                  field.options.features, {}, field.options.direction);
    for (std::size_t i = 0; i < hint.size(); ++i) {
      const std::string_view hintLine =
          std::string_view{field.options.placeholder}.substr(hint[i].start, hint[i].end - hint[i].start);
      renderer.drawText({.font = field.options.font.id(), .utf8 = hintLine, .position = {left + detail::textFieldLineStart(field, hintLine, hint[i].order()), top + ascent + (static_cast<float>(i) * lineHeight)}, .size = field.size, .color = colors.placeholder, .layer = order.layer, .z = order.z, .stack = order.stack, .transform = world, .clip = clip.rect, .clipId = clip.id, .features = field.options.features, .direction = hint[i].direction, .levels = hint[i].levels});
    }
  }
  if (const glm::vec4 thumb = detail::textFieldScrollbarThumb(field, rect.size); thumb.w > 0.0F) {
    const detail::SceneClip bounds =
        detail::clipInside(inherited, detail::containerClip(world, glm::vec2{0.0F}, rect.size), renderer);
    renderer.drawBox({.center = glm::vec2{thumb.x, thumb.y} + (glm::vec2{thumb.z, thumb.w} * 0.5F),
                      .size = {thumb.z, thumb.w}, .color = colors.scrollbar,
                      .layer = order.layer, .z = order.z, .stack = order.stack,
                      .transform = world, .clip = bounds.rect, .clipId = bounds.id,
                      .cornerRadii = glm::vec4{std::min(thumb.z, thumb.w) * 0.5F}});  // a pill
  }
  // The colored parts as displayed: a composition stands between them.
  std::vector<TextSpan> parts;
  if (!field.options.password) {
    parts = field.options.spans;
    for (TextSpan& span : parts) {
      span.begin = static_cast<std::uint32_t>(detail::textFieldToDisplay(field, span.begin));
      span.end = static_cast<std::uint32_t>(detail::textFieldToDisplay(field, span.end));
    }
  }
  const std::vector<TextColorRange> partColors = spanColors(parts, theme);
  std::vector<TextColorRange> inLine;
  const std::size_t selStart = detail::textFieldToDisplay(field, field.state.editor.selectionStart());
  const std::size_t selEnd = detail::textFieldToDisplay(field, field.state.editor.selectionEnd());
  for (std::size_t i = 0; i < lines.size(); ++i) {
    const TextLine& line = lines[i];
    const float y = top + (static_cast<float>(i) * lineHeight);
    if (y + lineHeight < clipLo.y || y > clipHi.y) {
      continue;  // scrolled out of view
    }
    const std::string_view content = text.substr(line.start, line.end - line.start);
    const float lineLeft = left + detail::textFieldLineStart(field, content, line.order());
    const bool composing = !field.state.composition.empty();  // it stands where the selection was
    if (focused && !composing && field.state.editor.hasSelection() && selStart <= line.end && selEnd >= line.start &&
        !(selEnd == line.start && i > 0)) {
      const std::size_t from = std::max(selStart, line.start) - line.start;
      const std::size_t to = std::min(selEnd, line.end) - line.start;
      // One box per visual span: a selection across a direction change has several.
      const auto run = slugFont->shape(content, field.options.features, {}, line.order());
      std::vector<glm::vec2> spans = run->spans(from, to);
      if (selEnd > line.end) {
        // The selection continues past this line's end: show it at the line's end side.
        const float end = run->caretAt(content.size());
        const float extra = 0.3F;
        spans.push_back(run->rtl ? glm::vec2{end - extra, end} : glm::vec2{end, end + extra});
      }
      for (const glm::vec2 span : spans) {
        const float x0 = lineLeft + (span.x * field.size);
        const float x1 = lineLeft + (span.y * field.size);
        if (x1 > x0) {
          renderer.drawBox({.center = {(x0 + x1) * 0.5F, y + (textHeight * 0.5F)},
                            .size = {x1 - x0, textHeight}, .color = colors.selection,
                            .layer = order.layer, .z = order.z, .stack = order.stack, .transform = world, .clip = clip.rect, .clipId = clip.id});
        }
      }
    }
    if (!content.empty()) {
      colorsWithin(partColors, line.start, line.end, inLine);
      renderer.drawText({.font = field.options.font.id(), .utf8 = content, .position = {lineLeft, y + ascent}, .size = field.size, .color = colors.text, .layer = order.layer, .z = order.z, .stack = order.stack, .transform = world, .clip = clip.rect, .clipId = clip.id, .features = field.options.features, .colors = inLine, .direction = line.direction, .levels = line.levels});
      if (!parts.empty()) {
        underlineSpans(parts, field.size, partColors, colors.text, *slugFont->shape(content, field.options.features, {}, line.order()), line.start, content.size(), {lineLeft, y + ascent},
                       {.layer = order.layer, .z = order.z, .stack = order.stack, .transform = world, .clip = clip.rect, .clipId = clip.id},
                       renderer);
      }
    }
    // What an input method is composing is underlined below the baseline, the clause being
    // converted twice as thick.
    if (composing) {
      const std::size_t clauseStart = selStart + field.state.clauseStart;
      const std::size_t clauseEnd = selStart + field.state.clauseEnd;
      const float thin = std::max(1.0F, field.size / 14.0F);
      const float under = y + ascent + (field.size * 0.12F);
      const auto underline = [&](std::size_t from, std::size_t to, float thickness) {
        from = std::max(from, line.start);
        to = std::min(to, line.end);
        if (from >= to) {
          return;
        }
        for (const glm::vec2 span : slugFont->shape(content, field.options.features, {}, line.order())->spans(from - line.start, to - line.start)) {
          renderer.drawBox({.center = {lineLeft + ((span.x + span.y) * 0.5F * field.size), under + (thickness * 0.5F)},
                            .size = {(span.y - span.x) * field.size, thickness},
                            .color = colors.text,
                            .layer = order.layer,
                            .z = order.z,
                            .stack = order.stack,
                            .transform = world,
                            .clip = clip.rect,
                            .clipId = clip.id});
        }
      };
      underline(selStart, clauseStart, thin);
      underline(clauseStart, clauseEnd, 2.0F * thin);
      underline(clauseEnd, selStart + field.state.composition.size(), thin);
    }
  }
  if (field.state.caretVisible) {
    const std::size_t caret = detail::textFieldShownCaret(field);
    const std::size_t index = detail::textFieldCaretLine(field, lines);
    const TextLine& line = lines[index];
    const float scale = renderer.contentScale() > 0.0F ? renderer.contentScale() : 1.0F;
    const std::string_view caretLine = text.substr(line.start, line.end - line.start);
    const float x = std::round((left + detail::textFieldLineStart(field, caretLine, line.order()) +
                                caretX(*slugFont, caretLine, field.size, caret - line.start, field.options.features, line.order())) *
                               scale) /
                    scale;
    const float y = top + (static_cast<float>(index) * lineHeight);
    renderer.drawBox({.center = {x + 0.75F, y + (textHeight * 0.5F)}, .size = {1.5F, textHeight},
                      .color = colors.caret, .layer = order.layer, .z = order.z, .stack = order.stack,
                      .transform = world, .clip = clip.rect, .clipId = clip.id});
  }
}

// The box color for the entity's state (InteractiveColors), else the box's own.
glm::vec4 boxColor(flecs::entity entity, const BoxVisual& box) {
  const Themed* themed = entity.try_get<Themed>();
  std::optional<InteractiveColors> fromTheme;
  if (themed != nullptr && themed->box) {
    const flecs::world ecs = entity.world();
    const Theme& theme = themeOf(ecs);
    const glm::vec4 base = theme[*themed->box];
    if (!themed->interactive) {
      return base;
    }
    fromTheme = InteractiveColors::fromBase(base, theme[ThemeColor::Accent]);
  }
  const InteractiveColors* colors = fromTheme ? &*fromTheme : entity.try_get<InteractiveColors>();
  if (colors == nullptr) {
    return box.color;
  }
  flecs::entity state = entity;
  if (const StateFrom* from = entity.try_get<StateFrom>(); from != nullptr && from->source.id() != 0 && from->source.is_alive()) {
    state = from->source;
  }
  if (state.has<BeingDragged>()) {
    return colors->dragging;
  }
  if (state.has<DropHovered>() || state.has<SnapHovered>()) {
    return colors->dropTarget;
  }
  if (state.has<Pressed>()) {
    return colors->pressed;
  }
  if (state.has<Hovered>()) {
    return colors->hovered;
  }
  return colors->normal;
}

// The border's color (theme role if any), or nullopt when there is nothing to draw.
std::optional<glm::vec4> borderColor(flecs::entity entity, const BorderVisual& border) {
  glm::vec4 color = border.color;
  if (const Themed* themed = entity.try_get<Themed>(); themed != nullptr && themed->border) {
    color = themeOf(entity.world())[*themed->border];
  }
  if (color.a <= 0.0F || border.width <= 0.0F) {
    return std::nullopt;
  }
  return color;
}

// One visual line of a text: its bytes and where its pen starts, in the entity's coordinates.
struct PlacedLine {
  std::size_t start{};
  // Without the spaces a wrap broke after: they do not count for alignment, and drawn in
  // right-to-left text they would stand left of the line and push it to the right.
  std::string_view visible;
  std::shared_ptr<const ShapedRun> run;
  glm::vec2 pen{0.0F};
  // Its order in the paragraph (TextLine), for drawing it.
  TextDirection direction{TextDirection::Auto};
  std::vector<std::uint8_t> levels{};
};

// The width lines are aligned in, and how far to the right of it they stand.
struct LineRoom {
  float width{0.0F};
  float shift{0.0F};
};

// `offset`: the entity's, while it is seen with another size (LayoutTransition), else null. A text as
// wide as the entity stands still where the entity does: a number at the right edge is where it will be
// at once, and is uncovered, instead of sticking out until it has slid there. Another one keeps to the
// edges that are seen. (It is wrapped for the size it will have.)
LineRoom lineRoom(const LayoutRect* rect, const detail::LayoutTransitions::Offset* offset) {
  if (rect == nullptr) {
    return {};
  }
  if (offset == nullptr) {
    return {.width = rect->size.x};
  }
  return offset->hugsText ? LineRoom{.width = rect->size.x, .shift = offset->textStands ? -offset->now.x : 0.0F}
                          : LineRoom{.width = offset->seen(rect->size).x};
}

const detail::LayoutTransitions::Offset* resizingOffset(flecs::entity entity) {
  return detail::resizing(detail::runningTransitions(entity.world()), entity);
}

// The lines of `text` as they are drawn; what is under the pointer is found with the same.
std::vector<PlacedLine> placeLines(const TextVisual& text, SlugFont& font, std::span<const FontRange> fonts,
                                   const FontMetrics& metrics, const LayoutRect* rect, LineRoom room) {
  const float lineHeight = (metrics.ascender - metrics.descender + metrics.lineGap) * text.size;
  const float boxWidth = rect != nullptr ? rect->size.x : 0.0F;
  const float top = rect != nullptr ? metrics.ascender * text.size : 0.0F;
  std::vector<PlacedLine> placed;
  for (TextLine& line : wrapLines(font, text.text, text.size, text.wrap && rect != nullptr ? boxWidth : 0.0F, text.features, fonts, text.direction)) {
    const std::string_view visible = withoutTrailingSpaces(std::string_view{text.text}.substr(line.start, line.end - line.start));
    auto run = font.shape(visible, text.features, fontsWithin(fonts, line.start, line.start + visible.size()), line.order());
    const glm::vec2 pen{room.shift + alignedLineStart(text.align, line.rtl, room.width, run->width * text.size),
                        top + (static_cast<float>(placed.size()) * lineHeight)};
    placed.push_back({line.start, visible, std::move(run), pen, line.direction, std::move(line.levels)});
  }
  return placed;
}

// Line by line: wrapped to the rect when asked, each line aligned in the rect (or around
// the pen when not laid out). Laid-out text starts at the first baseline below the top.
void submitTextVisual(const TextVisual& text, glm::vec4 color, const Theme& theme, const LayoutRect* rect, LineRoom lines, const glm::mat3& world,
                      const EffectiveDrawOrder& order, const detail::SceneClip& clip, IRenderer& renderer) {
  const auto font = renderer.font(text.font.id());
  if (font == nullptr) {
    // No font data to wrap or align with: hand the text over as it is (the renderer
    // decides what to do with an unknown font).
    renderer.drawText({.font = text.font.id(), .utf8 = text.text, .position = {0.0F, 0.0F}, .size = text.size, .color = color, .layer = order.layer, .z = order.z, .stack = order.stack, .transform = world, .clip = clip.rect, .clipId = clip.id, .features = text.features, .direction = text.direction});
    return;
  }
  if (rect != nullptr && clip.rect) {
    // Laid-out text stays near its rect: skip shaping and layout when the rect, with an
    // em of room for glyphs reaching past it, is outside the clip (scrolled out of view).
    const glm::vec2 room{text.size};
    const glm::vec2 shift{lines.shift, 0.0F};
    const ClipRect bounds = transformedBounds(world, shift - room, shift + rect->size + room);
    if (intersect(bounds, *clip.rect).empty()) {
      return;
    }
  }
  const std::vector<FontRange> fonts = detail::spanFonts(text, renderer);
  const FontMetrics m = lineMetrics(*font, fonts);
  const std::vector<TextColorRange> colors = spanColors(text.spans, theme);
  std::vector<TextColorRange> inLine;
  std::vector<TextFontRange> fontsInLine;
  for (const PlacedLine& line : placeLines(text, *font, fonts, m, rect, lines)) {
    const std::size_t end = line.start + line.visible.size();
    colorsWithin(colors, line.start, end, inLine);
    fontsInLine.clear();
    for (const TextSpan& span : text.spans) {
      const std::size_t from = std::max<std::size_t>(span.begin, line.start);
      const std::size_t to = std::min<std::size_t>(span.end, end);
      if (from < to && span.font && renderer.font(span.font.id()) != nullptr) {
        fontsInLine.push_back({.begin = static_cast<std::uint32_t>(from - line.start), .end = static_cast<std::uint32_t>(to - line.start), .font = span.font.id()});
      }
    }
    renderer.drawText({.font = text.font.id(), .utf8 = line.visible, .position = line.pen, .size = text.size, .color = color, .layer = order.layer, .z = order.z, .stack = order.stack, .transform = world, .clip = clip.rect, .clipId = clip.id, .features = text.features, .colors = inLine, .fonts = fontsInLine, .direction = line.direction, .levels = line.levels});
    if (!text.spans.empty()) {
      underlineSpans(text.spans, text.size, colors, color, *line.run, line.start, line.visible.size(), line.pen,
                     {.layer = order.layer, .z = order.z, .stack = order.stack, .transform = world, .clip = clip.rect, .clipId = clip.id},
                     renderer);
    }
  }
}

void submitImage(flecs::entity entity, const ImageVisual& image, const LayoutRect* rect, const glm::mat3& world,
                 const EffectiveDrawOrder& order, const detail::SceneClip& outer, IRenderer& renderer) {
  const glm::vec2 size = rect != nullptr ? rect->size : image.size;
  const glm::vec2 center = rect != nullptr ? size * 0.5F : localCenter(image);
  detail::SceneClip clip = outer;
  if (image.cornerRadii != CornerRadii{0.0F}) {
    // Rounded corners are a clip of the image's own, the innermost. Images out of view
    // (avatars in a long list) register none.
    const glm::vec2 half = glm::abs(size) * 0.5F;
    const detail::ContainerClip rounded = detail::containerClip(world, center - half, center + half, image.cornerRadii);
    if (outer.rect && intersect(*outer.rect, rounded.bounds).empty()) {
      return;
    }
    clip = detail::clipInside(outer, rounded, renderer);
  }
  const Themed* themed = entity.try_get<Themed>();
  const glm::vec4 tint = themed != nullptr && themed->image ? themeOf(entity.world())[*themed->image] : image.tint;
  renderer.drawImage({.image = image.image.id(renderer.contentScale()), .center = center, .size = size, .uv = image.uv, .slices = image.slices, .sourceSize = image.image.size(), .repeatX = image.repeatX, .repeatY = image.repeatY, .tint = tint, .layer = order.layer, .z = order.z, .stack = order.stack, .transform = world, .clip = clip.rect, .clipId = clip.id});
}

constexpr float kScrollbarZ = 1000.0F;  // a scroll container's bars above its content

// drawSubtree(): a transform after the world transforms, and one layer and stack for all:
// the subtree's own layers, stacking contexts and z become steps of z, in the same order.
class SubtreePass {
 public:
  SubtreePass(flecs::entity entity, detail::StackScope scope, const SubtreeView& subtree)
      : view{subtree.transform}, order_{subtree.order} {
    collect(entity, scope);
    std::ranges::sort(used_);
    const auto twice = std::ranges::unique(used_);
    used_.erase(twice.begin(), twice.end());
    step_ = std::min(1.0F, kSubtreeDepth / static_cast<float>(used_.size() + 2));
  }
  [[nodiscard]] EffectiveDrawOrder operator()(const EffectiveDrawOrder& own) const {
    const auto place = std::ranges::lower_bound(used_, key(own)) - used_.begin() + 1;
    return {.layer = order_.layer, .stack = order_.stack, .z = order_.z + (static_cast<float>(place) * step_)};
  }

  glm::mat3 view;

 private:
  using Key = std::tuple<std::uint8_t, std::uint16_t, float>;
  static Key key(const EffectiveDrawOrder& order) { return {order.layer, order.stack, order.z}; }
  // The orders submitSubtree() draws with.
  void collect(flecs::entity entity, detail::StackScope scope) {
    if (entity.has<Hidden>()) {
      return;
    }
    scope = detail::enterScope(entity, scope);
    EffectiveDrawOrder own = detail::orderIn(entity, scope);
    used_.push_back(key(own));
    if (entity.has<ScrollContainer>()) {
      own.z += kScrollbarZ;
      used_.push_back(key(own));
    }
    entity.children([&](flecs::entity child) { collect(child, scope); });
  }

  EffectiveDrawOrder order_;
  std::vector<Key> used_;
  float step_{1.0F};
};

// What is the same for all entities of one pass.
struct ScenePass {
  IRenderer& renderer;
  const SubtreePass* subtree{nullptr};              // drawSubtree()
  const detail::LayoutTransitions* moving{nullptr};  // while something is on its way
};

// The clip of what is in an entity that grows (growingClip()).
struct UncoveredClip {
  detail::SceneClip content;
  detail::SceneClip beside{};
};

void submitSubtree(flecs::entity entity, const glm::mat3& parent, const detail::SceneClip& around, detail::StackScope scope,
                   const ScenePass& all) {
  if (entity.has<Hidden>()) {
    return;
  }
  IRenderer& renderer = all.renderer;
  const SubtreePass* pass = all.subtree;
  const detail::SceneClip& clip = around.beside != nullptr && detail::slidesUnder(entity) ? *around.beside : around;
  if (clip.empty()) {
    return;
  }
  const WorldTransform2D* placed = entity.try_get<WorldTransform2D>();
  const glm::mat3 world = placed == nullptr ? parent : pass != nullptr ? pass->view * placed->matrix : placed->matrix;
  scope = detail::enterScope(entity, scope);
  const EffectiveDrawOrder own = detail::orderIn(entity, scope);
  const EffectiveDrawOrder order = pass != nullptr ? (*pass)(own) : own;

  // Layouted entities fill their LayoutRect from the origin (their top-left corner), or what is seen
  // of it on the way to it (LayoutTransition); their content is where it will be, cut off (`content`)
  // where it does not show yet.
  const LayoutRect* laidOut = entity.try_get<LayoutRect>();
  const LayoutRect* rect = laidOut;
  std::optional<LayoutRect> onItsWay;
  const detail::LayoutTransitions::Offset* resizing = rect != nullptr ? detail::resizing(all.moving, entity) : nullptr;
  std::optional<UncoveredClip> uncovered;
  if (resizing != nullptr) {
    onItsWay = LayoutRect{.size = resizing->seen(rect->size), .contentMin = rect->contentMin};
    rect = &*onItsWay;
    if (const std::optional<detail::ContainerClip> coming = detail::growingClip(*resizing, world, laidOut->size)) {
      uncovered.emplace(UncoveredClip{.content = detail::clipInside(clip, *coming, renderer)});
      if (clip.beside != nullptr) {
        uncovered->beside = detail::clipInside(*clip.beside, *coming, renderer);
        uncovered->content.beside = &uncovered->beside;
      }
    }
  }
  const detail::SceneClip& content = uncovered ? uncovered->content : clip;
  const BoxVisual* box = entity.try_get<BoxVisual>();
  const GradientVisual* gradient = entity.try_get<GradientVisual>();
  const BorderVisual* border = entity.try_get<BorderVisual>();
  const std::optional<glm::vec4> borderTint = border != nullptr ? borderColor(entity, *border) : std::nullopt;
  const ImageVisual* image = entity.try_get<ImageVisual>();
  const CornerRadii radii = detail::cornerRadiiOf(entity, box, image);
  if (const Modal* modal = entity.try_get<Modal>(); modal != nullptr && modal->dim > 0.0F && pass == nullptr) {
    // The backdrop: the whole window, under the modal and everything in it.
    const glm::vec2 viewport = renderer.viewportSize();
    renderer.drawBox({.center = viewport * 0.5F, .size = viewport,
                      .color = {0.0F, 0.0F, 0.0F, std::min(modal->dim, 1.0F)}, .layer = order.layer,
                      .z = -std::numeric_limits<float>::max(), .stack = order.stack});
  }
  if (const ShadowVisual* shadow = entity.try_get<ShadowVisual>()) {
    // The box's rectangle (laid out, else its own), blurred, under everything else.
    std::optional<std::pair<glm::vec2, glm::vec2>> area;  // center, size
    if (rect != nullptr) {
      area = std::pair{rect->size * 0.5F, rect->size};
    } else if (box != nullptr) {
      area = std::pair{localCenter(*box), box->size};
    }
    const glm::vec4 color = shadow->color.value_or(themeOf(entity.world())[ThemeColor::Shadow]);
    if (area && color.a > 0.0F) {
      const glm::vec2 size = glm::max(area->second + (2.0F * shadow->spread), glm::vec2{0.0F});
      // Rounded corners grow with the spread (as in CSS); square ones stay square.
      const CornerRadii fitted = fitCornerRadii(area->second, radii);
      const CornerRadii grown = glm::mix(fitted, glm::max(fitted + shadow->spread, CornerRadii{0.0F}),
                                         glm::greaterThan(fitted, CornerRadii{0.0F}));
      renderer.drawBox({.center = area->first + shadow->offset, .size = size, .color = color,
                        .layer = order.layer, .z = order.z, .stack = order.stack, .transform = world,
                        .clip = clip.rect, .clipId = clip.id, .cornerRadii = grown, .blur = shadow->blur});
    }
  }
  // A box with a border and nothing between them is one quad: no fill color fringe
  // under the border's antialiased edge.
  const MaterialVisual* material = box != nullptr ? entity.try_get<MaterialVisual>() : nullptr;
  if (material != nullptr && material->material.empty()) {
    material = nullptr;
  }
  const bool combined = box != nullptr && material == nullptr && borderTint && gradient == nullptr &&
                        (rect != nullptr || (border->size == box->size && box->pivot == glm::vec2{0.0F})) &&
                        (!border->cornerRadii || *border->cornerRadii == radii);
  if (box != nullptr) {
    const glm::vec4 color = boxColor(entity, *box);
    const glm::vec2 size = rect != nullptr ? rect->size : box->size;
    const glm::vec2 center = rect != nullptr ? size * 0.5F : localCenter(*box);
    if (material != nullptr) {
      submitMaterial(entity, *material,
                     {.center = center, .size = size, .color = color, .layer = order.layer, .z = order.z, .stack = order.stack, .transform = world, .clip = clip.rect, .clipId = clip.id, .cornerRadii = radii},
                     renderer);
    } else if (color.a > 0.0F || combined) {
      renderer.drawBox({.center = center, .size = size, .color = color, .layer = order.layer,
                        .z = order.z, .stack = order.stack, .transform = world, .clip = clip.rect, .clipId = clip.id,
                        .cornerRadii = radii, .borderWidth = combined ? border->width : 0.0F,
                        .borderColor = combined ? *borderTint : glm::vec4{0.0F}});
    }
  }
  if (gradient != nullptr) {
    const glm::vec2 size = rect != nullptr ? rect->size : gradient->size;
    const glm::vec4 a = gradient->from;
    const glm::vec4 b = gradient->to;
    // Corners: top-left, top-right, bottom-right, bottom-left.
    const std::array<glm::vec4, 4> corners =
        gradient->vertical ? std::array<glm::vec4, 4>{a, a, b, b} : std::array<glm::vec4, 4>{a, b, b, a};
    renderer.drawBox({.center = size * 0.5F, .size = size, .layer = order.layer, .z = order.z,
                      .stack = order.stack, .transform = world, .clip = clip.rect, .clipId = clip.id, .cornerColors = corners,
                      .cornerRadii = gradient->cornerRadii.value_or(radii)});
  }
  if (borderTint && !combined) {
    const glm::vec2 size = rect != nullptr ? rect->size : border->size;
    renderer.drawBox({.center = size * 0.5F, .size = size, .color = glm::vec4{0.0F}, .layer = order.layer,
                      .z = order.z, .stack = order.stack, .transform = world, .clip = clip.rect, .clipId = clip.id,
                      .cornerRadii = border->cornerRadii.value_or(radii),
                      .borderWidth = border->width, .borderColor = *borderTint});
  }
  if (image != nullptr && image->image) {
    submitImage(entity, *image, rect, world, order, clip, renderer);
  }
  submitPathVisuals(entity, world, order, content, renderer);
  if (const AtlasPageVisual* atlas = entity.try_get<AtlasPageVisual>()) {
    renderer.debugDrawAtlasPage(atlas->page, glm::vec2{world * glm::vec3{0.0F, 0.0F, 1.0F}}, atlas->size,
                                order.layer);
  }
  if (const TextVisual* text = entity.try_get<TextVisual>()) {
    const Themed* themed = entity.try_get<Themed>();
    const flecs::world ecs = entity.world();
    const Theme& theme = themeOf(ecs);
    submitTextVisual(*text, themed != nullptr && themed->text ? theme[*themed->text] : text->color, theme, laidOut, lineRoom(laidOut, resizing), world, order, content, renderer);
  }
  if (const std::optional<detail::FieldView> field = detail::viewField(entity); field && rect != nullptr) {
    submitTextField(entity, *field, *laidOut, world, order, content, renderer);
  }
  // A scroll container (or ClipsChildren) clips everything inside it to its rectangle; a
  // scroll container then draws its bars. Rotated or rounded ones clip exactly (their
  // shape), the others to their rect.
  detail::SceneClip childClip = content;
  bool cutOff = uncovered.has_value();
  detail::SceneClip beside;
  const ScrollContainer* scroll = entity.try_get<ScrollContainer>();
  if (const std::optional<glm::vec2> clipSize = detail::childClipSize(entity, all.moving)) {
    cutOff = false;  // it always clips
    childClip = detail::clipInside(clip, detail::containerClip(world, glm::vec2{0.0F}, *clipSize, radii), renderer);
    if (scroll != nullptr && entity.has<detail::PinnedArea>()) {
      beside = detail::clipInside(childClip, detail::containerClip(world, detail::childClipStart(entity, true), *clipSize), renderer);
      childClip.beside = &beside;
    }
  }
  entity.children([&](flecs::entity child) {
    // The focus ring is a child that goes around the entity: not cut off with its content.
    submitSubtree(child, world, cutOff && child.has<FocusRing>() ? clip : childClip, scope, all);
  });
  if (scroll != nullptr && rect != nullptr && scroll->showScrollbars) {
    const EffectiveDrawOrder above{.layer = own.layer, .stack = own.stack, .z = own.z + kScrollbarZ};
    const EffectiveDrawOrder bar = pass != nullptr ? (*pass)(above) : above;
    for (int axis = 0; axis < 2; ++axis) {
      const glm::vec4 thumb = scrollbarThumb(*scroll, entity.get<ScrollState>(), axis);
      if (thumb.z > 0.0F && thumb.w > 0.0F) {
        renderer.drawBox({.center = glm::vec2{thumb.x, thumb.y} + (glm::vec2{thumb.z, thumb.w} * 0.5F),
                          .size = {thumb.z, thumb.w},
                          .color = scroll->scrollbarColor.value_or(themeOf(entity.world())[ThemeColor::Scrollbar]),
                          .layer = bar.layer, .z = bar.z, .stack = bar.stack, .transform = world,
                          .clip = childClip.rect, .clipId = childClip.id, .cornerRadii = glm::vec4{std::min(thumb.z, thumb.w) * 0.5F}});
      }
    }
  }
}

}  // namespace

void registerSceneComponents(const flecs::world& world) {
  world.component<FrameDemand>();
  if (!world.has<FrameDemand>()) {
    world.set<FrameDemand>({});
  }
  world.component<Transform2D>().add(flecs::With, flecs::OrderedChildren);
  world.component<WorldTransform2D>();
  world.component<DrawOrder>();
  world.component<StackingContext>();
  world.component<detail::StackRanks>();
  if (!world.has<detail::StackRanks>()) {
    world.set<detail::StackRanks>({});  // present from the start: marking it is never structural
  }
  // New windows open in front of their siblings, which also gives every context its own order.
  world.observer<StackingContext>("NewStackingContextsInFront")
      .event(flecs::OnSet)
      .each([](flecs::iter& it, std::size_t row, StackingContext& context) {
        detail::markStackingChanged(it.world());
        if (context.order == 0) {
          detail::raiseAmongSiblings(it.world().get_world().entity(it.entity(row).id()));
        }
      });
  // The context tree changes with contexts (and modals) coming and going and with reparenting.
  world.observer("StackingTreeChanged")
      .with<StackingContext>()
      .event(flecs::OnRemove)
      .each([](flecs::iter& it, std::size_t) { detail::markStackingChanged(it.world()); });
  world.observer("StackingTreeChangedByModal")
      .with<Modal>()
      .event(flecs::OnAdd)
      .event(flecs::OnRemove)
      .each([](flecs::iter& it, std::size_t) { detail::markStackingChanged(it.world()); });
  world.observer("StackingTreeChangedByParent")
      .with(flecs::ChildOf, flecs::Wildcard)
      .event(flecs::OnAdd)
      .event(flecs::OnRemove)
      .each([](flecs::iter& it, std::size_t) { detail::markStackingChanged(it.world()); });
  // Visuals bring a Transform2D along (flecs With): an entity that draws something needs no
  // empty Transform2D of its own, and inside a LayoutContainer it is laid out.
  const flecs::entity transform = world.component<Transform2D>();
  world.component<BoxVisual>().add(flecs::With, transform);
  world.component<MaterialVisual>().add(flecs::With, world.component<BoxVisual>());
  world.component<ShadowVisual>();
  world.component<BorderVisual>().add(flecs::With, transform);
  world.component<GradientVisual>().add(flecs::With, transform);
  world.component<ClipsChildren>();
  world.component<InteractiveColors>();
  registerThemeComponents(world);
  world.component<ImageVisual>().add(flecs::With, transform);
  world.component<AtlasPageVisual>().add(flecs::With, transform);
  world.component<PathVisual>().add(flecs::With, transform);
  world.component<PathThrough>().add(flecs::With, transform);
  world.component<PathImageVisual>();
  world.component<ChainVisual>();
  world.observer<PathImageVisual>("ResolvePathImage")
      .event(flecs::OnSet)
      .each([](flecs::entity entity, PathImageVisual& visual) { resolveImagePath(entity, visual.imagePath, visual.image); });
  world.observer<ChainVisual>("ResolveChainImages")
      .event(flecs::OnSet)
      .each([](flecs::entity entity, ChainVisual& visual) {
        resolveImagePath(entity, visual.imagePath, visual.image);
        resolveImagePath(entity, visual.alternatePath, visual.alternate);
      });
  world.observer<MaterialVisual>("ResolveMaterialImage")
      .event(flecs::OnSet)
      .each([](flecs::entity entity, MaterialVisual& visual) { resolveImagePath(entity, visual.imagePath, visual.image); });
  world.component<Materials>();
  if (!world.has<Materials>()) {
    world.set<Materials>({});
  }
  world.component<ImageAssets>();
  world.observer<ImageVisual>("ResolveImageVisual").event(flecs::OnSet).each(resolveImage);
  world.component<FontAssets>();
  world.observer<TextVisual>("ResolveTextFont")
      .event(flecs::OnSet)
      .each([](flecs::entity entity, TextVisual& text) {
        resolveFont(entity, text.fontPath, text.font);
        for (TextSpan& span : text.spans) {
          if (!span.fontPath.empty()) {  // else the text's font, not the default one
            resolveFont(entity, span.fontPath, span.font);
          }
        }
      });
  world.observer<TextField>("ResolveTextFieldFont")
      .event(flecs::OnSet)
      .each([](flecs::entity entity, TextField& field) { resolveFont(entity, field.fontPath, field.font); });
  world.component<TextVisual>().add(flecs::With, transform);
  world.component<Hidden>();
  world.component<WidgetPart>();
  world.component<MakesParts>();
}

void registerFontAssets(const flecs::world& world, IFontCache& cache,
                        const std::filesystem::path& defaultFontPath) {
  world.set<FontAssets>({&cache, defaultFontPath.empty() ? FontHandle{} : cache.load(defaultFontPath)});
}

void registerImageAssets(const flecs::world& world, IImageCache& cache) {
  world.set<ImageAssets>({&cache});
}

void registerMaterials(const flecs::world& world, IRenderer& renderer, std::span<const MaterialShader> shaders) {
  Materials& all = world.ensure<Materials>();
  for (const MaterialShader& shader : shaders) {
    const std::string name{shader.name};
    const std::array<const void*, 5> code{shader.glsl.data(), shader.essl.data(), shader.spirv.data(), shader.metal.data(), shader.dxbc.data()};
    if (const auto older = all.byName.find(name); older != all.byName.end()) {
      if (older->second.code != code) {
        detail::say(MessageLevel::Warning, "ecs", "another material \"%s\" replaces the one registered before", name.c_str());
      }
      renderer.removeMaterial(older->second.handle);
      all.byName.erase(older);
    }
    try {
      all.byName[name] = {.handle = renderer.addMaterial(shader), .usesTime = shader.usesTime, .code = code};
      all.missing.erase(name);
    } catch (const std::exception& error) {
      detail::say(MessageLevel::Warning, "ecs", "%s", error.what());
      all.missing.insert(name);
    }
  }
}

void shareAssets(const flecs::world& from, const flecs::world& to) {
  if (const Materials* materials = from.try_get<Materials>(); materials != nullptr) {
    to.set<Materials>(*materials);
  }
  if (const ImageAssets* images = from.try_get<ImageAssets>(); images != nullptr) {
    to.set<ImageAssets>(*images);
  }
  if (const FontAssets* fonts = from.try_get<FontAssets>(); fonts != nullptr) {
    to.set<FontAssets>(*fonts);
  }
}

IImageCache* imageCache(const flecs::world& world) {
  const ImageAssets* images = world.try_get<ImageAssets>();
  return images != nullptr ? images->cache : nullptr;
}

IFontCache* fontCache(const flecs::world& world) {
  const FontAssets* fonts = world.try_get<FontAssets>();
  return fonts != nullptr ? fonts->cache : nullptr;
}

std::optional<std::filesystem::path> assetRoot(const flecs::world& world) {
  if (const IImageCache* images = imageCache(world); images != nullptr) {
    return images->root();
  }
  if (const IFontCache* fonts = fontCache(world); fonts != nullptr) {
    return fonts->root();
  }
  return std::nullopt;
}

void updateWorldTransforms(flecs::entity root) {
  PLUM_ZONE_SCOPED;
  updateWorldTransforms(root, glm::mat3{1.0F});
}

void updateWorldTransforms(flecs::entity entity, const glm::mat3& parentWorld) {
  if (const detail::LayoutTransitions* moving = detail::runningTransitions(entity.world())) {
    updateMovingSubtree(entity, parentWorld, *moving);
  } else {
    updateSubtree(entity, parentWorld);
  }
}

namespace {

void placeNextTo(flecs::entity child, flecs::entity sibling, bool after) {
  const flecs::entity parent = sibling.parent();
  if (child == sibling || parent.id() == 0) {
    return;
  }
  const flecs::entity left = child.parent();
  if (left != parent) {
    child.child_of(parent);
  }
  std::vector<flecs::entity_t> order;
  parent.children([&](flecs::entity c) {
    if (c != child) {
      if (c == sibling && !after) {
        order.push_back(child.id());
      }
      order.push_back(c.id());
      if (c == sibling && after) {
        order.push_back(child.id());
      }
    }
  });
  const flecs::world world = parent.world().get_world();
  ecs_set_child_order(world.c_ptr(), parent.id(), order.data(), static_cast<std::int32_t>(order.size()));
  markLayoutDirty(parent);  // a new order: no event tells layout
  if (const detail::TemplateSteps* templates = detail::linkedModules().templates; templates != nullptr) {
    templates->childrenPlaced(parent);  // nor templates
    if (left != parent && left.id() != 0) {
      templates->childrenPlaced(left);
    }
  }
}

}  // namespace

std::optional<glm::vec2> toLocal(flecs::entity entity, glm::vec2 point) {
  const WorldTransform2D* world = entity.try_get<WorldTransform2D>();
  return world != nullptr ? detail::toLocal(world->matrix, point) : std::nullopt;
}

flecs::entity stackingContextOf(flecs::entity entity) {
  flecs::entity outermost;
  for (flecs::entity e = entity; e.id() != 0 && e.is_alive(); e = e.parent()) {
    if (e.has<StackingContext>()) {
      outermost = e;
    }
  }
  return outermost;
}

flecs::entity nearestStackingContext(flecs::entity entity) {
  for (flecs::entity e = entity; e.id() != 0 && e.is_alive(); e = e.parent()) {
    if (e.has<StackingContext>()) {
      return e;
    }
  }
  return {};
}

void bringToFront(flecs::entity context) {
  for (flecs::entity c = context; c.id() != 0; c = detail::parentContext(c)) {
    detail::raiseAmongSiblings(c);
  }
}

namespace {

// The scope `entity` is in, its own stacking context included.
detail::StackScope scopeAt(flecs::entity entity) {
  detail::StackScope scope;
  const flecs::entity context = nearestStackingContext(entity);
  if (context.id() != 0) {
    // The layer of the root of its context tree, the stack of the nearest context.
    flecs::entity treeRoot = context;
    for (flecs::entity p = detail::parentContext(treeRoot); p.id() != 0; p = detail::parentContext(p)) {
      treeRoot = p;
    }
    scope = {.active = true, .layer = treeRoot.has<DrawOrder>() ? treeRoot.get<DrawOrder>().layer : std::uint8_t{0},
             .stack = detail::stackRank(context).rank};
  }
  return scope;
}

}  // namespace

EffectiveDrawOrder effectiveDrawOrder(flecs::entity entity) { return detail::orderIn(entity, scopeAt(entity)); }

void placeBefore(flecs::entity child, flecs::entity sibling) { placeNextTo(child, sibling, false); }
void placeAfter(flecs::entity child, flecs::entity sibling) { placeNextTo(child, sibling, true); }

void submitDrawables(flecs::entity root, IRenderer& renderer) {
  PLUM_ZONE_SCOPED;
  submitSubtree(root, glm::mat3{1.0F}, detail::SceneClip{}, detail::StackScope{},
                {.renderer = renderer, .moving = detail::runningTransitions(root.world())});
}

void drawSubtree(flecs::entity entity, IRenderer& renderer, const SubtreeView& view) {
  PLUM_ZONE_SCOPED;
  glm::mat3 parent{1.0F};
  for (flecs::entity p = entity.parent(); p.id() != 0; p = p.parent()) {
    if (const WorldTransform2D* world = p.try_get<WorldTransform2D>()) {
      parent = world->matrix;
      break;
    }
  }
  // In the stacking context around it: nested ones keep that one's layer.
  const detail::StackScope scope = scopeAt(entity.parent());
  const SubtreePass pass{entity, scope, view};
  submitSubtree(entity, view.transform * parent, detail::SceneClip{.rect = view.clip}, scope,
                {.renderer = renderer, .subtree = &pass, .moving = detail::runningTransitions(entity.world())});
}

std::vector<TextArea> textAreas(flecs::entity entity, std::size_t begin, std::size_t end) {
  std::vector<TextArea> areas;
  const TextVisual* text = entity.try_get<TextVisual>();
  const std::shared_ptr<SlugFont> font = text != nullptr ? text->font.font() : nullptr;
  if (font == nullptr) {
    return areas;
  }
  const std::vector<FontRange> fonts = detail::spanFonts(*text, [](const FontHandle& handle) { return handle.font(); });
  const FontMetrics m = lineMetrics(*font, fonts);
  const LayoutRect* rect = entity.try_get<LayoutRect>();
  for (const PlacedLine& line : placeLines(*text, *font, fonts, m, rect, lineRoom(rect, resizingOffset(entity)))) {
    const std::size_t from = std::max(begin, line.start);
    const std::size_t to = std::min(end, line.start + line.visible.size());
    if (from >= to) {
      continue;
    }
    for (const glm::vec2 x : line.run->spans(from - line.start, to - line.start)) {
      areas.push_back({.min = line.pen + (glm::vec2{x.x, -m.ascender} * text->size),
                       .size = glm::vec2{x.y - x.x, m.ascender - m.descender} * text->size});
    }
  }
  return areas;
}

std::optional<std::size_t> textOffsetAt(flecs::entity entity, glm::vec2 point) {
  const TextVisual* text = entity.try_get<TextVisual>();
  const std::shared_ptr<SlugFont> font = text != nullptr ? text->font.font() : nullptr;
  const std::optional<glm::vec2> local = detail::toLocal(entity, point);
  if (font == nullptr || !local || text->size <= 0.0F) {
    return std::nullopt;
  }
  const std::vector<FontRange> fonts = detail::spanFonts(*text, [](const FontHandle& handle) { return handle.font(); });
  const FontMetrics m = lineMetrics(*font, fonts);
  const LayoutRect* rect = entity.try_get<LayoutRect>();
  for (const PlacedLine& line : placeLines(*text, *font, fonts, m, rect, lineRoom(rect, resizingOffset(entity)))) {
    const glm::vec2 at = (*local - line.pen) / text->size;  // em from the pen, y down
    if (at.y < -m.ascender || at.y >= m.lineGap - m.descender) {
      continue;
    }
    const ShapedRun& run = *line.run;
    for (std::size_t i = 0; i + 1 < run.boundaries.size(); ++i) {
      if (at.x >= run.lefts[i] && at.x < run.lefts[i] + run.advances[i]) {
        return line.start + run.boundaries[i];
      }
    }
    return std::nullopt;
  }
  return std::nullopt;
}

void renderScene(flecs::entity root, IRenderer& renderer) {
  updateWorldTransforms(root);
  submitDrawables(root, renderer);
}

}  // namespace plum
