// SPDX-License-Identifier: MPL-2.0
#include "plum/ecs/accessibility.hpp"

#include <algorithm>
#include <format>
#include <optional>
#include <utility>

#include "access_kinds.hpp"
#include "access_text.hpp"
#include "describe.hpp"
#include "plum/core/profiling.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/links.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/render/affine2d.hpp"

namespace plum {

using namespace detail;  // AccessKind and what goes with it (access_kinds.hpp)

namespace {

// World singletons: the kinds added to the world, and whether a screen reader is connected.
struct AccessKinds {
  std::vector<AccessKind> kinds;
  std::vector<std::string (*)(flecs::entity)> help;
};
struct AccessConnection {
  bool connected{false};
};

// Where the entity is, in window pixels: its upright bounds.
std::optional<ClipRect> boundsOf(flecs::entity e) {
  const WorldTransform2D* world = e.try_get<WorldTransform2D>();
  if (world == nullptr) {
    return std::nullopt;
  }
  if (const std::optional<glm::vec2> size = seenSize(e)) {
    return transformedBounds(world->matrix, glm::vec2{0.0F}, *size);
  }
  if (const BoxVisual* box = e.try_get<BoxVisual>()) {
    const glm::vec2 topLeft = -box->pivot * box->size;
    return transformedBounds(world->matrix, topLeft, topLeft + box->size);
  }
  return std::nullopt;
}

void setBounds(flecs::entity e, AccessNode& node) {
  if (const std::optional<ClipRect> bounds = boundsOf(e)) {
    node.min = bounds->min;
    node.max = bounds->max;
  }
}

void addFocusAction(flecs::entity e, AccessNode& node) {
  if (e.has<Focusable>()) {
    node.actions.push_back(AccessAction::Focus);
  }
}

AccessDescription describeTextField(flecs::entity e, const TextField& field) {
  AccessDescription d = accessLeaf(e, field.password    ? AccessRole::PasswordInput
                                      : field.multiline ? AccessRole::MultilineTextInput
                                                        : AccessRole::TextInput);
  if (!field.password) {
    d.node.value = field.text;
  }
  d.node.placeholder = field.placeholder;
  d.node.readOnly = field.readOnly;
  if (!field.readOnly) {
    d.node.actions.push_back(AccessAction::SetValue);
  }
  return d;
}

// The field's text for reading by character, where it stands, and its selection.
void describeText(flecs::entity e, AccessTexts& texts, AccessNode& node) {
  const std::optional<FieldView> field = viewField(e);
  const LayoutRect* rect = e.try_get<LayoutRect>();
  const WorldTransform2D* world = e.try_get<WorldTransform2D>();
  if (!field || rect == nullptr || world == nullptr) {
    return;
  }
  node.text = texts.of(e, *field);
  if (node.text == nullptr) {
    return;  // no font yet
  }
  const glm::vec2 origin{field->options.padding.x - field->state.scroll.x,
                         textFieldTextTop(*field, field->state.fontData->data(), rect->size)};
  node.textPlace = world->matrix;
  node.textPlace[2] = world->matrix * glm::vec3{origin, 1.0F};
  node.textSelection = accessSelection(*field, *node.text);
  node.actions.push_back(AccessAction::SetTextSelection);
  if (!field->options.readOnly) {
    node.actions.push_back(AccessAction::ReplaceSelectedText);
  }
}

// The kind of an entity among those added (null: none of them).
const AccessKind* kindIn(const AccessKinds* kinds, flecs::entity e) {
  if (kinds != nullptr) {
    for (const AccessKind& kind : kinds->kinds) {
      if (kind.matches(e)) {
        return &kind;
      }
    }
  }
  return nullptr;
}

// What an entity of no added kind is by its visuals and input. The order matters: the first
// that fits.
std::optional<AccessDescription> describeCoreKind(flecs::entity e) {
  if (const TextField* field = e.try_get<TextField>()) {
    return describeTextField(e, *field);
  }
  if (e.has<Link>()) {
    const auto* part = e.try_get<detail::TextLinkPart>();
    if (part == nullptr) {
      return accessPressed(e, AccessRole::Link, firstText(e));
    }
    if (const TextVisual* text = e.parent().try_get<TextVisual>(); text != nullptr && part->piece == 0 && part->begin < text->text.size()) {
      return accessPressed(e, AccessRole::Link, text->text.substr(part->begin, part->end - part->begin));
    }
    return std::nullopt;
  }
  if (e.has<Button>()) {
    return accessPressed(e, AccessRole::Button, firstText(e));
  }
  if (e.has<ScrollContainer>()) {
    return accessGroup(e, AccessRole::ScrollView);
  }
  if (e.has<StackingContext>()) {
    // A window inside the main window (makeWindow): a group named by its title.
    return accessGroup(e, AccessRole::Group, firstText(e));
  }
  if (e.has<Interactive>() && e.has<Focusable>()) {
    return accessPressed(e, AccessRole::Button, firstText(e));
  }
  if (const TextVisual* text = e.try_get<TextVisual>(); text != nullptr && !text->text.empty()) {
    AccessDescription label = accessLeaf(e, AccessRole::Label, text->text);
    label.leaf = !e.has<detail::TextLinks>();  // its links are nodes of their own
    return label;
  }
  return std::nullopt;
}

// What the engine knows `e` (of the added kind `kind`, if any) to be, from its components.
std::optional<AccessDescription> describe(flecs::entity e, const AccessKind* kind, AccessBuild& build) {
  std::optional<AccessDescription> description;
  if (e.has<Modal>()) {
    description = accessGroup(e, AccessRole::Dialog, firstText(e));
    description->node.modal = true;
  } else {
    description = kind != nullptr ? kind->describe(e, build) : describeCoreKind(e);
  }
  if (description) {
    addFocusAction(e, description->node);
  }
  return description;
}

// What an entity's node scrolls: a part of the widget, or the entity itself; invalid: nothing.
flecs::entity scrollerOf(flecs::entity e, const AccessKind* kind) {
  const flecs::entity scroller = kind != nullptr && kind->scroller != nullptr ? kind->scroller(e) : e;
  return scroller.is_valid() && scroller.has<ScrollContainer>() ? scroller : flecs::entity{};
}

// How far a scroll container goes, in whole pixels; 0 along an axis it does not scroll.
glm::vec2 scrollRange(const ScrollContainer& scroll, const ScrollState& state) {
  return glm::floor(state.maxOffset() * glm::vec2{scroll.horizontal ? 1.0F : 0.0F, scroll.vertical ? 1.0F : 0.0F});
}

// Whether something in `e` may have to be scrolled into view.
bool scrollsWhatIsInIt(flecs::entity e) {
  const ScrollContainer* scroll = e.try_get<ScrollContainer>();
  return scroll != nullptr && scrollRange(*scroll, e.get<ScrollState>()) != glm::vec2{0.0F};
}

// How far `scroller` is scrolled, and the ways it can still go.
void describeScroll(flecs::entity scroller, AccessNode& node) {
  const ScrollContainer& scroll = scroller.get<ScrollContainer>();
  const ScrollState& state = scroller.get<ScrollState>();
  const glm::vec2 range = scrollRange(scroll, state);
  if (range == glm::vec2{0.0F}) {
    return;  // everything is in view
  }
  const glm::vec2 offset = glm::clamp(glm::round(state.offset), glm::vec2{0.0F}, range);
  node.scroll = AccessScroll{.offset = offset, .range = range};
  const auto offer = [&node](bool possible, AccessAction action) {
    if (possible) {
      node.actions.push_back(action);
    }
  };
  offer(offset.y > 0.0F, AccessAction::ScrollUp);
  offer(offset.y < range.y, AccessAction::ScrollDown);
  offer(offset.x > 0.0F, AccessAction::ScrollLeft);
  offer(offset.x < range.x, AccessAction::ScrollRight);
  node.actions.push_back(AccessAction::SetScrollOffset);
}

// The value and state the application gives a control of its own.
void describeValue(flecs::entity e, const Accessible& accessible, AccessNode& node) {
  if (!accessible.value.empty()) {
    node.value = accessible.value;
  }
  const auto take = [](auto& to, const auto& from) {
    if (from) {
      to = from;
    }
  };
  take(node.checked, accessible.checked);
  take(node.number, accessible.number);
  take(node.minimum, accessible.minimum);
  take(node.maximum, accessible.maximum);
  take(node.step, accessible.step);
  if (accessible.number && e.has<Adjustable>()) {
    std::erase(node.actions, AccessAction::Click);
    for (const AccessAction action : {AccessAction::Increment, AccessAction::Decrement, AccessAction::SetValue}) {
      if (!std::ranges::contains(node.actions, action)) {
        node.actions.push_back(action);
      }
    }
  }
}

// Engine overlays that are not content.
bool skipped(flecs::entity e) {
  if (e.has<Hidden>() || e.has<FocusRing>() || e.has<ScrollbarTrack>()) {
    return true;
  }
  const Accessible* accessible = e.try_get<Accessible>();
  return accessible != nullptr && accessible->hidden;
}

class TreeBuilder {
 public:
  // `texts`: also the text fields' texts.
  TreeBuilder(const flecs::world& world, float contentScale, bool texts)
      : kinds_(world.try_get<AccessKinds>()), texts_(texts ? world.try_get_mut<AccessTexts>() : nullptr) {
    if (texts_ != nullptr) {
      texts_->prune(world);
    }
    nodes_.push_back({.id = kAccessWindowNode, .role = AccessRole::Window, .scale = contentScale});
  }

