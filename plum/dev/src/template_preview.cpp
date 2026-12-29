// SPDX-License-Identifier: MPL-2.0
#include "template_preview.hpp"

#include <algorithm>
#include <functional>
#include <unordered_set>
#include <utility>

#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/templates.hpp"
#include "entity_tree_walk.hpp"
#include "tree_edit.hpp"
#include "template_versions.hpp"

namespace plum::dev {
namespace {

// The entity below `in` that was made from `node`.
flecs::entity findStandIn(flecs::entity in, flecs::entity node) {
  flecs::entity found;
  in.children([&](flecs::entity child) {
    if (found.is_valid()) {
      return;
    }
    const InstanceOf* of = child.try_get<InstanceOf>();
    found = of != nullptr && of->node == node.id() ? child : findStandIn(child, node);
  });
  return found;
}

}  // namespace

flecs::entity TemplatePreview::standInFor(UiSystem& ui, flecs::entity target) {
  const flecs::entity templ = templateHolding(target);
  if (!templ.is_valid()) {
    return target;
  }
  // What takes part in layout is an item of a container around it, as in the application:
  // alone it would be a layout root, which fills the window unless a rule says otherwise.
  const bool inContainer = templ.has<LayoutContainer>() || templ.has<LayoutItem>();
  auto at = std::ranges::find(previews_, templ, &Preview::templ);
  if (at == previews_.end()) {
    at = previews_.insert(at, {.templ = templ, .holder = {}});
  }
  if (!at->holder.is_alive() || !root(templ).is_valid() || at->holder.has<LayoutContainer>() != inContainer) {
    if (at->holder.is_alive()) {
      at->holder.destruct();
    }
    // Below one entity of that name, by which isPreview() knows them.
    const flecs::entity all = target.world().entity(kPreviewName);
    at->holder = target.world().entity().child_of(all).set<Transform2D>({}).add<BehaviorsOff>().add<detail::ExactTemplate>();
    if (inContainer) {
      compose(at->holder, LayoutContainer{.align = LayoutAlign::Start}, LayoutItem{SizeRule::fit(), SizeRule::fit()});
    }
    instantiate(at->holder, templ);
    showTo(ui);
    ++state_.writes;  // laid out in this frame
  }
  const std::function<void(flecs::entity)> strip = [&strip](flecs::entity e) {
    e.remove<Persist>();
    e.remove<NativeWindow>();
    e.remove<Modal>();
    e.children(strip);
  };
  const flecs::entity top = root(templ);
  strip(top);
  // The nearest entity with one that stands for it (a part a widget makes again has none).
  flecs::entity found;
  for (flecs::entity node = target; !found.is_valid(); node = node.parent()) {
    found = node == templ ? top : findStandIn(top, node);
  }
  return found;
}

std::vector<flecs::entity> TemplatePreview::standInsFor(flecs::entity target, std::span<const flecs::entity> more) const {
  const flecs::entity templ = templateHolding(target);
  std::unordered_set<flecs::entity_t> nodes;
  for (const flecs::entity entity : more) {
    nodes.insert(entity.id());
  }
  std::vector<flecs::entity> found;
  const flecs::entity top = root(templ);
  if (nodes.contains(templ.id()) && top.is_valid()) {
    found.push_back(top);
  }
  const auto visit = [&](this const auto& self, flecs::entity e) -> void {
    e.children([&](flecs::entity child) {
      if (const InstanceOf* of = child.try_get<InstanceOf>(); of != nullptr && nodes.erase(of->node) > 0) {
        found.push_back(child);
      }
      self(child);
    });
  };
  if (top.is_valid()) {
    visit(top);
  }
  return found;
}

void TemplatePreview::keepOnly(UiSystem& ui, std::span<const flecs::entity> templates) {
  const auto gone = std::ranges::stable_partition(previews_, [&](const Preview& preview) {
    return preview.templ.is_alive() && std::ranges::contains(templates, preview.templ);
  });
  if (gone.empty()) {
    return;
  }
  flecs::entity all;
  for (const Preview& preview : gone) {
    if (preview.holder.is_alive()) {
      all = preview.holder.parent();
      preview.holder.destruct();
    }
  }
  previews_.erase(gone.begin(), gone.end());
  if (previews_.empty() && all.is_valid()) {
    all.destruct();
  }
  showTo(ui);
}

void TemplatePreview::showTo(UiSystem& ui) const {
  std::vector<flecs::entity> roots;
  for (const Preview& preview : previews_) {
    roots.push_back(preview.holder);
  }
  ui.setDevRoots(std::move(roots));
}

flecs::entity TemplatePreview::root(flecs::entity templ) const {
  flecs::entity found;
  if (const auto at = std::ranges::find(previews_, templ, &Preview::templ); at != previews_.end() && at->holder.is_alive()) {
    at->holder.children([&](flecs::entity child) { found = child; });
  }
  return found;
}

flecs::entity TemplatePreview::standsFor(flecs::entity entity) const {
  if (previews_.empty() || !detail::alive(entity) || !isPreview(entity)) {
    return {};
  }
  for (flecs::entity e = entity; e.is_valid() && e.id() != 0; e = e.parent()) {
    if (const InstanceOf* of = e.try_get<InstanceOf>()) {
      const flecs::entity node = e.world().entity(of->node);
      return node.is_alive() ? node : flecs::entity{};
    }
    if (const auto at = std::ranges::find(previews_, e, &Preview::holder); at != previews_.end()) {
      return at->templ;
    }
  }
  return {};
}

}  // namespace plum::dev
