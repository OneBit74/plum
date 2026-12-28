// SPDX-License-Identifier: MIT-0
// The Gallery window: what the other windows do not show, on vertical, closable tabs that
// can be torn off into windows of their own (drag a tab out of the bar) and dragged back.
// Scrolling: a horizontal strip (Shift+wheel, its bar, Tab) with tooltips that follow the
// pointer, and a pad that takes the wheel itself (TakesWheel): it pans, Ctrl+wheel zooms. Drag & drop: tasks moved between two lists and onto a trash target. Shapes:
// gradients, an outline, a pill, a shadow, rounded clipping (ClipsChildren), round images, a patterned frame, an image with an
// @2x file and a nine-slice frame of any size. Text:
// alignment in labels and fields, a font by path, a right-to-left label. Windows: small
// windows nested in a workspace (nested stacking contexts). Layout: a resizable box with
// tags that wrap into lines (a clicked one goes first, the others ease aside), percentage widths and a button pushed to the end. Screen
// reader: what VoiceOver sees (the focused node), a described image and a hidden decoration.
// List: a to-do list whose rows follow a State<std::vector<Item>> by key (bindEach): add,
// check off, delete and sort; kept rows keep their focus and ease to their places; and a list of 10000 rows that
// makes only those in view (bindList), with the three kinds of selection; and a log whose rows are as
// high as their texts, or whose columns are as wide as theirs. Animation: markers following a
// new value (Transition, Spring), a tween with a chosen easing, keyframes, a spinner, a panel that grows. Paths: a
// B-spline through draggable handles drawn as a tapered gradient stroke, a chain, a rope or
// dots; a translucent zigzag with the chosen join; a filled closed spline. Snapping: boxes
// with sockets joined by curves whose ends snap onto the sockets. Docking: tabs in split
// panes, dragged beside or into each other (DockSpace), dividers dragged or moved by the
// arrow keys. Templates: cards made from one template follow its color and a badge; one
// keeps its own title (an override); Print writes the template as a file, Save into its file.
// Two counters get what their buttons do from a behavior the template names. Materials: the
// program's own shaders (sandbox/shaders) in an element: a turning gradient, water filled by a
// slider, an image under ripples that start where it is clicked.
// Right click the window: reopen closed pages, or an About dialog (dims the screen) that an outside click
// closes; focus goes back to where it was.
#include "sandbox.hpp"

#include <cctype>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <span>
#include <memory>
#include <numbers>
#include <numeric>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "plum/assets/font_cache.hpp"
#include "plum/dev/template_files.hpp"
#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/after_events.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/links.hpp"
#include "plum/ecs/list_view.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/selection.hpp"
#include "plum/ecs/table_view.hpp"
#include "plum/ecs/template_file.hpp"
#include "plum/ecs/template_groups.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/ui_thread.hpp"
#include "plum/ecs/widgets.hpp"

