// SPDX-License-Identifier: MIT-0
#include "tutorial.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/after_events.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/links.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/themes.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/platform/menu.hpp"

#include "find.hpp"
#include "lessons.hpp"
#include "logo.hpp"
#include "markdown.hpp"

namespace tutorial {
namespace {

using namespace plum;

constexpr const char* kStrongFont = "fonts/Inter-SemiBold.ttf";
constexpr const char* kCodeFont = "fonts/JetBrainsMonoNL-Regular.ttf";
constexpr std::string_view kRepository = "https://github.com/OneBit74/plum/blob/main/";
constexpr std::string_view kLessonLink = "lesson:";
constexpr float kTextSize = 16.0F;
constexpr float kCodeSize = 13.5F;
constexpr int kPartTwo = 12;           // the index of its first lesson
constexpr float kTextWidth = 760.0F;  // longer lines are hard to read

std::string scrollKey(std::string_view lesson) { return "tutorial/read/" + std::string{lesson}; }

// ---- Text ------------------------------------------------------------------------------

std::vector<TextSpan> spansOf(const InlineText& text) {
  std::vector<TextSpan> spans;
  for (const InlineSpan& span : text.spans) {
    switch (span.kind) {
      case InlineKind::Code:
        spans.push_back({.begin = span.begin, .end = span.end, .fontPath = kCodeFont});
        break;
      case InlineKind::Strong:
        spans.push_back({.begin = span.begin, .end = span.end, .fontPath = kStrongFont});
        break;
      case InlineKind::Link:
        spans.push_back(linkSpan(span.begin, span.end, linkTarget(span.url)));
        break;
    }
  }
  return spans;
}

flecs::entity addText(flecs::entity parent, const InlineText& text, float size = kTextSize) {
  const flecs::entity label = makeLabel(parent, text.text, size);
  TextVisual& visual = label.ensure<TextVisual>();
  visual.wrap = true;
  visual.spans = spansOf(text);
  label.modified<TextVisual>();  // loads the parts' fonts and makes the links
  return label.set<LayoutItem>({.width = SizeRule::grow(), .minSize = {0.0F, -1.0F}});
}

flecs::entity addHeading(flecs::entity parent, const Block& block) {
  constexpr std::array kSizes{30.0F, 21.0F, 17.0F};
  // Closer to what it is the heading of than to what stands before it.
  const flecs::entity around =
      spawn(parent, LayoutContainer{.padding = {0.0F, block.level == 1 ? 0.0F : 16.0F, 0.0F, 0.0F}, .align = LayoutAlign::Stretch});
  const flecs::entity label = addText(around, block.text, kSizes[static_cast<std::size_t>(block.level - 1)]);
  label.set<Accessible>({.role = AccessRole::Heading}).ensure<TextVisual>().fontPath = kStrongFont;
  label.modified<TextVisual>();
  return label;
}

// A list's item: its mark and its text, beside each other.
flecs::entity addItem(flecs::entity parent, const std::string& mark, const InlineText& text) {
  const flecs::entity item =
      spawn(parent, LayoutContainer{.direction = LayoutDirection::Row, .padding = {8.0F, 0.0F, 0.0F, 0.0F}, .gap = 6});
  makeLabel(item, mark, kTextSize, ThemeColor::TextDim).set<LayoutItem>({.width = SizeRule::fixed(20), .shrink = 0});
  return addText(item, text);
}

flecs::entity addNote(flecs::entity parent, const InlineText& text) {
  const flecs::entity note = spawn(parent, LayoutContainer{.direction = LayoutDirection::Row, .gap = 12, .align = LayoutAlign::Stretch});
  spawn(note, LayoutItem{.width = SizeRule::fixed(3), .shrink = 0}, surface(ThemeColor::Accent));
  return addText(note, text);
}

// ---- Code ------------------------------------------------------------------------------

// Keywords and comments. Enough to find one's way in short pieces of C++.
std::vector<TextSpan> cppSpans(std::string_view code) {
  constexpr std::array<std::string_view, 25> kKeywords{
      "auto", "bool", "class", "const", "constexpr", "else", "enum", "false", "float", "for", "if", "int",
      "namespace", "nullptr", "return", "static", "struct", "switch", "template", "true", "using", "void", "while", "case", "inline"};
  const auto isWord = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; };
  std::vector<TextSpan> spans;
  const auto span = [&spans](std::size_t begin, std::size_t end, ThemeColor role) {
    spans.push_back({.begin = static_cast<std::uint32_t>(begin), .end = static_cast<std::uint32_t>(end), .role = role});
  };
  for (std::size_t at = 0; at < code.size();) {
    std::size_t end = at + 1;
    if (code[at] == '"') {
      while (end < code.size() && code[end] != '"') {
        end += code[end] == '\\' ? 2 : 1;
      }
      ++end;
    } else if (code.substr(at).starts_with("//")) {
      end = std::min(code.find('\n', at), code.size());
      span(at, end, ThemeColor::TextDim);
    } else if (code[at] == '#') {
      end = std::min(code.find_first_of(" \n", at), code.size());
      span(at, end, ThemeColor::Accent);
    } else if (isWord(code[at])) {
      while (end < code.size() && isWord(code[end])) {
        ++end;
      }
      if (std::ranges::find(kKeywords, code.substr(at, end - at)) != kKeywords.end()) {
        span(at, end, ThemeColor::Accent);
      }
    }
    at = end;
  }
  return spans;
}

flecs::entity addCode(flecs::entity parent, const Block& block, IClipboard* clipboard) {
  const flecs::entity card = spawn(parent, LayoutContainer{.align = LayoutAlign::Stretch}, LayoutItem{.width = SizeRule::grow()},
                                   surface(ThemeColor::Field, ThemeRadius::Control));
  const flecs::entity top = spawn(card, LayoutContainer{.direction = LayoutDirection::Row, .padding = {12, 6, 6, 0}, .align = LayoutAlign::Center});
  const std::string language = block.language == "cpp" ? "C++" : block.language == "sh"  ? "Terminal"
                                                             : block.language == "cmake" ? "CMake"
                                                                                         : "Text";
  makeLabel(top, language, 12.0F, ThemeColor::TextDim);
  const State<bool> copied{false};
  const flecs::entity copy = makeButton(top, "Copy", {.role = ThemeColor::Field, .textSize = 12, .padding = {8, 3, 8, 3}});
  copy.set<LayoutItem>({.pushToEnd = true});
  bindText(copy, [copied] { return copied.get() ? "Copied" : "Copy"; });
  copy.observe<Click>([copied, clipboard, code = block.code](Click&) {
    if (clipboard != nullptr) {
      clipboard->setClipboardText(code);
      copied.set(true);
    }
  });
  return spawn(card,
               TextField{.text = block.code, .fontPath = kCodeFont, .textSize = kCodeSize, .multiline = true, .padding = {12, 6}, .readOnly = true, .spans = block.language == "cpp" ? cppSpans(block.code) : std::vector<TextSpan>{}},
               BoxVisual{.color = glm::vec4{0.0F}},  // the card's color shows
               Accessible{.name = language + " code"});
}

// The running example, in a frame that sets it apart from the text.
void addResult(flecs::entity parent, const Example& example) {
  const flecs::entity frame = spawn(parent, LayoutContainer{.padding = glm::vec4{16}, .gap = 10, .align = LayoutAlign::Stretch},
                                    LayoutItem{.width = SizeRule::grow()}, surface(ThemeColor::Window, ThemeRadius::Control),
                                    BorderVisual{}, Accessible{.role = AccessRole::Group, .name = example.title});
  frame.ensure<Themed>().border = ThemeColor::Border;
  makeLabel(frame, "Running", 12.0F, ThemeColor::TextDim);
  example.build(spawn(frame, LayoutContainer{.gap = 12}));
}

struct Fold {
  flecs::entity name;
  flecs::entity contents;  // a column
  State<bool> open;
};

// What the reader opens to see it: a button with its name, and below it the contents.
Fold addFold(flecs::entity parent, const std::string& name) {
  const State<bool> open{false};
  const flecs::entity fold = spawn(parent, LayoutContainer{.gap = 14, .align = LayoutAlign::Stretch});
  const flecs::entity button = makeButton(fold, "", {.role = ThemeColor::Surface, .padding = {12, 8, 12, 8}});
  LayoutContainer inside = rowLayout(10);
  inside.padding = {12, 8, 12, 8};
  button.set(inside);
  const flecs::entity mark = makeLabel(button, "", kTextSize, ThemeColor::TextDim).set<LayoutItem>({.width = SizeRule::fixed(12), .shrink = 0});
  bindText(mark, [open] { return open.get() ? "\u2212" : "+"; });
  const flecs::entity label = addText(button, {.text = name});
  bindWith<Accessible>(button, [open, name = name](Accessible& said) { said.name = (open.get() ? "Hide: " : "Show: ") + name; });
  button.observe<Click>([open](Click&) { open.set(!open.peek()); });
  const flecs::entity contents = spawn(fold, LayoutContainer{.gap = 14, .align = LayoutAlign::Stretch});
  bindShown(contents, [open] { return open.get(); });
  return {.name = label, .contents = contents, .open = open};
}

// ---- Finding ---------------------------------------------------------------------------

constexpr Shortcut kFindShortcut{.key = Key::F};

// What a lesson shows of a block.
struct ShownBlock {
  flecs::entity text;               // a TextVisual, or a TextField with code; invalid: only something running
  std::optional<State<bool>> fold;  // the fold it is in
};

// The spans of a text with its matches marked: in a color of their own, the current one underlined.
void addMarks(std::vector<TextSpan>& spans, const Found& found, int lesson, int block, bool light) {
  const glm::vec4 color = light ? glm::vec4{0.65F, 0.25F, 0.0F, 1.0F} : glm::vec4{1.0F, 0.75F, 0.2F, 1.0F};
  for (const Match& match : matchesIn(found.matches, lesson, block)) {
    const bool current = found.at >= 0 && found.matches[static_cast<std::size_t>(found.at)] == match;
    spans.push_back({.begin = match.begin, .end = match.end, .color = color, .underline = current});
  }
}

// Keeps the matches in `text` marked.
void markMatches(flecs::entity text, const State<Found>& found, const State<bool>& light, int lesson, int block) {
  const bool code = text.has<TextField>();
  const auto spansOfText = [code](flecs::entity e) -> std::vector<TextSpan>& {
    return code ? e.ensure<TextField>().spans : e.ensure<TextVisual>().spans;
  };
  effect(text, [=, plain = spansOfText(text), marked = false](flecs::entity self) mutable {
    std::vector<TextSpan> spans = plain;
    addMarks(spans, found.get(), lesson, block, light.get());
    const bool marks = spans.size() > plain.size();
    if (!marks && !marked) {
      return;  // most texts, with every letter that is typed
    }
    marked = marks;
    spansOfText(self) = std::move(spans);
    code ? self.modified<TextField>() : self.modified<TextVisual>();
  });
}

// Where a part of a block's text is, in the entity's own coordinates. As last laid out.
std::optional<TextArea> placeOf(flecs::entity text, const Match& match) {
  if (text.has<TextVisual>()) {
    const std::vector<TextArea> areas = textAreas(text, match.begin, match.end);
    return areas.empty() ? std::nullopt : std::optional{areas.front()};
  }
  // Code: the line. Its field is as high as all of them.
  const TextFieldState& state = text.get<TextFieldState>();
  const LayoutRect* rect = text.try_get<LayoutRect>();
  if (rect == nullptr || state.lines.empty()) {
    return std::nullopt;
  }
  const glm::vec2 padding = text.get<TextField>().padding;
  const float height = (rect->size.y - (2.0F * padding.y)) / static_cast<float>(state.lines.size());
  const auto behind = std::ranges::upper_bound(state.lines, std::size_t{match.begin}, {}, &TextLine::start);
  const auto line = static_cast<float>(std::max<std::ptrdiff_t>(behind - state.lines.begin() - 1, 0));
  return TextArea{.min = {padding.x, padding.y + (line * height)}, .size = {1.0F, height}};
}

// Scrolls to a match, with some of what is around it. A long piece of code is higher than the
// window, so an invisible entity at the line is what comes into view. Returns that.
flecs::entity scrollToMatch(flecs::entity text, const Match& match) {
  constexpr float kAround = 60.0F;
  const std::optional<TextArea> place = placeOf(text, match);
  if (!place) {
    return {};
  }
  const flecs::entity mark = spawn(text, Transform2D{.position = place->min - glm::vec2{0.0F, kAround}},
                                   LayoutRect{.size = place->size + glm::vec2{0.0F, 2.0F * kAround}});
  scrollIntoView(mark);
  return mark;
}

// Shows the current match whenever it is one of this lesson: opens the fold around it and scrolls.
void followMatch(flecs::entity page, const State<Found>& found, int lesson, std::vector<ShownBlock> blocks) {
  const auto mark = std::make_shared<flecs::entity>();  // the last one
  effect(page, [found, lesson, blocks = std::move(blocks), mark](flecs::entity self) {
    const Found& now = found.get();
    if (now.at < 0 || now.matches[static_cast<std::size_t>(now.at)].lesson != lesson) {
      return;
    }
    const Match match = now.matches[static_cast<std::size_t>(now.at)];
    const ShownBlock& block = blocks[static_cast<std::size_t>(match.block)];
    if (block.fold) {
      block.fold->set(true);
    }
    // Once it is laid out: the lesson or the fold may have just come.
    afterEvents(self.world(), [text = block.text, match, mark] {
      if (mark->id() != 0 && mark->is_alive()) {
        mark->destruct();
      }
      *mark = text.is_alive() ? scrollToMatch(text, match) : flecs::entity{};
    });
    requestFrame(self.world());
  });
}

}  // namespace

