// SPDX-License-Identifier: MPL-2.0
// The Inspector's entity tree: TreeView items for the application's entities (entity_tree.hpp).
#include "entity_tree.hpp"

#include <algorithm>
#include <cctype>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>

#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/template_groups.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/ui_texture.hpp"

#include "asset_browser.hpp"
#include "panel_parts.hpp"
#include "widget_kind.hpp"

namespace plum::dev {
namespace {

constexpr std::size_t kQuoteBytes = 24;  // text shown in a label, at most

bool internal(flecs::entity e) { return e.has(flecs::Observer) || e.has(flecs::System) || e.has(flecs::Query); }

bool hiddenPart(flecs::entity e, const EntityTreeFilter& filter) {
  return !filter.widgetParts && e.has<WidgetPart>();
}

// Calls `f` for each child of `e` the tree lists, in order: hidden widget parts are
// replaced by their own listed children, internals are left out with their subtrees.
template <typename F>
void forShownChildren(flecs::entity e, const EntityTreeFilter& filter, F& f) {
  e.children([&](flecs::entity child) {
    if (!filter.internals && internal(child)) {
      return;
    }
    if (hiddenPart(child, filter)) {
      forShownChildren(child, filter, f);
    } else {
      f(child);
    }
  });
}

bool anyShownChild(flecs::entity e, const EntityTreeFilter& filter) {
  bool found = false;
  auto mark = [&found](flecs::entity) { found = true; };
  forShownChildren(e, filter, mark);
  return found;
}

// `text` cut to kQuoteBytes (not inside a UTF-8 sequence), on one line, in quotes.
std::string inQuotes(std::string_view text) {
  std::string shown{text.substr(0, kQuoteBytes)};
  if (text.size() > kQuoteBytes) {
    while (!shown.empty() && (static_cast<unsigned char>(shown.back()) & 0xC0U) == 0x80U) {
      shown.pop_back();  // a continuation byte: drop the cut character
    }
    if (!shown.empty() && (static_cast<unsigned char>(shown.back()) & 0x80U) != 0) {
      shown.pop_back();  // its lead byte
    }
    shown += "\xE2\x80\xA6";  // U+2026 ellipsis
  }
  std::ranges::replace(shown, '\n', ' ');
  return "\"" + shown + "\"";
}

// What the entity is, and its text where it has one.
struct Kind {
  std::string name;
  std::optional<std::string> text;
  std::optional<EntityIcon> icon{};
  bool holds{false};  // it only places others
};

Kind kindOf(flecs::entity e) {
  if (const auto* window = e.try_get<NativeWindow>()) {
    return {"Window", window->title, EntityIcon::Window};
  }
  if (e.has<UiTexture>()) {
    return {"UI texture", {}, EntityIcon::Window};
  }
  if (const auto* button = e.try_get<Button>()) {
    const auto* label = button->label.is_alive() ? button->label.try_get<TextVisual>() : nullptr;
    return {"Button", label != nullptr ? std::optional{label->text} : std::nullopt, EntityIcon::Button};
  }
  if (const auto* checkbox = e.try_get<Checkbox>()) {
    return {"Checkbox", checkbox->label, EntityIcon::Control};
  }
  if (const auto* toggle = e.try_get<ToggleSwitch>()) {
    return {"Switch", toggle->label, EntityIcon::Control};
  }
  if (std::optional<std::string> widget = detail::widgetNameOf(e)) {
    return {std::move(*widget), {}, EntityIcon::Control};
  }
  if (e.has<TabBar>()) {
    return {"TabBar", {}, EntityIcon::Control};
  }
  if (e.has<Tab>()) {
    return {"Tab", {}, EntityIcon::Control};
  }
  if (e.has<TextField>()) {
    return {"TextField", {}, EntityIcon::Control};
  }
  if (e.has<ResizeHandle>()) {
    return {"ResizeHandle", {}, EntityIcon::Control};
  }
  if (e.has<ScrollContainer>()) {
    return {"ScrollContainer", {}};
  }
  if (internal(e)) {
    return {e.has(flecs::Observer) ? "Observer" : e.has(flecs::System) ? "System" : "Query", {}};
  }
  if (const auto* text = e.try_get<TextVisual>()) {
    return {"Text", text->text, EntityIcon::Text};
  }
  if (e.has<ImageVisual>()) {
    return {"Image", {}, EntityIcon::Image};
  }
  if (e.has<PathVisual>() || e.has<ChainVisual>()) {
    return {"Path", {}, EntityIcon::Path};
  }
  if (const auto* container = e.try_get<LayoutContainer>()) {
    if (!container->columns.empty()) {
      return {.name = "Grid", .text = {}, .holds = true};
    }
    return {.name = container->direction == LayoutDirection::Row ? "Row" : "Column", .text = {}, .holds = true};
  }
  if (e.has<BoxVisual>()) {
    return {"Box", {}, EntityIcon::Box};
  }
  if (e.parent().id() == 0 && e.has<Transform2D>()) {
    return {"Root", {}};
  }
  return {"Entity", {}};
}

// The first text directly inside a row, a column or a grid, which are told apart by it: "" for
// none among its first children (a long list is not looked through in every frame).
std::string textInside(flecs::entity e) {
  constexpr int kLooked = 8;
  int looked = 0;
  std::string found;
  ecs_iter_t it = ecs_children(e.world(), e);
  while (ecs_children_next(&it)) {
    for (int i = 0; i < it.count; ++i) {
      const flecs::entity child{e.world(), it.entities[i]};
      const TextVisual* text = child.has<WidgetPart>() ? nullptr : child.try_get<TextVisual>();
      if (text != nullptr) {
        found = text->text;
      }
      if (!found.empty() || ++looked == kLooked) {
        ecs_iter_fini(&it);
        return found;
      }
    }
  }
  return found;
}

std::string partName(flecs::entity e) {
  const Part* part = e.try_get<Part>();
  return part != nullptr ? part->name : std::string{};
}

std::uint32_t indexOf(flecs::entity e) { return static_cast<std::uint32_t>(e.id()); }

// `mark`: what stands before what the entity is, after its part's name.
std::string labelOf(flecs::entity entity, const std::string& mark) {
  std::string label = partName(entity);
  bool named = !label.empty();
  if (named) {
    label += ": ";
  }
  label += mark;
  if (const char* name = entity.name().c_str(); name != nullptr && *name != '\0') {
    label += std::string{name} + " ";
    named = true;
  }
  const Kind kind = kindOf(entity);
  label += kind.name;
  if (kind.text) {
    label += " " + inQuotes(*kind.text);
  } else if (kind.holds && !named) {
    if (const std::string text = textInside(entity); !text.empty()) {
      label += " " + inQuotes(text);
    }
  }
  return label + "  #" + std::to_string(indexOf(entity));
}

std::string rowLabel(flecs::entity e) { return labelOf(e, instanceMark(e)); }

int iconIndex(flecs::entity e) {
  const std::optional<EntityIcon> icon = entityIcon(e);
  return icon ? static_cast<int>(*icon) : -1;
}

struct Builder {
  const EntityTreeFilter& filter;
  std::unordered_set<std::uint64_t> expanded;
  std::vector<TreeItem> items;