namespace sandbox {

namespace {

constexpr float kTextSize = 14.0F;
constexpr const char* kThaiSentence =  // "Everyone has the right to life, liberty and security of person."
    "\u0E04\u0E19\u0E17\u0E38\u0E01\u0E04\u0E19\u0E21\u0E35\u0E2A\u0E34\u0E17\u0E18\u0E34\u0E43\u0E19\u0E01\u0E32\u0E23\u0E14\u0E33\u0E23\u0E07\u0E0A\u0E35\u0E27\u0E34\u0E15 "
    "\u0E40\u0E2A\u0E23\u0E35\u0E20\u0E32\u0E1E \u0E41\u0E25\u0E30\u0E04\u0E27\u0E32\u0E21\u0E21\u0E31\u0E48\u0E19\u0E04\u0E07\u0E41\u0E2B\u0E48\u0E07\u0E15\u0E31\u0E27\u0E15\u0E19";
constexpr const char* kCodeFont = "fonts/JetBrainsMonoNL-Regular.ttf";

flecs::entity page(flecs::entity tabs) {
  return spawn(tabs,
               LayoutContainer{.direction = LayoutDirection::Column, .gap = 8, .align = LayoutAlign::Stretch},
               LayoutItem{SizeRule::grow(), SizeRule::fit()});
}

flecs::entity hint(flecs::entity parent, const char* text) {
  const flecs::entity label = makeLabel(parent, text, 13.0F, ThemeColor::TextDim);
  label.ensure<TextVisual>().wrap = true;
  return label;
}

// A horizontal strip of cards: it scrolls sideways (Shift+wheel or a sideways swipe, its
// bar, or Tab through the cards, which scrolls the focused one into view). The cards'
// tooltips follow the pointer.
void scrollingPage(flecs::entity tabs) {
  const flecs::entity p = page(tabs);
  hint(p, "Shift+wheel, a finger's swipe, drag the bar or Tab through the cards; hover a card.");
  const flecs::entity strip = spawn(p,
                                    LayoutContainer{.direction = LayoutDirection::Row, .padding = {4, 4, 4, 14},
                                                    .gap = 6, .align = LayoutAlign::Center},
                                    LayoutItem{SizeRule::grow(), SizeRule::fit()},
                                    ScrollContainer{.vertical = false, .horizontal = true},
                                    surface(ThemeColor::Field, ThemeRadius::Control),
                                    Anchor{"GalleryStrip"});
  for (int i = 1; i <= 12; ++i) {
    const std::string name = std::to_string(i);
    compose(makeButton(strip, name, {.role = i % 2 == 0 ? ThemeColor::Raised : ThemeColor::Surface, .textSize = 18.0F}),
            LayoutItem{SizeRule::fixed(52), SizeRule::fixed(52)},
            Tooltip{.text = "Card " + name + " follows the pointer", .delay = 0.3F, .followPointer = true})
        .observe<Click>([card = name](Click&) { report("card %s", card.c_str()); });
  }

  // A pad whose wheel is its own (TakesWheel): the wheel pans what it shows, Ctrl+wheel
  // (Cmd+wheel on a Mac, a pinch in a browser) zooms it about the pointer, as maps and
  // canvases do. The page around it does not scroll while the pointer is over it. By these
  // amounts, 1.25 times and 48 pixels a step, it stays under two fingers.
  hint(p, "Pad: wheel or two fingers pan, Ctrl/Cmd+wheel or a pinch zooms.");
  const flecs::entity pad = spawn(p, LayoutItem{SizeRule::grow(), SizeRule::fixed(64)},
                                  surface(ThemeColor::Field, ThemeRadius::Control), ClipsChildren{}, Interactive{},
                                  TakesWheel{}, Anchor{"GalleryZoomPad"});
  const flecs::entity content = spawn(pad, floatingAt({8.0F, 8.0F}));
  for (int row = 0; row < 3; ++row) {
    for (int column = 0; column < 8; ++column) {
      spawn(content, Transform2D{.position = {static_cast<float>(column) * 44.0F, static_cast<float>(row) * 32.0F}},
            BoxVisual{.size = {36, 24}, .pivot = {0, 0}, .cornerRadii = CornerRadii{4.0F}},
            Themed{.box = (row + column) % 2 == 0 ? ThemeColor::Accent : ThemeColor::Raised});
    }
  }
  pad.observe<WheelTurned>([content](flecs::entity self, WheelTurned& wheel) {
    Transform2D placed = content.get<Transform2D>();
    const ShortcutStyle style = shortcutStyleOf(self.world());
    if (wheel.modifiers.control || primaryModifier(wheel.modifiers, style)) {
      // The point under the pointer stays where it is.
      const float scale = std::clamp(placed.scale.x * std::pow(1.25F, wheel.steps.y), 0.25F, 8.0F);
      const glm::vec2 under = (wheel.local - placed.position) / placed.scale.x;
      placed.scale = glm::vec2{scale};
      placed.position = wheel.local - (under * scale);
      report("zoom pad %.0f%%", static_cast<double>(scale * 100.0F));
    } else {
      placed.position += wheel.steps * 48.0F;
      report("zoom pad panned");
    }
    content.set<Transform2D>(placed);
  });
}

// Two lists of tasks: drag a task onto the other list to move it, onto the trash to delete
// it; dropped anywhere else it returns.
void dragAndDropPage(flecs::entity tabs) {
  const flecs::entity p = page(tabs);
  hint(p, "Drag tasks between the lists, or onto the trash.");
  const flecs::entity columns = spawn(p, LayoutContainer{.direction = LayoutDirection::Row, .gap = 8});
  const auto list = [&](const char* title) {
    const flecs::entity column =
        spawn(columns,
              LayoutContainer{.direction = LayoutDirection::Column, .padding = {6, 6, 6, 6}, .gap = 4,
                              .align = LayoutAlign::Stretch},
              LayoutItem{SizeRule::grow(), SizeRule::fixed(110)},
              BoxVisual{},
              // The drop target's highlight while a task is over it.
              Themed{.box = ThemeColor::Field, .interactive = true, .radius = ThemeRadius::Control},
              DropTarget{.accepts = "task"});
    makeLabel(column, title, 13.0F, ThemeColor::TextDim);
    column.observe<Drop>([title](flecs::entity self, Drop& drop) {
      if (drop.dragged.parent() == self) {
        return;  // dropped where it was: it goes back to its place
      }
      report("task %s to %s", drop.dragged.get<Button>().label.get<TextVisual>().text.c_str(), title);
      // Reparenting the dragged entity waits until the events are delivered.
      afterEvents(self.world(), [self, task = drop.dragged] { task.child_of(self); });
    });
    return column;
  };
  const flecs::entity todo = list("To do");
  list("Done");
  for (const char* task : {"Write docs", "Fix bug", "Review"}) {
    makeButton(todo, task, {.textSize = 13.0F, .padding = {8, 3, 8, 3}, .justify = LayoutJustify::Start})
        .set<Draggable>({.dropKind = "task", .returnUnlessDropped = true});
  }
  const flecs::entity trash = spawn(
      p,
      LayoutContainer{.padding = {8, 6, 8, 6}, .justify = LayoutJustify::Center},
      BoxVisual{},
      Themed{.box = ThemeColor::Danger, .interactive = true, .radius = ThemeRadius::Control},
      DropTarget{.accepts = "task"});
  makeLabel(trash, "Trash", 13.0F, ThemeColor::TextOnAccent);
  trash.observe<Drop>([](flecs::entity self, Drop& drop) {
    report("task %s deleted", drop.dragged.get<Button>().label.get<TextVisual>().text.c_str());
    afterEvents(self.world(), [task = drop.dragged] { task.destruct(); });
  });
}

// Visuals beyond plain boxes, all from the theme or fixed colors.
void shapesPage(flecs::entity tabs) {
  const flecs::entity p = page(tabs);
  const flecs::entity row = spawn(p, rowLayout());
  const auto shape = [&](float width, float height, auto&&... components) {
    return spawn(row, LayoutItem{SizeRule::fixed(width), SizeRule::fixed(height)}, components...);
  };
  // Gradients, across and down.
  shape(36, 36, GradientVisual{.from = {0.95F, 0.45F, 0.35F, 1}, .to = {0.95F, 0.8F, 0.3F, 1}},
        Themed{.radius = ThemeRadius::Control});
  shape(36, 36, GradientVisual{.from = {0.35F, 0.6F, 1, 1}, .to = {0.55F, 0.3F, 0.9F, 1}, .vertical = true},
        Themed{.radius = ThemeRadius::Control});
  // An outline only, a pill, and a box with a shadow.
  shape(36, 36, BorderVisual{.width = 2}, Themed{.border = ThemeColor::Accent, .radius = ThemeRadius::Control});
  shape(48, 22, surface(ThemeColor::Accent, ThemeRadius::Round));
  shape(36, 36, BoxVisual{}, ShadowVisual{.offset = {0, 4}, .blur = 12},
        Themed{.box = ThemeColor::Raised, .radius = ThemeRadius::Control});
  // Half transparent discs, mixed as the renderer does (chosen when the program starts): run
  // the sandbox with PLUM_COLOR_BLENDING=linear and =srgb to compare. A click tells which.
  const bool linear = colorBlending == ColorBlending::Linear;
  const flecs::entity discs = shape(52, 24,
                                    Interactive{},
                                    Tooltip{linear ? "Mixed as light. PLUM_COLOR_BLENDING=srgb mixes sRGB values"
                                                   : "Mixed as sRGB values. PLUM_COLOR_BLENDING=linear mixes light"},
                                    Anchor{"BlendedDiscs"});
  float left = 0.0F;
  for (const glm::vec4 color : {glm::vec4{1, 0, 0, 0.5F}, glm::vec4{0, 1, 0, 0.5F}, glm::vec4{0, 0.3F, 1, 0.5F}}) {
    spawn(discs,
          floatingAt({left, 0.0F}),
          BoxVisual{.size = {24, 24}, .color = color, .pivot = {0, 0}},
          Themed{.radius = ThemeRadius::Round},
          DrawOrder{.z = left});
    left += 14.0F;
  }
  discs.observe<Click>([linear](Click&) { report("color blending %s", linear ? "linear" : "srgb"); });
  // Rounded clipping: the icon is larger than the card and leaves it at the corners; the
  // card clips it to its rounded shape (ClipsChildren).
  const flecs::entity card = spawn(p,
                                   LayoutItem{SizeRule::grow(), SizeRule::fixed(64)},
                                   surface(ThemeColor::Raised, ThemeRadius::Window),
                                   ClipsChildren{});
  spawn(card,
        floatingAt({-24.0F, -30.0F}),
        ImageVisual{.path = "images/icon-128.png", .size = {120, 120}, .pivot = {0, 0}});
  spawn(card,
        floatingAt({104.0F, 22.0F}),
        TextVisual{.text = "ClipsChildren", .size = 13.0F},
        Themed{.text = ThemeColor::TextDim});
  // Avatars: images with corners of their own (ImageVisual::cornerRadii). What is cut off does not
  // take the pointer either: the tooltip does not come at the corners.
  const flecs::entity people = spawn(p, rowLayout());
  const auto avatar = [people](const char* name, const char* path, float radius) {
    spawn(people,
          ImageVisual{.path = path, .size = {36, 36}, .cornerRadii = CornerRadii{radius}},
          Interactive{},
          Tooltip{name},
          Anchor{std::string{"Avatar"} + name})
        .observe<Click>([name](Click&) { report("avatar %s", name); });
  };
  avatar("Round", "images/portrait.png", 18.0F);
  avatar("Soft", "images/portrait.png", 8.0F);
  avatar("Tile", "images/density.png", 18.0F);
  // A patterned frame whose edges and middle repeat; a click changes how.
  spawn(people,
        LayoutItem{SizeRule::grow(), SizeRule::fixed(40)},
        ImageVisual{.path = "images/quilt.png", .slices = {8, 8, 8, 8}, .repeatX = ImageRepeat::Round, .repeatY = ImageRepeat::Round},
        Interactive{},
        Tooltip{"Copies: whole ones, cut ones or a stretched one. Click to change"},
        Anchor{"QuiltFrame"})
      .observe<Click>([](flecs::entity self, Click&) {
        ImageVisual& image = self.ensure<ImageVisual>();
        const auto [next, name] = image.repeatX == ImageRepeat::Round    ? std::pair{ImageRepeat::Repeat, "repeat"}
                                  : image.repeatX == ImageRepeat::Repeat ? std::pair{ImageRepeat::Stretch, "stretch"}
                                                                         : std::pair{ImageRepeat::Round, "round"};
        image.repeatX = next;
        image.repeatY = next;
        self.modified<ImageVisual>();
        report("quilt %s", name);
      });
  const flecs::entity pictures = spawn(p, rowLayout());
  // An image with a second file of twice the pixels (density@2x.png); the tile says which one
  // it is: "2x" on a screen with two pixels per logical one, "1x" on another.
  spawn(pictures, ImageVisual{.path = "images/density.png"}, Anchor{"DensityImage"});
  // A frame of any size from one small image (ImageVisual::slices): its corners keep their
  // size while the grip changes the frame's.
  const flecs::entity framed = spawn(pictures,
                                     LayoutContainer{.padding = {12, 12, 12, 12}, .align = LayoutAlign::Center, .justify = LayoutJustify::Center},
                                     LayoutItem{SizeRule::fixed(130), SizeRule::fixed(50)},
                                     ImageVisual{.path = "images/frame.png", .slices = {11, 11, 11, 11}},
                                     Anchor{"SlicedFrame"});
  // In front of the frame: images draw over text of the same z.
  spawn(framed, TextVisual{.text = "nine slices", .size = 13.0F, .color = {0.95F, 0.9F, 0.8F, 1}}, DrawOrder{.z = 1});
  spawn(framed, ResizeHandle{.vertical = true, .min = {24, 16}, .max = {164, 60}}, DrawOrder{.z = 1})
      .observe<DragEnd>([framed](DragEnd&) {
        const glm::vec2 size = framed.get<LayoutRect>().size;
        report("sliced frame %.0f x %.0f", size.x, size.y);
      });
}

// Two tab bars of one group: tabs dragged from one into the other stay there, also after
// a restart (Persist on both bars brings a moved tab back to the bar it was moved to).
void pairedBars(flecs::entity parent) {
  const flecs::entity row = spawn(parent, LayoutContainer{.direction = LayoutDirection::Row, .gap = 8});
  const auto bar = [row](const char* key, const std::vector<std::string>& labels) {
    const flecs::entity tabs = spawn(row,
                                     Tabs{.labels = labels, .textSize = 12.0F, .detachable = true, .group = "pair"},
                                     LayoutItem{SizeRule::grow(), SizeRule::fit()},
                                     Persist{key});
    for (const std::string& label : labels) {
      makeLabel(tabs, label + " page", 12.0F, ThemeColor::TextDim);
    }
    // Moves between the two bars are agreed to; tearing off is not offered here.
    tabs.observe<TabMoveRequested>([](TabMoveRequested& request) {
      report("pair moved %s", request.tabs.get<Tabs>().labels[static_cast<std::size_t>(request.index)].c_str());
      moveTab(request.tabs, request.index, request.to, request.at);
    });
  };
  bar("gallery/pair/left", {"Red", "Green"});
  bar("gallery/pair/right", {"Blue", "Gold"});
}

// Windows inside a window: each is a nested stacking context. A press raises it among the
// others (and the Gallery among the outer windows); they move with the Gallery and are
// clipped by the workspace. Below them, two tab bars of one group.
void windowsPage(flecs::entity tabs) {
  const flecs::entity p = page(tabs);
  hint(p, "Drag the small windows; a press brings one to the front. Drag tabs between the bars below.");
  const flecs::entity workspace = spawn(p,
                                        LayoutItem{SizeRule::grow(), SizeRule::fixed(96)},
                                        surface(ThemeColor::Field, ThemeRadius::Control),
                                        ClipsChildren{},
                                        Anchor{"GalleryWorkspace"});
  const std::pair<const char*, glm::vec2> windows[] = {{"One", {8, 4}}, {"Two", {56, 16}}, {"Three", {104, 28}}};
  for (const auto& [name, at] : windows) {
    const flecs::entity w = makeWindow(workspace, {.position = at, .width = SizeRule::fixed(110), .gap = 4,
                                                   .title = name, .border = true})
                                .add<Floating>()  // placed by hand, not by the workspace
                                .set<Anchor>({std::string{"Nested"} + name});
    w.ensure<Draggable>().min = {-60, 0};  // the title stays reachable
    w.ensure<Draggable>().max = {220, 60};
    makeButton(w, "Hello", {.textSize = 13.0F, .padding = {8, 3, 8, 3}})
        .observe<Click>([name](Click&) { report("nested %s hello", name); });
    const auto front = [name](flecs::entity) { report("nested %s in front", name); };
    w.observe<Click>([front](flecs::entity self, Click&) { front(self); });
    w.observe<DragStart>([front](flecs::entity self, DragStart&) { front(self); });
  }
  pairedBars(p);
}

// Layout features: a box resized by its grip holds a toolbar whose last button is pushed
// to the end, tags in a wrapping row (they reflow into lines) and bars of 25/50/25 %.
void layoutPage(flecs::entity tabs) {
  const flecs::entity p = page(tabs);
  p.ensure<LayoutContainer>().align = LayoutAlign::Start;
  hint(p, "Drag the grip: tags wrap into lines, bars keep their shares. A clicked tag goes first.");
  const flecs::entity box = spawn(p,
                                  LayoutContainer{.padding = {6, 6, 6, 14}, .gap = 6, .align = LayoutAlign::Stretch},
                                  LayoutItem{SizeRule::fixed(240), SizeRule::fit()},
                                  surface(ThemeColor::Field, ThemeRadius::Control),
                                  Anchor{"GalleryLayoutBox"});
  const flecs::entity toolbar = spawn(box, LayoutContainer{.direction = LayoutDirection::Row, .gap = 4});
  for (const char* name : {"New", "Open", "Help"}) {
    const flecs::entity button = makeButton(toolbar, name, {.textSize = 13.0F, .padding = {8, 2, 8, 2}});
    if (std::string_view{name} == "Help") {
      button.ensure<LayoutItem>().pushToEnd = true;
    }
    button.observe<Click>([name](Click&) { report("layout %s", name); });
  }
  const flecs::entity tags = spawn(box,
                                   LayoutContainer{.direction = LayoutDirection::Row, .gap = 4, .wrap = true},
                                   LayoutTransition{.seconds = 0.4F});  // the grip's changes are there at once
  for (const char* name : {"red", "green", "blue", "cyan", "magenta", "yellow", "black", "white"}) {
    makeButton(tags, name, {.role = ThemeColor::Raised, .textSize = 12.0F, .padding = {6, 1, 6, 1}, .radius = ThemeRadius::Round})
        .set<Anchor>({std::string{"Tag-"} + name})
        .observe<Click>([name, tags](flecs::entity self, Click&) {
          report("tag %s", name);
          // The others make room for it; a click on the way hits what is seen there.
          afterEvents(tags.world(), [tags, tag = flecs::entity{tags.world(), self.id()}] {
            flecs::entity first;
            tags.children([&](flecs::entity c) { first = first.is_valid() || !c.has<Button>() ? first : c; });
            placeBefore(tag, first);
          });
        });
  }
  const flecs::entity bars = spawn(box, LayoutContainer{.direction = LayoutDirection::Row});
  for (const auto& [share, role] : {std::pair{25.0F, ThemeColor::Accent}, std::pair{50.0F, ThemeColor::Raised},
                                    std::pair{25.0F, ThemeColor::Accent}}) {
    spawn(bars, LayoutItem{SizeRule::percent(share), SizeRule::fixed(8)}, surface(role));
  }
  spawn(box, ResizeHandle{.min = {120.0F, 0.0F}, .max = {280.0F, 0.0F}})
      .observe<DragEnd>([box](DragEnd&) { report("layout box %.0f wide", box.get<LayoutRect>().size.x); });

  // The mouse pointer's shape over each (PointerCursor). The turned one has the resize shape
  // of the grip above, along the way it is turned.
  hint(p, "Hover: the pointer's shape. The last one is turned, and so is its shape.");
  const flecs::entity shapes = spawn(p, rowLayout(6),
                                     Anchor{"PointerShapes"});
  for (const auto& [name, shape, turn] :
       {std::tuple{"hand", PointerShape::Hand, 0.0F}, std::tuple{"cross", PointerShape::Crosshair, 0.0F},
        std::tuple{"move", PointerShape::Move, 0.0F}, std::tuple{"no", PointerShape::NotAllowed, 0.0F},
        std::tuple{"size", PointerShape::ResizeHorizontal, 0.785F}}) {
    const flecs::entity chip = makeButton(shapes, name, {.role = ThemeColor::Raised, .textSize = 12.0F, .padding = {6, 2, 6, 2}});
    chip.set<PointerCursor>({shape});
    chip.ensure<Transform2D>().rotation = turn;
    chip.observe<Click>([name](Click&) { report("pointer %s", name); });
  }
}

void openAbout(flecs::entity root);

// Text alignment, a field with a right-to-left part, an input method's field, lines that break without
// spaces and between Thai words, styled parts, small sizes, a font by path and a right-to-left label.
void textPage(flecs::entity tabs) {
  const flecs::entity p = page(tabs);
  std::vector<flecs::entity> directed;  // what the checkbox "RTL" below turns around
  for (const auto& [name, align] : {std::pair{"Start", TextAlign::Start}, std::pair{"Center", TextAlign::Center},
                                    std::pair{"End", TextAlign::End}}) {
    const flecs::entity box = spawn(p,
                                    LayoutContainer{.padding = {6, 3, 6, 3}},
                                    surface(ThemeColor::Field, ThemeRadius::Control));
    const flecs::entity label = makeLabel(box, name, kTextSize);
    label.set<LayoutItem>({SizeRule::grow(), SizeRule::fit()}).ensure<TextVisual>().align = align;
    directed.push_back(label);
  }
  spawn(p,
        LayoutItem{SizeRule::grow(), SizeRule::fit()},
        TextField{.text = "\u0E04\u0E19\u0E17\u0E38\u0E01\u0E04\u0E19\u0E21\u0E35\u0E2A\u0E34\u0E17\u0E18\u0E34",  // the first words of kThaiSentence
                  .textSize = kTextSize,
                  .placeholder = "a centered field",
                  .align = TextAlign::Center},
        Anchor{"TextCentered"})
      .observe<TextSubmitted>([](flecs::entity self) { report("centered \"%s\"", self.get<TextField>().text.c_str()); });
  // An isolate (U+2067 to U+2069) around a Hebrew title: its number and full stop stay with it, on its
  // left. The arrow keys pass the two invisible characters by; erasing the whole title takes them along.
  spawn(p,
        LayoutItem{SizeRule::grow(), SizeRule::fit()},
        TextField{.text = "\u2067\u05E9\u05DC\u05D5\u05DD 7.\u2069: 9 pages", .textSize = kTextSize},
        Anchor{"TextIsolated"})
      .observe<TextSubmitted>([](flecs::entity self) { report("isolated \"%s\"", self.get<TextField>().text.c_str()); });
  // Input methods: what is being composed is underlined at the caret, the clause being
  // converted (Japanese: the space key) with a thicker line; Enter there accepts it
  // and only the next one submits. (The placeholder says "Japanese, Korean, Chinese".)
  spawn(p,
        LayoutItem{SizeRule::grow(), SizeRule::fit()},
        TextField{.textSize = kTextSize,
                  .placeholder = "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E, \xED\x95\x9C\xEA\xB5\xAD\xEC\x96\xB4, \xE4\xB8\xAD\xE6\x96\x87 (input method)"})
      .observe<TextComposition>(reportComposition)
      .observe<TextSubmitted>([](flecs::entity self) { report("composed \"%s\"", self.get<TextField>().text.c_str()); });
  // Lines break between Chinese, Japanese and Korean characters too, but not before a full
  // stop, and at the soft hyphens of "internationalization": drag the grip.
  // ("Japanese is written without spaces. The Chinese one too. Korean as well.")
  const flecs::entity narrow = spawn(p,
                                     LayoutContainer{.padding = {6, 3, 14, 3}, .align = LayoutAlign::Stretch},
                                     LayoutItem{SizeRule::fixed(250), SizeRule::fit()},
                                     surface(ThemeColor::Field, ThemeRadius::Control),
                                     Anchor{"WrappedText"});
  makeLabel(narrow,
            "\u65E5\u672C\u8A9E\u306F\u7A7A\u767D\u306A\u3057\u3067\u66F8\u304F\u3002\u4E2D\u6587\u4E5F\u662F\u3002"
            "\uD55C\uAD6D\uC5B4\uB3C4. inter\u00ADnation\u00ADal\u00ADiza\u00ADtion",
            kTextSize)
      .ensure<TextVisual>()
      .wrap = true;
  // Thai has no spaces between words: lines break between those of a word list, and a double click or
  // Ctrl+Left selects or passes one in the centered field. The checkbox "Thai" takes the list away.
  const flecs::entity thai = makeLabel(narrow, kThaiSentence, kTextSize);
  thai.set<Anchor>({"ThaiText"}).ensure<TextVisual>().wrap = true;
  // Parts of one text with their own color, underline and font (TextSpan): they wrap with it.
  const std::string styled = "Parts of a text: colored, underlined, both at once, code() in another font.";
  const auto part = [&styled](std::string_view words, std::optional<ThemeColor> role, bool underline) {
    const auto begin = static_cast<std::uint32_t>(styled.find(words));
    return TextSpan{.begin = begin, .end = begin + static_cast<std::uint32_t>(words.size()), .role = role, .underline = underline};
  };
  const flecs::entity styledLabel = makeLabel(narrow, styled, kTextSize);
  compose(styledLabel, Anchor{"StyledText"}, Interactive{});
  directed.push_back(styledLabel);
  TextVisual& parts = styledLabel.ensure<TextVisual>();
  parts.wrap = true;
  parts.spans = {part("colored", ThemeColor::Accent, false), part("underlined", std::nullopt, true),
                 part("both at once", ThemeColor::Accent, true), part("code()", std::nullopt, false)};
  parts.spans.back().fontPath = kCodeFont;
  styledLabel.modified<TextVisual>();  // loads the font
  // A click tells the part it hit and marks it, on each line it is on.
  styledLabel.observe<Click>([styledLabel](Click& click) {
    const TextVisual& shown = styledLabel.get<TextVisual>();
    const std::optional<std::size_t> at = textOffsetAt(styledLabel, click.position);
    const auto hit = std::ranges::find_if(shown.spans, [at](const TextSpan& s) { return at && *at >= s.begin && *at < s.end; });
    styledLabel.children([](flecs::entity child) {
      if (child.has<BoxVisual>()) {  // the last marks; handlers are children too
        child.destruct();
      }
    });
    if (hit != shown.spans.end()) {
      for (const TextArea& area : textAreas(styledLabel, hit->begin, hit->end)) {
        spawn(styledLabel, floatingAt(area.min), BoxVisual{.size = area.size, .color = {0.95F, 0.75F, 0.2F, 0.3F}, .pivot = {0.0F, 0.0F}});
      }
    }
    report("text part \"%s\"", hit != shown.spans.end() ? shown.text.substr(hit->begin, hit->end - hit->begin).c_str() : "");
  });
  spawn(narrow, ResizeHandle{.min = {90.0F, 0.0F}, .max = {250.0F, 0.0F}})
      .observe<DragEnd>([narrow](DragEnd&) { report("wrapped text %.0f wide", narrow.get<LayoutRect>().size.x); });
  // Links inside a text: the first opens in the browser, the second is the program's own.
  // Tab goes from one to the next, Enter opens.
  const std::string sentence = "Links: a web page, the about box.";
  const auto link = [&sentence](std::string_view words, std::string url) {
    const auto begin = static_cast<std::uint32_t>(sentence.find(words));
    return linkSpan(begin, begin + static_cast<std::uint32_t>(words.size()), std::move(url));
  };
  const flecs::entity links = makeLabel(p, sentence, kTextSize);
  links.set<Anchor>({"TextLinks"}).ensure<TextVisual>().spans = {link("a web page", "https://example.com/"), link("the about box", "sandbox:about")};
  links.modified<TextVisual>();
  links.observe<LinkOpened>([links](LinkOpened& event) {
    report("link %s", event.url.c_str());
    if (event.url == "sandbox:about") {
      event.handled = true;
      flecs::entity top = links;
      while (top.parent().id() != 0) {
        top = top.parent();
      }
      openAbout(top);
    }
  });
  // Small sizes: fitted to the screen's pixel rows, most visible at 1x (PLUM_CONTENT_SCALE=1).
  const flecs::entity sizes = spawn(p, LayoutContainer{.direction = LayoutDirection::Row, .gap = 10}, Anchor{"TextSizes"});
  for (const int size : {10, 11, 12, 13, 14}) {
    makeLabel(sizes, std::to_string(size) + " px", static_cast<float>(size));
  }
  // The same family from its CFF (cubic) file, by path; and Hebrew from its own font: a
  // right-to-left line, so Start is the right edge.
  const flecs::entity fonts = spawn(p, LayoutContainer{.direction = LayoutDirection::Row, .gap = 8});
  const flecs::entity otf = makeLabel(fonts, ".otf", kTextSize);
  otf.ensure<TextVisual>().fontPath = "fonts/Inter-Regular.otf";
  otf.modified<TextVisual>();  // loads it
  const flecs::entity hebrew = makeLabel(fonts, "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D \xD7\xA2\xD7\x95\xD7\x9C\xD7\x9D", kTextSize);
  hebrew.set<LayoutItem>({SizeRule::grow(), SizeRule::fit()}).ensure<TextVisual>().fontPath = "fonts/NotoSansHebrew-Regular.ttf";
  hebrew.modified<TextVisual>();
  // Posted: fonts change between frames, not in the middle of one.
  spawn(fonts, Checkbox{.checked = true, .label = "Thai", .textSize = kTextSize}, Anchor{"ThaiWords"})
      .observe<Toggled>([](flecs::entity self, Toggled& toggled) {
        const flecs::world world = self.world().get_world();
        uiPoster(world).post([ecs = world.c_ptr(), on = toggled.on] {
          IFontCache& cache = *fontCache(flecs::world{ecs});
          on ? static_cast<void>(cache.loadWords(kThaiWords)) : cache.unloadWords();
          report("Thai words %s", on ? "loaded" : "unloaded");
        });
      });
  // The direction of paragraphs, given instead of taken from their letters: Start is the right edge
  // then, and full stops stand on the left.
  spawn(fonts, Checkbox{.label = "RTL", .textSize = kTextSize}, Anchor{"TextRightToLeft"})
      .observe<Toggled>([directed](Toggled& toggled) {
        for (const flecs::entity label : directed) {
          label.ensure<TextVisual>().direction = toggled.on ? TextDirection::RightToLeft : TextDirection::Auto;
        }
        report("text direction %s", toggled.on ? "right to left" : "by its letters");
      });
  // Where the links are once the page shows (for the browser test).
  tabs.observe<SelectionChanged>([p](flecs::entity self, SelectionChanged& changed) {
    if (self.get<Tabs>().labels[static_cast<std::size_t>(changed.index)] == "Text") {
      logAnchorsWhenLaidOut(p);
    }
  });
}

// A small modal: Escape, OK or a click outside close it.
void openAbout(flecs::entity root) {
  const flecs::entity dialog =
      makeWindow(root, {.position = {500.0F, 280.0F}, .width = SizeRule::fixed(260.0F), .border = true});
  dialog.set<Modal>({.closeOnEscape = true, .closeOnOutsideClick = true, .dim = 0.4F});
  makeLabel(dialog, "Gallery", 18.0F);
  hint(dialog, "Features the other windows do not show. Click outside, press Escape or OK to close.");
  const auto close = [](flecs::entity d) { afterEvents(d.world(), [d] { d.destruct(); }); };
  makeButton(dialog, "OK", {.role = ThemeColor::Accent}).observe<Click>([dialog, close](Click&) {
    report("about closed (ok)");
    close(dialog);
  });
  dialog.observe<CloseRequested>([close](flecs::entity self, CloseRequested& request) {
    report("about closed (%s)", request.reason == CloseReason::Escape ? "escape" : "outside click");
    close(self);
  });
}

// The lines updateAccessView() writes.
flecs::entity accessStatus;
flecs::entity accessFocus;

// Animations of fields, no callbacks: Move sets a new x that two markers follow, one with a
// Transition (eased), one with a Spring (overshoots a little); Tween runs a ball across and
// back with the easing chosen in the dropdown, Stops with rests on the way (Keyframes); the square spins at a constant Rate and a
// click pauses it. Arrivals and ends come as AnimationFinished. A panel grows and shrinks by a
// LayoutTransition.
void animationPage(flecs::entity tabs) {
  const flecs::entity p = page(tabs);
  constexpr float kMarker = 14.0F;
  // A track: markers inside are Floating (layout does not place them; animations move them).
  const auto track = [&](float height) {
    return spawn(p,
                 LayoutItem{SizeRule::grow(), SizeRule::fixed(height)},
                 surface(ThemeColor::Field, ThemeRadius::Control));
  };
  const auto marker = [&](flecs::entity parent, float y, ThemeColor role) {
    return spawn(parent,
                 floatingAt({2.0F, y}),
                 BoxVisual{.size = glm::vec2{kMarker}, .pivot = {0, 0}},
                 Themed{.box = role, .radius = ThemeRadius::Round});
  };
  // The far end of a track for a marker (its width once laid out).
  const auto farEnd = [](flecs::entity t) {
    return t.has<LayoutRect>() ? t.get<LayoutRect>().size.x - kMarker - 2.0F : 120.0F;
  };
  const AnimatedField position = field(&Transform2D::position);

  const flecs::entity moveRow = spawn(p, rowLayout());
  const flecs::entity move = makeButton(moveRow, "Move", {.textSize = 13.0F, .padding = {10, 3, 10, 3}})
                                 .set<Anchor>({"AnimationMove"});
  hint(moveRow, "Transition above, Spring below").ensure<LayoutItem>().width = SizeRule::grow();
  const flecs::entity follow = track(42);
  const flecs::entity eased = marker(follow, 4.0F, ThemeColor::Accent);
  const flecs::entity sprung = marker(follow, 24.0F, ThemeColor::Danger);
  animate(eased, Transition{.field = position, .seconds = 0.6F, .ease = ease::inOutCubic});
  animate(sprung, Spring{.field = position, .stiffness = 120.0F, .damping = 12.0F});
  eased.observe<AnimationFinished>([](AnimationFinished&) { report("animation transition arrived"); });
  sprung.observe<AnimationFinished>([](AnimationFinished&) { report("animation spring arrived"); });
  // The handler only sets the new positions; the animations make them move.
  move.observe<Click>([follow, eased, sprung, farEnd](Click&) {
    const bool right = eased.get<Transform2D>().position.x < 10.0F &&
                       animationTarget(eased, field(&Transform2D::position)).value_or(glm::vec4{0.0F}).x < 10.0F;
    const float x = right ? farEnd(follow) : 2.0F;
    eased.ensure<Transform2D>().position.x = x;
    sprung.ensure<Transform2D>().position.x = x;
    report("animation move %s", right ? "right" : "left");
  });

  const flecs::entity tweenRow = spawn(p, rowLayout());
  const flecs::entity run = makeButton(tweenRow, "Tween", {.textSize = 13.0F, .padding = {10, 3, 10, 3}});
  run.set<Anchor>({"AnimationTween"});
  const flecs::entity easing = spawn(
      tweenRow,
      Dropdown{.options = {"Linear", "Out cubic", "In-out cubic", "Out back", "CSS ease"}, .selected = 2, .textSize = 13.0F});
  const flecs::entity stops = makeButton(tweenRow, "Stops", {.textSize = 13.0F, .padding = {10, 3, 10, 3}});
  compose(stops, Anchor{"AnimationStops"}, Tooltip{"Keyframes: to the middle, a rest, to the end and back"});
  // A square spinning at a constant rate; a click pauses or resumes it.
  const flecs::entity holder = spawn(tweenRow,
                                     LayoutItem{SizeRule::fixed(22), SizeRule::fixed(22)},
                                     Interactive{},
                                     Tooltip{.text = "Rate: turns at a constant speed; click to pause"},
                                     Anchor{"AnimationSpinner"});
  const flecs::entity square = spawn(holder,
                                     floatingAt({11, 11}),
                                     BoxVisual{.size = {14, 14}},
                                     Themed{.box = ThemeColor::Accent, .radius = ThemeRadius::Control});
  animate(square, spin(3.0F));
  pauseMotion(square, !demoMotion());
  holder.observe<Click>([square](Click&) {
    const bool paused = !square.get<DemoMotion>().paused;
    pauseMotion(square, paused);
    report("animation spinner %s", paused ? "paused" : "running");
  });
  const flecs::entity lane = track(20);
  const flecs::entity ball = marker(lane, 3.0F, ThemeColor::Accent);
  const auto runs = std::make_shared<const char*>("");  // what moves the ball
  ball.observe<AnimationFinished>([runs](AnimationFinished&) { report("animation %s finished", *runs); });
  // Several values on the way; it starts from where the ball is.
  stops.observe<Click>([lane, ball, runs, farEnd](Click&) {
    const glm::vec2 end{farEnd(lane), 3.0F};
    const glm::vec2 middle{end.x * 0.5F, 3.0F};
    *runs = "keyframes";
    animate(ball, Keyframes{.field = field(&Transform2D::position),
                            .frames = {{.at = 0.25F, .value = middle},
                                       {.at = 0.45F, .value = middle},
                                       {.at = 0.7F, .value = end, .ease = ease::outBack},
                                       {.at = 1.0F, .value = glm::vec2{2.0F, 3.0F}}},
                            .seconds = 1.8F});
    report("animation keyframes");
  });
  run.observe<Click>([lane, ball, easing, runs, farEnd](Click&) {
    *runs = "tween";
    const std::array<Easing, 5> curves{ease::linear, ease::outCubic, ease::inOutCubic, ease::outBack,
                                       ease::cubicBezier(0.25F, 0.1F, 0.25F, 1.0F)};
    const int chosen = std::clamp(easing.get<Dropdown>().selected, 0, 4);
    // Across and back (yoyo), from the start each time.
    animate(ball, Tween{.field = field(&Transform2D::position), .to = glm::vec2{farEnd(lane), 3.0F},
                        .from = glm::vec2{2.0F, 3.0F}, .seconds = 0.8F,
                        .ease = curves[static_cast<std::size_t>(chosen)], .repeat = 1, .yoyo = true});
    report("animation tween %s", easing.get<Dropdown>().options[static_cast<std::size_t>(chosen)].c_str());
  });

  // Layout's own changes: a click opens the panel, which grows and uncovers its text, and the line
  // below makes room. The number at its right edge gets longer to the left.
  const flecs::entity fold = spawn(p,
                                   LayoutContainer{.gap = 6, .align = LayoutAlign::Stretch},
                                   LayoutTransition{.seconds = 0.4F});
  const flecs::entity panel = spawn(fold,
                                    LayoutContainer{.padding = {8, 3, 8, 3}, .align = LayoutAlign::Stretch},
                                    surface(ThemeColor::Raised, ThemeRadius::Control),
                                    Interactive{},
                                    Anchor{"AnimationPanel"});
  const flecs::entity head = spawn(panel, rowLayout(), LayoutTransition{.seconds = 0.4F});
  makeLabel(head, "Panel", 13.0F).set<LayoutItem>({.width = SizeRule::grow()});
  const flecs::entity number = makeLabel(head, "9", 13.0F);
  const flecs::entity details = spawn(panel, LayoutContainer{.padding = {0, 4, 0, 4}, .align = LayoutAlign::Stretch}, Hidden{});
  hint(details, "Its text is laid out at once and uncovered.");
  hint(fold, "Click the panel: it grows, and this makes room.");
  panel.observe<Click>([details, number](Click&) {
    const bool open = details.has<Hidden>();
    open ? details.remove<Hidden>() : details.add<Hidden>();
    number.ensure<TextVisual>().text = open ? "10000" : "9";
    report("animation panel %s", open ? "open" : "closed");
  });
}

// A list of 1000 rows of which only those in view exist, and a button that asks for its next page
// the way a screen reader does.
void readersList(flecs::entity parent) {
  const flecs::entity column = spawn(parent, LayoutContainer{.direction = LayoutDirection::Column, .gap = 6});
  const flecs::entity list = spawn(column,
                                   LayoutContainer{.direction = LayoutDirection::Column, .padding = {4, 4, 4, 4}, .align = LayoutAlign::Stretch},
                                   LayoutItem{SizeRule::fixed(130), SizeRule::fixed(84)},
                                   ScrollContainer{},
                                   surface(ThemeColor::Field, ThemeRadius::Control),
                                   ListView{},
                                   Accessible{.name = "Rows"},
                                   Anchor{"AccessList"});
  const State<std::vector<int>> numbers;
  numbers.mutate([](std::vector<int>& v) {
    for (int i = 1; i <= 1000; ++i) {
      v.push_back(i);
    }
  });
  bindList(list, numbers, [](int i) { return i; }, [](flecs::entity rows, const State<int>& number) {
    const flecs::entity row = spawn(rows, LayoutContainer{.padding = {6, 2, 6, 2}});
    makeLabel(row, "Row " + std::to_string(number.peek()), 13.0F);
    return row; });
  makeButton(column, "Next page, as readers ask", {.textSize = 13.0F, .padding = {8, 2, 8, 2}})
      .set<Anchor>({"AccessPage"})
      .observe<Click>([list](Click&) {
        const AccessActionRequest next{.action = AccessAction::ScrollDown, .target = list.id()};
        applyAccessActions(windowRootOf(list), {&next, 1});
        const ScrollState& scroll = list.get<ScrollState>();
        report("accessibility list to %.0f of %.0f", scroll.destination().y, scroll.maxOffset().y);
      });
}

// Screen readers: the page shows what the engine tells them (the same tree, built here for
// display); an entity described with Accessible, one left out, and a status line that is
// spoken when it changes.
void accessibilityPage(flecs::entity tabs) {
  const flecs::entity p = page(tabs);
  hint(p, "VoiceOver: Cmd+F5 (desktop and browser). Tab or click anywhere: the focused node is shown below.");
  accessStatus = makeLabel(p, "", kTextSize, ThemeColor::TextDim);
  accessFocus = makeLabel(p, "", kTextSize);
  accessFocus.ensure<TextVisual>().wrap = true;
  const flecs::entity row = spawn(p, rowLayout());
  // A picture the engine cannot describe by itself, and a decoration screen readers skip.
  spawn(row,
        BoxVisual{.size = {32, 32}},
        Themed{.box = ThemeColor::Accent, .radius = ThemeRadius::Control},
        Accessible{.role = AccessRole::Image, .name = "Accent color sample"});
  spawn(row, BoxVisual{.size = {32, 2}}, Themed{.box = ThemeColor::Border}, Accessible{.hidden = true});
  makeLabel(row, "an image (described) and a line (hidden)", 13.0F, ThemeColor::TextDim);
  // A live region: spoken when its text changes, wherever the focus is.
  const flecs::entity announce = spawn(p, rowLayout());
  const State<int> saved{0};
  makeButton(announce, "Save", {.textSize = 13.0F, .padding = {8, 2, 8, 2}})
      .set<Anchor>({"AccessSave"})
      .observe<Click>([saved](Click&) {
        saved.set(saved.peek() + 1);
        report("accessibility status \"Saved %d\"", saved.peek());
      });
  const flecs::entity status = makeLabel(announce, "", 13.0F, ThemeColor::TextDim);
  status.set<Accessible>({.live = AccessLive::Polite});
  bindText(status, [saved] {
    return saved.get() == 0 ? std::string{"Not saved (read out when it changes)"} : "Saved " + std::to_string(saved.get());
  });
  const flecs::entity reading = spawn(p, LayoutContainer{.direction = LayoutDirection::Row, .gap = 12});
  readersList(reading);
  // Read by character, word and line: the line above says where the caret stands.
  spawn(reading,
        TextField{.text = "Readers hear this by characters, words and lines.\nCafe\u0301 is four letters.",
                  .textSize = 14.0F,
                  .multiline = true,
                  .rows = 4},
        LayoutItem{SizeRule::grow(), SizeRule::fixed(84)}, Accessible{.name = "Text to read"},
        Anchor{"AccessText"});
}

// A to-do list kept in one State; the rows follow it by key (bindEach), so sorting moves
// the row entities (focus stays on the moved row) and deleting removes only that row; its focus goes to the
// next one.
struct TodoItem {
  int id{};
  std::string title;
  bool done{false};
  bool operator==(const TodoItem&) const = default;
};

void todoList(flecs::entity p) {
  const State<std::vector<TodoItem>> items{std::vector<TodoItem>{{1, "Milk"}, {2, "Bread"}, {3, "Apples"}}};
  const State<int> nextId{4};

  const flecs::entity bar = spawn(p, rowLayout(6));
  const flecs::entity field = spawn(bar,
                                    TextField{.textSize = 13.0F, .placeholder = "New item"},
                                    LayoutItem{SizeRule::grow(), SizeRule::fit()},
                                    Anchor{"ListField"});
  const auto add = [items, nextId, field] {
    const std::string title = field.get<TextField>().text;
    if (title.empty()) {
      return;
    }
    const int id = nextId.peek();
    nextId.set(id + 1);
    items.mutate([&](std::vector<TodoItem>& v) { v.push_back({id, title}); });
    field.ensure<TextField>().text = "";
    field.modified<TextField>();
    report("list added %s", title.c_str());
  };
  field.observe<TextSubmitted>([add] { add(); });
  makeButton(bar, "Add", {.textSize = 13.0F, .padding = {10, 3, 10, 3}}).observe<Click>([add](Click&) { add(); });
  makeButton(bar, "Sort", {.textSize = 13.0F, .padding = {10, 3, 10, 3}})
      .set<Anchor>({"ListSort"})
      .observe<Click>([items](Click&) {
        items.mutate([](std::vector<TodoItem>& v) {
          std::ranges::stable_sort(v, {}, [](const TodoItem& i) { return std::pair{i.done, i.title}; });
        });
        report("list sorted");
      });

  // What is typed is a State too, which a line below the field follows.
  const State<std::string> draft;
  bind(field, &TextField::text, draft);
  bindText(makeLabel(p, "", 13.0F), [draft, items] {
    return draft.get().empty() ? std::to_string(items.get().size()) + " items" : "Enter adds \"" + draft.get() + "\"";
  });

  const flecs::entity list = spawn(p,
                                   LayoutContainer{.direction = LayoutDirection::Column, .padding = {4, 4, 4, 4}, .gap = 2, .align = LayoutAlign::Stretch},
                                   LayoutItem{SizeRule::grow(), SizeRule::fixed(96)},
                                   ScrollContainer{},
                                   surface(ThemeColor::Field, ThemeRadius::Control),
                                   FocusMovesToNextRow{},  // Enter on one × after the other
                                   LayoutTransition{});    // sorted, added and removed rows move there
  bindEach(list, items, [](const TodoItem& i) { return i.id; }, [items](flecs::entity parent, const State<TodoItem>& item) {
    const flecs::entity row = spawn(parent, rowLayout(6));
    const flecs::entity check = spawn(row, Checkbox{.textSize = 13.0F}, LayoutItem{SizeRule::grow(), SizeRule::fit()});
    bindWith<Checkbox>(check, [item](Checkbox& c) {
      c.checked = item.get().done;
      c.label = item.get().title;
    });
    // The row writes its own item; the list gets the change.
    check.observe<Toggled>([item](Toggled& toggled) {
      item.mutate([&](TodoItem& i) { i.done = toggled.on; });
      report("list %s %s", item.peek().title.c_str(), toggled.on ? "done" : "to do");
    });
    makeButton(row, "×", {.role = ThemeColor::Surface, .textSize = 13.0F, .padding = {6, 0, 6, 0}})
        .observe<Click>([items, item](Click&) {
          const int id = item.peek().id;
          report("list removed %s", item.peek().title.c_str());
          // The row is deleted by the binding after the events: safe to do from its own button.
          items.mutate([id](std::vector<TodoItem>& v) { std::erase_if(v, [id](const TodoItem& i) { return i.id == id; }); });
        });
    return row; });
  const flecs::entity status = makeLabel(p, "", 13.0F, ThemeColor::TextDim);
  bindText(status, [items] {
    const auto done = std::ranges::count_if(items.get(), &TodoItem::done);
    return std::to_string(items.get().size()) + " items, " + std::to_string(done) + " done";
  });
}

// 10000 rows, of which only those in view exist (bindList), with the three kinds of
// selection: click, Ctrl/Cmd+click, Shift+click, the arrows, PageUp/PageDown, Home, End,
// Ctrl/Cmd+A; Enter or a double click opens an item.
void longList(flecs::entity p) {
  const State<std::vector<TodoItem>> items;
  items.mutate([](std::vector<TodoItem>& v) {
    for (int i = 1; i <= 10000; ++i) {
      v.push_back({i, "Item " + std::to_string(i)});
    }
  });
  const State<int> mode{2};
  const flecs::entity bar = spawn(p, rowLayout(6));
  const flecs::entity modes = spawn(bar,
                                    RadioGroup{.options = {"None", "Single", "Multiple"},
                                               .direction = LayoutDirection::Row,
                                               .textSize = 13.0F},
                                    LayoutItem{SizeRule::grow(), SizeRule::fit()},
                                    Anchor{"LongListModes"});
  bind(modes, &RadioGroup::selected, mode);
  const flecs::entity list = spawn(p,
                                   LayoutContainer{.direction = LayoutDirection::Column, .padding = {4, 4, 4, 4}, .align = LayoutAlign::Stretch},
                                   LayoutItem{SizeRule::grow(), SizeRule::fixed(96)},
                                   ScrollContainer{},
                                   surface(ThemeColor::Field, ThemeRadius::Control),
                                   ListView{.selection = {.mode = SelectionMode::Multiple}},
                                   Persist{.key = "gallery/long list", .selection = true},
                                   Tooltip{.text = "Type a number to go to the next item that starts with it. What is "
                                                   "chosen, and where the list is scrolled to, is there after a restart"},
                                   Anchor{"LongList"});
  bindWith<ListView>(list, [mode](ListView& view) {
    const auto wanted = static_cast<SelectionMode>(mode.get());
    if (view.selection.mode != wanted) {
      view.selection = {.mode = wanted};
      report("long list selection mode %d", mode.get());
    }
  });
  const auto makeRow = [](flecs::entity parent, const State<TodoItem>& item) {
    const flecs::entity row = spawn(parent, LayoutContainer{.padding = {6, 2, 6, 2}});
    bindText(makeLabel(row, "", 13.0F), [item] { return item.get().title; });
    return row;
  };
  bindList(list, items, [](const TodoItem& i) { return i.id; }, makeRow, [](const TodoItem& i) { return std::to_string(i.id); });
  list.observe<ListSelectionChanged>([](flecs::entity self, ListSelectionChanged& changed) {
    report("long list %zu selected, at %zu", self.get<ListView>().selection.keys.size(), changed.index + 1);
  });
  list.observe<ListActivated>([](ListActivated& opened) { report("long list opened %zu", opened.index + 1); });
  makeButton(bar, "To 5000", {.textSize = 13.0F, .padding = {8, 3, 8, 3}})
      .set<Anchor>({"LongListJump"})
      .observe<Click>([list](Click&) {
        scrollToItem(list, itemKey(5000));
        report("long list to 5000");
      });
}

struct LogEntry {
  int id{0};
  std::string source{};
  std::string text{};
  friend bool operator==(const LogEntry&, const LogEntry&) = default;
};

// 10000 entries of different lengths in a table. "Rows fit": the columns have their widths, texts wrap and
// rows are as high as they get (drag the line after "Source": they follow). "Columns fit": the program
// says how high each row is (warnings are higher), and columns are as wide as the longest text seen so far; they
// grow while scrolling, a double click on the line after one fits it to what is in view.
void logTable(flecs::entity p) {
  State<std::vector<LogEntry>> entries;
  entries.mutate([](std::vector<LogEntry>& v) {
    static constexpr const char* kSources[] = {"net", "disk", "scheduler", "ui"};
    static constexpr const char* kTexts[] = {"Done.", "Connected after two attempts; the first one timed out.",
                                             "Warning: nearly full. Old files are deleted first, then the user is asked.",
                                             "Nothing to do."};
    for (int i = 1; i <= 10000; ++i) {
      std::string text = kTexts[(i * 7) % 4];
      if (i % 11 == 0) {
        text += " Tried again " + std::to_string(i % 90) + " seconds later, with the same result as before.";
      }
      v.push_back({i, kSources[(i * 5) % 4], std::move(text)});
    }
  });
  const flecs::entity bar = spawn(p, rowLayout(6));
  const State<int> fits{0};
  const flecs::entity choice = spawn(bar,
                                     RadioGroup{.options = {"Rows fit", "Columns fit"}, .direction = LayoutDirection::Row, .textSize = 13.0F},
                                     LayoutItem{SizeRule::grow(), SizeRule::fit()},
                                     Anchor{"LogFits"});
  bind(choice, &RadioGroup::selected, fits);
  const flecs::entity table = spawn(p,
                                    TableView{.selection = {.mode = SelectionMode::Single}, .textSize = 13.0F},
                                    LayoutItem{SizeRule::grow(), SizeRule::fixed(120)},
                                    surface(ThemeColor::Field, ThemeRadius::Control),
                                    Anchor{"LogTable"});
  const auto fit = [table, entries](bool rows) {
    TableView& view = table.ensure<TableView>();
    view.fitRows = rows;
    view.widths.clear();
    view.columns = {{.title = "Source", .width = rows ? SizeRule::fixed(74) : SizeRule::fit()},
                    {.title = "Entry", .width = rows ? SizeRule::grow() : SizeRule::fit()}};
    table.modified<TableView>();
    if (rows) {
      bindTable(table, entries, &LogEntry::id, &LogEntry::source, &LogEntry::text);
    } else {
      const auto height = [](const LogEntry& e) { return e.text.starts_with("Warning") ? 36.0F : 22.0F; };
      bindTable(table, entries, &LogEntry::id, rowHeights(height), &LogEntry::source, &LogEntry::text);
    }
  };
  fit(true);
  choice.observe<SelectionChanged>([fit](SelectionChanged& changed) {
    fit(changed.index == 0);
    report("log %s fit", changed.index == 0 ? "rows" : "columns");
  });
  table.observe<ListSelectionChanged>([](flecs::entity self, ListSelectionChanged& changed) {
    const flecs::entity row = listRow(self, changed.key);
    report("log entry %zu, %.0f high", changed.index + 1, row.is_valid() ? static_cast<double>(row.get<LayoutRect>().size.y) : 0.0);
  });
  table.observe<TableColumnResized>([](TableColumnResized& resized) {
    report("log column %d %.0f wide", resized.column, static_cast<double>(resized.width));
  });
  makeButton(bar, "To 5000", {.textSize = 13.0F, .padding = {8, 3, 8, 3}})
      .set<Anchor>({"LogJump"})
      .observe<Click>([table](Click&) {
        scrollToItem(table, itemKey(5000));
        report("log to 5000");
      });
}

void listPage(flecs::entity tabs) {
  const flecs::entity p = page(tabs);
  const State<int> shown{0};
  const flecs::entity choice = spawn(p,
                                     RadioGroup{.options = {"To-do", "10000 rows", "Log"}, .direction = LayoutDirection::Row, .textSize = 13.0F},
                                     Anchor{"ListChoice"});
  bind(choice, &RadioGroup::selected, shown);
  choice.observe<SelectionChanged>([](SelectionChanged& changed) {
    static constexpr const char* kParts[] = {"to-do", "10000 rows", "log"};
    report("list page %s", kParts[changed.index]);
  });
  const std::array<void (*)(flecs::entity), 3> build{todoList, longList, logTable};
  for (int i = 0; i < 3; ++i) {
    const flecs::entity part = page(p);
    bindShown(part, [shown, i] { return shown.get() == i; });
    build.at(static_cast<std::size_t>(i))(part);
  }
}

}  // namespace

namespace {

// Where the caret of the text field `node` stands, as readers are told it; empty: no text field.
std::string caretAsRead(const AccessNode& node) {
  if (node.text == nullptr || !node.textSelection) {
    return {};
  }
  const AccessTextPosition& caret = node.textSelection->focus;
  const auto& runs = node.text->runs;
  const auto startsLine = [](const std::shared_ptr<const AccessTextRun>& run) { return run->startsLine; };
  const auto line = std::count_if(runs.begin(), runs.begin() + static_cast<std::ptrdiff_t>(caret.run) + 1, startsLine);
  const AccessTextRun& run = *runs[caret.run];
  std::string next = "end of the line";
  if (caret.character < run.lengths.size()) {
    const auto start = std::accumulate(run.lengths.begin(), run.lengths.begin() + static_cast<std::ptrdiff_t>(caret.character), std::size_t{0});
    next = "\"" + run.text.substr(start, run.lengths[caret.character]) + "\"";
    next = next == "\"\n\"" ? "line break" : next;
  }
  return "line " + std::to_string(line) + " of " + std::to_string(std::ranges::count_if(runs, startsLine)) + ", at " + next;
}

}  // namespace

void updateAccessView(flecs::entity root, const IAccessibility& access, float contentScale) {
  // Native: active once a screen reader connected; web: always (the page holds a copy).
  static bool connected = false;
  if (access.active() != connected) {
    connected = access.active();
    report("accessibility %s", connected ? "active" : "inactive");
  }
  if (!accessStatus.is_alive() || !accessFocus.is_alive()) {
    return;  // the page was closed
  }
  for (flecs::entity e = accessStatus; e.is_valid(); e = e.parent()) {
    if (e.has<Hidden>()) {
      return;  // not shown: nothing to build
    }
  }
  flecs::entity focused;
  root.world().query_builder().with<Focused>().build().each([&](flecs::entity e) { focused = e; });
  std::uint64_t focusNode = kAccessWindowNode;
  const std::vector<AccessNode> nodes = buildAccessTree(root, contentScale, focused, &focusNode);
  const auto node = std::ranges::find(nodes, focusNode, &AccessNode::id);
  accessStatus.ensure<TextVisual>().text = std::string{"Accessibility "} +
                                           (connected ? "active" : "inactive (no screen reader)") + " \u00b7 " +
                                           std::to_string(nodes.size()) + " nodes";
  accessFocus.ensure<TextVisual>().text =
      "Focus: " + (node != nodes.end() ? describeAccessNode(*node) : std::string{"-"});
  static std::string lastCaret;
  if (const std::string caret = node != nodes.end() ? caretAsRead(*node) : std::string{}; !caret.empty()) {
    accessFocus.ensure<TextVisual>().text += " \u00b7 " + caret;
    if (caret != lastCaret) {
      lastCaret = caret;
      report("accessibility caret %s", caret.c_str());
    }
  }
}

// Paths: drag the round handles and the B-spline through them follows (PathThrough). Look draws it as a
// stroke (tapered, with a color gradient, over its dashed control polygon), a chain of
// links (ChainVisual, every other link edge-on), a rope (an image bent along it) or dots
// (zero-length dashes with round caps); Move animates the dashes, links and rope along
// it. The zigzag is half transparent with the chosen join (each pixel covered once); the
// blob is a closed spline, filled and outlined. Curve, zigzag and blob take the pointer where
// they are drawn: it is a hand there, and a click is reported.
void pathsPage(flecs::entity tabs) {
  const flecs::entity p = page(tabs);
  const flecs::entity controls = spawn(p, rowLayout());
  const flecs::entity look = spawn(
      controls,
      Dropdown{.options = {"Stroke", "Chain", "Rope", "Dots"}, .selected = 0, .textSize = 13.0F},
      Anchor{"PathsLook"});
  const flecs::entity join = spawn(controls,
                                   Dropdown{.options = {"Miter", "Round", "Bevel"}, .selected = 0, .textSize = 13.0F},
                                   Anchor{"PathsJoin"});
  const flecs::entity move = spawn(controls, Checkbox{.label = "Move", .textSize = 13.0F}, Anchor{"PathsMove"});
  // A drawing among widgets takes the room of its path: a click makes it larger, and the row
  // makes room.
  const auto star = [](float size) {
    Path path;
    for (int i = 0; i < 10; ++i) {
      const float angle = static_cast<float>(i) * std::numbers::pi_v<float> / 5.0F;
      const float radius = size * (i % 2 == 0 ? 0.5F : 0.22F);
      const glm::vec2 point = glm::vec2{size * 0.5F} + (glm::vec2{std::sin(angle), -std::cos(angle)} * radius);
      i == 0 ? path.moveTo(point) : path.lineTo(point);
    }
    return path.close();
  };
  const flecs::entity starIcon = spawn(controls,
                                       PathVisual{.path = star(14.0F), .fill = themeOf(p.world())[ThemeColor::Accent]},
                                       Interactive{},
                                       PointerCursor{PointerShape::Hand},
                                       Anchor{"PathsStar"});
  starIcon.observe<Click>([star](flecs::entity self, Click&) {
    const bool large = self.get<PathVisual>().path.controlBounds().second.x < 18.0F;
    self.ensure<PathVisual>().path = star(large ? 22.0F : 14.0F);
    report("paths star %s", large ? "large" : "small");
  });
  const flecs::entity canvas = spawn(p,
                                     LayoutItem{SizeRule::grow(), SizeRule::fixed(150)},
                                     surface(ThemeColor::Field, ThemeRadius::Control),
                                     ClipsChildren{},
                                     Anchor{"PathsCanvas"});
  const auto layer = [&] { return spawn(canvas, Floating{}, Transform2D{}); };
  const flecs::entity polygon = layer();
  const flecs::entity curve = layer();
  const flecs::entity zigzag = layer();
  const flecs::entity blob = layer();

  const flecs::world world = p.world();
  const Theme& theme = themeOf(world);
  const glm::vec4 accent = theme[ThemeColor::Accent];
  const glm::vec4 danger = theme[ThemeColor::Danger];
  const glm::vec4 dim = theme[ThemeColor::TextDim];

  Path blobPath;
  blobPath.bspline(std::vector<glm::vec2>{{142, 92}, {185, 80}, {208, 115}, {175, 144}, {140, 130}}, 3, true);
  blob.set<PathVisual>({.path = blobPath, .fill = glm::vec4{glm::vec3{accent}, 0.35F},
                        .stroke = Stroke{.width = 2.0F, .color = accent}});

  const std::array<glm::vec2, 5> start{{{12, 120}, {34, 18}, {66, 132}, {96, 22}, {122, 112}}};
  std::vector<flecs::entity> handles;
  for (std::size_t i = 0; i < start.size(); ++i) {
    const flecs::entity handle = spawn(canvas,
                                       floatingAt(start[i]),
                                       BoxVisual{.size = {10, 10}},
                                       Themed{.box = ThemeColor::Accent, .radius = ThemeRadius::Round},
                                       DrawOrder{.z = 1},
                                       Draggable{.min = {4, 4}, .max = {128, 146}},
                                       Anchor{"PathsHandle" + std::to_string(i)});
    handle.observe<DragEnd>([i](DragEnd& end) { report("paths handle %zu at %.0f %.0f", i, end.position.x, end.position.y); });
    handles.push_back(handle);
  }

  // A text without layout is hit where its letters stand, turned as it is.
  const flecs::entity turned = spawn(canvas,
                                     Floating{},
                                     Transform2D{.position = {232, 132}, .rotation = -std::numbers::pi_v<float> / 2.0F},
                                     TextVisual{.text = "a turned text", .size = 13.0F},
                                     Themed{.text = ThemeColor::Text});

  for (const auto& [shape, name] : {std::pair{turned, "text"}, std::pair{curve, "curve"}, std::pair{zigzag, "zigzag"}, std::pair{blob, "blob"}}) {
    compose(shape, Interactive{}, PointerCursor{PointerShape::Hand});
    shape.observe<Click>([name](Click&) { report("paths clicked %s", name); });
  }

  // The control polygon and the spline run through the handles (PathThrough): they follow
  // them by themselves. Their builds also read the look and the Move offset, so a change of
  // those clears `last` to rebuild.
  const auto offset = std::make_shared<float>(0.0F);
  polygon.set<PathThrough>({.points = handles, .build = [offset, dim](std::span<const glm::vec2> points) {
                              Path control;
                              control.bspline(points, 1);
                              return PathVisual{.path = control, .stroke = Stroke{.width = 1.0F, .color = dim, .dashes = {4, 4},
                                                                                  .dashOffset = *offset * 0.5F}};
                            }});
  curve.set<PathThrough>({.points = handles, .build = [offset, look, accent, danger](std::span<const glm::vec2> points) {
                            Path spline;
                            spline.bspline(points, 3);
                            PathVisual visual{.path = spline};
                            const int chosen = look.get<Dropdown>().selected;
                            if (chosen == 0) {
                              visual.stroke = Stroke{.cap = LineCap::Round,
                                                     .colors = {{0.0F, accent}, {1.0F, danger}},
                                                     .widths = {{0.0F, 2.0F}, {0.5F, 10.0F}, {1.0F, 2.0F}}};
                            } else if (chosen == 3) {
                              visual.stroke = Stroke{.width = 6.0F, .color = accent, .cap = LineCap::Round, .dashes = {0, 10},
                                                     .dashOffset = -*offset};
                            }
                            return visual;
                          }});
  // The look's chain or rope along the curve, and the rebuild of both drawings.
  const auto restyle = [=] {
    const int chosen = look.get<Dropdown>().selected;
    curve.remove<ChainVisual>().remove<PathImageVisual>();
    if (chosen == 1) {
      curve.set<ChainVisual>({.imagePath = "images/chain-link.png", .alternatePath = "images/chain-link-edge.png",
                              .size = {16, 8}, .along = {.spacing = 11.0F, .offset = *offset, .chord = true}});
    } else if (chosen == 2) {
      curve.set<PathImageVisual>({.imagePath = "images/rope.png", .width = 10.0F, .offset = *offset});
    }
    polygon.ensure<PathThrough>().last.clear();
    curve.ensure<PathThrough>().last.clear();
  };
  const auto setJoin = [=] {
    Path zig;
    zig.moveTo({140, 14}).lineTo({158, 62}).lineTo({176, 20}).lineTo({206, 58});
    zigzag.set<PathVisual>({.path = zig,
                            .stroke = Stroke{.width = 12.0F, .color = glm::vec4{glm::vec3{danger}, 0.6F},
                                             .join = static_cast<LineJoin>(std::clamp(join.get<Dropdown>().selected, 0, 2))}});
  };
  setJoin();

  look.observe<SelectionChanged>([restyle](flecs::entity self, SelectionChanged& changed) {
    restyle();
    report("paths look %s", self.get<Dropdown>().options[static_cast<std::size_t>(changed.index)].c_str());
  });
  join.observe<SelectionChanged>([setJoin](flecs::entity self, SelectionChanged& changed) {
    setJoin();
    report("paths join %s", self.get<Dropdown>().options[static_cast<std::size_t>(changed.index)].c_str());
  });
  // Move: the offset runs while checked; the drawings take it when they are rebuilt.
  curve.set<Animated>({.update = [offset, restyle](flecs::entity, const AnimationTime& time) {
                         *offset += time.delta * 24.0F;
                         restyle();
                       },
                       .paused = true});
  move.observe<Toggled>([curve](Toggled& toggled) {
    curve.ensure<Animated>().paused = !toggled.on;
    report("paths move %s", toggled.on ? "on" : "off");
  });
}

// Snapping: boxes with sockets (SnapPoints) joined by curves whose ends snap onto the
// sockets. Drag an end near a socket and it jumps onto it; let go there and it stays on it,
// following the box when the box is dragged (one box is turned). An end is no child of its
// socket's box, so the boxes' clipping never cuts it. A socket takes one end; the one an
// end is about to snap to lights up. Boxes, ends and the plug stay inside the canvas
// (Draggable::confine), the turned box too. Each curve is a PathThrough its two ends, so it
// follows them however they move. The plug snaps by its dot (SnapAnchor on a descendant).
void snappingPage(flecs::entity tabs) {
  const flecs::entity p = page(tabs);
  hint(p, "Drag a curve's end onto a socket; drag a box and its curves follow.");
  const flecs::entity canvas = spawn(p,
                                     LayoutItem{SizeRule::grow(), SizeRule::fixed(150)},
                                     surface(ThemeColor::Field, ThemeRadius::Control),
                                     ClipsChildren{},
                                     Anchor{"SnapCanvas"});
  const flecs::world world = p.world();
  const glm::vec2 nodeSize{56, 30};
  const auto node = [&](const char* name, glm::vec2 at, float rotation) {
    const flecs::entity box = spawn(
        canvas,
        Floating{},
        Transform2D{.position = at, .rotation = rotation},
        LayoutContainer{.align = LayoutAlign::Center, .justify = LayoutJustify::Center},
        LayoutItem{SizeRule::fixed(nodeSize.x), SizeRule::fixed(nodeSize.y)},
        BoxVisual{},
        Themed{.box = ThemeColor::Raised, .interactive = true, .radius = ThemeRadius::Control},
        Draggable{.confine = true},  // inside the canvas, turned or not
        Anchor{std::string{"SnapNode"} + name});
    makeLabel(box, name, 13.0F);
    box.observe<DragEnd>([name](DragEnd& end) { report("snap node %s at %.0f %.0f", name, end.position.x, end.position.y); });
    return box;
  };
  const auto socket = [&](flecs::entity box, const std::string& name, float x) {
    const flecs::entity s = spawn(box,
                                  floatingAt({x, nodeSize.y * 0.5F}),
                                  BoxVisual{.size = {10, 10}},
                                  Themed{.box = ThemeColor::TextDim, .interactive = true, .radius = ThemeRadius::Round},
                                  SnapPoint{.accepts = "edge", .radius = 14.0F},
                                  Anchor{"SnapSocket" + name});
    s.observe<Snapped>([on = name](Snapped& snapped) { report("snap %s on %s", snapped.dragged.name().c_str(), on.c_str()); });
    s.observe<Unsnapped>([off = name](Unsnapped& left) { report("snap %s off %s", left.dragged.name().c_str(), off.c_str()); });
    return s;
  };
  const flecs::entity a = node("A", {14, 18}, 0.0F);
  const flecs::entity b = node("B", {108, 92}, 0.0F);
  const flecs::entity c = node("C", {136, 14}, 0.35F);  // turned: its sockets turn with it
  const flecs::entity aOut = socket(a, "A.out", nodeSize.x);
  const flecs::entity bIn = socket(b, "B.in", 0.0F);
  const flecs::entity bOut = socket(b, "B.out", nodeSize.x);
  socket(c, "C.in", 0.0F);
  socket(c, "C.out", nodeSize.x);

  const glm::vec4 accent = themeOf(world)[ThemeColor::Accent];
  int count = 0;
  const auto edge = [&](flecs::entity from, flecs::entity to, glm::vec2 fromAt, glm::vec2 toAt) {
    const flecs::entity curve = spawn(canvas, Floating{}, Transform2D{}, DrawOrder{.z = 1});
    const auto end = [&](const char* side, glm::vec2 at) {
      // Named, so the report says which end snapped.
      return spawn(canvas,
                   floatingAt(at),
                   BoxVisual{.size = {8, 8}},
                   Themed{.box = ThemeColor::Accent, .interactive = true, .radius = ThemeRadius::Round},
                   DrawOrder{.z = 2},
                   Draggable{.dropKind = "edge", .confine = true},
                   Anchor{"SnapEnd" + std::to_string(count) + side})
          .set_name(("edge" + std::to_string(count) + side).c_str());
    };
    const flecs::entity head = end("from", fromAt);
    const flecs::entity tail = end("to", toAt);
    ++count;
    // A curve through its two ends, leaving to the right and arriving from the left, as in
    // node editors.
    curve.set<PathThrough>({.points = {head, tail}, .build = [accent](std::span<const glm::vec2> ends) {
                              const float pull = std::max(24.0F, std::abs(ends[1].x - ends[0].x) * 0.5F);
                              Path path;
                              path.moveTo(ends[0]).cubicTo(ends[0] + glm::vec2{pull, 0}, ends[1] - glm::vec2{pull, 0}, ends[1]);
                              return PathVisual{.path = path,
                                                .stroke = Stroke{.width = 2.5F, .color = accent, .cap = LineCap::Round}};
                            }});
    // Ends that start on a socket: put there by the first frame.
    if (from.is_valid()) {
      head.add<SnappedTo>(from);
    }
    if (to.is_valid()) {
      tail.add<SnappedTo>(to);
    }
  };
  edge(aOut, bIn, {}, {});
  edge(bOut, flecs::entity{}, {}, {196, 132});
  // A plug: a laid-out row whose dot (not its centre) goes onto a socket: SnapAnchor names
  // the dot, a descendant, so the dot's laid-out place is what snaps.
  const flecs::entity plug =
      spawn(canvas,
            floatingAt({14, 112}),
            LayoutContainer{.direction = LayoutDirection::Row, .padding = {4, 3, 8, 3}, .gap = 5,
                            .align = LayoutAlign::Center},
            LayoutItem{},  // fits its content
            BoxVisual{},
            Themed{.box = ThemeColor::Surface, .interactive = true, .radius = ThemeRadius::Round},
            Draggable{.dropKind = "edge", .confine = true},
            Anchor{"SnapPlug"})
          .set_name("plug");
  const flecs::entity tip = spawn(plug,
                                  LayoutItem{SizeRule::fixed(8), SizeRule::fixed(8)},
                                  surface(ThemeColor::Accent, ThemeRadius::Round));
  makeLabel(plug, "plug", 12.0F, ThemeColor::TextDim);
  plug.set<SnapAnchor>({.local = {4, 4}, .entity = tip});  // the dot's centre
}

// Docking: a DockSpace whose stacks (tabs) sit in SplitPanes. Drag a divider (or focus it
// with Tab and use the arrow keys) to share the room; drag a tab off its bar onto another
// stack: near its edge it gets a stack of its own beside it, inside it joins it. The area
// it would take shows while dragging. Every request arrives at the dock, which agrees. The
// layout is kept across a restart.
void dockingPage(flecs::entity tabs) {
  const flecs::entity p = page(tabs);
  hint(p, "Drag a tab onto a pane's edge or into it; drag the lines between panes (double click: as they were).");
  // Its layout comes back after a restart (Persist): stacks, shares and selections.
  const flecs::entity dock = spawn(p, DockSpace{.group = "gallery-dock"}, LayoutItem{SizeRule::grow(), SizeRule::fixed(150)},
                                   Persist{"gallery/dock"}, Anchor{"GalleryDock"});
  const auto stack = [](flecs::entity parent, const std::vector<std::string>& labels) {
    const flecs::entity s = spawn(parent, Tabs{.labels = labels, .textSize = 12.0F, .detachable = true, .group = "gallery-dock"});
    for (const std::string& label : labels) {
      const flecs::entity body = spawn(s, LayoutContainer{.padding = {6, 4, 6, 4}}, LayoutItem{SizeRule::grow(), SizeRule::grow()},
                                       surface(ThemeColor::Field, ThemeRadius::Control), ClipsChildren{});
      makeLabel(body, label == "Files" ? "main.cpp\nREADME.md" : label + "…", 12.0F, ThemeColor::TextDim);
    }
    return s;
  };
  const auto reportShares = [](flecs::entity self, SplitResized&) {
    std::string shares;
    const SplitPane& split = self.get<SplitPane>();
    float total = 0.0F;
    for (const float r : split.ratios) {
      total += r;
    }
    for (const float r : split.ratios) {
      shares += (shares.empty() ? "" : " ") + std::to_string(static_cast<int>(std::lround(100.0F * r / total)));
    }
    report("panes %s %s", self.has<Anchor>() ? self.get<Anchor>().name.c_str() : "new", shares.c_str());
  };
  const flecs::entity outer = spawn(dock, SplitPane{.ratios = {2, 3}, .minPane = 50}, Anchor{"GalleryPanes"});
  outer.observe<SplitResized>(reportShares);
  stack(outer, {"Files", "Search"});
  const flecs::entity right = spawn(outer, SplitPane{.vertical = true, .minPane = 40});
  right.observe<SplitResized>(reportShares);
  stack(right, {"Editor"});
  stack(right, {"Output"});
  // The app decides: here it always agrees.
  dock.observe<TabDockRequested>([](TabDockRequested& request) {
    static constexpr const char* kSides[] = {"into", "left of", "right of", "above", "below"};
    const std::vector<std::string>& there = request.stack.get<Tabs>().labels;  // empty: the dock's last stack
    report("dock %s %s %s", request.tabs.get<Tabs>().labels[static_cast<std::size_t>(request.index)].c_str(),
           kSides[static_cast<int>(request.side)], there.empty() ? "the empty stack" : there.front().c_str());
    dockTab(request.tabs, request.index, request.stack, request.side);
  });
  dock.observe<TabMoveRequested>([](TabMoveRequested& request) { moveTab(request.tabs, request.index, request.to, request.at); });
  dock.observe<TabDetachRequested>(
      [](TabDetachRequested& request) { detachTab(request.tabs, request.index, request.screenPosition); });
  // Where the dock is once the page shows (for the browser test).
  tabs.observe<SelectionChanged>([p](flecs::entity self, SelectionChanged& changed) {
    if (self.get<Tabs>().labels[static_cast<std::size_t>(changed.index)] == "Docking") {
      logAnchorsWhenLaidOut(p);
    }
  });
}

namespace {

// How saving a template ended, for the report.
const char* saveResult(dev::SaveStatus status) {
  switch (status) {
    case dev::SaveStatus::Saved: return "saved";
    case dev::SaveStatus::Unchanged: return "unchanged";
    case dev::SaveStatus::Refused: return "not saved";
    case dev::SaveStatus::Failed: return "cannot be saved";
  }
  return "";
}

}  // namespace

// The parts the behavior "counter" needs from a template (templates/gallery_counter.plum).
struct CounterParts {
  PartRef less{"less"};
  PartRef value{"value"};
  PartRef more{"more"};
};

// Counters: the template says how they look, the behavior it names what they do. Break
// takes the name off the template's part "value": the behavior is detached from both and
// says what is missing, until the name is back. The third is a variant
// (templates/gallery_total_counter.plum) whose number is the part "total": an alias tells the
// behavior, so Break does not concern it.
void addCounters(flecs::entity p) {
  const flecs::world world = p.world();
  // The part "value", also under the name Break gives it.
  const auto valueOf = [](flecs::entity templ) {
    const flecs::entity value = part(templ, "value");
    return value.is_valid() ? value : part(templ, "renamed");
  };
  behavior<CounterParts>(world, "counter", [](flecs::entity, const CounterParts& parts) {
    const State<int> count{0};
    bindText(parts.value, [count] { return std::to_string(count.get()); });
    const auto step = [count](int by) {
      count.set(count.peek() + by);
      report("counter %d", count.peek());
    };
    parts.less->observe<Click>([step](Click&) { step(-1); });
    parts.more->observe<Click>([step](Click&) { step(1); });
  });
  hint(p, "Counters: the template names a behavior, code that finds the parts it needs. Break renames one; the variant beside it has an alias for it.");
  const flecs::entity row = spawn(p, rowLayout(6));
  const flecs::entity counter = findTemplate(world, "GalleryCounter");
  const flecs::entity first = instantiate(row, counter);
  instantiate(row, counter);
  makeButton(row, "Break", {.textSize = 13.0F, .padding = {8, 2, 8, 2}}).observe<Click>([first, counter, valueOf](Click&) {
    const flecs::entity value = valueOf(shownTemplate(counter));  // of the version in use
    const bool broken = value.get<Part>().name != "value";
    writeField<Part>(value, "name", broken ? "\"value\"" : "\"renamed\"");
    afterEvents(first.world(), [first] {
      flecs::world w = first.world();
      syncTemplates(w);
      updateBehaviors(w);  // both run by themselves in the frame; here for the report
      const BehaviorErrors* errors = first.try_get<BehaviorErrors>();
      report("counters %s", errors != nullptr ? errors->messages.front().c_str() : "work");
    });
  });
  instantiate(row, findTemplate(world, "GalleryTotalCounter"));
}

// Templates: cards that are instances of one template, from the template file
// templates/gallery_card.plum (compiled in, see main.cpp). The buttons change the template:
// its color role (Themed) and a badge entity reach every card; the second card keeps its own
// title (an override) until Revert, or until Apply gives that title to the template and so to
// the others. The warning card is made from a variant of the template
// (templates/gallery_warning_card.plum): it follows, too, but keeps its color, and has the title in
// a column of its own; Move puts that where the card has it, and back. The pair beside it is
// another template with two cards in it. Add makes another instance. Print writes the template as
// a file's text, Save into its file (with dev tools, where the source tree is).
void templatesPage(flecs::entity tabs) {
  const flecs::entity p = page(tabs);
  const flecs::world world = tabs.world();
  const flecs::entity card = findTemplate(world, "GalleryCard");
  const flecs::entity warning = findTemplate(world, "GalleryWarningCard");
  hint(p,
       "Cards made from one template: change the template and every card follows. The second keeps its own "
       "title (an override) until Revert, or Apply gives it to all; below, one from a variant (Move: its title as in the card, or not) and a template with two. Ornate shows the "
       "versions of the template group Parchment, as the theme of that name does.");
  const flecs::entity toolbar = spawn(p, LayoutContainer{.direction = LayoutDirection::Row, .gap = 4, .wrap = true});
  const flecs::entity cards = spawn(p, LayoutContainer{.direction = LayoutDirection::Row, .gap = 6, .wrap = true});
  for (int i = 0; i < 3; ++i) {
    instantiate(cards, card);
  }
  const flecs::entity variants = spawn(p, LayoutContainer{.direction = LayoutDirection::Row, .gap = 6, .wrap = true});
  const flecs::entity warned = instantiate(variants, warning);
  instantiate(variants, findTemplate(world, "GalleryCardPair"));  // a template with instances of the card in it
  std::vector<flecs::entity> made;
  cards.children([&](flecs::entity c) { made.push_back(c); });
  part(made[1], "title").ensure<TextVisual>().text = "Own";
  // The report counts the cards that look like the template (its color role, its badge or
  // none), once the change has reached them.
  const auto reportFollowing = [cards, card, warned](const std::string& change) {
    afterEvents(cards.world(), [cards, card, warned, what = change] {
      flecs::world w = cards.world();
      syncTemplates(w);
      const flecs::entity shown = shownTemplate(card);
      const bool badge = part(shown, "badge").is_valid();
      int following = 0;
      int count = 0;
      cards.children([&](flecs::entity c) {
        ++count;
        following += c.get<Themed>().box == shown.get<Themed>().box && part(c, "badge").is_valid() == badge ? 1 : 0;
      });
      report("templates %s, %d of %d cards follow", what.c_str(), following, count);
      report("templates variant %s the badge, %s", part(warned, "badge").is_valid() == badge ? "follows" : "misses",
             warned.get<Themed>().box == ThemeColor::Danger ? "keeps its color" : "lost its color");
    });
  };
  const std::array roles{std::pair{ThemeColor::Raised, "Raised"}, std::pair{ThemeColor::Accent, "Accent"},
                         std::pair{ThemeColor::Field, "Field"}};
  const flecs::entity color = makeButton(toolbar, "Color", {.textSize = 13.0F, .padding = {8, 2, 8, 2}});
  color.set<Anchor>({"TemplatesColor"});
  color.observe<Click>([card, roles, reportFollowing](Click&) {
    // The template's color role, written as the Inspector writes fields (writeField marks
    // the template changed; code that sets components itself calls templateChanged). The
    // version that is shown: the cards are its instances.
    const flecs::entity shown = shownTemplate(card);
    const std::optional<ThemeColor> now = shown.get<Themed>().box;
    const auto at = std::ranges::find(roles, now, [](const auto& r) { return std::optional{r.first}; });
    const auto& next = roles[at == roles.end() ? 0 : static_cast<std::size_t>(at - roles.begin() + 1) % roles.size()];
    writeField<Themed>(shown, "box", std::string{"[\""} + next.second + "\"]");
    reportFollowing(std::string{"color "} + next.second);
  });
  makeButton(toolbar, "Badge", {.textSize = 13.0F, .padding = {8, 2, 8, 2}})
      .observe<Click>([card, reportFollowing](Click&) {
        // A change of the template's structure: added to (or removed from) every card.
        const flecs::entity shown = shownTemplate(card);
        if (const flecs::entity badge = part(shown, "badge"); badge.is_valid()) {
          badge.destruct();
          reportFollowing("badge off");
        } else {
          spawn(shown, LayoutItem{SizeRule::fixed(8), SizeRule::fixed(8)}, surface(ThemeColor::Accent, ThemeRadius::Round),
                Part{"badge"});
          reportFollowing("badge on");
        }
        templateChanged(shown);
      });
  makeButton(toolbar, "Add", {.textSize = 13.0F, .padding = {8, 2, 8, 2}})
      .observe<Click>([cards, card, reportFollowing](Click&) {
        instantiate(cards, card);
        reportFollowing("added");
      });
  makeButton(toolbar, "Revert", {.textSize = 13.0F, .padding = {8, 2, 8, 2}})
      .observe<Click>([cards](Click&) {
        cards.children([](flecs::entity c) {
          if (const flecs::entity title = part(c, "title"); isOverridden<TextVisual>(title, "text")) {
            revertOverride<TextVisual>(title, "text");
            report("templates reverted %s", title.get<TextVisual>().text.c_str());
          }
        });
      });
  makeButton(toolbar, "Apply", {.textSize = 13.0F, .padding = {8, 2, 8, 2}})
      .observe<Click>([cards, card](Click&) {
        // Outside the click: the other cards follow at once (applyChange brings them up to date).
        afterEvents(cards.world(), [cards, card] {
          std::vector<flecs::entity> all;
          cards.children([&](flecs::entity c) { all.push_back(c); });
          for (const flecs::entity c : all) {
            for (const TemplateChange& change : changesOf(c)) {
              if (change.kind == TemplateChange::Kind::Field && change.field == "text" && applyChange(change)) {
                const std::string title = part(shownTemplate(card), "title").get<TextVisual>().text;
                const auto same = std::ranges::count_if(
                    all, [&](flecs::entity e) { return part(e, "title").get<TextVisual>().text == title; });
                report("templates applied %s, on %d of %d cards", title.c_str(), static_cast<int>(same),
                       static_cast<int>(all.size()));
                return;
              }
            }
          }
          report("templates nothing to apply");
        });
      });
  makeButton(toolbar, "Print", {.textSize = 13.0F, .padding = {8, 2, 8, 2}}).observe<Click>([card](Click&) {
    // The template with its changes as a file's text; `lost` would list what it cannot hold.
    const TemplateText file = writeTemplate(shownTemplate(card));
    std::printf("%s", file.text.c_str());
    report("templates printed %d lines, %d things lost",
           static_cast<int>(std::ranges::count(file.text, '\n')), static_cast<int>(file.lost.size()));
  });
  makeButton(toolbar, "Save", {.textSize = 13.0F, .padding = {8, 2, 8, 2}}).observe<Click>([card](Click&) {
    // Outside the click: saving brings other templates up to date first.
    afterEvents(card.world(), [card] {
      const dev::TemplateSave save = dev::saveTemplate(shownTemplate(card));
      report("templates %s %s%s", save.file.empty() ? "file" : save.file.c_str(), saveResult(save.status),
             save.reasons.empty() ? "" : (": " + save.reasons.front()).c_str());
      for (const std::string& comment : save.commentsLeft) {
        report("templates left a comment beside what was removed: %s", comment.c_str());
      }
    });
  });
  // A template group: another version of the cards and counters, built differently. The
  // theme "Parchment" enables the same group; here the program does.
  makeButton(toolbar, "Ornate", {.textSize = 13.0F, .padding = {8, 2, 8, 2}}).observe<Click>([cards, card](Click&) {
    const flecs::entity group = findTemplateGroup(cards.world(), "Parchment");
    const bool enable = !isTemplateGroupEnabled(group);
    enableTemplateGroup(group, enable);
    afterEvents(cards.world(), [cards, card, enable] {
      flecs::world w = cards.world();
      syncTemplates(w);
      int ornate = 0;
      std::string titles;
      cards.children([&](flecs::entity c) {
        ornate += part(c, "seal").is_valid() ? 1 : 0;
        titles += (titles.empty() ? "" : ",") + part(c, "title").get<TextVisual>().text;
      });
      report("templates group %s, %d ornate cards, titles %s", shownTemplate(card) != card ? "on" : "off",
             ornate, titles.c_str());
      if (!enable && ornate > 0) {
        report("templates group stays: the theme enables it, too");
      }
    });
  });
  // A part the variant has from its base, elsewhere than there.
  makeButton(toolbar, "Move", {.textSize = 13.0F, .padding = {8, 2, 8, 2}}).observe<Click>([warning, warned](Click&) {
    const flecs::entity title = part(warning, "title");
    if (title.parent() == part(warning, "lines")) {
      restorePlace(title);  // follows the card again
    } else {
      placeBefore(title, part(warning, "advice"));
    }
    afterEvents(warning.world(), [warning, warned] {
      flecs::world w = warning.world();
      syncTemplates(w);
      const auto moved = std::ranges::count(changesOf(warning), TemplateChange::Kind::EntityMoved, &TemplateChange::kind);
      report("templates variant has the title %s, %d moved", part(warned, "title").parent() == warned ? "as in the card" : "in its lines",
             static_cast<int>(moved));
    });
  });
  addCounters(p);
}

namespace {

// Elements drawn by shaders of the sandbox's own (shaders/*.sc, registered by scene.cpp). They
// use the time, so the page asks for frames while it is shown, and only then.
void materialsPage(flecs::entity tabs) {
  const flecs::entity p = page(tabs);
  hint(p, "Shaders of the sandbox's own. The slider fills the glass; click the picture.");
  const flecs::entity row = spawn(p, rowLayout());
  const auto cell = [](float width, float height) { return LayoutItem{SizeRule::fixed(width), SizeRule::fixed(height)}; };
  // A button like any other: the material fills its box, the label is its child.
  const flecs::entity button = spawn(row,
                                     LayoutContainer{.align = LayoutAlign::Center, .justify = LayoutJustify::Center},
                                     cell(76, 36),
                                     MaterialVisual{.material = "aurora", .p0 = {0.36F, 0.42F, 0.95F, 1}, .p1 = {0.9F, 0.35F, 0.55F, 1}},
                                     Themed{.radius = ThemeRadius::Control},
                                     Interactive{},
                                     Focusable{},
                                     Anchor{"MaterialButton"});
  spawn(button, TextVisual{.text = "Aurora", .size = kTextSize, .color = glm::vec4{1}});
  button.observe<Click>([](Click&) { report("material button"); });

  const flecs::entity glass = spawn(row,
                                    cell(64, 96),
                                    MaterialVisual{.material = "wave", .p0 = {0.4F, 3, 0, 0}, .p1 = {0.2F, 0.6F, 0.95F, 1}},
                                    surface(ThemeColor::Field, ThemeRadius::Window));
  const flecs::entity ripple = spawn(row,
                                     cell(96, 96),
                                     MaterialVisual{.material = "ripple", .p0 = {0.5F, 0.5F, 0.06F, 0}, .imagePath = "images/icon-128.png"},
                                     Themed{.radius = ThemeRadius::Window},
                                     Interactive{},
                                     Anchor{"MaterialRipple"});
  ripple.observe<Click>([](flecs::entity self, Click& click) {
    // Where it was clicked, in its own coordinates.
    const glm::vec2 local = toLocal(self, click.position).value_or(glm::vec2{0});
    const glm::vec2 from = local / seenSize(self).value_or(glm::vec2{1});
    MaterialVisual& material = self.ensure<MaterialVisual>();
    material.p0.x = from.x;
    material.p0.y = from.y;
    self.modified<MaterialVisual>();
    report("material ripple from %.2f %.2f", static_cast<double>(from.x), static_cast<double>(from.y));
  });

  spawn(p, Slider{.value = 40.0F, .min = 0.0F, .max = 100.0F, .step = 1.0F}, Anchor{"MaterialLevel"})
      .observe<ValueChanged>([glass](ValueChanged& changed) {
        glass.ensure<MaterialVisual>().p0.x = static_cast<float>(changed.value) / 100.0F;
        glass.modified<MaterialVisual>();
        report("material wave %.0f%% full", static_cast<double>(changed.value));
      });
}

// A read-only field: select with the mouse or Shift+arrows, copy with Ctrl+C; it fits its text.
// Below it one that can be typed into, whose keywords are colored again after every change.
std::vector<TextSpan> keywordSpans(const std::string& code) {
  std::vector<TextSpan> spans;
  for (const std::string_view word : {"int", "return", "const"}) {
    for (std::size_t at = code.find(word); at != std::string::npos; at = code.find(word, at + word.size())) {
      const auto letter = [&code](std::size_t i) { return i < code.size() && std::isalnum(static_cast<unsigned char>(code[i])) != 0; };
      if ((at == 0 || !letter(at - 1)) && !letter(at + word.size())) {
        spans.push_back({.begin = static_cast<std::uint32_t>(at), .end = static_cast<std::uint32_t>(at + word.size()), .role = ThemeColor::Accent});
      }
    }
  }
  return spans;
}

void codePage(flecs::entity tabs) {
  const flecs::entity p = page(tabs);
  const std::string code = "int twice(int x) {\n  return 2 * x;\n}";
  spawn(p,
        TextField{.text = code, .fontPath = kCodeFont, .textSize = kTextSize, .multiline = true, .readOnly = true, .spans = keywordSpans(code)},
        Anchor{"CodeToRead"},
        Accessible{.name = "Code to copy"});
  hint(p, "Read-only: select and copy. Below: keywords are colored as you type.");
  const std::string own = "const int n = 1;";
  spawn(p, TextField{.text = own, .fontPath = kCodeFont, .textSize = kTextSize, .multiline = true, .rows = 2, .spans = keywordSpans(own)}, Anchor{"CodeToEdit"})
      .observe<TextChanged>([](flecs::entity self) {
        TextField& field = self.ensure<TextField>();
        field.spans = keywordSpans(field.text);
        report("code with %d keywords", static_cast<int>(field.spans.size()));
      });
  // Where the fields are once the page shows (for the browser test).
  tabs.observe<SelectionChanged>([p](flecs::entity self, SelectionChanged& changed) {
    if (self.get<Tabs>().labels[static_cast<std::size_t>(changed.index)] == "Code") {
      logAnchorsWhenLaidOut(p);
    }
  });
}

// `reopenClosed`: with every page, also those closed before (in this run or an earlier one).
flecs::entity buildGalleryWindow(flecs::entity root, bool reopenClosed) {
  const flecs::entity window = makeWindow(root, {.position = {250.0F, 28.0F}, .width = SizeRule::fixed(380.0F),
                                                 .gap = 8, .layer = 3, .title = "Gallery"});
  const flecs::entity tabs =
      spawn(window,
            Tabs{.labels = {"Scrolling", "Drag & drop", "Shapes", "Text", "Windows", "Layout", "List",
                            "Screen reader", "Animation", "Paths", "Snapping", "Docking", "Templates", "Materials", "Code"},
                 // Smaller than the pages' text, so fifteen tabs fit above the Widgets window.
                 .textSize = 12.0F,
                 .vertical = true,
                 .closable = true,
                 .detachable = true,
                 .group = "gallery",
                 .rememberClosed = true},
            // One height for every page, so the window keeps its size when the tab changes.
            LayoutItem{SizeRule::grow(), SizeRule::fixed(200)},
            // The selected page and the tab order come back after a restart, closed pages do not.
            Persist{"gallery/tabs"},
            Anchor{"GalleryTabs"});
  if (reopenClosed) {
    tabs.set<ClosedTabs>({});  // counts instead of what was saved
  }
  // Closing (the x, a middle click or Delete) is the app's decision: here it always agrees.
  // Requests of pages torn off into windows of their own arrive here too (request.tabs).
  tabs.observe<TabCloseRequested>([](TabCloseRequested& request) {
    report("gallery closed %s", request.tabs.get<Tabs>().labels[static_cast<std::size_t>(request.index)].c_str());
    closeTab(request.tabs, request.index);
  });
  // Tear-off: a page dragged out of the bar gets an OS window of its own; dragged onto a
  // Gallery bar (this one, or a torn-off page's) it moves there. The app agrees here.
  tabs.observe<TabDetachRequested>([](TabDetachRequested& request) {
    report("gallery detached %s", request.tabs.get<Tabs>().labels[static_cast<std::size_t>(request.index)].c_str());
    detachTab(request.tabs, request.index, request.screenPosition);
  });
  tabs.observe<TabMoveRequested>([](TabMoveRequested& request) {
    report("gallery moved %s", request.tabs.get<Tabs>().labels[static_cast<std::size_t>(request.index)].c_str());
    moveTab(request.tabs, request.index, request.to, request.at);
  });
  tabs.observe<SelectionChanged>([](flecs::entity self, SelectionChanged& changed) {
    const std::string& name = self.get<Tabs>().labels[static_cast<std::size_t>(changed.index)];
    report("gallery %s", name.c_str());
    if (whenGalleryPageShows) {
      whenGalleryPageShows(name);
    }
  });
  scrollingPage(tabs);
  dragAndDropPage(tabs);
  shapesPage(tabs);
  textPage(tabs);
  windowsPage(tabs);
  layoutPage(tabs);
  listPage(tabs);
  accessibilityPage(tabs);
  animationPage(tabs);
  pathsPage(tabs);
  snappingPage(tabs);
  dockingPage(tabs);
  templatesPage(tabs);
  materialsPage(tabs);
  codePage(tabs);
  window.set<ContextMenu>({.items = {{.label = "Reopen closed pages"}, {.separator = true}, {.label = "About…"}},
                           .textSize = kTextSize})
      .observe<MenuChosen>([root, window](MenuChosen& chosen) {
        if (chosen.index == 0) {
          // A fresh gallery where this one was.
          report("gallery reopened closed pages");
          afterEvents(root.world(), [root, window] {
            const glm::vec2 at = window.get<Transform2D>().position;
            window.destruct();
            buildGalleryWindow(root, true).ensure<Transform2D>().position = at;
          });
        } else {
          afterEvents(root.world(), [root] { openAbout(root); });
        }
      });
  return remembered(window, "gallery");
}

}  // namespace

flecs::entity buildGallery(flecs::entity root) { return buildGalleryWindow(root, false); }

std::function<void(const std::string&)> whenGalleryPageShows;

void showGalleryPage(const flecs::world& world, const std::string& name) {
  flecs::entity gallery;
  world.each([&gallery](flecs::entity e, const Anchor& anchor, const Tabs&) {
    if (anchor.name == "GalleryTabs") {
      gallery = e;
    }
  });
  if (gallery.id() == 0) {
    return;
  }
  Tabs& tabs = gallery.ensure<Tabs>();
  const auto found = std::ranges::find(tabs.labels, name);
  if (found == tabs.labels.end()) {
    return;
  }
  tabs.selected = static_cast<int>(found - tabs.labels.begin());
  gallery.modified<Tabs>();
  report("gallery at %s", name.c_str());
}

}  // namespace sandbox
