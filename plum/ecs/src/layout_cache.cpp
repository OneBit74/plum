// SPDX-License-Identifier: MPL-2.0
// Reusing layouts: dirty roots, and what each laid-out entity's last layout read.
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <string_view>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "plum/core/profiling.hpp"
#include "text_spans.hpp"
#include "plum/core/message.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "layout_store.hpp"

namespace plum {

/// What layout read from an entity the last time its root was laid out.
struct LayoutInputs {
  std::optional<LayoutItem> item;
  std::optional<LayoutContainer> container;
  bool hasText{false};
  std::string text;
  float textSize{0.0F};
  FontId textFont{kNoFont};
  std::vector<detail::SpanFont> spanFonts;
  std::string textFeatures;
  TextDirection textDirection{TextDirection::Auto};
  bool wrap{false};
  std::optional<glm::vec2> imageSize;
  std::optional<glm::vec2> pathSize;
  bool hasScroll{false};
  glm::vec2 scrollOffset{0.0F};
  bool scrollVertical{false};
  bool scrollHorizontal{false};
  bool showScrollbars{false};
  DrawOrder scrollOrder;  // the scrollbar tracks follow the container's
  bool hasField{false};
  std::string placeholder;
  std::optional<std::string> readOnlyText;  // the size of the others does not depend on it
  float fieldSize{0.0F};
  FontId fieldFont{kNoFont};
  std::string fieldFeatures;
  TextDirection fieldDirection{TextDirection::Auto};
  bool multiline{false};
  int rows{0};
  glm::vec2 padding{0.0F};
};

namespace {

std::atomic<std::uint64_t> processMismatches{0};

// The cached query that compares inputs (a world singleton).
struct LayoutInputsQuery {
  flecs::query<LayoutInputs, const LayoutItem*, const LayoutContainer*, const TextVisual*,
               const ImageVisual*, const PathVisual*, const ScrollContainer*, const ScrollState*, const TextField*, const DrawOrder*>
      query;
};

// What the world keeps between layouts (a world singleton).
struct KeptLayouts {
  std::shared_ptr<detail::LayoutStore> store;
};

DrawOrder orderOf(const DrawOrder* order) { return order != nullptr ? *order : DrawOrder{}; }

// A field without a size of its own has the theme's: another theme is another input.
float sizeIn(const TextField& field, float themeSize) { return field.textSize > 0.0F ? field.textSize : themeSize; }

glm::vec2 offsetOf(const ScrollState* scrolled) { return scrolled != nullptr ? scrolled->offset : glm::vec2{0.0F}; }

bool same(const LayoutInputs& in, const LayoutItem* item, const LayoutContainer* container, const TextVisual* text,
          const ImageVisual* image, const PathVisual* path, const ScrollContainer* scroll, const ScrollState* scrolled, const TextField* field,
          const DrawOrder* order, float themeSize) {
  if (in.item.has_value() != (item != nullptr) || (item != nullptr && *in.item != *item)) {
    return false;
  }
  if (in.container.has_value() != (container != nullptr) || (container != nullptr && *in.container != *container)) {
    return false;
  }
  if (in.hasText != (text != nullptr) ||
      (text != nullptr && (in.text != text->text || in.textSize != text->size || in.textFont != text->font.id() ||
                           in.textFeatures != text->features || in.wrap != text->wrap ||
                           in.textDirection != text->direction ||
                           !detail::sameSpanFonts(in.spanFonts, text->spans)))) {
    return false;
  }
  if (in.imageSize.has_value() != (image != nullptr) || (image != nullptr && *in.imageSize != image->size)) {
    return false;
  }
  // The path keeps its bounds: nothing goes through its points here.
  if (in.pathSize.has_value() != (path != nullptr) || (path != nullptr && *in.pathSize != detail::pathSize(*path, item))) {
    return false;
  }
  if (in.hasScroll != (scroll != nullptr) ||
      (scroll != nullptr && (in.scrollOffset != offsetOf(scrolled) || in.scrollVertical != scroll->vertical ||
                             in.scrollHorizontal != scroll->horizontal || in.showScrollbars != scroll->showScrollbars ||
                             in.scrollOrder.layer != orderOf(order).layer || in.scrollOrder.z != orderOf(order).z))) {
    return false;
  }
  return in.hasField == (field != nullptr) &&
         (field == nullptr || (in.placeholder == field->placeholder && in.readOnlyText.has_value() == field->readOnly &&
                               (!field->readOnly || *in.readOnlyText == field->text) && in.fieldSize == sizeIn(*field, themeSize) &&
                               in.fieldFont == field->font.id() && in.fieldFeatures == field->features &&
                               in.fieldDirection == field->direction &&
                               in.multiline == field->multiline && in.rows == field->rows && in.padding == field->padding));
}

LayoutInputs capture(const LayoutItem* item, const LayoutContainer* container, const TextVisual* text,
                     const ImageVisual* image, const PathVisual* path, const ScrollContainer* scroll, const ScrollState* scrolled, const TextField* field,
                     const DrawOrder* order, float themeSize) {
  LayoutInputs in;
  if (item != nullptr) {
    in.item = *item;
  }
  if (container != nullptr) {
    in.container = *container;
  }
  if (text != nullptr) {
    in.hasText = true;
    in.text = text->text;
    in.textSize = text->size;
    in.textFont = text->font.id();
    for (const TextSpan& span : text->spans) {
      if (span.font) {
        in.spanFonts.push_back({span.begin, span.end, span.font.id()});
      }
    }
    in.textFeatures = text->features;
    in.textDirection = text->direction;
    in.wrap = text->wrap;
  }
  if (image != nullptr) {
    in.imageSize = image->size;
  }
  if (path != nullptr) {
    in.pathSize = detail::pathSize(*path, item);
  }
  if (scroll != nullptr) {
    in.hasScroll = true;
    in.scrollOffset = offsetOf(scrolled);
    in.scrollVertical = scroll->vertical;
    in.scrollHorizontal = scroll->horizontal;
    in.showScrollbars = scroll->showScrollbars;
    in.scrollOrder = orderOf(order);
  }
  if (field != nullptr) {
    in.hasField = true;
    in.placeholder = field->placeholder;
    if (field->readOnly) {
      in.readOnlyText = field->text;
    }
    in.fieldSize = sizeIn(*field, themeSize);
    in.fieldFont = field->font.id();
    in.fieldFeatures = field->features;
    in.fieldDirection = field->direction;
    in.multiline = field->multiline;
    in.rows = field->rows;
    in.padding = field->padding;
  }
  return in;
}

LayoutInputs capture(flecs::entity e) {
  return capture(e.try_get<LayoutItem>(), e.try_get<LayoutContainer>(), e.try_get<TextVisual>(),
                 e.try_get<ImageVisual>(), e.try_get<PathVisual>(), e.try_get<ScrollContainer>(), e.try_get<ScrollState>(), e.try_get<TextField>(), e.try_get<DrawOrder>(),
                 themeOf(e.world()).textSize);
}

// The entities a root's layout reads: the root and, through containers, the children it
// arranges (Hidden ones too: showing them again must be noticed). Children of other items
// and Floating children belong to layouts of their own.
template <typename Visit>
void walkLaidOut(flecs::entity e, Visit&& visit) {
  visit(e);
  if (!e.has<LayoutContainer>()) {
    return;
  }
  e.children([&](flecs::entity child) {
    if ((child.has<Transform2D>() || child.has<LayoutItem>()) && !child.has<Floating>()) {
      walkLaidOut(child, visit);
    }
  });
}

// Marks the entity's root and its parent's (a child that became Hidden or Floating, was
// added or removed, changes how its parent arranges).
void markWithParent(flecs::entity e) {
  markLayoutDirty(e);
  if (e.parent().is_valid()) {
    markLayoutDirty(e.parent());
  }
}

}  // namespace

std::uint64_t layoutMismatchesInProcess() { return processMismatches.load(); }

void markLayoutDirty(flecs::entity entity) {
  // Not while the world is destroyed (see markStackingChanged): LayoutCache may be gone.
  if (!entity.is_valid() || ecs_should_quit(entity.world().get_world().c_ptr()) || !entity.is_alive()) {
    return;
  }
  flecs::entity e{entity.world().get_world(), entity.id()};
  const KeptLayouts* kept = e.world().try_get<KeptLayouts>();
  for (;;) {
    if (kept != nullptr) {
      kept->store->invalidate(e.id());  // everything around the change; the rest is reused
    }
    const flecs::entity parent = e.parent();
    if (!parent.is_valid() || !parent.has<LayoutContainer>() || e.has<Floating>()) {
      break;
    }
    e = parent;
  }
  if (LayoutCache* cache = e.try_get_mut<LayoutCache>()) {
    cache->dirty = true;  // data only: no structural change (safe in observers and handlers)
  }
}

void detectLayoutChanges(const flecs::world& world) {
  PLUM_ZONE_SCOPED;
  const LayoutInputsQuery* inputs = world.try_get<LayoutInputsQuery>();
  if (inputs == nullptr) {
    return;
  }
  std::vector<flecs::entity> changed;
  // A changed entity's copy is brought up to date here: its root is laid out this frame
  // and reads exactly these values.
  const float themeSize = themeOf(world).textSize;
  inputs->query.each([&](flecs::entity e, LayoutInputs& in, const LayoutItem* item, const LayoutContainer* container,
                         const TextVisual* text, const ImageVisual* image, const PathVisual* path, const ScrollContainer* scroll,
                         const ScrollState* scrolled, const TextField* field, const DrawOrder* order) {
    if (!same(in, item, container, text, image, path, scroll, scrolled, field, order, themeSize)) {
      in = capture(item, container, text, image, path, scroll, scrolled, field, order, themeSize);
      changed.push_back(e);
    }
  });
  for (const flecs::entity e : changed) {
    markLayoutDirty(e);
  }
}

const detail::LayoutNode* detail::keptLayoutNode(flecs::entity entity) {
  const KeptLayouts* kept = entity.world().try_get<KeptLayouts>();
  return kept != nullptr ? kept->store->find(entity.id()) : nullptr;
}

void detail::detectLayoutChangesIn(flecs::entity entity) {
  if (const LayoutInputs* known = entity.try_get<LayoutInputs>()) {
    const bool unchanged = same(*known, entity.try_get<LayoutItem>(), entity.try_get<LayoutContainer>(), entity.try_get<TextVisual>(),
                                entity.try_get<ImageVisual>(), entity.try_get<PathVisual>(), entity.try_get<ScrollContainer>(),
                                entity.try_get<ScrollState>(), entity.try_get<TextField>(), entity.try_get<DrawOrder>(),
                                themeOf(entity.world()).textSize);
    if (!unchanged) {
      entity.set<LayoutInputs>(capture(entity));
      markLayoutDirty(entity);
    }
  }
  entity.children([](flecs::entity child) { detectLayoutChangesIn(child); });
}

std::optional<float> detail::naturalWidth(flecs::entity entity) {
  const LayoutNode* node = keptLayoutNode(entity);
  return node != nullptr && node->measured[0].valid ? std::optional{node->measured[0].content.x} : std::nullopt;
}

void detail::dropKeptLayout(flecs::entity root) {
  const KeptLayouts* kept = root.world().try_get<KeptLayouts>();
  if (kept == nullptr || kept->store->find(root.id()) == nullptr) {
    return;
  }
  LayoutStore& store = *kept->store;
  walkLaidOut(root, [&](flecs::entity e) { store.invalidate(e.id()); });
  for (flecs::entity e = root.parent(); e.is_valid(); e = e.parent()) {
    store.invalidate(e.id());
  }
}

namespace {

struct Placed {
  flecs::entity e;
  glm::vec2 position;
  LayoutRect rect;
};

bool differs(glm::vec2 a, glm::vec2 b) { return glm::any(glm::greaterThan(glm::abs(a - b), glm::vec2{1e-3F})); }

// Compares the layout in place (reused, or partly) with one from scratch.
void verifyLayout(flecs::entity root, glm::vec2 available, const IRenderer& renderer, LayoutCacheStats& stats) {
  std::vector<Placed> before;
  walkLaidOut(root, [&](flecs::entity e) {
    const LayoutRect* rect = e.try_get<LayoutRect>();
    if (rect != nullptr && !e.has<Hidden>() && !e.has<BeingDragged>()) {
      before.push_back({e, e.get<Transform2D>().position, *rect});
    }
  });
  // In a store of its own: what the world keeps goes on being used, and so being checked,
  // over many partial layouts.
  detail::LayoutStore fresh;
  detail::layOut(root, available, renderer, fresh);
  for (const Placed& p : before) {
    const glm::vec2 position = p.e.get<Transform2D>().position;
    const LayoutRect rect = p.e.get<LayoutRect>();
    if (!differs(position, p.position) && !differs(rect.size, p.rect.size) &&
        !differs(rect.contentMin, p.rect.contentMin)) {
      continue;
    }
    ++stats.mismatches;
    detail::dropKeptLayout(root);  // the fresh layout is in place now
    if (!stats.quiet) {
      ++processMismatches;
      detail::say(MessageLevel::Warning, "layout cache",
                  "stale layout under root %llu: entity %llu at (%.1f, %.1f) size (%.1f, %.1f), "
                  "fresh (%.1f, %.1f) size (%.1f, %.1f)",
                  static_cast<unsigned long long>(root.id()), static_cast<unsigned long long>(p.e.id()),
                  static_cast<double>(p.position.x), static_cast<double>(p.position.y),
                  static_cast<double>(p.rect.size.x), static_cast<double>(p.rect.size.y),
                  static_cast<double>(position.x), static_cast<double>(position.y), static_cast<double>(rect.size.x),
                  static_cast<double>(rect.size.y));
    }
    break;  // one line per stale root
  }
}

// Copies of what layout read, for entities that have none yet (detectLayoutChanges() keeps
// the others up to date). A layout reads the values detection saw this frame; changes made
// after it are found next frame. New entities are items of containers measured just now.
void captureNew(flecs::entity e, const detail::LayoutStore& store) {
  if (!e.has<LayoutInputs>()) {
    e.set<LayoutInputs>(capture(e));
  }
  const detail::LayoutNode* node = store.find(e.id());
  if (node == nullptr || node->layout != store.layout || !e.has<LayoutContainer>()) {
    return;
  }
  e.children([&](flecs::entity child) {
    if ((child.has<Transform2D>() || child.has<LayoutItem>()) && !child.has<Floating>()) {
      captureNew(child, store);
    }
  });
}

}  // namespace

bool updateLayoutIfChanged(flecs::entity root, glm::vec2 available, const IRenderer& renderer) {
  const flecs::world world = root.world();
  const float scale = renderer.contentScale() > 0.0F ? renderer.contentScale() : 1.0F;
  const LayoutCache* cache = root.try_get<LayoutCache>();
  // From scratch the first time, and when positions round to other pixels.
  const bool full = cache == nullptr || cache->contentScale != scale || !root.has<LayoutRect>();
  const bool due = full || cache->dirty || cache->available != available;
  LayoutCacheStats& stats = world.ensure<LayoutCacheStats>();
  if (!due && !stats.verify) {
    ++stats.reused;
    return false;
  }
  PLUM_ZONE_SCOPED_N("Lay out root");
  PLUM_ZONE_TEXT(due ? "changed" : "verify", due ? 7U : 6U);
  if (due) {
    if (full) {
      detail::dropKeptLayout(root);
    }
    const std::shared_ptr<detail::LayoutStore> store = world.get<KeptLayouts>().store;
    detail::layOut(root, available, renderer, *store);
    root.set<LayoutCache>({.dirty = false, .available = available, .contentScale = scale});
    captureNew(root, *store);
    ++stats.laidOut;
    stats.measured += store->measured;
    stats.arranged += store->arranged;
  } else {
    ++stats.reused;
  }
  if (stats.verify) {
    verifyLayout(root, available, renderer, stats);
    root.set<LayoutCache>({.dirty = false, .available = available, .contentScale = scale});
  }
  return due;
}

namespace detail {

void registerLayoutCache(const flecs::world& world) {
  world.component<LayoutCache>();
  world.component<LayoutInputs>();
  world.component<LayoutCacheStats>();
  if (!world.has<LayoutCacheStats>()) {
    // PLUM_VERIFY_LAYOUT=1: check every reused layout (tests run with it).
    const char* verify = std::getenv("PLUM_VERIFY_LAYOUT");
    world.set<LayoutCacheStats>({.verify = verify != nullptr && std::string_view{verify} == "1"});
  }
  world.component<KeptLayouts>();
  if (!world.has<KeptLayouts>()) {
    world.set<KeptLayouts>({std::make_shared<LayoutStore>()});
  }
  // An entity's results go with it (every entity with results has a copy of its inputs).
  world.observer<const LayoutInputs>("LayoutResultsDropped")
      .event(flecs::OnRemove)
      .each([store = world.get<KeptLayouts>().store](flecs::entity e, const LayoutInputs&) { store->erase(e.id()); });
  world.component<LayoutInputsQuery>();
  world.set<LayoutInputsQuery>(
      {world.query_builder<LayoutInputs, const LayoutItem*, const LayoutContainer*, const TextVisual*,
                           const ImageVisual*, const PathVisual*, const ScrollContainer*, const ScrollState*, const TextField*, const DrawOrder*>()
           .cached()
           .build()});
  // Structure changes that values cannot show: children added or removed, and what makes
  // a child count (Hidden, Floating, a transform or rules) or keeps its position (a drag).
  world.observer("LayoutChildAddedOrRemoved")
      .with(flecs::ChildOf, flecs::Wildcard)
      .event(flecs::OnAdd)
      .event(flecs::OnRemove)
      .each([](flecs::entity e) { markWithParent(e); });
  const auto structural = [&world](flecs::entity component) {
    world.observer().with(component).event(flecs::OnAdd).event(flecs::OnRemove).each([](flecs::entity e) {
      markWithParent(e);
    });
  };
  structural(world.component<Hidden>());
  structural(world.component<Floating>());
  structural(world.component<BeingDragged>());
  structural(world.component<Transform2D>());
  structural(world.component<LayoutItem>());
  structural(world.component<LayoutContainer>());
  structural(world.component<TextVisual>());
  structural(world.component<ImageVisual>());
  structural(world.component<PathVisual>());
  structural(world.component<ScrollContainer>());
}

}  // namespace detail

}  // namespace plum
