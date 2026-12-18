// The Gallery window: what the other windows do not show, on vertical, closable tabs that
// can be torn off into windows of their own (drag a tab out of the bar) and dragged back.
// Scrolling: a horizontal strip (Shift+wheel, its bar, Tab) with tooltips that follow the
// pointer. Drag & drop: tasks moved between two lists and onto a trash target. Shapes:
// gradients, an outline, a pill, a shadow and rounded clipping (ClipsChildren). Text:
// alignment in labels and fields, a font by path, a right-to-left label. Windows: small
// windows nested in a workspace (nested stacking contexts). Layout: a resizable box with
// tags that wrap into lines, percentage widths and a button pushed to the end. Screen
// reader: what VoiceOver sees (the focused node), a described image and a hidden decoration.
// List: a to-do list whose rows follow a State<std::vector<Item>> by key (bindEach): add,
// check off, delete and sort; kept rows keep their focus. Animation: markers following a
// new value (Transition, Spring), a tween with a chosen easing, a spinner. Paths: a
// B-spline through draggable handles drawn as a tapered gradient stroke, a chain, a rope or
// dots; a translucent zigzag with the chosen join; a filled closed spline. Snapping: boxes
// with sockets joined by curves whose ends snap onto the sockets. Right click the
// window: reopen closed pages, or an About dialog (dims the screen) that an outside click
// closes; focus goes back to where it was.
#include "sandbox.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/after_events.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"

namespace sandbox {

namespace {

constexpr float kTextSize = 14.0F;

flecs::entity page(flecs::entity tabs) {
  return child(tabs)
      .set<LayoutContainer>({.direction = LayoutDirection::Column, .gap = 8, .align = LayoutAlign::Stretch})
      .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()});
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
  hint(p, "Shift+wheel, drag the bar or Tab through the cards; hover a card.");
  const flecs::entity strip = child(p)
                                  .set<LayoutContainer>({.direction = LayoutDirection::Row, .padding = {4, 4, 4, 14},
                                                         .gap = 6, .align = LayoutAlign::Center})
                                  .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()})
                                  .set<ScrollContainer>({.vertical = false, .horizontal = true})
                                  .set<BoxVisual>({})
                                  .set<Themed>({.box = ThemeColor::Field, .radius = ThemeRadius::Control})
                                  .set<Anchor>({"GalleryStrip"});
  for (int i = 1; i <= 12; ++i) {
    const std::string name = std::to_string(i);
    makeButton(strip, name, {.role = i % 2 == 0 ? ThemeColor::Raised : ThemeColor::Surface, .textSize = 18.0F})
        .set<LayoutItem>({SizeRule::fixed(52), SizeRule::fixed(52)})
        .set<Tooltip>({.text = "Card " + name + " follows the pointer", .delay = 0.3F, .followPointer = true})
        .observe<Click>([name](Click&) { report("card %s", name.c_str()); });
  }
}

// Two lists of tasks: drag a task onto the other list to move it, onto the trash to delete
// it; dropped anywhere else it returns.
void dragAndDropPage(flecs::entity tabs) {
  const flecs::entity p = page(tabs);
  hint(p, "Drag tasks between the lists, or onto the trash.");
  const flecs::entity columns = child(p).set<LayoutContainer>({.direction = LayoutDirection::Row, .gap = 8});
  const auto list = [&](const char* title) {
    const flecs::entity column = child(columns)
                                     .set<LayoutContainer>({.direction = LayoutDirection::Column, .padding = {6, 6, 6, 6},
                                                            .gap = 4, .align = LayoutAlign::Stretch})
                                     .set<LayoutItem>({SizeRule::grow(), SizeRule::fixed(110)})
                                     .set<BoxVisual>({})
                                     // The drop target's highlight while a task is over it.
                                     .set<Themed>({.box = ThemeColor::Field, .interactive = true, .radius = ThemeRadius::Control})
                                     .set<DropTarget>({.accepts = "task"});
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
    makeButton(todo, task, {.textSize = 13.0F, .padding = {8, 3, 8, 3}})
        .set<Draggable>({.dropKind = "task", .returnUnlessDropped = true});
  }
  const flecs::entity trash = child(p)
                                  .set<LayoutContainer>({.padding = {8, 6, 8, 6}, .justify = LayoutJustify::Center})
                                  .set<BoxVisual>({})
                                  .set<Themed>({.box = ThemeColor::Danger, .interactive = true, .radius = ThemeRadius::Control})
                                  .set<DropTarget>({.accepts = "task"});
  makeLabel(trash, "Trash", 13.0F, ThemeColor::TextOnAccent);
  trash.observe<Drop>([](flecs::entity self, Drop& drop) {
    report("task %s deleted", drop.dragged.get<Button>().label.get<TextVisual>().text.c_str());
    afterEvents(self.world(), [task = drop.dragged] { task.destruct(); });
  });
}

