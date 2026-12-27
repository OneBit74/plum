// SPDX-License-Identifier: MPL-2.0
#include "asset_drag.hpp"

#include <algorithm>
#include <filesystem>

#include "plum/ecs/components.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"
#include "entity_tree.hpp"
#include "entity_tree_walk.hpp"
#include "panel_parts.hpp"

namespace plum::dev {
namespace {

constexpr float kLabelZ = 3.0e4F;  // over the panels and what the render view draws
constexpr float kLabelSize = 13.0F;

}  // namespace

AssetDrag::Drop AssetDrag::dropAt(const std::string& path, AssetKind kind, glm::vec2 at) const {
  // `at` is in the window of the Assets panel: a panel torn off into another is not there.
  const auto isThere = [&](flecs::entity panel) {
    return state_.windowOf(panel) == state_.windowOf(assets_.tree()) && isOnPanel(panel, at);
  };
  const DropPanels panels = panels_();
  const auto details = std::ranges::find_if(panels.details, [&](const DetailPanel* p) { return isThere(p->panel()); });
  const auto over = std::ranges::find_if(panels.views, [&](const ViewInteraction* v) { return isThere(v->view()->panel()); });
  const bool onDetails = details != panels.details.end();
  const bool onRender = !onDetails && over != panels.views.end();
  const std::string file = path.substr(path.rfind('/') + 1);
  if (!onDetails && !onRender) {
    return {.says = file};
  }
  if (kind != AssetKind::Image && kind != AssetKind::Font) {
    return {.says = file + ": only images and fonts can be used"};
  }
  if (!(onDetails ? (*details)->shown() : (*over)->view()->root()).is_valid()) {
    return {.says = file + ": select an entity first"};
  }
  if (onDetails) {
    const Selection shown = (*details)->shownAll();
    const std::vector<flecs::entity> all = shown.all();
    const auto cannot = std::ranges::find_if_not(all, [&](flecs::entity e) { return StructureEditor::canUseAsset(e, kind); });
    if (cannot != all.end()) {
      return {.says = file + ": " + entityShortLabel(*cannot) + " has no text"};
    }
    const flecs::entity entity = shown.current;
    if (shown.several()) {
      return {.says = (kind == AssetKind::Font ? "Font of " : "Image of ") + std::to_string(all.size()) + " entities",
              .entity = entity,
              .others = shown.others};
    }
    return {.says = (kind == AssetKind::Font      ? "Font of "
                     : entity.has<ImageVisual>() ? "New image of "
                                                 : "Image of ") +
                    entityShortLabel(entity),
            .entity = entity};
  }
  const std::optional<glm::mat3> view = (*over)->view()->transform();
  const flecs::entity root = (*over)->view()->root();
  const std::optional<glm::vec2> inApplication = view ? detail::toLocal(*view, at) : std::nullopt;
  if (!inApplication || !root.is_valid()) {
    return {.says = file + ": nothing is drawn here"};
  }
  const flecs::entity hit = pickVisual(root, *inApplication, state_.renderer);
  // Up from what is drawn there to the first entity that can use it; for an image one that
  // arranges its children, else the view's root.
  for (flecs::entity e = hit.is_valid() ? hit : root; e.is_valid() && e.id() != 0; e = e.parent()) {
    const flecs::entity entity = preview_.edited(e);
    if (kind == AssetKind::Font && StructureEditor::canUseAsset(e, kind)) {
      return {.says = "Font of " + entityShortLabel(entity), .entity = entity, .outlined = e, .view = *over};
    }
    if (kind == AssetKind::Image && (e.has<LayoutContainer>() || e == root) && StructureEditor::canHoldChildren(entity) &&
        (entity == e || !e.has<WidgetPart>())) {
      return {.says = "Add to " + entityShortLabel(entity),
              .entity = entity,
              .child = true,
              .position = detail::toLocal(e, *inApplication).value_or(glm::vec2{0.0F}),
              .outlined = e,
              .view = *over};
    }
    if (e == root) {
      break;
    }
  }
  return {.says = file + (kind == AssetKind::Font ? ": no text here" : ": nothing here can hold it")};
}

void AssetDrag::update() {
  const std::optional<AssetBrowser::Drag> drag = assets_.takeDrag();
  if (!drag) {
    return;  // none, or the pointer rests: what is shown stays
  }
  if (drag->cancelled) {
    target_ = {};
    hideLabel();
    return;
  }
  const AssetKind kind = assetKind(std::filesystem::path{std::u8string{drag->path.begin(), drag->path.end()}});
  const Drop drop = dropAt(drag->path, kind, drag->position);
  target_ = drag->released ? flecs::entity{} : drop.outlined;
  over_ = drop.view;
  if (!drag->released) {
    showLabel(drop.says, drag->position);
    return;
  }
  hideLabel();
  if (!drop.entity.is_valid()) {
    return;
  }
  if (!drop.child) {
    const std::optional<UndoGroup> step =
        drop.others.empty() ? std::nullopt : std::optional<UndoGroup>{std::in_place, state_.history, drop.says};
    editor_.useAsset(drop.entity, kind, drag->path);
    for (const flecs::entity other : drop.others) {
      editor_.useAsset(other, kind, drag->path);
    }
  } else if (const flecs::entity made = editor_.addImage(drop.entity, drag->path, drop.position); made.is_valid()) {
    const flecs::entity shown = drop.view->view()->root();
    state_.selectQuietly(made);  // the Assets panel stays in front, for the next file
    if (!templateHolding(made).is_valid() && shown.is_valid()) {
      drop.view->view()->pickedInView(made);  // the view stays on what it shows
    }
  }
  if (drop.view != nullptr) {
    drop.view->forgetClick();
  }
}

void AssetDrag::showLabel(const std::string& text, glm::vec2 at) {
  const flecs::entity window = state_.windowOf(assets_.tree());
  if (!label_.is_valid() || !label_.is_alive()) {
    label_ = spawn(window, floatingAt({0.0F, 0.0F}), DrawOrder{.z = kLabelZ},
                        LayoutContainer{.direction = LayoutDirection::Row, .padding = {8, 4, 8, 4}},
                        LayoutItem{SizeRule::fit(), SizeRule::fit()}, surface(ThemeColor::Raised, ThemeRadius::Control),
                        BorderVisual{.width = 1.0F}, ShadowVisual{});
    label_.ensure<Themed>().border = ThemeColor::Accent;
    makeLabel(label_, "", kLabelSize).set<DrawOrder>({.z = kLabelZ + 1.0F});  // z is not inherited
  }
  label_.children([&](flecs::entity label) {
    if (label.has<TextVisual>()) {
      setText(label, text);
    }
  });
  const glm::vec2 local = detail::toLocal(window, at).value_or(at);
  label_.ensure<Transform2D>().position = local + glm::vec2{14.0F, 10.0F};  // clear of the pointer
  label_.modified<Transform2D>();
  requestFrame(state_.window.world());
}

void AssetDrag::hideLabel() {
  if (label_.is_valid() && label_.is_alive()) {
    label_.destruct();
    requestFrame(state_.window.world());
  }
  label_ = {};
}

}  // namespace plum::dev
