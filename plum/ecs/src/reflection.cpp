// Reflection of the engine's components (flecs meta). See reflection.hpp.
#include "plum/ecs/reflection.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>

#include <glm/glm.hpp>

#include "behaviors_detail.hpp"
#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/after_events.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/themes.hpp"
#include "plum/ecs/widgets.hpp"

namespace plum {
namespace {

// Marks a world whose components are described.
struct ReflectionRegistered {};

void registerValueTypes(flecs::world& world) {
  world.component<std::string>()
      .opaque(flecs::String)
      .serialize([](const flecs::serializer* s, const std::string* value) {
        const char* text = value->c_str();
        return s->value(flecs::String, &text);
      })
      .assign_string([](std::string* value, const char* text) { *value = text; })
      .assign_null([](std::string* value) { value->clear(); });
  world.component<glm::vec2>().member<float>("x").member<float>("y");
  world.component<glm::vec3>().member<float>("x").member<float>("y").member<float>("z");
  world.component<glm::vec4>().member<float>("x").member<float>("y").member<float>("z").member<float>("w");
  world.component<glm::bvec2>().member<bool>("x").member<bool>("y");
  world.component<glm::mat3>().array<glm::vec3>(3);  // columns
  reflectOptional<float>(world);
  reflectOptional<glm::vec2>(world);
  reflectOptional<glm::vec4>(world);
  reflectVector<float>(world);
  reflectVector<int>(world);
  reflectVector<std::string>(world);
  reflectVector<flecs::entity>(world);
}

// Keys (TreeItem::key...) are plain numbers, but std::uint64_t is flecs::entity_t, which
// flecs describes as an entity (written as a path, and cleaned up as one when entities are
// deleted). Members and containers of keys therefore name flecs::U64 explicitly.
template <typename C, typename M>
std::size_t offsetIn(M C::* member) {
  const C probe{};
  return static_cast<std::size_t>(reinterpret_cast<const char*>(&(probe.*member)) -
                                  reinterpret_cast<const char*>(&probe));
}

void reflectKeys(flecs::world& world) {
  using Keys = std::vector<std::uint64_t>;
  using Key = std::optional<std::uint64_t>;
  world.component<Keys>()
      .opaque(world.vector(flecs::U64))
      .serialize([](const flecs::serializer* s, const Keys* value) {
        for (const std::uint64_t& key : *value) {
          s->value(flecs::U64, &key);
        }
        return 0;
      })
      .count([](const Keys* value) { return value->size(); })
      .resize([](Keys* value, std::size_t count) { value->resize(count); })
      .ensure_element([](Keys* value, std::size_t index) -> void* {
        if (value->size() <= index) {
          value->resize(index + 1);
        }
        return &(*value)[index];
      });
  world.component<Key>().set<OptionalType>({flecs::U64});
  world.component<Key>()
      .opaque(world.vector(flecs::U64))
      .serialize([](const flecs::serializer* s, const Key* value) {
        return value->has_value() ? s->value(flecs::U64, &**value) : 0;
      })
      .count([](const Key* value) -> std::size_t { return value->has_value() ? 1 : 0; })
      .resize([](Key* value, std::size_t count) {
        if (count == 0) {
          value->reset();
        } else if (!value->has_value()) {
          value->emplace();
        }
      })
      .ensure_element([](Key* value, std::size_t /*index*/) -> void* {
        if (!value->has_value()) {
          value->emplace();
        }
        return &**value;
      });
}

// Gives a component its role and returns it for describing its members.
template <typename C>
flecs::component<C> as(flecs::world& world, ComponentRole role) {
  flecs::component<C> component = world.component<C>();
  component.template set<Reflection>({role});
  return component;
}

template <typename... C>
void events(flecs::world& world) {
  (as<C>(world, ComponentRole::Event), ...);
}

template <typename... C>
void internal(flecs::world& world) {
  (as<C>(world, ComponentRole::Internal), ...);
}

constexpr ComponentRole kEditable = ComponentRole::Editable;
constexpr ComponentRole kComputed = ComponentRole::Computed;
constexpr ComponentRole kValue = ComponentRole::Value;

void registerSceneReflection(flecs::world& world) {
  as<Transform2D>(world, kEditable)
      .member(&Transform2D::position, "position")
      .member(&Transform2D::rotation, "rotation")
      .member(&Transform2D::scale, "scale");
  as<WorldTransform2D>(world, kComputed).member(&WorldTransform2D::matrix, "matrix");
  as<DrawOrder>(world, kEditable).member(&DrawOrder::layer, "layer").member(&DrawOrder::z, "z");
  as<StackingContext>(world, kEditable)
      .member(&StackingContext::order, "order")
      .member(&StackingContext::raiseOnPress, "raiseOnPress")
      .member(&StackingContext::keepInView, "keepInView");
  as<BoxVisual>(world, kEditable)
      .member(&BoxVisual::size, "size")
      .member(&BoxVisual::color, "color")
      .member(&BoxVisual::pivot, "pivot")
      .member(&BoxVisual::cornerRadii, "cornerRadii");
  as<BorderVisual>(world, kEditable)
      .member(&BorderVisual::size, "size")
      .member(&BorderVisual::width, "width")
      .member(&BorderVisual::color, "color")
      .member(&BorderVisual::cornerRadii, "cornerRadii");
  as<GradientVisual>(world, kEditable)
      .member(&GradientVisual::from, "from")
      .member(&GradientVisual::to, "to")
      .member(&GradientVisual::vertical, "vertical")
      .member(&GradientVisual::size, "size")
      .member(&GradientVisual::cornerRadii, "cornerRadii");
  as<InteractiveColors>(world, kEditable)
      .member(&InteractiveColors::normal, "normal")
      .member(&InteractiveColors::hovered, "hovered")
      .member(&InteractiveColors::pressed, "pressed")
      .member(&InteractiveColors::dropTarget, "dropTarget")
      .member(&InteractiveColors::dragging, "dragging");
  as<ImageVisual>(world, kEditable)
      .member(&ImageVisual::path, "path")
      .member(&ImageVisual::size, "size")
      .member(&ImageVisual::tint, "tint")
      .member(&ImageVisual::pivot, "pivot")
      .member(&ImageVisual::uv, "uv");
  as<TextAlign>(world, kValue);
  as<TextVisual>(world, kEditable)
      .member(&TextVisual::fontPath, "fontPath")
      .member(&TextVisual::text, "text")
      .member(&TextVisual::size, "size")
      .member(&TextVisual::color, "color")
      .member(&TextVisual::features, "features")
      .member(&TextVisual::align, "align")
      .member(&TextVisual::wrap, "wrap");
  as<ColorStop>(world, kValue).member(&ColorStop::offset, "offset").member(&ColorStop::color, "color");
  as<WidthStop>(world, kValue).member(&WidthStop::offset, "offset").member(&WidthStop::width, "width");
  reflectVector<ColorStop>(world);
  reflectVector<WidthStop>(world);
  as<LineCap>(world, kValue);
  as<LineJoin>(world, kValue);
  as<Stroke>(world, kValue)
      .member(&Stroke::width, "width")
      .member(&Stroke::color, "color")
      .member(&Stroke::cap, "cap")
      .member(&Stroke::join, "join")
      .member(&Stroke::miterLimit, "miterLimit")
      .member(&Stroke::dashes, "dashes")
      .member(&Stroke::dashOffset, "dashOffset")
      .member(&Stroke::colors, "colors")
      .member(&Stroke::widths, "widths");
  reflectOptional<Stroke>(world);
  as<PathVisual>(world, kEditable).member(&PathVisual::fill, "fill").member(&PathVisual::stroke, "stroke");
  as<PathThrough>(world, kEditable).member(&PathThrough::points, "points");
  as<PathImageVisual>(world, kEditable)
      .member(&PathImageVisual::imagePath, "imagePath")
      .member(&PathImageVisual::width, "width")
      .member(&PathImageVisual::repeat, "repeat")
      .member(&PathImageVisual::offset, "offset")
      .member(&PathImageVisual::tint, "tint");
  as<AlongPath>(world, kValue)
      .member(&AlongPath::spacing, "spacing")
      .member(&AlongPath::offset, "offset")
      .member(&AlongPath::fitClosed, "fitClosed")
      .member(&AlongPath::chord, "chord");
  as<ChainVisual>(world, kEditable)
      .member(&ChainVisual::imagePath, "imagePath")
      .member(&ChainVisual::alternatePath, "alternatePath")
      .member(&ChainVisual::size, "size")
      .member(&ChainVisual::along, "along")
      .member(&ChainVisual::tint, "tint");
  as<ShadowVisual>(world, kEditable)
      .member(&ShadowVisual::offset, "offset")
      .member(&ShadowVisual::blur, "blur")
      .member(&ShadowVisual::spread, "spread")
      .member(&ShadowVisual::color, "color");
  as<AtlasPageVisual>(world, kEditable).member(&AtlasPageVisual::page, "page").member(&AtlasPageVisual::size, "size");
  as<ClipsChildren>(world, kEditable).member(&ClipsChildren::size, "size");
  as<Hidden>(world, kEditable);
  as<WidgetPart>(world, kComputed);
  internal<MakesParts>(world);
  as<ThemeColor>(world, kValue);
  as<ThemeRadius>(world, kValue);
  reflectOptional<ThemeColor>(world);
  reflectOptional<ThemeRadius>(world);
  world.component<decltype(Theme::colors)>().array<glm::vec4>(static_cast<std::int32_t>(ThemeColor::Count));
  as<Theme>(world, kEditable)
      .member(&Theme::colors, "colors")
      .member(&Theme::textSize, "textSize")
      .member(&Theme::smallTextSize, "smallTextSize")
      .member(&Theme::titleTextSize, "titleTextSize")
      .member(&Theme::windowRadius, "windowRadius")
      .member(&Theme::controlRadius, "controlRadius");
  as<Themed>(world, kEditable)
      .member(&Themed::box, "box")
      .member(&Themed::text, "text")
      .member(&Themed::border, "border")
      .member(&Themed::interactive, "interactive")
      .member(&Themed::radius, "radius");
  internal<FrameDemand, Themes>(world);
}

void registerLayoutReflection(flecs::world& world) {
  as<SizeRule::Kind>(world, kValue);
  as<SizeRule>(world, kValue).member(&SizeRule::kind, "kind").member(&SizeRule::value, "value");
  reflectVector<SizeRule>(world);
  as<LayoutDirection>(world, kValue);
  as<LayoutAlign>(world, kValue);
  as<LayoutJustify>(world, kValue);
  reflectOptional<LayoutAlign>(world);
  as<LayoutItem>(world, kEditable)
      .member(&LayoutItem::width, "width")
      .member(&LayoutItem::height, "height")
      .member(&LayoutItem::minSize, "minSize")
      .member(&LayoutItem::maxSize, "maxSize")
      .member(&LayoutItem::shrink, "shrink")
      .member(&LayoutItem::pushToEnd, "pushToEnd")
      .member(&LayoutItem::alignSelf, "alignSelf");
  as<LayoutContainer>(world, kEditable)
      .member(&LayoutContainer::direction, "direction")
      .member(&LayoutContainer::padding, "padding")
      .member(&LayoutContainer::gap, "gap")
      .member(&LayoutContainer::align, "align")
      .member(&LayoutContainer::justify, "justify")
      .member(&LayoutContainer::wrap, "wrap")
      .member(&LayoutContainer::columns, "columns");
  as<LayoutRect>(world, kComputed).member(&LayoutRect::size, "size").member(&LayoutRect::contentMin, "contentMin");
  as<Floating>(world, kEditable);
  as<ScrollContainer>(world, kEditable)
      .member(&ScrollContainer::vertical, "vertical")
      .member(&ScrollContainer::horizontal, "horizontal")
      .member(&ScrollContainer::wheelStep, "wheelStep")
      .member(&ScrollContainer::showScrollbars, "showScrollbars")
      .member(&ScrollContainer::scrollbarColor, "scrollbarColor")
      .member(&ScrollContainer::smooth, "smooth")
      .member(&ScrollContainer::offset, "offset");
  internal<LayoutCache, LayoutCacheStats, ScrollbarTrack, ScrollIntoView>(world);
  // Declared only (defined where layout reuse lives): found by name once registered.
  if (const flecs::entity inputs = world.lookup("plum::LayoutInputs"); inputs.is_valid()) {
    inputs.set<Reflection>({ComponentRole::Internal});
  }
}

void registerInteractionReflection(flecs::world& world) {
  as<Interactive>(world, kEditable);
  as<TracksPointer>(world, kEditable);
  as<TakesWheel>(world, kEditable);
  as<StateFrom>(world, kEditable).member(&StateFrom::source, "source");
  as<Draggable>(world, kEditable)
      .member(&Draggable::target, "target")
      .member(&Draggable::horizontal, "horizontal")
      .member(&Draggable::vertical, "vertical")
      .member(&Draggable::min, "min")
      .member(&Draggable::max, "max")
      .member(&Draggable::threshold, "threshold")
      .member(&Draggable::dropKind, "dropKind")
      .member(&Draggable::returnUnlessDropped, "returnUnlessDropped")
      .member(&Draggable::confine, "confine");
  as<DropTarget>(world, kEditable).member(&DropTarget::accepts, "accepts");
  as<SnapPoint>(world, kEditable)
      .member(&SnapPoint::accepts, "accepts")
      .member(&SnapPoint::radius, "radius")
      .member(&SnapPoint::capacity, "capacity");
  as<SnapAnchor>(world, kEditable).member(&SnapAnchor::local, "local").member(&SnapAnchor::entity, "entity");
  // States the engine keeps: shown, not edited.
  as<Hovered>(world, kComputed);
  as<Pressed>(world, kComputed);
  as<Dragging>(world, kComputed);
  as<BeingDragged>(world, kComputed);
  as<DropHovered>(world, kComputed);
  as<SnapHovered>(world, kComputed);
  as<CarriedByDrag>(world, kComputed);
  as<SnappedTo>(world, kComputed);
  as<Modal>(world, kEditable)
      .member(&Modal::closeOnEscape, "closeOnEscape")
      .member(&Modal::closeOnOutsideClick, "closeOnOutsideClick")
      .member(&Modal::dim, "dim");
  events<Click, ContextRequested, PointerHeld, WheelTurned, DragStart, DragMove, DragEnd, DragEnter, DragLeave, Drop, SnapEnter,
         SnapLeave, Snapped, Unsnapped, CloseRequested, UserAction>(world);
  internal<PointerPosition, AfterEventsQueue>(world);
}

void registerFocusReflection(flecs::world& world) {
  as<Focusable>(world, kEditable);
  as<OutOfTabOrder>(world, kEditable);
  as<AcceptsText>(world, kEditable);
  as<KeepsFocus>(world, kEditable);
  as<NoFocusRing>(world, kEditable);
  as<Focused>(world, kComputed);
  as<FocusRingStyle>(world, kEditable)
      .member(&FocusRingStyle::enabled, "enabled")
      .member(&FocusRingStyle::gap, "gap")
      .member(&FocusRingStyle::width, "width")
      .member(&FocusRingStyle::color, "color")
      .member(&FocusRingStyle::zOffset, "zOffset");
  as<ShortcutStyle>(world, kValue);
  as<KeyboardShortcuts>(world, kEditable).member(&KeyboardShortcuts::style, "style");
  events<FocusGained, FocusLost, KeyInput, TextInput, TextChanged, TextSubmitted>(world);
  internal<FocusRing, FocusRequest>(world);
  as<TextField>(world, kEditable)
      .member(&TextField::fontPath, "fontPath")
      .member(&TextField::size, "size")
      .member(&TextField::placeholder, "placeholder")
      .member(&TextField::multiline, "multiline")
      .member(&TextField::rows, "rows")
      .member(&TextField::padding, "padding")
      .member(&TextField::color, "color")
      .member(&TextField::placeholderColor, "placeholderColor")
      .member(&TextField::selectionColor, "selectionColor")
      .member(&TextField::caretColor, "caretColor")
      .member(&TextField::scrollbarColor, "scrollbarColor")
      .member(&TextField::features, "features")
      .member(&TextField::align, "align")
      .member(&TextField::maxLength, "maxLength")
      .member(&TextField::password, "password");
}

void registerWidgetReflection(flecs::world& world) {
  as<Checkbox>(world, kEditable)
      .member(&Checkbox::checked, "checked")
      .member(&Checkbox::label, "label")
      .member(&Checkbox::size, "size");
  as<ToggleSwitch>(world, kEditable)
      .member(&ToggleSwitch::on, "on")
      .member(&ToggleSwitch::label, "label")
      .member(&ToggleSwitch::size, "size");
  as<RadioGroup>(world, kEditable)
      .member(&RadioGroup::options, "options")
      .member(&RadioGroup::selected, "selected")
      .member(&RadioGroup::direction, "direction")
      .member(&RadioGroup::size, "size");
  as<Slider>(world, kEditable)
      .member(&Slider::value, "value")
      .member(&Slider::min, "min")
      .member(&Slider::max, "max")
      .member(&Slider::step, "step")
      .member(&Slider::knobSize, "knobSize")
      .member(&Slider::trackColor, "trackColor")
      .member(&Slider::knobColor, "knobColor");
  as<DropdownGroup>(world, kValue).member(&DropdownGroup::label, "label").member(&DropdownGroup::first, "first");
  reflectVector<DropdownGroup>(world);
  as<Dropdown>(world, kEditable)
      .member(&Dropdown::options, "options")
      .member(&Dropdown::selected, "selected")
      .member(&Dropdown::disabled, "disabled")
      .member(&Dropdown::groups, "groups")
      .member(&Dropdown::multiple, "multiple")
      .member(&Dropdown::chosen, "chosen")
      .member(&Dropdown::placeholder, "placeholder")
      .member(&Dropdown::size, "size")
      .member(&Dropdown::maxVisible, "maxVisible")
      .member(&Dropdown::color, "color")
      .member(&Dropdown::popupColor, "popupColor")
      .member(&Dropdown::textColor, "textColor")
      .member(&Dropdown::highlightColor, "highlightColor");
  as<ColorPicker>(world, kEditable)
      .member(&ColorPicker::color, "color")
      .member(&ColorPicker::alpha, "alpha")
      .member(&ColorPicker::size, "size");
  as<Tabs>(world, kEditable)
      .member(&Tabs::labels, "labels")
      .member(&Tabs::selected, "selected")
      .member(&Tabs::size, "size")
      .member(&Tabs::vertical, "vertical")
      .member(&Tabs::closable, "closable")
      .member(&Tabs::reorderable, "reorderable")
      .member(&Tabs::detachable, "detachable")
      .member(&Tabs::group, "group")
      .member(&Tabs::keys, "keys");
  as<NumberField>(world, kEditable)
      .member(&NumberField::value, "value")
      .member(&NumberField::min, "min")
      .member(&NumberField::max, "max")
      .member(&NumberField::step, "step")
      .member(&NumberField::decimals, "decimals")
      .member(&NumberField::buttons, "buttons")
      .member(&NumberField::width, "width")
      .member(&NumberField::size, "size");
  as<ProgressBar>(world, kEditable)
      .member(&ProgressBar::value, "value")
      .member(&ProgressBar::indeterminate, "indeterminate")
      .member(&ProgressBar::height, "height");
  // A menu item holds its submenu's items: the list type needs the item's other members.
  as<MenuItem>(world, kValue)
      .member(&MenuItem::label, "label")
      .member(&MenuItem::enabled, "enabled")
      .member(&MenuItem::checked, "checked")
      .member(&MenuItem::separator, "separator");
  reflectVector<MenuItem>(world);
  world.component<MenuItem>().member(&MenuItem::submenu, "submenu");
  as<ContextMenu>(world, kEditable)
      .member(&ContextMenu::items, "items")
      .member(&ContextMenu::size, "size")
      .member(&ContextMenu::submenuDelay, "submenuDelay");
  as<Tooltip>(world, kEditable)
      .member(&Tooltip::text, "text")
      .member(&Tooltip::delay, "delay")
      .member(&Tooltip::size, "size")
      .member(&Tooltip::followPointer, "followPointer");
  reflectKeys(world);
  as<TreeItem>(world, kValue)
      .member(flecs::U64, "key", 0, offsetIn(&TreeItem::key))
      .member(&TreeItem::label, "label")
      .member(&TreeItem::depth, "depth")
      .member(&TreeItem::hasChildren, "hasChildren")
      .member(&TreeItem::icon, "icon");
  reflectVector<TreeItem>(world);
  as<TreeView>(world, kEditable)
      .member(&TreeView::items, "items")
      .member(&TreeView::expanded, "expanded")
      .member(&TreeView::selected, "selected")
      .member(&TreeView::size, "size")
      .member(&TreeView::indent, "indent")
      .member(&TreeView::draggable, "draggable")
      .member(&TreeView::dragOut, "dragOut");
  as<TreeDropPlace>(world, kValue);
  as<ResizeHandle>(world, kEditable)
      .member(&ResizeHandle::target, "target")
      .member(&ResizeHandle::horizontal, "horizontal")
      .member(&ResizeHandle::vertical, "vertical")
      .member(&ResizeHandle::min, "min")
      .member(&ResizeHandle::max, "max")
      .member(&ResizeHandle::size, "size");
  as<SplitPane>(world, kEditable)
      .member(&SplitPane::vertical, "vertical")
      .member(&SplitPane::ratios, "ratios")
      .member(&SplitPane::minPane, "minPane")
      .member(&SplitPane::divider, "divider");
  as<SplitDivider>(world, kComputed).member(&SplitDivider::before, "before").member(&SplitDivider::after, "after");
  as<DockSpace>(world, kEditable).member(&DockSpace::group, "group");
  as<DockSide>(world, kValue);
  as<ReorderableChildren>(world, kEditable).member(&ReorderableChildren::kind, "kind");
  as<Button>(world, kComputed).member(&Button::label, "label");
  events<Reordered, Toggled, ValueChanged, SelectionChanged, ColorChanged, TabCloseRequested, TabMoved,
         TabDetachRequested, TabMoveRequested, MenuChosen, TreeSelectionChanged, TreeExpanded, TreeActivated, TreeItemDropped, TreeItemDragged, SplitResized, TabDockRequested>(world);
  internal<RadioOption, SliderKnob, DropdownPopup, DropdownOption, TabBar, Tab, TabClose, TabsOrigin, TearingOff,
           DetachedTabsWindow, ContextMenuPopup, ContextMenuItem, MenuSeparator, OpenSubmenu, TooltipPopup, TreeRow, TreeArrow, TreeIconPart, TreeDropMarker, DockPreview>(world);
}

void registerOtherReflection(flecs::world& world) {
  as<AccessRole>(world, kValue);
  as<Accessible>(world, kEditable)
      .member(&Accessible::role, "role")
      .member(&Accessible::name, "name")
      .member(&Accessible::description, "description")
      .member(&Accessible::hidden, "hidden");
  as<NativeWindow>(world, kEditable)
      .member(&NativeWindow::title, "title")
      .member(&NativeWindow::size, "size")
      .member(&NativeWindow::position, "position")
      .member(&NativeWindow::resizable, "resizable")
      .member(&NativeWindow::decorated, "decorated")
      .member(&NativeWindow::floating, "floating")
      .member(&NativeWindow::ownedByMain, "ownedByMain")
      .member(&NativeWindow::maximized, "maximized")
      .member(&NativeWindow::fullscreen, "fullscreen");
  as<InCanvasWindow>(world, kComputed)
      .member(&InCanvasWindow::title, "title")
      .member(&InCanvasWindow::close, "close")
      .member(&InCanvasWindow::position, "position");
  as<WindowViewport>(world, kComputed)
      .member(&WindowViewport::size, "size")
      .member(&WindowViewport::screenOrigin, "screenOrigin")
      .member(&WindowViewport::screenScale, "screenScale");
  as<Persist>(world, kEditable).member(&Persist::key, "key");
  internal<PersistRestored, PendingScroll>(world);
  as<Animated>(world, kEditable).member(&Animated::paused, "paused");
  events<AnimationFinished>(world);
  internal<AnimationClock, Bindings, Reflection, OptionalType, ColorMembers>(world);
  registerTemplateComponents(world);
  internal<Template, TemplateSource>(world);
  as<InstanceOf>(world, kComputed).member(&InstanceOf::node, "node");
  as<Part>(world, kEditable).member(&Part::name, "name");
  as<OverriddenField>(world, kValue)
      .member(&OverriddenField::component, "component")
      .member(&OverriddenField::field, "field");
  reflectVector<OverriddenField>(world);
  as<TemplateOverrides>(world, kComputed).member(&TemplateOverrides::fields, "fields");
  as<Behaviors>(world, kEditable).member(&Behaviors::names, "names");
  as<BehaviorErrors>(world, kComputed).member(&BehaviorErrors::messages, "messages");
  internal<detail::AttachedBehaviors, BehaviorsOff>(world);
}

// Every engine member that holds a color, by name: tools show a color picker for them.
void registerColors(flecs::world& world) {
  markColors(world.component<BoxVisual>(), {"color"});
  markColors(world.component<BorderVisual>(), {"color"});
  markColors(world.component<GradientVisual>(), {"from", "to"});
  markColors(world.component<InteractiveColors>(), {"normal", "hovered", "pressed", "dropTarget", "dragging"});
  markColors(world.component<ImageVisual>(), {"tint"});
  markColors(world.component<TextVisual>(), {"color"});
  markColors(world.component<ColorStop>(), {"color"});
  markColors(world.component<Stroke>(), {"color"});
  markColors(world.component<PathVisual>(), {"fill"});
  markColors(world.component<PathImageVisual>(), {"tint"});
  markColors(world.component<ChainVisual>(), {"tint"});
  markColors(world.component<ShadowVisual>(), {"color"});
  markColors(world.component<ScrollContainer>(), {"scrollbarColor"});
  markColors(world.component<FocusRingStyle>(), {"color"});
  markColors(world.component<TextField>(),
             {"color", "placeholderColor", "selectionColor", "caretColor", "scrollbarColor"});
  markColors(world.component<Slider>(), {"trackColor", "knobColor"});
  markColors(world.component<Dropdown>(), {"color", "popupColor", "textColor", "highlightColor"});
  markColors(world.component<ColorPicker>(), {"color"});
}

template <typename... C>
void inGroup(flecs::world& world, std::string_view group) {
  ((world.component<C>().template ensure<Reflection>().group = group), ...);
}

constexpr std::array<std::string_view, 10> kGroups{"Placement", "Layout",          "Visuals",           "Theme",
                                                   "Input",     "Focus and keys", "Controls",          "Panels",
                                                   "Popups and windows", "Other"};

// What each editable engine component is for (engineComponentGroups(); the Inspector's
// "Add component" list groups by it). A new editable component belongs in one.
void registerGroups(flecs::world& world) {
  inGroup<Transform2D, DrawOrder, StackingContext, ClipsChildren, Hidden>(world, kGroups[0]);
  inGroup<LayoutItem, LayoutContainer, Floating, ScrollContainer>(world, kGroups[1]);
  inGroup<BoxVisual, BorderVisual, GradientVisual, ShadowVisual, ImageVisual, TextVisual, PathVisual, PathThrough,
          PathImageVisual, ChainVisual, AtlasPageVisual>(world, kGroups[2]);
  inGroup<Theme, Themed, InteractiveColors>(world, kGroups[3]);
  inGroup<Interactive, TracksPointer, TakesWheel, StateFrom, Draggable, DropTarget, SnapPoint, SnapAnchor>(world,
                                                                                                      kGroups[4]);
  inGroup<Focusable, OutOfTabOrder, AcceptsText, KeepsFocus, NoFocusRing, FocusRingStyle, KeyboardShortcuts>(
      world, kGroups[5]);
  inGroup<TextField, NumberField, Checkbox, ToggleSwitch, RadioGroup, Slider, Dropdown, ColorPicker, ProgressBar,
          TreeView>(world, kGroups[6]);
  inGroup<Tabs, SplitPane, DockSpace, ResizeHandle, ReorderableChildren>(world, kGroups[7]);
  inGroup<ContextMenu, Tooltip, Modal, NativeWindow>(world, kGroups[8]);
  inGroup<Accessible, Persist, Animated, Part, Behaviors>(world, kGroups[9]);
}

void registerComponents(flecs::world& world) {
  registerSceneReflection(world);
  registerLayoutReflection(world);
  registerInteractionReflection(world);
  registerFocusReflection(world);
  registerWidgetReflection(world);
  registerOtherReflection(world);
  registerColors(world);
  registerGroups(world);
}

}  // namespace

void registerReflection(flecs::world& world) {
  if (world.has<ReflectionRegistered>()) {
    return;
  }
  world.component<Reflection>();
  world.component<OptionalType>();
  world.component<ColorMembers>();
  world.add<ReflectionRegistered>();
  registerValueTypes(world);
  registerComponents(world);
}

void markColors(flecs::entity type, std::initializer_list<std::string_view> members) {
  ColorMembers& colors = type.ensure<ColorMembers>();
  for (const std::string_view member : members) {
    if (!std::ranges::contains(colors.names, member)) {
      colors.names.emplace_back(member);
    }
  }
  type.modified<ColorMembers>();
}

bool isColorMember(flecs::entity type, std::string_view member) {
  const ColorMembers* colors = type.is_valid() ? type.try_get<ColorMembers>() : nullptr;
  return colors != nullptr && std::ranges::contains(colors->names, member);
}

std::span<const std::string_view> engineComponentGroups() { return kGroups; }

std::string componentGroup(flecs::entity component) {
  const Reflection* reflection = component.is_valid() ? component.try_get<Reflection>() : nullptr;
  return reflection != nullptr ? reflection->group : std::string{};
}

std::optional<ComponentRole> componentRole(flecs::entity component) {
  if (const Reflection* reflection = component.try_get<Reflection>(); reflection != nullptr) {
    return reflection->role;
  }
  // The engine's implementation details (plum::detail, anonymous namespaces: clang names
  // them "(anonymous namespace)", GCC "{anonymous}").
  const std::string path = component.path(".", "").c_str();
  if (path.starts_with("plum.") &&
      (path.find(".detail.") != std::string::npos || path.find("(anonymous namespace)") != std::string::npos ||
       path.find("{anonymous}") != std::string::npos)) {
    return ComponentRole::Internal;
  }
  return std::nullopt;
}

std::vector<FieldInfo> fieldsOf(flecs::entity component) {
  std::vector<FieldInfo> fields;
  const EcsStruct* description = component.try_get<EcsStruct>();
  if (description == nullptr) {
    return fields;
  }
  const flecs::world world = component.world();
  const auto* members = static_cast<const ecs_member_t*>(description->members.array);
  for (std::int32_t i = 0; i < description->members.count; ++i) {
    fields.push_back({.name = members[i].name, .type = world.entity(members[i].type)});
  }
  return fields;
}

namespace {

// Where the field at `path` of `value` (a `component`) lies, and its type: a cursor walk
// through the described members.
struct FieldLocation {
  void* pointer{nullptr};
  flecs::entity_t type{0};
};

std::optional<FieldLocation> locate(const flecs::world& world, flecs::entity component, void* value,
                                    std::string_view path) {
  if (path.empty()) {
    return FieldLocation{.pointer = value, .type = component.id()};
  }
  if (!component.has<EcsStruct>()) {
    return std::nullopt;
  }
  ecs_meta_cursor_t cursor = ecs_meta_cursor(world, component.id(), value);
  if (ecs_meta_push(&cursor) != 0) {
    return std::nullopt;
  }
  const std::string dotted{path};
  if (ecs_meta_try_dotmember(&cursor, dotted.c_str()) != 0) {
    return std::nullopt;
  }
  return FieldLocation{.pointer = ecs_meta_get_ptr(&cursor), .type = ecs_meta_get_type(&cursor)};
}

}  // namespace

std::optional<std::string> readField(flecs::entity entity, flecs::entity component, std::string_view path) {
  if (!entity.is_alive() || !component.is_valid() || !entity.has(component)) {
    return std::nullopt;
  }
  const flecs::world world = entity.world();
  if (!component.has<EcsStruct>() && !component.has<EcsOpaque>() && !component.has<EcsPrimitive>() &&
      !component.has<EcsEnum>()) {
    return std::nullopt;  // not described
  }
  // Reading through a cursor needs a mutable pointer; the value is not changed.
  void* value = const_cast<void*>(entity.get(component));
  const std::optional<FieldLocation> field = locate(world, component, value, path);
  if (!field) {
    return std::nullopt;
  }
  char* json = ecs_ptr_to_json(world, field->type, field->pointer);
  if (json == nullptr) {
    return std::nullopt;
  }
  std::string text{json};
  ecs_os_free(json);
  return text;
}

bool writeField(flecs::entity entity, flecs::entity component, std::string_view path, std::string_view json) {
  if (!entity.is_alive() || !component.is_valid() || !entity.has(component) ||
      componentRole(component) != ComponentRole::Editable) {
    return false;
  }
  const flecs::world world = entity.world();
  void* value = ecs_get_mut_id(world, entity, component);
  const std::optional<FieldLocation> field = locate(world, component, value, path);
  if (!field) {
    return false;
  }
  // Parse into a copy and move it in only when the whole text fit: a failed parse leaves
  // the field as it was.
  ecs_value_t copy = ecs_value_init(world, field->type, field->pointer);
  if (copy.ptr == nullptr) {
    return false;
  }
  const std::string text{json};
  const char* end = ecs_ptr_from_json(world, field->type, copy.ptr, text.c_str(), nullptr);
  const bool parsed = end != nullptr && *end == '\0';
  if (parsed) {
    ecs_value_t target{.type = field->type, .ptr = field->pointer};
    ecs_value_copy(world, &target, &copy);
  }
  ecs_value_fini(world, &copy);
  if (!parsed) {
    return false;
  }
  entity.modified(component);
  markLayoutDirty(entity);
  if (entity.has(flecs::Prefab)) {
    templateChanged(entity);  // a template's entity: its instances follow
  }
  return true;
}

}  // namespace plum
