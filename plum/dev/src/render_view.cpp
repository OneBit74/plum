#include "render_view.hpp"

#include <algorithm>
#include <cmath>
#include <string>

#include "plum/core/profiling.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/render/affine2d.hpp"
#include "entity_tree.hpp"

namespace plum::dev {
namespace {

// Above the panel's background; the handles go above the drawn subtree.
constexpr float kViewZ = 1.0e4F;

void setText(flecs::entity label, const std::string& text) {
  if (label.get<TextVisual>().text != text) {
    label.ensure<TextVisual>().text = text;
    label.modified<TextVisual>();
  }
}

void setShown(flecs::entity e, bool shown) {
  if (shown == e.has<Hidden>()) {
    if (shown) {
      e.remove<Hidden>();
    } else {
      e.add<Hidden>();
    }
  }
}

[[nodiscard]] bool within(flecs::entity entity, flecs::entity root) {
  for (flecs::entity e = entity; e.id() != 0; e = e.parent()) {
    if (e == root) {
      return true;
    }
  }
  return false;
}

}  // namespace

RenderView::RenderView(flecs::entity parent, float textSize) {
  header_ = spawn(parent, LayoutContainer{.direction = LayoutDirection::Row, .gap = 6, .align = LayoutAlign::Center});
  caption_ = compose(makeLabel(header_, "Render view", textSize, ThemeColor::TextDim),
                     LayoutItem{SizeRule::grow(), SizeRule::fit()},
                     Tooltip{.text = "The entity drawn on its own, fitted (at most 4 times enlarged); checkered squares "
                                     "show where it is translucent. Click in it to select what is drawn there (again on "
                                     "the same place: its parent), drag the handles to move, resize and turn it."});
  show_ = compose(makeButton(header_, "Show the selection", {.textSize = textSize, .padding = {10.0F, 3.0F, 10.0F, 3.0F}}),
                  Tooltip{.text = "Show only the selected entity in the render view"});
  show_.observe<Click>([this](Click&) { showOnly(selection_); });
  panel_ = spawn(parent,
                 LayoutContainer{.direction = LayoutDirection::Column, .align = LayoutAlign::Center,
                                 .justify = LayoutJustify::Center},
                 LayoutItem{SizeRule::grow(), SizeRule::fixed(200)}, surface(ThemeColor::Surface, ThemeRadius::Control),
                 Interactive{}, TracksPointer{});
  note_ = makeLabel(panel_, "Nothing selected", textSize, ThemeColor::TextDim);
}

RenderView::~RenderView() {
  for (const flecs::entity e : {header_, panel_}) {
    if (e.is_alive()) {
      e.destruct();
    }
  }
}

void RenderView::refresh(flecs::entity selection, const IRenderer* renderer) {
  const flecs::entity before = selection_;
  selection_ = selection.is_alive() ? selection : flecs::entity{};
  const bool keep = selection_ == before || (selection_ == picked_ && within(selection_, root_));
  if (!root_.is_alive() || !selection_.is_valid() || !keep) {
    root_ = selection_;
  }
  picked_ = {};
  setText(caption_, root_.is_valid() ? "Render view: " + entityShortLabel(root_) : "Render view");
  setShown(show_, selection_.is_valid() && selection_ != root_);
  std::string note;
  if (!root_.is_valid()) {
    note = "Nothing selected";
  } else if (root_.has<Hidden>()) {
    note = "Hidden";
  } else if (!drawnBounds(root_, renderer)) {
    note = "Draws nothing";
  }
  setShown(note_, !note.empty());
  if (!note.empty()) {
    setText(note_, note);
  }
}

void RenderView::fit(const IRenderer* renderer, float contentScale) {
  const LayoutRect* rect = panel_.try_get<LayoutRect>();
  const WorldTransform2D* placed = panel_.try_get<WorldTransform2D>();
  if (rect == nullptr || placed == nullptr) {
    transform_.reset();
    return;
  }
  area_ = transformedBounds(placed->matrix, glm::vec2{0.0F}, rect->size);
  order_ = effectiveDrawOrder(panel_);
  order_.z += kViewZ;
  const flecs::entity root = this->root();
  const std::optional<ClipRect> bounds =
      root.is_valid() && !root.has<Hidden>() ? drawnBounds(root, renderer) : std::nullopt;
  if (!bounds) {
    transform_.reset();
    return;
  }
  if (frozen_ && transform_) {
    fitted_ = ClipRect{transformPoint(*transform_, bounds->min), transformPoint(*transform_, bounds->max)};
    return;
  }
  const glm::vec2 lo = area_.min + glm::vec2{kMargin, kTopMargin};
  const glm::vec2 hi = area_.max - glm::vec2{kMargin};
  const glm::vec2 room = hi - lo;
  if (room.x <= 0.0F || room.y <= 0.0F) {
    transform_.reset();
    return;
  }
  const glm::vec2 size = glm::max(bounds->max - bounds->min, glm::vec2{1.0F});
  const float zoom = std::min({room.x / size.x, room.y / size.y, kMaxZoom});
  // The fitted entity in the middle of the panel, on whole physical pixels (at zoom 1 it
  // looks exactly as in the application).
  const float scale = contentScale > 0.0F ? contentScale : 1.0F;
  const glm::vec2 center = (lo + hi) * 0.5F;
  const glm::vec2 offset = glm::round((center - (zoom * (bounds->min + bounds->max) * 0.5F)) * scale) / scale;
  glm::mat3 view{zoom};
  view[2] = glm::vec3{offset, 1.0F};
  transform_ = view;
  fitted_ = ClipRect{offset + (zoom * bounds->min), offset + (zoom * bounds->max)};
}

void RenderView::draw(IRenderer& renderer) const {
  PLUM_ZONE_SCOPED_N("Inspector render view");
  const flecs::entity root = this->root();
  if (!transform_ || !fitted_ || !root.is_valid() || root.has<Hidden>() || panel_.has<Hidden>()) {
    return;
  }
  // The backdrop: squares of two shades of the panel's color under the fitted entity.
  const flecs::world inspector = panel_.world();
  const Theme& theme = themeOf(inspector);
  const glm::vec4 light = theme[ThemeColor::Surface];
  const glm::vec4 dark = glm::vec4{glm::mix(glm::vec3{light}, glm::vec3{theme[ThemeColor::Text]}, 0.12F), 1.0F};
  const ClipRect fitted{glm::max(fitted_->min, area_.min), glm::min(fitted_->max, area_.max)};
  if (!fitted.empty()) {
    renderer.drawBox({.center = (fitted.min + fitted.max) * 0.5F, .size = fitted.max - fitted.min,
                      .color = glm::vec4{glm::vec3{light}, 1.0F}, .layer = order_.layer, .z = order_.z,
                      .stack = order_.stack, .clip = area_});
    const auto columns = static_cast<int>(std::ceil((fitted.max.x - fitted.min.x) / kCell));
    const auto rows = static_cast<int>(std::ceil((fitted.max.y - fitted.min.y) / kCell));
    for (int row = 0; row < rows; ++row) {
      for (int column = row % 2; column < columns; column += 2) {
        const glm::vec2 lo = fitted.min + (glm::vec2{static_cast<float>(column), static_cast<float>(row)} * kCell);
        const glm::vec2 hi = glm::min(lo + kCell, fitted.max);
        renderer.drawBox({.center = (lo + hi) * 0.5F, .size = hi - lo, .color = dark, .layer = order_.layer,
                          .z = order_.z, .stack = order_.stack, .clip = area_});
      }
    }
  }
  drawSubtree(root, renderer, {.transform = *transform_, .clip = area_, .order = order_});
}

}  // namespace plum::dev