// Visuals beyond plain boxes, all from the theme or fixed colors.
void shapesPage(flecs::entity tabs) {
  const flecs::entity p = page(tabs);
  const flecs::entity row = child(p).set<LayoutContainer>({.direction = LayoutDirection::Row, .gap = 8,
                                                           .align = LayoutAlign::Center});
  const auto shape = [&](float width, float height) {
    return child(row).set<LayoutItem>({SizeRule::fixed(width), SizeRule::fixed(height)});
  };
  // Gradients, across and down.
  shape(36, 36).set<GradientVisual>({.from = {0.95F, 0.45F, 0.35F, 1}, .to = {0.95F, 0.8F, 0.3F, 1}})
      .set<Themed>({.radius = ThemeRadius::Control});
  shape(36, 36).set<GradientVisual>({.from = {0.35F, 0.6F, 1, 1}, .to = {0.55F, 0.3F, 0.9F, 1}, .vertical = true})
      .set<Themed>({.radius = ThemeRadius::Control});
  // An outline only, a pill, and a box with a shadow.
  shape(36, 36).set<BorderVisual>({.width = 2}).set<Themed>({.border = ThemeColor::Accent, .radius = ThemeRadius::Control});
  shape(48, 22).set<BoxVisual>({}).set<Themed>({.box = ThemeColor::Accent, .radius = ThemeRadius::Round});
  shape(36, 36).set<BoxVisual>({}).set<ShadowVisual>({.offset = {0, 4}, .blur = 12})
      .set<Themed>({.box = ThemeColor::Raised, .radius = ThemeRadius::Control});
  // Rounded clipping: the icon is larger than the card and leaves it at the corners; the
  // card clips it to its rounded shape (ClipsChildren).
  const flecs::entity card = child(p)
                                 .set<LayoutItem>({SizeRule::grow(), SizeRule::fixed(64)})
                                 .set<BoxVisual>({})
                                 .set<Themed>({.box = ThemeColor::Raised, .radius = ThemeRadius::Window})
                                 .set<ClipsChildren>({});
  child(card).add<Floating>().set<Transform2D>({.position = {-24.0F, -30.0F}}).set<ImageVisual>(
      {.path = "images/icon-128.png", .size = {120, 120}, .pivot = {0, 0}});
  child(card).add<Floating>().set<Transform2D>({.position = {104.0F, 22.0F}})
      .set<TextVisual>({.text = "ClipsChildren", .size = 13.0F})
      .set<Themed>({.text = ThemeColor::TextDim});
}