// ---- Places ----------------------------------------------------------------------------

std::string linkTarget(std::string_view url) {
  if (url.contains(':')) {
    return std::string{url};
  }
  if (url.ends_with(".md") && lessonIndex(url.substr(0, url.size() - 3)) >= 0) {
    return std::string{kLessonLink} + std::string{url.substr(0, url.size() - 3)};
  }
  return std::string{kRepository} + (std::filesystem::path{"tutorial/lessons"} / url).lexically_normal().generic_string();
}

void Tutorial::go(int lesson) const {
  if (lesson < 0 || lesson >= static_cast<int>(lessons().size())) {
    return;
  }
  found_.mutate([](Found& found) { found.at = -1; });  // the next match is one of that lesson
  show(lesson);
}

void Tutorial::show(int lesson) const {
  const std::string_view id = lessons()[static_cast<std::size_t>(lesson)].id;
  if (services_.settings != nullptr) {
    services_.settings->removePrefix(scrollKey(id));  // from its top; Back and a new start keep the place
  }
  if (services_.address != nullptr) {
    services_.address->go(id);
  }
  current_.set(lesson);
}

// ---- The window ------------------------------------------------------------------------

Tutorial::Tutorial(flecs::entity root, const Services& services)
    : services_(services),
      light_(services.settings != nullptr ? persistent(*services.settings, "tutorial/light", false) : State<bool>{false}),
      last_(services.settings != nullptr ? persistent(*services.settings, "tutorial/lesson", std::string{}) : State<std::string>{}),
      texts_(std::make_shared<const LessonTexts>()) {
  // The lesson in the page's address, else the one read last, else the first.
  int start = services_.address != nullptr ? lessonIndex(services_.address->fragment()) : -1;
  start = start >= 0 ? start : lessonIndex(last_.peek());
  current_.set(std::max(start, 0));
  if (services_.address != nullptr) {
    services_.address->replace(lessons()[static_cast<std::size_t>(current_.peek())].id);
    services_.address->onChange([current = current_, found = found_](const std::string& fragment) {
      if (const int lesson = lessonIndex(fragment); lesson >= 0) {
        found.mutate([](Found& now) { now.at = -1; });
        current.set(lesson);
      }
    });
  }

  const flecs::entity window =
      spawn(root, LayoutContainer{.direction = LayoutDirection::Row, .align = LayoutAlign::Stretch}, surface(ThemeColor::Window));
  effect(window, [light = light_](flecs::entity self) { useTheme(self.world(), light.get() ? "Light" : "Dark"); });
  effect(window, [current = current_, last = last_](flecs::entity) {
    last.set(std::string{lessons()[static_cast<std::size_t>(current.get())].id});
  });
  // The list and the lesson, with a divider to drag between them.
  const flecs::entity panes = spawn(window, SplitPane{.ratios = {290, 810}, .minPane = 170},
                                    LayoutItem{.width = SizeRule::grow(), .minSize = {0, 0}}, Persist{"tutorial/list"});
  buildList(panes);
  const flecs::entity main = spawn(panes, LayoutContainer{.align = LayoutAlign::Stretch}, LayoutItem{.width = SizeRule::grow(), .minSize = {0, 0}});
  buildMenu(main);
  buildFindBar(main);
  const flecs::entity place = spawn(main, LayoutContainer{.align = LayoutAlign::Stretch}, LayoutItem{.height = SizeRule::grow(), .minSize = {0, 0}});
  effect(place, [this](flecs::entity self) {
    const int lesson = current_.get();
    useTheme(self.world(), light_.peek() ? "Light" : "Dark");  // lesson 10's examples change it
    self.children([](flecs::entity old) { old.destruct(); });
    buildLesson(self, lesson);
  });
  window.observe<LinkOpened>([this](LinkOpened& link) {
    if (link.url.starts_with(kLessonLink)) {
      link.handled = true;
      go(lessonIndex(std::string_view{link.url}.substr(kLessonLink.size())));
    }
  });
  // On the root, where the keys go when nothing has the focus. It outlives this, as in the tests.
  root.observe<KeyInput>([this, root, alive = std::weak_ptr{texts_}](KeyInput& input) {
    if (!alive.expired() && !input.handled && input.event.action == KeyAction::Press &&
        matchesShortcut(kFindShortcut, input.event, shortcutStyleOf(root.world()))) {
      openFind();
      input.handled = true;
    }
  });
}

