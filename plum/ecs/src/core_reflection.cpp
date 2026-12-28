// SPDX-License-Identifier: MPL-2.0
// Describes the components of plum/ecs's core (see describe.hpp).
#include "describe.hpp"
#include "given_by_widget.hpp"
#include "layout_transition.hpp"

#include <cstdint>

#include "plum/ecs/after_events.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/links.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/themes.hpp"
#include "plum/ecs/window_viewport.hpp"

namespace plum::detail {
namespace {

void describeScene(const flecs::world& world) {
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
  as<MaterialVisual>(world, kEditable)
      .member(&MaterialVisual::material, "material")
      .member(&MaterialVisual::p0, "p0")
      .member(&MaterialVisual::p1, "p1")
      .member(&MaterialVisual::p2, "p2")
      .member(&MaterialVisual::p3, "p3")
      .member(&MaterialVisual::imagePath, "imagePath");
  as<InteractiveColors>(world, kEditable)
      .member(&InteractiveColors::normal, "normal")
      .member(&InteractiveColors::hovered, "hovered")
      .member(&InteractiveColors::pressed, "pressed")
      .member(&InteractiveColors::dropTarget, "dropTarget")
      .member(&InteractiveColors::dragging, "dragging");
  as<ImageRepeat>(world, kValue);
  as<ImageVisual>(world, kEditable)
      .member(&ImageVisual::path, "path")
      .member(&ImageVisual::size, "size")
      .member(&ImageVisual::tint, "tint")
      .member(&ImageVisual::pivot, "pivot")
      .member(&ImageVisual::uv, "uv")
      .member(&ImageVisual::slices, "slices")
      .member(&ImageVisual::repeatX, "repeatX")
      .member(&ImageVisual::repeatY, "repeatY")
      .member(&ImageVisual::cornerRadii, "cornerRadii");
  as<ThemeColor>(world, kValue);
  reflectOptional<ThemeColor>(world);
  as<TextAlign>(world, kValue);
  as<TextDirection>(world, kValue);
  as<TextSpan>(world, kValue)
      .member(&TextSpan::begin, "begin")
      .member(&TextSpan::end, "end")
      .member(&TextSpan::color, "color")
      .member(&TextSpan::role, "role")
      .member(&TextSpan::underline, "underline")
      .member(&TextSpan::fontPath, "fontPath")
      .member(&TextSpan::url, "url");
  reflectVector<TextSpan>(world);
  as<TextVisual>(world, kEditable)
      .member(&TextVisual::fontPath, "fontPath")
      .member(&TextVisual::text, "text")
      .member(&TextVisual::size, "size")
      .member(&TextVisual::color, "color")
      .member(&TextVisual::features, "features")
      .member(&TextVisual::align, "align")
      .member(&TextVisual::direction, "direction")
      .member(&TextVisual::wrap, "wrap")
      .member(&TextVisual::spans, "spans");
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
  internal<MakesParts, GivenByWidgets, NotesGivenOn>(world);
  as<Button>(world, kComputed).member(&Button::label, "label");
  as<ThemeRadius>(world, kValue);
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
      .member(&Themed::radius, "radius")
      .member(&Themed::image, "image");
  internal<FrameDemand, Themes>(world);
  markColors(world.component<BoxVisual>(), {"color"});
  markColors(world.component<BorderVisual>(), {"color"});
  markColors(world.component<GradientVisual>(), {"from", "to"});
  markColors(world.component<InteractiveColors>(), {"normal", "hovered", "pressed", "dropTarget", "dragging"});
  markColors(world.component<ImageVisual>(), {"tint"});
  markColors(world.component<TextVisual>(), {"color"});
  markColors(world.component<TextSpan>(), {"color"});
  markColors(world.component<ColorStop>(), {"color"});
  markColors(world.component<Stroke>(), {"color"});
  markColors(world.component<PathVisual>(), {"fill"});
  markColors(world.component<PathImageVisual>(), {"tint"});
  markColors(world.component<ChainVisual>(), {"tint"});
  markColors(world.component<ShadowVisual>(), {"color"});
  inGroup<Transform2D, DrawOrder, StackingContext, ClipsChildren, Hidden>(world, ComponentGroup::Placement);
  inGroup<BoxVisual, MaterialVisual, BorderVisual, GradientVisual, ShadowVisual, ImageVisual, TextVisual, PathVisual, PathThrough,
          PathImageVisual, ChainVisual, AtlasPageVisual>(world, ComponentGroup::Visuals);
  inGroup<Theme, Themed, InteractiveColors>(world, ComponentGroup::Theme);
}

void describeLayout(const flecs::world& world) {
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
      .member(&ScrollContainer::smooth, "smooth");
  as<ScrollState>(world, kComputed)
      .member(&ScrollState::offset, "offset")
      .member(&ScrollState::content, "content")
      .member(&ScrollState::viewport, "viewport");
  internal<LayoutCache, LayoutCacheStats, ScrollbarTrack, ScrollIntoView>(world);
  // Declared only (defined where layout reuse lives): found by name once registered.
  if (const flecs::entity inputs = world.lookup("plum::LayoutInputs"); inputs.is_valid()) {
    inputs.set<Reflection>({ComponentRole::Internal});
  }
  markColors(world.component<ScrollContainer>(), {"scrollbarColor"});
  inGroup<LayoutItem, LayoutContainer, Floating, ScrollContainer>(world, ComponentGroup::Layout);
}

void describeInteraction(const flecs::world& world) {
  as<Interactive>(world, kEditable);
  as<TracksPointer>(world, kEditable);
  as<TakesWheel>(world, kEditable);
  as<PointerShape>(world, kValue);
  as<PointerCursor>(world, kEditable).member(&PointerCursor::shape, "shape");
  as<Link>(world, kEditable).member(&Link::url, "url");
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
  as<FileDropTarget>(world, kEditable).member(&FileDropTarget::extensions, "extensions");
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
  events<Click, MiddleClick, ContextRequested, PointerHeld, WheelTurned, DragStart, DragMove, DragEnd, DragEnter, DragLeave, Drop,
         FilesDropped, SnapEnter, SnapLeave, Snapped, Unsnapped, CloseRequested, UserAction, LinkOpened>(world);
  internal<PointerPosition, AfterEventsQueue, detail::TextLinks, detail::TextLinkPart, detail::UrlOpenerRef, detail::ClipsOverflow>(world);
  inGroup<Interactive, TracksPointer, TakesWheel, PointerCursor, Link, StateFrom, Draggable, DropTarget, FileDropTarget, SnapPoint, SnapAnchor>(
      world, ComponentGroup::Input);
  inGroup<Modal>(world, ComponentGroup::PopupsAndWindows);
}

void describeFocusAndText(const flecs::world& world) {
  as<Focusable>(world, kEditable);
  as<Adjustable>(world, kEditable)
      .member(&Adjustable::horizontal, "horizontal")
      .member(&Adjustable::vertical, "vertical");
  as<FocusesParent>(world, kEditable);
  as<OutOfTabOrder>(world, kEditable);
  as<AcceptsText>(world, kEditable);
  as<KeepsFocus>(world, kEditable);
  as<FocusMovesToNextRow>(world, kEditable);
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
  as<FocusNavigation>(world, kEditable).member(&FocusNavigation::arrowKeys, "arrowKeys").member(&FocusNavigation::gamepad, "gamepad");
  events<FocusGained, FocusLost, KeyInput, GamepadInput, TextInput, TextComposition, TextChanged, TextSubmitted>(world);
  internal<FocusRing, FocusRequest>(world);
  as<TextField>(world, kEditable)
      .member(&TextField::text, "text")
      .member(&TextField::fontPath, "fontPath")
      .member(&TextField::textSize, "textSize")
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
      .member(&TextField::direction, "direction")
      .member(&TextField::maxLength, "maxLength")
      .member(&TextField::password, "password")
      .member(&TextField::readOnly, "readOnly")
      .member(&TextField::spans, "spans");
  markColors(world.component<FocusRingStyle>(), {"color"});
  markColors(world.component<TextField>(),
             {"color", "placeholderColor", "selectionColor", "caretColor", "scrollbarColor"});
  inGroup<Focusable, Adjustable, FocusesParent, OutOfTabOrder, AcceptsText, KeepsFocus, FocusMovesToNextRow, NoFocusRing, FocusRingStyle, KeyboardShortcuts, FocusNavigation>(
      world, ComponentGroup::FocusAndKeys);
  inGroup<TextField>(world, ComponentGroup::Controls);
}

void describeMotionAndBindings(const flecs::world& world) {
  as<Animated>(world, kEditable).member(&Animated::paused, "paused");
  as<LayoutTransition>(world, kEditable).member(&LayoutTransition::seconds, "seconds").member(&LayoutTransition::sizes, "sizes");
  events<AnimationFinished>(world);
  internal<AnimationClock, Bindings, TextFieldState, LayoutTransitionsRef>(world);
  inGroup<Animated>(world, ComponentGroup::Other);
  inGroup<LayoutTransition>(world, ComponentGroup::Layout);
}

}  // namespace

void describeCore(const flecs::world& world) {
  describeScene(world);
  describeLayout(world);
  describeInteraction(world);
  describeFocusAndText(world);
  describeMotionAndBindings(world);
  as<WindowViewport>(world, kComputed)
      .member(&WindowViewport::size, "size")
      .member(&WindowViewport::screenOrigin, "screenOrigin")
      .member(&WindowViewport::screenScale, "screenScale")
      .member(&WindowViewport::raised, "raised");
}

}  // namespace plum::detail