  // `scrolled`: in a scroll container, so that it can be brought into view.
  void visit(flecs::entity e, std::size_t parent, bool scrolled = false) {
    if (skipped(e)) {
      return;
    }
    const AccessKind* kind = kindIn(kinds_, e);
    if (kind != nullptr && kind->describe == nullptr) {
      return;
    }
    // Popups hang under the scene's top entity; they are listed under their owner.
    if (kind != nullptr && kind->owner != nullptr) {
      deferred_.push_back({.popup = e, .owner = kind->owner(e), .kind = kind});
      return;
    }
    std::optional<AccessDescription> description = describe(e, kind, build_);
    const bool inside = scrolled || scrollsWhatIsInIt(e);
    const Accessible* accessible = e.try_get<Accessible>();
    if (!description && accessible != nullptr &&
        (accessible->role != AccessRole::Unknown || accessible->live != AccessLive::Off)) {
      // A live region has to be a node: a group, unless the application says what it is.
      description = AccessDescription{AccessNode{.id = e.id(), .role = AccessRole::Group}, false};
    }
    if (!description) {
      e.children([&](flecs::entity child) { visit(child, parent, inside); });
      return;
    }
    AccessNode& node = description->node;
    if (accessible != nullptr) {
      if (accessible->role != AccessRole::Unknown) {
        node.role = accessible->role;
      }
      if (!accessible->name.empty()) {
        node.name = accessible->name;
      }
      node.description = accessible->description;
      node.live = accessible->live;
      describeValue(e, *accessible, node);
    }
    if (node.description.empty() && kinds_ != nullptr) {
      for (const auto help : kinds_->help) {
        if (node.description = help(e); !node.description.empty()) {
          break;
        }
      }
    }
    setBounds(e, node);
    if (texts_ != nullptr) {
      describeText(e, *texts_, node);
    }
    if (scrolled) {
      node.actions.push_back(AccessAction::ScrollIntoView);
    }
    if (const flecs::entity scroller = scrollerOf(e, kind); scroller.is_valid()) {
      describeScroll(scroller, node);
    }
    const std::size_t index = add(std::move(node), parent);
    if (!description->leaf) {
      e.children([&](flecs::entity child) { visit(child, index, inside); });
    }
  }