// Two tab bars of one group: tabs dragged from one into the other stay there, also after
// a restart (Persist on both bars brings a moved tab back to the bar it was moved to).
void pairedBars(flecs::entity parent) {
  const flecs::entity row = child(parent).set<LayoutContainer>({.direction = LayoutDirection::Row, .gap = 8});
  const auto bar = [row](const char* key, std::vector<std::string> labels) {
    const flecs::entity tabs = child(row)
                                   .set<Tabs>({.labels = labels, .size = 12.0F, .detachable = true, .group = "pair"})
                                   .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()})
                                   .set<Persist>({key});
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
  const flecs::entity workspace = child(p)
                                      .set<LayoutItem>({SizeRule::grow(), SizeRule::fixed(96)})
                                      .set<BoxVisual>({})
                                      .set<Themed>({.box = ThemeColor::Field, .radius = ThemeRadius::Control})
                                      .set<ClipsChildren>({})
                                      .set<Anchor>({"GalleryWorkspace"});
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
  hint(p, "Drag the grip: tags wrap into lines, bars keep their shares.");
  const flecs::entity box = child(p)
                                .set<LayoutContainer>({.padding = {6, 6, 6, 14}, .gap = 6, .align = LayoutAlign::Stretch})
                                .set<LayoutItem>({SizeRule::fixed(240), SizeRule::fit()})
                                .set<BoxVisual>({})
                                .set<Themed>({.box = ThemeColor::Field, .radius = ThemeRadius::Control})
                                .set<Anchor>({"GalleryLayoutBox"});
  const flecs::entity toolbar = child(box).set<LayoutContainer>({.direction = LayoutDirection::Row, .gap = 4});
  for (const char* name : {"New", "Open", "Help"}) {
    const flecs::entity button = makeButton(toolbar, name, {.textSize = 13.0F, .padding = {8, 2, 8, 2}});
    if (std::string_view{name} == "Help") {
      button.ensure<LayoutItem>().pushToEnd = true;
    }
    button.observe<Click>([name](Click&) { report("layout %s", name); });
  }
  const flecs::entity tags = child(box).set<LayoutContainer>({.direction = LayoutDirection::Row, .gap = 4,
                                                              .wrap = true});
  for (const char* name : {"red", "green", "blue", "cyan", "magenta", "yellow", "black", "white"}) {
    makeButton(tags, name, {.role = ThemeColor::Raised, .textSize = 12.0F, .padding = {6, 1, 6, 1},
                            .radius = ThemeRadius::Round})
        .observe<Click>([name](Click&) { report("tag %s", name); });
  }
  const flecs::entity bars = child(box).set<LayoutContainer>({.direction = LayoutDirection::Row});
  for (const auto& [share, role] : {std::pair{25.0F, ThemeColor::Accent}, std::pair{50.0F, ThemeColor::Raised},
                                    std::pair{25.0F, ThemeColor::Accent}}) {
    child(bars).set<LayoutItem>({SizeRule::percent(share), SizeRule::fixed(8)}).set<BoxVisual>({}).set<Themed>({.box = role});
  }
  child(box)
      .set<ResizeHandle>({.min = {120.0F, 0.0F}, .max = {280.0F, 0.0F}})
      .observe<DragEnd>([box](DragEnd&) { report("layout box %.0f wide", box.get<LayoutRect>().size.x); });
}