Tutorial::~Tutorial() {
  if (services_.address != nullptr) {
    services_.address->onChange({});
  }
}

// ---- The find bar ----------------------------------------------------------------------

void Tutorial::openFind() const {
  finding_.set(true);
  findAsked_.set(findAsked_.peek() + 1);
}

// Looks for the words anew. Shows the match the reader is at, or the next one in this lesson; to go
// to another lesson they press Enter.
void Tutorial::search() const {
  Found now{.matches = finding_.get() ? texts_->find(words_.get()) : std::vector<Match>{}};
  const Found& before = found_.peek();
  const int lesson = current_.peek();
  const Match from = before.at >= 0 ? before.matches[static_cast<std::size_t>(before.at)] : Match{.lesson = lesson};
  const Match start{.lesson = from.lesson, .block = from.block, .begin = from.begin};
  if (const std::optional<int> at = nearestMatch(now.matches, start); at && now.matches[static_cast<std::size_t>(*at)].lesson == lesson) {
    now.at = *at;
  }
  found_.set(std::move(now));
}

void Tutorial::findNext(bool backwards) const {
  const Found& now = found_.peek();
  if (now.matches.empty()) {
    return;
  }
  const auto count = static_cast<int>(now.matches.size());
  const int next = now.at >= 0 ? (now.at + (backwards ? count - 1 : 1)) % count
                               : *nearestMatch(now.matches, {.lesson = current_.peek()}, backwards);
  const int lesson = now.matches[static_cast<std::size_t>(next)].lesson;
  found_.mutate([next](Found& found) {
    found.at = next;
    ++found.steps;
  });
  if (lesson != current_.peek()) {
    show(lesson);
  }
}