  // Attaches the popups under their owners (or the window when the owner is no node).
  void finish() {
    for (std::size_t i = 0; i < deferred_.size(); ++i) {  // popups may defer more (none today)
      const auto [popup, owner, kind] = deferred_[i];
      const auto found = owner.is_valid() ? index_.find(owner.id()) : index_.end();
      const std::size_t parent = found != index_.end() ? found->second : 0;
      std::optional<AccessDescription> description = describe(popup, kind, build_);
      if (!description) {
        continue;
      }
      setBounds(popup, description->node);
      const std::size_t index = add(std::move(description->node), parent);
      popup.children([&](flecs::entity child) { visit(child, index, scrollsWhatIsInIt(popup)); });
    }
  }

  [[nodiscard]] std::uint64_t focusNode(flecs::entity focused) const {
    for (flecs::entity e = focused; e.is_valid() && e.id() != 0; e = e.parent()) {
      if (index_.contains(e.id())) {
        return e.id();
      }
    }
    return kAccessWindowNode;
  }

  std::vector<AccessNode> take() { return std::move(nodes_); }

 private:
  std::size_t add(AccessNode node, std::size_t parent) {
    const std::size_t index = nodes_.size();
    nodes_[parent].children.push_back(node.id);
    index_[node.id] = index;
    nodes_.push_back(std::move(node));
    return index;
  }

