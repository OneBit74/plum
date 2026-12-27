// SPDX-License-Identifier: MIT-0
#include "inspector_reporter.hpp"

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <string_view>
#include <utility>
#include <vector>

#include "plum/core/undo.hpp"
#include "plum/dev/dev_mode.hpp"
#include "plum/dev/inspector_parts.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/widgets.hpp"
#include "sandbox.hpp"

namespace sandbox {
namespace {

bool shows(flecs::entity e, std::string_view text) {
  const TextVisual* visual = e.is_valid() && e.is_alive() ? e.try_get<TextVisual>() : nullptr;
  return visual != nullptr && visual->text == text;
}

// Whether the entity and everything above it is shown (not on a tab in the background).
bool shown(flecs::entity e) {
  for (flecs::entity p = e; p.is_valid() && p.id() != 0; p = p.parent()) {
    if (p.has<Hidden>()) {
      return false;
    }
  }
  return true;
}

flecs::entity tabNamed(const flecs::world& world, std::string_view label) {
  flecs::entity found;
  world.each([&](flecs::entity tab, const Tab&) {
    tab.children([&](flecs::entity child) { found = shows(child, label) ? tab : found; });
  });
  return found;
}

// The first button with this label, one that shows before a hidden one, on `page` (a button's row lies on it) when one is given.
flecs::entity buttonNamed(const flecs::world& world, std::string_view label, flecs::entity page = {}) {
  flecs::entity found;
  world.each([&](flecs::entity e, const Button& button) {
    if ((!found.is_valid() || (!shown(found) && shown(e))) && shows(button.label, label) && (!page.is_valid() || e.parent().parent() == page)) {
      found = e;
    }
  });
  return found;
}

// The number field's text field in the detail panel's editor of `path` (invalid: not shown).
flecs::entity numberEditor(const UiSystem& ui, flecs::entity component, std::string_view path) {
  const flecs::entity editor = dev::detailEditor(ui, component, path);
  return editor.is_valid() ? editor.get<NumberFieldState>().field : flecs::entity{};
}

std::string undoStep(const UiSystem& ui) {
  const UndoStack* history = dev::undoStack(ui);
  return history != nullptr ? history->undoLabel().get() : std::string{};
}

void reportHandle(const char* prefix, const char* name, std::optional<glm::vec2> position) {
  const glm::vec2 at = position.value_or(glm::vec2{-1.0F});  // -1: none
  report("anchor %s%s %.1f %.1f 8 8", prefix, name, static_cast<double>(at.x), static_cast<double>(at.y));
}

}  // namespace

void InspectorReporter::update() {
  const flecs::entity inspector = dev::inspectorWindow(*ui_);
  const bool inPage = inspector.is_valid() && inspector.has<InCanvasWindow>();
  if (inPage) {
    anchorPanels(inspector);
    anchorTemplatePanel(inspector);
  }
  reportTemplateGap();
  reportState();
  reportVariant();
  reportHandles();
  reportView();
  if (inPage) {
    anchorThemePanel(inspector);
    anchorAssetsPanel(inspector);
    anchorFound("InspectorUndo", [&] { return buttonNamed(inspector.world(), "Undo"); });
    anchorFound("InspectorBack", [&] { return buttonNamed(inspector.world(), "\u2190"); });
    anchorFound("InspectorPin", [&] { return buttonNamed(inspector.world(), "Pin", dev::renderView(*ui_).parent()); });
    anchorMoving("InspectorUnpin", buttonNamed(inspector.world(), "Unpin"));
  }
}

void InspectorReporter::anchor(const std::string& name, flecs::entity e) {
  if (!e.is_valid() || !shown(e)) {
    return;
  }
  flecs::entity& known = anchored_[name];
  if (e != known) {
    known = e;
    e.set<Anchor>({name});
    logAnchorsWhenLaidOut(e);
  }
}

void InspectorReporter::anchorMoving(const std::string& name, flecs::entity e) {
  anchor(name, e);
  const WorldTransform2D* placed = e.is_valid() ? e.try_get<WorldTransform2D>() : nullptr;
  if (placed == nullptr || !shown(e)) {
    return;
  }
  if (const glm::vec2 at{placed->matrix[2]}; at != movedTo_[name]) {
    movedTo_[name] = at;
    logAnchorsWhenLaidOut(e);
  }
}

void InspectorReporter::anchorFound(const std::string& name, const std::function<flecs::entity()>& find) {
  if (const auto known = anchored_.find(name); known == anchored_.end() || !known->second.is_alive()) {
    anchor(name, find());
  }
}

// The window's title and close button, the entity tree's first row (the application's root),
// and the editor of the root's x position while the root is selected.
void InspectorReporter::anchorPanels(flecs::entity inspector) {
  if (inspector != window_) {
    window_ = inspector;
    const InCanvasWindow inPage = inspector.get<InCanvasWindow>();  // a copy: set() below may move it
    inPage.title.set<Anchor>({"InspectorTitle"});
    inPage.close.set<Anchor>({"InspectorClose"});
    logAnchorsWhenLaidOut(inspector);
  }
  // The grip that resizes it, in its corner: where it is whenever the size has changed.
  if (const LayoutRect* rect = inspector.try_get<LayoutRect>();
      rect != nullptr && rect->size != size_ && inspector.has<WorldTransform2D>()) {
    size_ = rect->size;
    reportHandle("Inspector", "Grip", glm::vec2{inspector.get<WorldTransform2D>().matrix * glm::vec3{size_ - 6.0F, 1.0F}});
    report("inspector size %.0f %.0f", static_cast<double>(size_.x), static_cast<double>(size_.y));
  }
  // Only once laid out: the window's anchors above are logged together, when all of them are.
  if (const flecs::entity row = treeRow(dev::entityTree(*ui_), root_.id()); row.is_valid() && row.has<LayoutRect>()) {
    anchor("InspectorRoot", row);
  }
  if (dev::selected(*ui_) == root_) {
    anchor("InspectorPositionX", numberEditor(*ui_, root_.world().component<Transform2D>(), "position.x"));
  }
}

// The Templates tab, the Gallery's card in there, that template's gap (or a variant's) in the
// detail panel, and the buttons to make a variant and to take its changes back.
void InspectorReporter::anchorTemplatePanel(flecs::entity inspector) {
  anchorFound("InspectorTemplates", [&] { return tabNamed(inspector.world(), "Templates"); });
  const flecs::world world = root_.world();
  const flecs::entity card = findTemplate(world, "GalleryCard");
  if (!card.is_valid()) {
    return;
  }
  anchor("InspectorCard", treeRow(dev::templateTree(*ui_), card.id()));
  anchorFound("InspectorNewVariant", [&] { return buttonNamed(inspector.world(), "New variant"); });
  anchorMoving("InspectorRevertChanges", buttonNamed(inspector.world(), "Revert all"));
  if (dev::selected(*ui_) != card && baseOf(dev::selected(*ui_)) != card) {
    return;
  }
  const flecs::entity field = numberEditor(*ui_, world.component<LayoutContainer>(), "gap");
  if (!field.is_valid()) {
    return;
  }
  anchorMoving("InspectorGap", field);
}

// The Theme tab and its New button.
void InspectorReporter::anchorThemePanel(flecs::entity inspector) {
  anchorFound("InspectorThemeTab", [&] { return tabNamed(inspector.world(), "Theme"); });
  anchorFound("InspectorNewTheme", [&] {
    const flecs::entity page = dev::themeList(*ui_).parent();
    return page.has<Hidden>() ? flecs::entity{} : buttonNamed(inspector.world(), "New", page);
  });
}

// The Assets tab, its first row, and a selected image's row (the test drags it onto the
// render view).
void InspectorReporter::anchorAssetsPanel(flecs::entity inspector) {
  anchorFound("InspectorAssetsTab", [&] { return tabNamed(inspector.world(), "Assets"); });
  const flecs::entity tree = dev::assetTree(*ui_);
  const auto anchorRow = [&](const char* name, std::uint64_t key) {
    if (const flecs::entity row = treeRow(tree, key); row.is_valid() && row.has<LayoutRect>()) {
      anchor(name, row);
    }
  };
  // Copies: anchoring adds components, which may move the TreeView.
  const std::vector<TreeItem>& items = tree.get<TreeView>().items;
  const std::optional<std::uint64_t> first = items.empty() ? std::nullopt : std::optional{items.front().key};
  const std::optional<std::uint64_t> chosen = tree.get<TreeView>().selected;
  if (first) {
    anchorRow("InspectorAsset", *first);
  }
  if (chosen && asset_.ends_with(".png")) {
    anchorRow("InspectorAssetImage", *chosen);
  }
}

// The selected template when it is a variant, and how much it does differently.
void InspectorReporter::reportVariant() {
  const flecs::entity selected = dev::isEnabled(*ui_) ? dev::selected(*ui_) : flecs::entity{};
  const flecs::entity base = selected.is_valid() ? baseOf(selected) : flecs::entity{};
  std::string now;
  if (base.is_valid()) {
    now = std::string{selected.name().c_str()} + " of " + base.name().c_str() + ", " +
          std::to_string(changesOf(selected).size()) + " changes";
  }
  if (now != variant_ && !now.empty()) {
    report("inspector variant %s", now.c_str());
  }
  variant_ = std::move(now);
}

// Whether the Gallery's cards follow their template when its gap is edited.
void InspectorReporter::reportTemplateGap() {
  const flecs::world world = root_.world();
  const flecs::entity card = findTemplate(world, "GalleryCard");
  if (!card.is_valid() || !dev::isEnabled(*ui_)) {
    return;
  }
  const float gap = card.get<LayoutContainer>().gap;
  if (gap_ && gap != *gap_) {
    const std::vector<flecs::entity> cards = instancesOf(card);
    const auto following =
        std::ranges::count_if(cards, [gap](flecs::entity c) { return c.get<LayoutContainer>().gap == gap; });
    report("template GalleryCard gap %.0f, %d of %d cards follow", static_cast<double>(gap), static_cast<int>(following),
           static_cast<int>(cards.size()));
  }
  gap_ = gap;
}

// The undo step, select mode, the selection (by its entity tree or a click in select mode),
// what the label at the pointer says while a handle is dragged, and the selected asset.
void InspectorReporter::reportState() {
  if (dev::undoStack(*ui_) != nullptr && undoStep(*ui_) != undo_) {
    undo_ = undoStep(*ui_);
    report("inspector can undo %s", undo_.empty() ? "nothing" : undo_.c_str());
  }
  if (dev::selectMode(*ui_) != selectMode_) {
    selectMode_ = dev::selectMode(*ui_);
    report("inspector select mode %s", selectMode_ ? "on" : "off");
  }
  if (const flecs::entity selected = dev::selected(*ui_); selected != selection_) {
    selection_ = selected;
    if (selected.is_valid()) {
      report("inspector selected %s #%u", selected.name().c_str(), static_cast<std::uint32_t>(selected.id()));
    } else {
      report("inspector selected nothing");
    }
  }
  if (const std::vector<dev::PinnedPanel> pinned = dev::pinned(*ui_); pinned.size() != pinned_) {
    if (pinned.size() > pinned_) {
      report("inspector pinned %s", pinned.back().kind == dev::PinKind::Details ? "details" : "render view");
    } else {
      report("inspector unpinned");
    }
    pinned_ = pinned.size();
  }
  if (std::string readout = dev::handleReadout(*ui_); readout != readout_) {
    readout_ = std::move(readout);
    report("inspector drag %s", readout_.empty() ? "over" : readout_.c_str());
  }
  if (std::string asset = dev::selectedAsset(*ui_); asset != asset_) {
    asset_ = std::move(asset);
    report("inspector asset %s", asset_.empty() ? "nothing" : asset_.c_str());
  }
}

// The selection's handles, whenever the selection or the Inspector's last undo step changes:
// the browser test turns, moves, resizes and scales the selection with them.
void InspectorReporter::reportHandles() {
  const flecs::entity selected = dev::selected(*ui_);
  const std::string step = undoStep(*ui_);
  if ((selected == handlesOf_ && step == handlesStep_) || !dev::handlePosition(*ui_, dev::Handle::Rotate)) {
    return;
  }
  handlesOf_ = selected;
  handlesStep_ = step;
  for (const auto& [name, which] :
       {std::pair{"Rotate", dev::Handle::Rotate}, std::pair{"Pivot", dev::Handle::Pivot},
        std::pair{"Move", dev::Handle::Move}, std::pair{"Right", dev::Handle::Right},
        std::pair{"BottomRight", dev::Handle::BottomRight}}) {
    reportHandle("Inspector", name, dev::handlePosition(*ui_, which));
  }
}

// The render view: its zoom and the selection's handles in it whenever they move (a new
// selection, an undo step, a zoom or pan), and what is under the pointer in it.
void InspectorReporter::reportView() {
  const std::optional<glm::mat3> view = dev::renderViewTransform(*ui_);
  const flecs::entity selected = dev::selected(*ui_);
  const std::string step = undoStep(*ui_);
  if (view != view_ || selected != viewSelection_ || step != viewStep_) {
    view_ = view;
    viewSelection_ = selected;
    viewStep_ = step;
    if (view) {
      report("inspector view zoom %.0f%%", static_cast<double>(glm::length(glm::vec2{(*view)[0]}) * 100.0F));
      for (const auto& [name, which] : {std::pair{"Move", dev::Handle::Move}, std::pair{"Right", dev::Handle::Right}}) {
        reportHandle("InspectorView", name, dev::renderViewHandlePosition(*ui_, which));
      }
    }
  }
  if (const flecs::entity hovered = dev::renderViewHovered(*ui_); hovered != viewHover_) {
    viewHover_ = hovered;
    if (hovered.is_valid()) {
      report("inspector view hovers #%u", static_cast<std::uint32_t>(hovered.id()));
    }
  }
}

}  // namespace sandbox
