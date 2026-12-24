// SPDX-License-Identifier: MPL-2.0
#include "template_preview.hpp"

#include <functional>

#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/templates.hpp"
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
    drop(ui);
    return target;
  }
  // What takes part in layout is an item of a container around it, as in the application:
  // alone it would be a layout root, which fills the window unless a rule says otherwise.
  const bool inContainer = templ.has<LayoutContainer>() || templ.has<LayoutItem>();
  if (template_ != templ || !holder_.is_alive() || !root().is_valid() ||
      holder_.has<LayoutContainer>() != inContainer) {
    drop(ui);
    template_ = templ;
    holder_ = target.world().entity(kPreviewName).set<Transform2D>({}).add<BehaviorsOff>().add<detail::ExactTemplate>();
    if (inContainer) {
      compose(holder_, LayoutContainer{.align = LayoutAlign::Start}, LayoutItem{SizeRule::fit(), SizeRule::fit()});
    }
    instantiate(holder_, templ);
    ui.setDevRoots({holder_});
    ++state_.writes;  // laid out in this frame
  }
  const std::function<void(flecs::entity)> strip = [&strip](flecs::entity e) {
    e.remove<Persist>();
    e.remove<NativeWindow>();
    e.remove<Modal>();
    e.children(strip);
  };
  strip(root());
  // The nearest entity with one that stands for it (a part a widget makes again has none).
  flecs::entity found;
  for (flecs::entity node = target; !found.is_valid(); node = node.parent()) {
    found = node == templ ? root() : findStandIn(root(), node);
  }
  return found;
}

void TemplatePreview::drop(UiSystem& ui) {
  if (holder_.is_valid() && holder_.is_alive()) {
    holder_.destruct();
  }
  if (holder_.is_valid()) {
    ui.setDevRoots({});
  }
  holder_ = {};
  template_ = {};
}

flecs::entity TemplatePreview::root() const {
  flecs::entity found;
  holder_.children([&](flecs::entity child) { found = child; });
  return found;
}

flecs::entity TemplatePreview::standsFor(flecs::entity entity) const {
  if (!holder_.is_valid() || !entity.is_valid() || !entity.is_alive() || !isPreview(entity)) {
    return {};
  }
  for (flecs::entity e = entity; e.is_valid() && e.id() != 0; e = e.parent()) {
    if (const InstanceOf* of = e.try_get<InstanceOf>()) {
      const flecs::entity node = e.world().entity(of->node);
      return node.is_alive() ? node : flecs::entity{};
    }
  }
  return template_;
}

}  // namespace plum::dev