// Above the lesson, while it is open.
void Tutorial::buildFindBar(flecs::entity parent) const {
  LayoutContainer row = rowLayout(6);
  row.padding = {12, 8, 12, 8};
  const flecs::entity bar = spawn(parent, row, LayoutItem{.shrink = 0}, surface(ThemeColor::Surface));
  bindShown(bar, [finding = finding_] { return finding.get(); });
  effect(bar, [this](flecs::entity) { search(); });

  const flecs::entity field = spawn(bar, TextField{.placeholder = "Find in all lessons"},
                                    LayoutItem{.width = SizeRule::grow(), .minSize = {0, -1}}, Accessible{.name = "Find in all lessons"});
  bind(field, &TextField::text, words_);
  effect(field, [asked = findAsked_](flecs::entity self) {
    if (asked.get() > 0) {
      self.ensure<TextFieldState>().editor.selectAll();
      requestFocus(self.world(), self);
    }
  });
  field.observe<KeyInput>([this](KeyInput& input) {
    if (input.event.action == KeyAction::Release) {
      return;
    }
    if (input.event.key == Key::Enter) {
      findNext(input.event.modifiers.shift);
      input.handled = true;
    } else if (input.event.key == Key::Escape) {
      finding_.set(false);
      input.handled = true;
    }
  });
  const flecs::entity count = makeLabel(bar, "", 13.0F, ThemeColor::TextDim);
  count.set<Accessible>({.live = AccessLive::Polite}).set<LayoutItem>({.shrink = 0});
  bindText(count, [found = found_, words = words_]() -> std::string {
    const Found& now = found.get();
    if (words.get().empty()) {
      return "";
    }
    if (now.matches.empty()) {
      return "Not found";
    }
    const std::string all = std::to_string(now.matches.size());
    return now.at >= 0 ? std::to_string(now.at + 1) + " of " + all : all + " found";
  });
  const auto button = [bar](const char* sign, const char* name) {
    return makeButton(bar, sign, {.role = ThemeColor::Surface, .padding = {9, 5, 9, 5}}).set<Accessible>({.name = name});
  };
  button("\u2191", "Previous match").observe<Click>([this](Click&) { findNext(true); });
  button("\u2193", "Next match").observe<Click>([this](Click&) { findNext(); });
  button("\u00D7", "Close the find bar").observe<Click>([finding = finding_](Click&) { finding.set(false); });
}