// Text alignment, a font by path and a right-to-left label.
void textPage(flecs::entity tabs) {
  const flecs::entity p = page(tabs);
  for (const auto& [name, align] : {std::pair{"Start", TextAlign::Start}, std::pair{"Center", TextAlign::Center},
                                    std::pair{"End", TextAlign::End}}) {
    const flecs::entity box = child(p)
                                  .set<LayoutContainer>({.padding = {6, 3, 6, 3}})
                                  .set<BoxVisual>({})
                                  .set<Themed>({.box = ThemeColor::Field, .radius = ThemeRadius::Control});
    makeLabel(box, name, kTextSize).set<LayoutItem>({SizeRule::grow(), SizeRule::fit()}).ensure<TextVisual>().align = align;
  }
  child(p)
      .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()})
      .set<TextField>({.size = kTextSize, .placeholder = "a centered field", .align = TextAlign::Center})
      .observe<TextSubmitted>([](flecs::entity self) { report("centered \"%s\"", self.get<TextField>().text().c_str()); });
  // The same family from its CFF (cubic) file, by path; and Hebrew from its own font: a
  // right-to-left line, so Start is the right edge.
  makeLabel(p, "Inter from its .otf file (fontPath)", kTextSize).ensure<TextVisual>().fontPath = "fonts/Inter-Regular.otf";
  TextVisual& hebrew = makeLabel(p, "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D \xD7\xA2\xD7\x95\xD7\x9C\xD7\x9D", kTextSize)
                           .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()})
                           .ensure<TextVisual>();
  hebrew.fontPath = "fonts/NotoSansHebrew-Regular.ttf";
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
// back with the easing chosen in the dropdown; the square spins at a constant Rate and a
// click pauses it. Arrivals and ends come as AnimationFinished.
void animationPage(flecs::entity tabs) {
  const flecs::entity p = page(tabs);
  constexpr float kMarker = 14.0F;
  // A track: markers inside are Floating (layout does not place them; animations move them).
  const auto track = [&](float height) {
    return child(p)
        .set<LayoutItem>({SizeRule::grow(), SizeRule::fixed(height)})
        .set<BoxVisual>({})
        .set<Themed>({.box = ThemeColor::Field, .radius = ThemeRadius::Control});
  };
  const auto marker = [&](flecs::entity parent, float y, ThemeColor role) {
    return child(parent)
        .add<Floating>()
        .set<Transform2D>({.position = {2.0F, y}})
        .set<BoxVisual>({.size = glm::vec2{kMarker}, .pivot = {0, 0}})
        .set<Themed>({.box = role, .radius = ThemeRadius::Round});
  };
  // The far end of a track for a marker (its width once laid out).
  const auto farEnd = [](flecs::entity t) {
    return t.has<LayoutRect>() ? t.get<LayoutRect>().size.x - kMarker - 2.0F : 120.0F;
  };
  const AnimatedField position = field(&Transform2D::position);

  const flecs::entity moveRow = child(p).set<LayoutContainer>(
      {.direction = LayoutDirection::Row, .gap = 8, .align = LayoutAlign::Center});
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

  const flecs::entity tweenRow = child(p).set<LayoutContainer>(
      {.direction = LayoutDirection::Row, .gap = 8, .align = LayoutAlign::Center});
  const flecs::entity run = makeButton(tweenRow, "Tween", {.textSize = 13.0F, .padding = {10, 3, 10, 3}});
  const flecs::entity easing = child(tweenRow).set<Dropdown>(
      {.options = {"Linear", "Out cubic", "In-out cubic", "Out back", "CSS ease"}, .selected = 2, .size = 13.0F});
  // A square spinning at a constant rate; a click pauses or resumes it.
  const flecs::entity holder = child(tweenRow)
                                   .set<LayoutItem>({SizeRule::fixed(22), SizeRule::fixed(22)})
                                   .add<Interactive>()
                                   .set<Tooltip>({.text = "Rate: turns at a constant speed; click to pause"});
  const flecs::entity square = child(holder).add<Floating>().set<Transform2D>({.position = {11, 11}})
      .set<BoxVisual>({.size = {14, 14}}).set<Themed>({.box = ThemeColor::Accent, .radius = ThemeRadius::Control});
  animate(square, spin(3.0F));
  holder.observe<Click>([square, paused = std::make_shared<bool>(false)](Click&) {
    *paused = !*paused;
    pauseAnimations(square, *paused);
    report("animation spinner %s", *paused ? "paused" : "running");
  });
  const flecs::entity lane = track(20);
  const flecs::entity ball = marker(lane, 3.0F, ThemeColor::Accent);
  ball.observe<AnimationFinished>([](AnimationFinished&) { report("animation tween finished"); });
  run.observe<Click>([lane, ball, easing, farEnd](Click&) {
    const std::array<Easing, 5> curves{ease::linear, ease::outCubic, ease::inOutCubic, ease::outBack,
                                       ease::cubicBezier(0.25F, 0.1F, 0.25F, 1.0F)};
    const int chosen = std::clamp(easing.get<Dropdown>().selected, 0, 4);
    // Across and back (yoyo), from the start each time.
    animate(ball, Tween{.field = field(&Transform2D::position), .to = glm::vec2{farEnd(lane), 3.0F},
                        .from = glm::vec2{2.0F, 3.0F}, .seconds = 0.8F,
                        .ease = curves[static_cast<std::size_t>(chosen)], .repeat = 1, .yoyo = true});
    report("animation tween %s", easing.get<Dropdown>().options[static_cast<std::size_t>(chosen)].c_str());
  });
}