  struct Deferred {
    flecs::entity popup;
    flecs::entity owner;
    const AccessKind* kind;
  };

  const AccessKinds* kinds_;  // null: none added
  AccessTexts* texts_;        // null: not asked for
  AccessBuild build_;
  std::vector<AccessNode> nodes_;
  std::unordered_map<std::uint64_t, std::size_t> index_;
  std::vector<Deferred> deferred_;
};

glm::vec2 centerOf(flecs::entity e) {
  const ClipRect bounds = boundsOf(e).value_or(ClipRect{glm::vec2{0.0F}, glm::vec2{0.0F}});
  return (bounds.min + bounds.max) * 0.5F;
}

// Scrolls as a screen reader asks for; returns whether that is what it asked for.
bool scrollAsAsked(flecs::entity e, const AccessKind* kind, const AccessActionRequest& request) {
  glm::vec2 direction{0.0F};
  switch (request.action) {
    case AccessAction::ScrollUp:
      direction.y = -1.0F;
      break;
    case AccessAction::ScrollDown:
      direction.y = 1.0F;
      break;
    case AccessAction::ScrollLeft:
      direction.x = -1.0F;
      break;
    case AccessAction::ScrollRight:
      direction.x = 1.0F;
      break;
    case AccessAction::SetScrollOffset:
      break;
    default:
      return false;
  }
  const flecs::entity scroller = scrollerOf(e, kind);
  if (!scroller.is_valid()) {
    return true;
  }
  if (request.action == AccessAction::SetScrollOffset) {
    if (request.offset) {
      scrollToOffset(scroller, *request.offset);
    }
  } else if (request.byStep) {
    scrollBySteps(scroller, direction);
  } else {
    scrollByPages(scroller, direction);
  }
  return true;
}

// Scrolls a multi-line field as little as shows the run.
void scrollToRun(FieldEdit field, const AccessTextRun& run, glm::vec2 fieldSize) {
  if (!field.options.multiline) {
    return;
  }
  const float height = fieldSize.y - (2.0F * field.options.padding.y);
  const float lowest = std::min(run.min.y, field.state.scrollRange);  // the scroll with the run at the top
  field.state.scroll.y = std::clamp(field.state.scroll.y, std::clamp(run.max.y - height, 0.0F, lowest), lowest);
}

// A control of the application's whose value a screen reader may change.
bool isAdjustedByReaders(flecs::entity e) {
  const Accessible* accessible = e.try_get<Accessible>();
  return accessible != nullptr && accessible->number && e.has<Adjustable>();
}

// What a request does to an entity whose kind does not see to it.
void actAsUsual(const flecs::world& world, flecs::entity e, const AccessActionRequest& request) {
  switch (request.action) {
    case AccessAction::Click: {
      if (e.has<Adjustable>()) {
        break;  // changed, not pressed: as with Enter
      }
      Click click{.position = centerOf(e)};
      detail::sendClick(e, click);
      break;
    }
    case AccessAction::Focus:
      requestFocus(world, e);
      break;
    case AccessAction::SetValue:
      if (const TextField* field = e.try_get<TextField>(); field != nullptr && !field->readOnly) {
        e.ensure<TextField>().text = request.text;
        e.modified<TextField>();
        e.emit<TextChanged>();
      } else if (request.number && isAdjustedByReaders(e)) {
        e.emit<AdjustRequested>({.value = request.number});
      }
      break;
    case AccessAction::Increment:
    case AccessAction::Decrement:
      if (isAdjustedByReaders(e)) {
        e.emit<AdjustRequested>({.steps = request.action == AccessAction::Increment ? 1 : -1});
      }
      break;
    case AccessAction::ShowContextMenu: {
      AccessNode bounds;
      setBounds(e, bounds);
      ContextRequested context{.position = {bounds.min.x, bounds.max.y}};
      bubble(e, context);
      break;
    }
    case AccessAction::SetTextSelection: {
      AccessTexts* texts = world.try_get_mut<AccessTexts>();
      if (texts == nullptr || !request.selection || !e.has<TextField>()) {
        break;
      }
      const FieldEdit field = *editField(e);
      if (const std::shared_ptr<const AccessText> text = texts->of(e, field); text != nullptr) {
        selectAsAsked(field, *text, *request.selection);
        e.modified<TextField>();
      }
      break;
    }
    case AccessAction::ReplaceSelectedText:
      if (e.has<TextField>() && insertInField(*editField(e), request.text)) {
        e.modified<TextField>();
        e.emit<TextChanged>();
      }
      break;
    case AccessAction::ScrollIntoView: {
      AccessTexts* texts = world.try_get_mut<AccessTexts>();
      const LayoutRect* rect = e.try_get<LayoutRect>();
      if (request.run && texts != nullptr && rect != nullptr && e.has<TextField>()) {
        const glm::vec2 size = rect->size;
        const FieldEdit field = *editField(e);
        if (const std::shared_ptr<const AccessText> text = texts->of(e, field);
            text != nullptr && *request.run < text->runs.size()) {
          scrollToRun(field, *text->runs[*request.run], size);
          e.modified<TextField>();
        }
      }
      scrollIntoView(e);
      break;
    }
    default:
      break;  // only some kinds do it (sliders, tree items)
  }
}

}  // namespace

std::string detail::firstText(flecs::entity e) {
  if (e.has<Hidden>()) {
    return {};
  }
  if (const TextVisual* text = e.try_get<TextVisual>(); text != nullptr && !text->text.empty()) {
    return text->text;
  }
  std::string found;
  e.children([&](flecs::entity child) {
    if (found.empty()) {
      found = firstText(child);
    }
  });
  return found;
}

void detail::addAccessKind(const flecs::world& world, const AccessKind& kind) {
  std::vector<AccessKind>& kinds = world.ensure<AccessKinds>().kinds;
  if (std::ranges::none_of(kinds, [&](const AccessKind& k) {
        return k.matches == kind.matches && k.describe == kind.describe && k.owner == kind.owner && k.act == kind.act &&
               k.scroller == kind.scroller;
      })) {
    kinds.push_back(kind);
  }
}

void detail::addAccessHelp(const flecs::world& world, std::string (*help)(flecs::entity entity)) {
  auto& all = world.ensure<AccessKinds>().help;
  if (!std::ranges::contains(all, help)) {
    all.push_back(help);
  }
}

void detail::setAccessConnected(const flecs::world& world, bool connected) {
  if (connected != accessConnected(world)) {
    world.set<AccessConnection>({connected});
  }
}

bool detail::accessConnected(const flecs::world& world) {
  const AccessConnection* connection = world.try_get<AccessConnection>();
  return connection != nullptr && connection->connected;
}

std::vector<AccessNode> buildAccessTree(flecs::entity root, float contentScale, flecs::entity focused,
                                        std::uint64_t* focusNode, bool texts) {
  PLUM_ZONE_SCOPED;
  TreeBuilder builder(root.world(), contentScale, texts);
  root.children([&](flecs::entity child) { builder.visit(child, 0); });
  builder.finish();
  if (focusNode != nullptr) {
    *focusNode = builder.focusNode(focused);
  }
  return builder.take();
}

std::size_t AccessTreeSender::send(flecs::entity root, IAccessibility& access, float contentScale,
                                   flecs::entity focused) {
  if (!access.active()) {
    return 0;
  }
  PLUM_ZONE_SCOPED;
  if (const std::uint64_t now = access.activations(); now != activations_) {
    activations_ = now;
    sent_.clear();  // a new connection knows only the window node: send everything
  }
  AccessTreeUpdate update{.activation = activations_};
  std::vector<AccessNode> nodes = buildAccessTree(root, contentScale, focused, &update.focus, access.takesText());
  std::unordered_map<std::uint64_t, AccessNode> now;
  now.reserve(nodes.size());
  for (AccessNode& node : nodes) {
    const auto old = sent_.find(node.id);
    if (old == sent_.end() || old->second != node) {
      update.nodes.push_back(node);
    }
    const std::uint64_t id = node.id;
    now.emplace(id, std::move(node));
  }
  for (const auto& [id, node] : sent_) {
    if (!now.contains(id)) {
      update.removed.push_back(id);
    }
  }
  sent_ = std::move(now);
  access.update(update);
  return update.nodes.size();
}

bool applyAccessActions(flecs::entity root, std::span<const AccessActionRequest> requests) {
  const flecs::world world = root.world();
  bool applied = false;
  for (const AccessActionRequest& request : requests) {
    if (request.target == kAccessWindowNode || !world.is_alive(request.target)) {
      continue;
    }
    const flecs::entity e = world.entity(request.target);
    if (blockedByModal(e, activeModal(root))) {
      continue;
    }
    emitUserAction(e);  // each screen-reader action is an action of its own
    const AccessKind* kind = kindIn(world.try_get<AccessKinds>(), e);
    if (!scrollAsAsked(e, kind, request) && (kind == nullptr || kind->act == nullptr || !kind->act(e, request))) {
      actAsUsual(world, e, request);
    }
    applied = true;
  }
  return applied;
}

std::string describeAccessNode(const AccessNode& node) {
  std::string line = accessRoleName(node.role);
  if (!node.name.empty()) {
    line += std::format(" \"{}\"", node.name);
  }
  if (!node.value.empty()) {
    line += std::format(" = \"{}\"", node.value);
  }
  if (node.number) {
    line += std::format(" = {:g}", *node.number);
  }
  if (node.checked) {
    line += *node.checked ? " checked" : " unchecked";
  }
  if (node.selected && *node.selected) {
    line += " selected";
  }
  if (node.expanded) {
    line += *node.expanded ? " expanded" : " collapsed";
  }
  if (node.level) {
    line += std::format(" level {}", *node.level);
  }
  if (node.disabled) {
    line += " disabled";
  }
  return line;
}

void registerAccessibilityComponents(const flecs::world& world) {
  world.component<Accessible>();
  if (!world.has<AccessTexts>()) {
    world.set<AccessTexts>({});
  }
  if (!world.has<AccessConnection>()) {
    world.set<AccessConnection>({});
  }
}

void detail::describeAccessibility(const flecs::world& world) {
  as<AccessRole>(world, kValue);
  as<AccessLive>(world, kValue);
  reflectOptional<bool>(world);
  reflectOptional<double>(world);
  as<AdjustRequested>(world, ComponentRole::Event);
  as<Accessible>(world, kEditable)
      .member(&Accessible::role, "role")
      .member(&Accessible::name, "name")
      .member(&Accessible::description, "description")
      .member(&Accessible::hidden, "hidden")
      .member(&Accessible::live, "live")
      .member(&Accessible::value, "value")
      .member(&Accessible::checked, "checked")
      .member(&Accessible::number, "number")
      .member(&Accessible::minimum, "minimum")
      .member(&Accessible::maximum, "maximum")
      .member(&Accessible::step, "step");
  inGroup<Accessible>(world, ComponentGroup::Other);
}

}  // namespace plum
