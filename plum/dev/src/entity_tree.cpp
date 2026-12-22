// The Inspector's entity tree: TreeView items for the application's entities (entity_tree.hpp).
#include "entity_tree.hpp"

#include <algorithm>
#include <cctype>
#include <optional>
#include <string_view>
#include <unordered_set>

#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/text_field.hpp"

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
  std::string_view name;
  std::optional<std::string> text;
};

Kind kindOf(flecs::entity e) {
  if (const auto* window = e.try_get<NativeWindow>()) {
    return {"Window", window->title};
  }
  if (const auto* button = e.try_get<Button>()) {
    const auto* label = button->label.is_alive() ? button->label.try_get<TextVisual>() : nullptr;
    return {"Button", label != nullptr ? std::optional{label->text} : std::nullopt};
  }
  if (const auto* checkbox = e.try_get<Checkbox>()) {
    return {"Checkbox", checkbox->label};
  }
  if (const auto* toggle = e.try_get<ToggleSwitch>()) {
    return {"Switch", toggle->label};
  }
  if (e.has<RadioGroup>()) {
    return {"RadioGroup", {}};
  }
  if (e.has<Slider>()) {
    return {"Slider", {}};
  }
  if (e.has<Dropdown>()) {
    return {"Dropdown", {}};
  }
  if (e.has<NumberField>()) {
    return {"NumberField", {}};
  }
  if (e.has<ProgressBar>()) {
    return {"ProgressBar", {}};
  }
  if (e.has<ColorPicker>()) {
    return {"ColorPicker", {}};
  }
  if (e.has<Tabs>()) {
    return {"Tabs", {}};
  }
  if (e.has<TabBar>()) {
    return {"TabBar", {}};
  }
  if (e.has<Tab>()) {
    return {"Tab", {}};
  }
  if (e.has<TreeView>()) {
    return {"TreeView", {}};
  }
  if (e.has<TextField>()) {
    return {"TextField", {}};
  }
  if (e.has<ResizeHandle>()) {
    return {"ResizeHandle", {}};
  }
  if (e.has<ScrollContainer>()) {
    return {"ScrollContainer", {}};
  }
  if (internal(e)) {
    return {e.has(flecs::Observer) ? "Observer" : e.has(flecs::System) ? "System" : "Query", {}};
  }
  if (const auto* text = e.try_get<TextVisual>()) {
    return {"Text", text->text};
  }
  if (e.has<ImageVisual>()) {
    return {"Image", {}};
  }
  if (e.has<PathVisual>() || e.has<ChainVisual>()) {
    return {"Path", {}};
  }
  if (const auto* container = e.try_get<LayoutContainer>()) {
    if (!container->columns.empty()) {
      return {"Grid", {}};
    }
    return {container->direction == LayoutDirection::Row ? "Row" : "Column", {}};
  }
  if (e.has<BoxVisual>()) {
    return {"Box", {}};
  }
  if (e.parent().id() == 0 && e.has<Transform2D>()) {
    return {"Root", {}};
  }
  return {"Entity", {}};
}

bool contains(std::string_view text, std::string_view part) {
  const auto lower = [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); };
  return !std::ranges::search(text, part, {}, lower, lower).empty();
}

std::uint32_t indexOf(flecs::entity e) { return static_cast<std::uint32_t>(e.id()); }

struct Builder {
  const EntityTreeFilter& filter;
  std::unordered_set<std::uint64_t> expanded;
  std::vector<TreeItem> items;

  void add(flecs::entity e, int depth) {
    TreeItem item{.key = e.id(), .label = entityLabel(e), .depth = depth};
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
    items.push_back({.key = e.id(), .label = entityLabel(e), .depth = depth});
    bool listed = contains(items.back().label, filter.text);
    auto child = [&](flecs::entity c) { listed = addMatching(c, depth + 1) || listed; };
    forShownChildren(e, filter, child);
    if (!listed) {
      items.resize(at);
    }
    return listed;
  }
};

}  // namespace

std::string entityLabel(flecs::entity entity) {
  std::string label;
  if (const char* name = entity.name().c_str(); name != nullptr && *name != '\0') {
    label = std::string{name} + " ";
  }
  const Kind kind = kindOf(entity);
  label += kind.name;
  if (kind.text) {
    label += " " + inQuotes(*kind.text);
  }
  return label + "  #" + std::to_string(indexOf(entity));
}

std::string entityShortLabel(flecs::entity entity) {
  if (const char* name = entity.name().c_str(); name != nullptr && *name != '\0') {
    return name;
  }
  return std::string{kindOf(entity).name};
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

}  // namespace plum::dev