// On the left: the lessons, one below the other.
void Tutorial::buildList(flecs::entity parent) const {
  const flecs::entity list = spawn(parent, LayoutContainer{.padding = {12, 20, 12, 16}, .gap = 4, .align = LayoutAlign::Stretch},
                                   surface(ThemeColor::Surface));
  bindShown(list, [narrow = narrow_] { return !narrow.get(); });
  LayoutContainer heading = rowLayout(10);
  heading.padding = {8, 0, 0, 14};
  const flecs::entity name = spawn(list, heading);
  addLogo(name, 38);
  const flecs::entity title = makeLabel(name, "Learn PLUM", 19.0F);
  title.ensure<TextVisual>().fontPath = kStrongFont;
  title.modified<TextVisual>();
  const std::string keys = shortcutText(kFindShortcut, shortcutStyleOf(list.world()));
  makeButton(list, "Find   " + keys, {.role = ThemeColor::Field, .textSize = 14, .padding = {10, 7, 10, 7}})
      .set<Accessible>({.name = "Find in all lessons"})
      .observe<Click>([this](Click&) { openFind(); });
  const flecs::entity all = spawn(list, LayoutContainer{.gap = 4, .align = LayoutAlign::Stretch}, LayoutItem{.height = SizeRule::grow(), .minSize = {0, 0}}, ScrollContainer{});
  for (int i = 0; i < static_cast<int>(lessons().size()); ++i) {
    if (i == kPartTwo) {
      const flecs::entity part = spawn(all, LayoutContainer{.padding = {10, 12, 10, 4}});
      makeLabel(part, "Part two", 12.0F, ThemeColor::TextDim);
    }
    const std::string label = std::to_string(i + 1) + ".  " + parseLesson(lessons()[static_cast<std::size_t>(i)].markdown).title();
    const flecs::entity button = makeButton(all, label, {.role = ThemeColor::Surface, .textSize = 14, .padding = {10, 7, 10, 7}});
    const flecs::entity text = button.get<Button>().label;  // in a narrow list a long title takes two lines
    text.ensure<TextVisual>().wrap = true;
    text.modified<TextVisual>();
    text.set<LayoutItem>({.width = SizeRule::grow(), .minSize = {0, -1}});
    bindWith<Themed>(button, [current = current_, i](Themed& themed) { themed.box = current.get() == i ? ThemeColor::Raised : ThemeColor::Surface; });
    bindText(button, [found = found_, label = label, i] {  // while finding: how often it is in that lesson
      const std::size_t matches = matchesIn(found.get().matches, i).size();
      return matches == 0 ? label : label + "  (" + std::to_string(matches) + ")";
    });
    button.observe<Click>([this, i](Click&) { go(i); });
  }
  LayoutContainer below = rowLayout();
  below.padding = {0, 12, 0, 0};
  const flecs::entity bottom = spawn(list, below, LayoutItem{.shrink = 0});
  bind(spawn(bottom, ToggleSwitch{.label = "Light theme"}), &ToggleSwitch::on, light_);
}