  void add(flecs::entity e, int depth) {
    TreeItem item{.key = e.id(), .label = rowLabel(e), .depth = depth, .icon = iconIndex(e)};
    if (!expanded.contains(e.id())) {
      item.hasChildren = anyShownChild(e, filter);
      items.push_back(std::move(item));
      return;
    }
    items.push_back(std::move(item));
    auto child = [this, depth](flecs::entity c) { add(c, depth + 1); };
    forShownChildren(e, filter, child);
  }

  // Lists `e` if it or a descendant matches the filter text; returns whether it did.
  bool addMatching(flecs::entity e, int depth) {
    const std::size_t at = items.size();
    items.push_back({.key = e.id(), .label = rowLabel(e), .depth = depth, .icon = iconIndex(e)});
    bool listed = containsText(items.back().label, filter.text);
    auto child = [&](flecs::entity c) { listed = addMatching(c, depth + 1) || listed; };
    forShownChildren(e, filter, child);
    if (!listed) {
      items.resize(at);
    }
    return listed;
  }
};

}  // namespace

// Told apart by shape and by color; pictures and text as in the Assets panel.
std::vector<TreeIcon> entityIcons() {
  const std::vector<TreeIcon> assets = assetIcons();
  Path window;  // with its title bar
  window.addRoundedRect({1.5F, 2.5F}, {14.5F, 13.5F}, 1.5F).moveTo({1.5F, 5.8F}).lineTo({14.5F, 5.8F});
  Path button;  // with its label
  button.addRoundedRect({1.0F, 4.0F}, {15.0F, 12.0F}, 3.0F).moveTo({5.0F, 8.0F}).lineTo({11.0F, 8.0F});
  Path control;  // two sliders
  control.moveTo({1.5F, 5.0F}).lineTo({8.0F, 5.0F}).moveTo({12.0F, 5.0F}).lineTo({14.5F, 5.0F});
  control.moveTo({1.5F, 11.0F}).lineTo({4.0F, 11.0F}).moveTo({8.0F, 11.0F}).lineTo({14.5F, 11.0F});
  control.addCircle({10.0F, 5.0F}, 2.0F).addCircle({6.0F, 11.0F}, 2.0F);
  Path path;  // a curve between two points
  path.moveTo({3.6F, 11.2F}).cubicTo({5.0F, 4.0F}, {11.0F, 12.0F}, {12.4F, 4.8F});
  path.addCircle({3.2F, 12.8F}, 1.6F).addCircle({12.8F, 3.2F}, 1.6F);
  Path box;
  box.addRoundedRect({2.5F, 2.5F}, {13.5F, 13.5F}, 2.0F);
  constexpr float kLine = 1.4F;
  return {{.path = window, .stroke = kLine, .color = glm::vec4{0.45F, 0.80F, 0.85F, 1.0F}},
          {.path = button, .stroke = kLine, .color = glm::vec4{0.72F, 0.60F, 1.0F, 1.0F}},
          {.path = control, .stroke = kLine, .color = glm::vec4{0.95F, 0.60F, 0.40F, 1.0F}},
          assets[static_cast<std::size_t>(AssetKind::Font)],
          assets[static_cast<std::size_t>(AssetKind::Image)],
          {.path = path, .stroke = kLine, .color = glm::vec4{0.95F, 0.55F, 0.75F, 1.0F}},
          {.path = box}};
}

std::optional<EntityIcon> entityIcon(flecs::entity entity) {
  if (const std::optional<EntityIcon> icon = kindOf(entity).icon) {
    return icon;
  }
  // Named for something else (a column, a scroll area, the root), but it draws.
  if (entity.has<TextVisual>()) {
    return EntityIcon::Text;
  }
  if (entity.has<ImageVisual>()) {
    return EntityIcon::Image;
  }
  if (entity.has<PathVisual>() || entity.has<ChainVisual>() || entity.has<PathImageVisual>()) {
    return EntityIcon::Path;
  }
  if (entity.has<BoxVisual>() || entity.has<BorderVisual>() || entity.has<GradientVisual>() || entity.has<ShadowVisual>()) {
    return EntityIcon::Box;
  }
  return std::nullopt;
}

std::string entityLabel(flecs::entity entity) { return labelOf(entity, ""); }

std::string crumbLabel(flecs::entity entity) {
  if (entity.name().length() > 0) {
    return entity.name().c_str();
  }
  if (std::string part = partName(entity); !part.empty()) {
    return part;
  }
  if (std::string mark = instanceMark(entity); !mark.empty()) {
    mark.pop_back();  // the space before what would follow
    return mark;
  }
  return kindOf(entity).name;
}

std::string templateLabel(flecs::entity templ) {
  std::string groups;
  for (const flecs::entity group : groupsOfTemplate(templ)) {
    groups += (groups.empty() ? "" : ", ") + std::string{group.name().c_str()};
  }
  return (groups.empty() ? "" : groups + " / ") + templ.name().c_str();
}

std::string instanceMark(flecs::entity entity) {
  const InstanceOf* of = entity.try_get<InstanceOf>();
  if (of == nullptr) {
    return {};
  }
  const flecs::entity node = entity.world().entity(of->node);
  return node.is_alive() && node.has<Template>() ? "<" + std::string{node.name().c_str()} + "> " : std::string{};
}

std::string entityShortLabel(flecs::entity entity) {
  if (const char* name = entity.name().c_str(); name != nullptr && *name != '\0') {
    return name;
  }
  return kindOf(entity).name;
}

std::vector<TreeItem> entityTreeItems(std::span<const flecs::entity> roots, std::span<const std::uint64_t> expanded,
                                      const EntityTreeFilter& filter) {
  Builder builder{.filter = filter, .expanded = {expanded.begin(), expanded.end()}, .items = {}};
  for (const flecs::entity root : roots) {
    if (!root.is_alive()) {
      continue;
    }
    if (filter.text.empty()) {
      builder.add(root, 0);
    } else {
      builder.addMatching(root, 0);
    }
  }
  return std::move(builder.items);
}

flecs::entity shownInTree(flecs::entity entity, std::span<const flecs::entity> roots, const EntityTreeFilter& filter) {
  if (!entity.is_alive()) {
    return {};
  }
  std::vector<flecs::entity> chain;  // the entity, its parent, ..., its top ancestor
  for (flecs::entity e = entity; e.id() != 0; e = e.parent()) {
    chain.push_back(e);
    if (std::ranges::contains(roots, e)) {
      break;  // a template: its scope above it is not listed
    }
  }
  if (std::ranges::find(roots, chain.back()) == roots.end()) {
    return {};
  }
  flecs::entity shown = chain.back();  // roots are always listed
  for (auto it = chain.rbegin() + 1; it != chain.rend(); ++it) {
    if (!filter.internals && internal(*it)) {
      break;
    }
    if (!hiddenPart(*it, filter)) {
      shown = *it;
    }
  }
  return shown;
}

std::optional<ItemSelection> selectionToShow(const TreeView& view, const Selection& selected,
                                             std::span<const flecs::entity> roots, const EntityTreeFilter& filter) {
  std::vector<std::uint64_t> keys;
  const auto add = [&](flecs::entity entity) {
    if (const flecs::entity shown = shownInTree(entity, roots, filter); shown.is_valid()) {
      keys.push_back(shown.id());
    }
  };
  add(selected.current);
  for (const flecs::entity other : selected.others) {
    add(other);
  }
  if (keys.size() < 2 && keys == view.selection.keys) {
    return std::nullopt;
  }
  const std::optional<std::uint64_t> current = keys.empty() ? std::nullopt : std::optional{keys.front()};
  // Two of them can be shown by the same row.
  std::unordered_set<std::uint64_t> had;
  std::erase_if(keys, [&](std::uint64_t key) { return !had.insert(key).second; });
  if (had.size() == view.selection.keys.size() &&
      std::ranges::all_of(view.selection.keys, [&](std::uint64_t key) { return had.contains(key); })) {
    return std::nullopt;
  }
  return ItemSelection{.mode = view.selection.mode, .keys = std::move(keys), .current = current, .anchor = current};
}

void showItems(flecs::entity tree, std::vector<TreeItem> items, std::vector<std::uint64_t> expanded,
               std::optional<ItemSelection> selection) {
  const TreeView& view = tree.get<TreeView>();
  if (items == view.items && expanded == view.expanded && !selection) {
    return;
  }
  TreeView& changed = tree.ensure<TreeView>();
  changed.items = std::move(items);
  changed.expanded = std::move(expanded);
  if (selection) {
    changed.selected = selection->current;
    changed.selection = std::move(*selection);
  }
  tree.modified<TreeView>();
}

std::vector<flecs::entity> outermostInOrder(std::span<const flecs::entity> entities) {
  if (entities.size() < 2) {
    return {entities.begin(), entities.end()};
  }
  std::unordered_set<flecs::entity_t> wanted;
  std::unordered_set<flecs::entity_t> around;  // what has some of them inside
  std::vector<flecs::entity> tops;
  for (const flecs::entity entity : entities) {
    wanted.insert(entity.id());
    flecs::entity e = entity;
    for (; e.parent().id() != 0 && around.insert(e.parent().id()).second;) {
      e = e.parent();
    }
    if (e.parent().id() == 0 && !std::ranges::contains(tops, e)) {
      tops.push_back(e);
    }
  }
  std::vector<flecs::entity> found;
  const auto visit = [&](this const auto& self, flecs::entity e) -> void {
    if (wanted.contains(e.id())) {
      found.push_back(e);
    } else if (around.contains(e.id())) {
      e.children([&](flecs::entity child) { self(child); });
    }
  };
  for (const flecs::entity top : tops) {
    visit(top);
  }
  return found;
}

}  // namespace plum::dev
