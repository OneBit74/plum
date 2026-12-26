// SPDX-License-Identifier: MPL-2.0
#include "pinned_panels.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <utility>

#include "plum/ecs/components.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/widgets.hpp"
#include "entity_tree.hpp"
#include "panel_parts.hpp"

namespace plum::dev {
namespace {

// What a panel needs: narrower, details run into the next pane, and a render view shows little.
constexpr float kDetailsWidth = 320.0F;
constexpr float kRenderWidth = 120.0F;

// Told from others by the number the entity tree shows; short for render views, whose panes are narrow.
std::string tabLabel(const PinnedPanels::Pin& pin) {
  return entityShortLabel(pin.entity) + " #" + std::to_string(static_cast<std::uint32_t>(pin.entity.id())) +
         (pin.kind == PinKind::Details ? " details" : "");
}

// Gives the panes of `row`, all in one split, equal parts of what they have together.
void shareWidth(const std::vector<flecs::entity>& row) {
  const flecs::entity split = row.front().parent();
  SplitPane& pane = split.ensure<SplitPane>();
  std::vector<std::size_t> places;
  std::size_t place = 0;
  float sum = 0.0F;
  split.children([&](flecs::entity child) {
    if (!child.has<Tabs>() && !child.has<SplitPane>()) {
      return;  // a divider
    }
    if (std::ranges::contains(row, child) && place < pane.ratios.size()) {
      places.push_back(place);
      sum += pane.ratios[place];
    }
    ++place;
  });
  for (const std::size_t at : places) {
    pane.ratios[at] = sum / static_cast<float>(places.size());
  }
  split.modified<SplitPane>();
}

int tabIndex(flecs::entity stack, std::string_view key) {
  const Tabs& tabs = stack.get<Tabs>();
  for (std::size_t i = 0; i < tabs.labels.size(); ++i) {
    if (tabKey(tabs, i) == key) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

}  // namespace

flecs::entity PinnedPanels::shown(const Pin& pin) {
  return pin.entity.is_alive() && !isSetAside(pin.entity) ? pin.entity : flecs::entity{};
}

std::vector<PinnedPanels::Pin>::iterator PinnedPanels::find(flecs::entity entity, PinKind kind) {
  return std::ranges::find_if(pins_, [&](const Pin& pin) { return pin.kind == kind && pin.entity == entity; });
}

bool PinnedPanels::isPin(std::string_view key) const { return std::ranges::contains(pins_, key, &Pin::key); }

void PinnedPanels::pin(flecs::entity entity, PinKind kind) {
  if (!entity.is_alive() || isSetAside(entity)) {
    return;
  }
  // The render view shows a template as a whole.
  const flecs::entity templ = kind == PinKind::Render ? templateHolding(entity) : flecs::entity{};
  const flecs::entity pinned = templ.is_valid() ? templ : entity;
  // Bound to the world itself: inside a handler an entity may belong to the handler's stage.
  asked_.push_back({.entity = flecs::entity{pinned.world().get_world().c_ptr(), pinned.id()}, .kind = kind, .unpin = {}});
  requestFrame(entity.world());
}

void PinnedPanels::unpin(std::string_view key) {
  asked_.push_back({.entity = {}, .unpin = std::string{key}});
  if (state_.appRoot.is_alive()) {
    requestFrame(state_.appRoot.world());
  }
}

void PinnedPanels::unpin(flecs::entity entity, PinKind kind) {
  if (const auto at = find(entity, kind); at != pins_.end()) {
    unpin(at->key);
  }
}

void PinnedPanels::open(const flecs::world& inspectorWorld, flecs::entity details, flecs::entity render, float textSize,
                        std::function<void(const DetailPanel*)> pointOut) {
  world_ = &inspectorWorld;
  size_ = textSize;
  pointOut_ = std::move(pointOut);
  std::erase_if(pins_, [](const Pin& pin) { return !pin.entity.is_alive(); });
  for (Pin& pin : pins_) {
    build(pin, pin.kind == PinKind::Details ? details : render);
  }
}

void PinnedPanels::endDrags() {
  for (const Pin& pin : pins_) {
    if (pin.view) {
      pin.view->endDrags();
    }
  }
}

void PinnedPanels::close() {
  for (Pin& pin : pins_) {
    pin.page = {};
    pin.details.reset();
    if (pin.view) {
      pin.view->discard();
      pin.view.reset();
    }
  }
}

bool PinnedPanels::update(flecs::entity details, flecs::entity render) {
  if (asked_.empty()) {
    return false;
  }
  for (const Request& request : std::exchange(asked_, {})) {
    if (!request.unpin.empty()) {
      remove(request.unpin);
    } else {
      add(request.entity, request.kind, request.kind == PinKind::Details ? details : render);
    }
  }
  return true;
}

void PinnedPanels::refresh(double seconds) {
  for (const Pin& pin : pins_) {
    if (pin.details && isShown(pin.page)) {
      pin.details->show(shown(pin));
      pin.details->refresh(seconds);
    }
  }
}

void PinnedPanels::add(flecs::entity entity, PinKind kind, flecs::entity beside) {
  if (!entity.is_alive()) {
    return;  // deleted since
  }
  if (const auto known = find(entity, kind); known != pins_.end()) {
    showPage(known->page, known->key);
    return;
  }
  // Beside the panel that follows the selection and the pins that are there already, all as wide;
  // where that gets too narrow, a tab behind that panel. Never into another pin's window.
  const flecs::entity stack = beside.parent();
  const std::vector<flecs::entity> row = rowOf(stack, kind);
  float width = 0.0F;
  for (const flecs::entity each : row) {
    const LayoutRect* rect = each.try_get<LayoutRect>();
    width += rect != nullptr ? rect->size.x : 0.0F;
  }
  const bool fits = width >= static_cast<float>(row.size() + 1) * (kind == PinKind::Details ? kDetailsWidth : kRenderWidth);
  Pin& pin = pins_.emplace_back(Pin{.kind = kind, .entity = entity, .key = "pin-" + std::to_string(++made_), .page = {}, .details = {}, .view = {}});
  build(pin, stack);
  if (fits && dockTab(stack, tabIndex(stack, pin.key), row.back(), DockSide::Right)) {
    shareWidth(rowOf(stack, kind));
  }
}

// `stack` and the panes beside it that hold pins of `kind`, from the left.
std::vector<flecs::entity> PinnedPanels::rowOf(flecs::entity stack, PinKind kind) const {
  const flecs::entity split = stack.parent();
  if (const SplitPane* pane = split.try_get<SplitPane>(); pane == nullptr || pane->vertical) {
    return {stack};
  }
  std::vector<flecs::entity> row;
  split.children([&](flecs::entity pane) {
    const bool pinned = pane.has<Tabs>() && std::ranges::any_of(pins_, [&](const Pin& pin) {
                          return pin.kind == kind && pin.page.is_alive() && pin.page.parent() == pane;
                        });
    if (pane == stack || pinned) {
      row.push_back(pane);
    }
  });
  return row;
}

void PinnedPanels::build(Pin& pin, flecs::entity stack) {
  pin.page = spawn(stack, LayoutContainer{.direction = LayoutDirection::Column, .gap = 6, .align = LayoutAlign::Stretch},
                   LayoutItem{SizeRule::grow(), SizeRule::grow()}, Hidden{});
  Tabs& tabs = stack.ensure<Tabs>();
  tabs.labels.push_back(tabLabel(pin));
  tabs.keys.push_back(pin.key);
  stack.modified<Tabs>();
  const PinButton button{.pinned = true, .press = [this, key = pin.key] { unpin(key); }};
  if (pin.kind == PinKind::Details) {
    pin.details = std::make_unique<DetailPanel>(pin.page, state_.history, nullptr, editor_, state_.writes, size_,
                                                DetailActions{.select = state_.select, .pointOut = pointOut_, .pin = button});
    pin.details->show(shown(pin));
  } else {
    pin.view = std::make_unique<ViewInteraction>(state_, app_, preview_, *world_, pin.entity);
    pin.view->open(pin.page, size_, button);
  }
}

void PinnedPanels::remove(std::string_view key) {
  const auto at = std::ranges::find(pins_, key, &Pin::key);
  if (at == pins_.end()) {
    return;
  }
  if (at->view) {
    at->view->endDrags();
  }
  if (at->page.is_alive()) {
    const flecs::entity stack = at->page.parent();
    closeTab(stack, tabIndex(stack, key));  // the panel's entities and their handlers go first
  }
  if (at->view) {
    at->view->discard();
  }
  if (pointOut_) {
    pointOut_(nullptr);  // it may have been this one's list
  }
  pins_.erase(at);
}

}  // namespace plum::dev