// On top of a narrow window: the same as a menu.
void Tutorial::buildMenu(flecs::entity parent) const {
  LayoutContainer bar = rowLayout(12);
  bar.padding = {12, 8, 12, 8};
  const flecs::entity menu = spawn(parent, bar, surface(ThemeColor::Surface));
  bindShown(menu, [narrow = narrow_] { return narrow.get(); });
  addLogo(menu, 28);
  Dropdown chooser{.placeholder = "Lessons"};
  for (const Lesson& lesson : lessons()) {
    chooser.options.push_back(std::to_string(chooser.options.size() + 1) + ". " + parseLesson(lesson.markdown).title());
  }
  const flecs::entity dropdown = spawn(menu, chooser, LayoutItem{.width = SizeRule::grow(), .minSize = {0, -1}}, Accessible{.name = "Lesson"});
  bindWith<Dropdown>(dropdown, [current = current_](Dropdown& shown) { shown.selected = current.get(); });
  dropdown.observe<SelectionChanged>([this](SelectionChanged& chosen) { go(chosen.index); });
  makeButton(menu, "Find").observe<Click>([this](Click&) { openFind(); });
  bind(spawn(menu, ToggleSwitch{.label = "Light"}), &ToggleSwitch::on, light_);
}

void Tutorial::buildLesson(flecs::entity parent, int index) const {
  const Lesson& lesson = lessons()[static_cast<std::size_t>(index)];
  const flecs::entity page = spawn(parent, LayoutContainer{.padding = {24, 32, 24, 48}, .align = LayoutAlign::Center},
                                   LayoutItem{.width = SizeRule::grow(), .height = SizeRule::grow(), .minSize = {0, 0}}, ScrollContainer{},
                                   Persist{scrollKey(lesson.id)});
  const flecs::entity column = spawn(page, LayoutContainer{.gap = 14, .align = LayoutAlign::Stretch},
                                     LayoutItem{.width = SizeRule::grow(), .minSize = {0, -1}, .maxSize = {kTextWidth, 1e9F}, .shrink = 0});
  flecs::entity into = column;  // or the open fold
  std::optional<State<bool>> fold;
  std::vector<ShownBlock> shown;  // as many as there are blocks
  for (const Block& block : parseLesson(lesson.markdown).blocks) {
    flecs::entity text;
    switch (block.kind) {
      case BlockKind::Heading:
        text = addHeading(into, block);
        break;
      case BlockKind::Paragraph:
        text = addText(into, block.text);
        break;
      case BlockKind::Bullet:
        text = addItem(into, "\u2022", block.text);
        break;
      case BlockKind::Numbered:
        text = addItem(into, std::to_string(block.level) + ".", block.text);
        break;
      case BlockKind::Note:
        text = addNote(into, block.text);
        break;
      case BlockKind::Code:
        text = addCode(into, block, services_.clipboard);
        break;
      case BlockKind::Example: {
        if (!block.code.empty()) {
          text = addCode(into, block, services_.clipboard);
        }
        const auto example = std::ranges::find(lesson.examples, block.name, &Example::name);
        if (example != lesson.examples.end()) {
          addResult(into, *example);
        }
        break;
      }
      case BlockKind::Fold: {
        const Fold added = addFold(column, block.text.text);
        text = added.name;
        into = added.contents;
        fold = added.open;
        break;
      }
      case BlockKind::FoldEnd:
        into = column;
        fold.reset();
        break;
    }
    if (text.id() != 0) {
      markMatches(text, found_, light_, index, static_cast<int>(shown.size()));
    }
    // A match in a fold's name does not open it.
    shown.push_back({.text = text, .fold = block.kind == BlockKind::Fold ? std::nullopt : fold});
  }
  followMatch(page, found_, index, std::move(shown));

  const flecs::entity ways = spawn(column, LayoutContainer{.direction = LayoutDirection::Row, .padding = {0, 24, 0, 0}, .gap = 12});
  if (index > 0) {
    makeButton(ways, "\u2190 Previous").observe<Click>([this, index](Click&) { go(index - 1); });
  }
  if (index + 1 < static_cast<int>(lessons().size())) {
    const flecs::entity next = makeButton(ways, "Next lesson \u2192", {.role = ThemeColor::Accent});
    next.set<LayoutItem>({.pushToEnd = true}).observe<Click>([this, index](Click&) { go(index + 1); });
  }
}

}  // namespace tutorial