// Screen readers: the page shows what the engine tells them (the same tree, built here for
// display); an entity described with Accessible and one left out.
void accessibilityPage(flecs::entity tabs) {
  const flecs::entity p = page(tabs);
  hint(p, "VoiceOver: Cmd+F5 (desktop and browser). Tab or click anywhere: the focused node is shown below.");
  accessStatus = makeLabel(p, "", kTextSize, ThemeColor::TextDim);
  accessFocus = makeLabel(p, "", kTextSize);
  accessFocus.ensure<TextVisual>().wrap = true;
  const flecs::entity row = child(p).set<LayoutContainer>({.direction = LayoutDirection::Row, .gap = 8,
                                                           .align = LayoutAlign::Center});
  // A picture the engine cannot describe by itself, and a decoration screen readers skip.
  child(row)
      .set<BoxVisual>({.size = {32, 32}})
      .set<Themed>({.box = ThemeColor::Accent, .radius = ThemeRadius::Control})
      .set<Accessible>({.role = AccessRole::Image, .name = "Accent color sample"});
  child(row).set<BoxVisual>({.size = {32, 2}}).set<Themed>({.box = ThemeColor::Border})
      .set<Accessible>({.hidden = true});
  makeLabel(row, "an image (described) and a line (hidden)", 13.0F, ThemeColor::TextDim);
}

// A to-do list kept in one State; the rows follow it by key (bindEach), so sorting moves
// the row entities (focus stays on the moved row) and deleting removes only that row.
struct TodoItem {
  int id{};
  std::string title;
  bool done{false};
  bool operator==(const TodoItem&) const = default;
};

void listPage(flecs::entity tabs) {
  const flecs::entity p = page(tabs);
  hint(p, "Type and press Enter; check items off, delete them, sort.");
  const State<std::vector<TodoItem>> items{std::vector<TodoItem>{{1, "Milk"}, {2, "Bread"}, {3, "Apples"}}};
  const State<int> nextId{4};

  const flecs::entity bar = child(p).set<LayoutContainer>({.direction = LayoutDirection::Row, .gap = 6,
                                                           .align = LayoutAlign::Center});
  const flecs::entity field = child(bar)
                                  .set<TextField>({.size = 13.0F, .placeholder = "New item"})
                                  .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()})
                                  .set<Anchor>({"ListField"});
  const auto add = [items, nextId, field] {
    const std::string title = field.get<TextField>().text();
    if (title.empty()) {
      return;
    }
    const int id = nextId.peek();
    nextId.set(id + 1);
    items.mutate([&](std::vector<TodoItem>& v) { v.push_back({id, title}); });
    field.ensure<TextField>().editor.setText("");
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

  const flecs::entity list = child(p)
                                 .set<LayoutContainer>({.direction = LayoutDirection::Column, .padding = {4, 4, 4, 4},
                                                        .gap = 2, .align = LayoutAlign::Stretch})
                                 .set<LayoutItem>({SizeRule::grow(), SizeRule::fixed(96)})
                                 .set<ScrollContainer>({})
                                 .set<BoxVisual>({})
                                 .set<Themed>({.box = ThemeColor::Field, .radius = ThemeRadius::Control});
  bindEach(list, items, [](const TodoItem& i) { return i.id; }, [items](flecs::entity parent, State<TodoItem> item) {
    const flecs::entity row = child(parent).set<LayoutContainer>({.direction = LayoutDirection::Row, .gap = 6,
                                                                  .align = LayoutAlign::Center});
    const flecs::entity check = child(row).set<Checkbox>({.size = 13.0F})
                                    .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()});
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
    return row;
  });
  const flecs::entity status = makeLabel(p, "", 13.0F, ThemeColor::TextDim);
  bindText(status, [items] {
    const auto done = std::ranges::count_if(items.get(), &TodoItem::done);
    return std::to_string(items.get().size()) + " items, " + std::to_string(done) + " done";
  });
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
}

// Paths: drag the round handles and the B-spline through them follows (PathThrough). Look draws it as a
// stroke (tapered, with a color gradient, over its dashed control polygon), a chain of
// links (ChainVisual, every other link edge-on), a rope (an image bent along it) or dots
// (zero-length dashes with round caps); Move animates the dashes, links and rope along
// it. The zigzag is half transparent with the chosen join (each pixel covered once); the
// blob is a closed spline, filled and outlined.
void pathsPage(flecs::entity tabs) {
  const flecs::entity p = page(tabs);
  const flecs::entity controls =
      child(p).set<LayoutContainer>({.direction = LayoutDirection::Row, .gap = 8, .align = LayoutAlign::Center});
  const flecs::entity look = child(controls)
                                 .set<Dropdown>({.options = {"Stroke", "Chain", "Rope", "Dots"}, .selected = 0, .size = 13.0F})
                                 .set<Anchor>({"PathsLook"});
  const flecs::entity join = child(controls)
                                 .set<Dropdown>({.options = {"Miter", "Round", "Bevel"}, .selected = 0, .size = 13.0F})
                                 .set<Anchor>({"PathsJoin"});
  const flecs::entity move = child(controls).set<Checkbox>({.label = "Move", .size = 13.0F}).set<Anchor>({"PathsMove"});
  const flecs::entity canvas = child(p)
                                   .set<LayoutItem>({SizeRule::grow(), SizeRule::fixed(150)})
                                   .set<BoxVisual>({})
                                   .set<Themed>({.box = ThemeColor::Field, .radius = ThemeRadius::Control})
                                   .set<ClipsChildren>({})
                                   .set<Anchor>({"PathsCanvas"});
  const auto layer = [&] { return child(canvas).add<Floating>().set<Transform2D>({}); };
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
    const flecs::entity handle = child(canvas)
                                     .add<Floating>()
                                     .set<Transform2D>({.position = start[i]})
                                     .set<BoxVisual>({.size = {10, 10}})
                                     .set<Themed>({.box = ThemeColor::Accent, .radius = ThemeRadius::Round})
                                     .set<DrawOrder>({.z = 1})
                                     .set<Draggable>({.min = {4, 4}, .max = {128, 146}})
                                     .set<Anchor>({"PathsHandle" + std::to_string(i)});
    handle.observe<DragEnd>([i](DragEnd& end) { report("paths handle %zu at %.0f %.0f", i, end.position.x, end.position.y); });
    handles.push_back(handle);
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
  const flecs::entity canvas = child(p)
                                   .set<LayoutItem>({SizeRule::grow(), SizeRule::fixed(150)})
                                   .set<BoxVisual>({})
                                   .set<Themed>({.box = ThemeColor::Field, .radius = ThemeRadius::Control})
                                   .set<ClipsChildren>({})
                                   .set<Anchor>({"SnapCanvas"});
  flecs::world world = p.world();
  const glm::vec2 nodeSize{56, 30};
  const auto node = [&](const char* name, glm::vec2 at, float rotation) {
    const flecs::entity box = child(canvas)
                                  .add<Floating>()
                                  .set<Transform2D>({.position = at, .rotation = rotation})
                                  .set<LayoutContainer>({.align = LayoutAlign::Center, .justify = LayoutJustify::Center})
                                  .set<LayoutItem>({SizeRule::fixed(nodeSize.x), SizeRule::fixed(nodeSize.y)})
                                  .set<BoxVisual>({})
                                  .set<Themed>({.box = ThemeColor::Raised, .interactive = true, .radius = ThemeRadius::Control})
                                  .set<Draggable>({.confine = true})  // inside the canvas, turned or not
                                  .set<Anchor>({std::string{"SnapNode"} + name});
    makeLabel(box, name, 13.0F);
    box.observe<DragEnd>([name](DragEnd& end) { report("snap node %s at %.0f %.0f", name, end.position.x, end.position.y); });
    return box;
  };
  const auto socket = [&](flecs::entity box, const std::string& name, float x) {
    const flecs::entity s = child(box)
                                .add<Floating>()
                                .set<Transform2D>({.position = {x, nodeSize.y * 0.5F}})
                                .set<BoxVisual>({.size = {10, 10}})
                                .set<Themed>({.box = ThemeColor::TextDim, .interactive = true, .radius = ThemeRadius::Round})
                                .set<SnapPoint>({.accepts = "edge", .radius = 14.0F})
                                .set<Anchor>({"SnapSocket" + name});
    s.observe<Snapped>([name](Snapped& snapped) { report("snap %s on %s", snapped.dragged.name().c_str(), name.c_str()); });
    s.observe<Unsnapped>([name](Unsnapped& left) { report("snap %s off %s", left.dragged.name().c_str(), name.c_str()); });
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
    const flecs::entity curve = child(canvas).add<Floating>().set<Transform2D>({}).set<DrawOrder>({.z = 1});
    const auto end = [&](const char* side, glm::vec2 at) {
      // Named, so the report says which end snapped.
      return child(canvas)
          .set_name(("edge" + std::to_string(count) + side).c_str())
          .add<Floating>()
          .set<Transform2D>({.position = at})
          .set<BoxVisual>({.size = {8, 8}})
          .set<Themed>({.box = ThemeColor::Accent, .interactive = true, .radius = ThemeRadius::Round})
          .set<DrawOrder>({.z = 2})
          .set<Draggable>({.dropKind = "edge", .confine = true})
          .set<Anchor>({"SnapEnd" + std::to_string(count) + side});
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
  const flecs::entity plug = child(canvas)
                                 .set_name("plug")
                                 .add<Floating>()
                                 .set<Transform2D>({.position = {14, 112}})
                                 .set<LayoutContainer>({.direction = LayoutDirection::Row, .padding = {4, 3, 8, 3},
                                                        .gap = 5, .align = LayoutAlign::Center})
                                 .set<LayoutItem>({})  // fits its content
                                 .set<BoxVisual>({})
                                 .set<Themed>({.box = ThemeColor::Surface, .interactive = true, .radius = ThemeRadius::Round})
                                 .set<Draggable>({.dropKind = "edge", .confine = true})
                                 .set<Anchor>({"SnapPlug"});
  const flecs::entity tip = child(plug)
                                .set<LayoutItem>({SizeRule::fixed(8), SizeRule::fixed(8)})
                                .set<BoxVisual>({})
                                .set<Themed>({.box = ThemeColor::Accent, .radius = ThemeRadius::Round});
  makeLabel(plug, "plug", 12.0F, ThemeColor::TextDim);
  plug.set<SnapAnchor>({.local = {4, 4}, .entity = tip});  // the dot's centre
}

flecs::entity buildGallery(flecs::entity root) {
  const flecs::entity window = makeWindow(root, {.position = {250.0F, 28.0F}, .width = SizeRule::fixed(380.0F),
                                                 .gap = 8, .layer = 3, .title = "Gallery"});
  const flecs::entity tabs =
      child(window).set<Tabs>({.labels = {"Scrolling", "Drag & drop", "Shapes", "Text", "Windows", "Layout", "List", "Screen reader", "Animation", "Paths", "Snapping"}, .size = kTextSize,
                               .vertical = true, .closable = true, .detachable = true, .group = "gallery"})
          // One height for every page, so the window keeps its size when the tab changes.
          .set<LayoutItem>({SizeRule::grow(), SizeRule::fixed(200)})
          // The selected page and the tab order come back after a restart.
          .set<Persist>({"gallery/tabs"});
  // Closing is the app's decision: here it always agrees (right click to reopen).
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
    report("gallery %s", self.get<Tabs>().labels[static_cast<std::size_t>(changed.index)].c_str());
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
  window.set<ContextMenu>({.items = {{.label = "Reopen closed pages"}, {.separator = true}, {.label = "About…"}},
                           .size = kTextSize})
      .observe<MenuChosen>([root](flecs::entity self, MenuChosen& chosen) {
        if (chosen.index == 0) {
          // A fresh gallery where this one was.
          afterEvents(root.world(), [root, self] {
            const glm::vec2 at = self.get<Transform2D>().position;
            self.destruct();
            buildGallery(root).ensure<Transform2D>().position = at;
          });
        } else {
          afterEvents(root.world(), [root] { openAbout(root); });
        }
      });
  return remembered(window, "gallery");
}

}  // namespace sandbox
