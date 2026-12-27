// SPDX-License-Identifier: MPL-2.0
// TableView and bindTable: columns, the header over the rows, sorting. What rows and their
// selection have in common with lists is tested in list_view_test.cpp too.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/after_events.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/clone.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/table_view.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/settings/settings_store.hpp"
#include "ui_fixture.hpp"
#include "widgets/table_columns.hpp"

namespace {

using namespace plum;
using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::Pair;

// --- The columns' widths ---

TEST(TableColumnsTest, GrowingColumnsShareWhatIsLeftInWholePixelsAboveTheirMinimum) {
  const std::vector<TableColumn> columns{{.width = SizeRule::grow(2)}, {.width = SizeRule::fixed(50)}, {.width = SizeRule::grow()}};
  EXPECT_THAT(detail::tableColumnWidths(columns, {}, 350), ElementsAre(200, 50, 100));
  const std::vector<float> odd = detail::tableColumnWidths(columns, {}, 250.5F);
  EXPECT_THAT(odd, ElementsAre(133, 50, 67)) << "never wider than the room";
  // Too little room: the minimums, and the table scrolls. In between, the others share again.
  EXPECT_THAT(detail::tableColumnWidths(columns, {}, 60), ElementsAre(40, 50, 40));
  EXPECT_THAT(detail::tableColumnWidths(columns, {}, 160), ElementsAre(70, 50, 40));
}

TEST(TableColumnsTest, WidthsOfTheUserPercentagesAndMinimumsHold) {
  const std::vector<TableColumn> columns{{.width = SizeRule::percent(25)},
                                         {.width = SizeRule::fixed(10), .minWidth = 30},
                                         {.width = SizeRule::fit(), .minWidth = 20},
                                         {.width = SizeRule::grow()}};
  EXPECT_THAT(detail::tableColumnWidths(columns, {}, 400), ElementsAre(100, 30, 20, 250));
  EXPECT_THAT(detail::tableColumnWidths(columns, std::vector<float>{0, 80, 5, 90}, 400), ElementsAre(100, 80, 20, 90));
  EXPECT_THAT(detail::tableColumnWidths({}, {}, 400), IsEmpty());
}

TEST(TableColumnsTest, TheOrderShownForgivesWhatItDoesNotKnow) {
  EXPECT_THAT(detail::shownColumns(3, {}), ElementsAre(0, 1, 2));
  EXPECT_THAT(detail::shownColumns(3, std::vector{2, 0, 1}), ElementsAre(2, 0, 1));
  EXPECT_THAT(detail::shownColumns(4, std::vector{7, 2, 2, -1, 0}), ElementsAre(2, 0, 1, 3)) << "stale, repeated, missing";
  EXPECT_THAT(detail::shownColumns(0, std::vector{1}), IsEmpty());
  EXPECT_THAT(detail::columnPlaces(std::vector{2, 0, 1}), ElementsAre(1, 2, 0));
}

TEST(TableColumnsTest, FrozenColumnsLeaveTheOthersRoomToScroll) {
  const std::vector shown{1, 0, 2};
  const std::vector<float> widths{100, 60, 200};
  using Frozen = detail::FrozenColumns;
  EXPECT_EQ(detail::frozenColumns(shown, widths, 0, 300), Frozen{});
  EXPECT_EQ(detail::frozenColumns(shown, widths, 1, 300), (Frozen{1, 60}));
  EXPECT_EQ(detail::frozenColumns(shown, widths, 2, 300), (Frozen{2, 160}));
  EXPECT_EQ(detail::frozenColumns(shown, widths, 2, 230), (Frozen{1, 60})) << "80 pixels are left";
  EXPECT_EQ(detail::frozenColumns(shown, widths, 9, 300), (Frozen{2, 160}));
  EXPECT_EQ(detail::frozenColumns(shown, widths, 1, 120), (Frozen{1, 60})) << "half of a narrow table";
  EXPECT_EQ(detail::frozenColumns(shown, widths, 1, 100), Frozen{});
  EXPECT_EQ(detail::frozenColumns({}, {}, 2, 300), Frozen{});
}

// --- The widget ---

struct File {
  int id{0};
  std::string name{};
  int size{0};
  bool shared{false};
  friend bool operator==(const File&, const File&) = default;
};

constexpr float kRow = 20.0F;
constexpr float kBody = 100.0F;  // five rows
constexpr int kCount = 1000;
constexpr KeyModifiers kShift{.shift = true};

class TableViewTest : public testing_support::UiFixture {
 protected:
  void SetUp() override {
    setShortcutStyle(world, ShortcutStyle::Standard);
    files.mutate([](std::vector<File>& v) {
      for (int i = 0; i < kCount; ++i) {
        v.push_back({.id = i, .name = "File " + std::to_string(i), .size = (i * 37) % 1000});
      }
    });
  }

  // 300 pixels wide: Name 140, Size 100, Shared 60.
  static std::vector<TableColumn> threeColumns() {
    return {{.title = "Name", .sortable = true},
            {.title = "Size", .width = SizeRule::fixed(100), .sortable = true, .align = LayoutJustify::End},
            {.title = "Shared", .width = SizeRule::fixed(60), .resizable = false}};
  }
  void makeTable(TableView view, Transform2D placement = {.position = {50, 50}}, flecs::entity parent = {}) {
    view.rowHeight = kRow;
    table = spawn(parent.is_valid() ? parent : root, placement, LayoutItem{SizeRule::fixed(300), SizeRule::fixed(200)}, std::move(view));
    bindRows(table);
    table.observe<ListSelectionChanged>([this](ListSelectionChanged& e) { changes.push_back(e.index); });
    table.observe<ListActivated>([this](ListActivated& e) { activated.push_back(e.key); });
    table.observe<TableSortRequested>([this](TableSortRequested& e) { sorts.emplace_back(e.sort.column, e.sort.descending); });
    table.observe<TableColumnResized>([this](TableColumnResized& e) { resized.emplace_back(e.column, e.width); });
    table.observe<TableColumnMoved>([this](TableColumnMoved& e) { moved.push_back({e.column, e.from, e.to}); });
    step();
    // A body of five rows, whatever the header's text needs.
    table.ensure<LayoutItem>().height = SizeRule::fixed(kBody + tableHeader(table, 0).get<LayoutRect>().size.y);
    step();
  }
  void makeTable(SelectionMode mode = SelectionMode::None, Transform2D placement = {.position = {50, 50}}) {
    makeTable(TableView{.columns = threeColumns(), .selection = {.mode = mode}}, placement);
  }
  void bindRows(flecs::entity to) {
    bindTable(
        to, files, &File::id, [](const File& f) { return f.name; }, [](const File& f) { return std::to_string(f.size); },
        [this](flecs::entity cell, const State<File>& file) {
          ++made;
          const flecs::entity box = spawn(cell, Checkbox{.textSize = 10});
          bindWith<Checkbox>(box, [file](Checkbox& c) { c.checked = file.get().shared; });
          box.observe<Toggled>([file](Toggled& t) { file.mutate([&](File& f) { f.shared = t.on; }); });
        });
  }

  void step(PointerState pointer = {}, std::vector<InputEvent> events = {}) {
    seconds += 1.0F;  // clicks are apart
    frame(std::move(pointer), std::move(events), seconds);
  }
  void key(Key k, KeyModifiers modifiers = {}) {
    step({}, {KeyEvent{.key = k, .action = KeyAction::Press, .modifiers = modifiers}});
    step();
  }
  void clickAt(glm::vec2 at, KeyModifiers modifiers = {}) {
    step({.position = at, .primaryDown = true, .modifiers = modifiers});
    step({.position = at, .modifiers = modifiers});
    step();
  }
  void drag(glm::vec2 from, glm::vec2 to) {
    step({.position = from, .primaryDown = true});
    step({.position = (from + to) * 0.5F, .primaryDown = true});
    step({.position = to, .primaryDown = true});
    step({.position = to});
  }
  flecs::entity header() { return tableHeader(table, 0).parent(); }
  flecs::entity body() {
    return part([](flecs::entity e) { return e.get<ScrollContainer>().vertical; });
  }
  template <typename Fits>
  flecs::entity part(Fits fits) {
    flecs::entity found;
    table.children([&](flecs::entity child) {
      if (child.has<ScrollContainer>() && fits(child)) {
        found = child;
      }
    });
    return found;
  }
  void scrollTo(glm::vec2 offset) {
    ScrollState& scroll = body().ensure<ScrollState>();
    scroll.offset = offset;
    scroll.animating = false;
    body().modified<ScrollContainer>();
    step();
  }
  flecs::entity cell(int id, int column) { return tableCell(table, itemKey(id), column); }
  static std::string text(flecs::entity e) {
    std::string found;
    e.children([&](flecs::entity child) {
      if (const TextVisual* visual = child.try_get<TextVisual>()) {
        found = visual->text;
      }
    });
    return found;
  }
  // Where a point of `e` is in the table's own coordinates.
  glm::vec2 inTable(flecs::entity e, glm::vec2 at = {0, 0}) {
    return transformPoint(glm::inverse(table.get<WorldTransform2D>().matrix) * e.get<WorldTransform2D>().matrix, at);
  }
  // In window pixels: the point of the table's own coordinates.
  glm::vec2 fromTable(glm::vec2 at) { return transformPoint(table.get<WorldTransform2D>().matrix, at); }
  // The middle of the divider after a column.
  glm::vec2 divider(int column) {
    const flecs::entity title = tableHeader(table, column);
    return transformPoint(title.get<WorldTransform2D>().matrix, title.get<LayoutRect>().size * glm::vec2{1.0F, 0.5F});
  }
  // The columns from left to right, by where their headers are; the cells of a row agree.
  std::vector<int> shown() {
    std::vector<int> columns;
    for (int c = 0; tableHeader(table, c).is_valid(); ++c) {
      columns.push_back(c);
    }
    const auto left = [this](int c) { return inTable(tableHeader(table, c)).x; };
    std::ranges::sort(columns, {}, left);
    std::vector<int> cells;
    listRow(table, 1).children([&](flecs::entity child) {
      for (const int c : columns) {
        if (child == cell(1, c)) {
          cells.push_back(c);
        }
      }
    });
    EXPECT_EQ(cells, columns);
    return columns;
  }
  std::vector<float> widths() {
    std::vector<float> found;
    for (int c = 0; tableHeader(table, c).is_valid(); ++c) {
      found.push_back(tableHeader(table, c).get<LayoutRect>().size.x);
    }
    return found;
  }
  // The rows in view are there, complete, and their cells stand under their headers.
  void expectFilled(const std::string& what) {
    SCOPED_TRACE(what);
    const glm::vec2 offset = body().get<ScrollState>().offset;
    const int first = static_cast<int>(offset.y / kRow);
    for (int i = first; i < first + 5; ++i) {
      ASSERT_TRUE(cell(i, 2).is_valid()) << i;
      EXPECT_EQ(text(cell(i, 0)), "File " + std::to_string(i));
      EXPECT_EQ(text(cell(i, 1)), std::to_string((i * 37) % 1000));
      for (int c = 0; c < 3; ++c) {
        const flecs::entity title = tableHeader(table, c);
        EXPECT_NEAR(inTable(cell(i, c)).x, inTable(title).x, 0.01F) << i << ", " << c;
        EXPECT_FLOAT_EQ(cell(i, c).get<LayoutRect>().size.x, title.get<LayoutRect>().size.x) << i << ", " << c;
      }
      EXPECT_NEAR(inTable(cell(i, 0)).y, header().get<LayoutRect>().size.y + (static_cast<float>(i) * kRow) - offset.y, 0.5F);
    }
  }
  int childCount() {
    int count = 0;
    table.children([&](flecs::entity) { ++count; });
    return count;
  }
  flecs::entity lastChild() {
    flecs::entity last;
    table.children([&](flecs::entity child) { last = child; });
    return last;
  }
  std::size_t rowCount() {
    std::size_t count = 0;
    body().children([&](flecs::entity child) { count += child.has<ListRow>() ? 1U : 0U; });
    return count;
  }
  std::vector<std::uint64_t> selected() { return table.get<TableView>().selection.keys; }
  flecs::entity focused() { return ui.focus().focused(); }

  State<std::vector<File>> files;
  flecs::entity table;
  std::vector<std::size_t> changes;
  std::vector<std::uint64_t> activated;
  std::vector<std::pair<int, bool>> sorts;
  std::vector<std::pair<int, float>> resized;
  std::vector<std::array<int, 3>> moved;  // column, from, to
  float seconds{0.0F};
  int made{0};
};

TEST_F(TableViewTest, TheFocusOfARemovedRowGoesToTheSameCellOfTheNextOne) {
  makeTable();
  table.add<FocusMovesToNextRow>();
  const auto box = [this](std::uint64_t key) {
    flecs::entity found;
    world.each([&](flecs::entity e, const Checkbox&) {
      if (e.parent().parent() == listRow(table, key)) {
        found = e;
      }
    });
    return found;
  };
  ui.focus().focus(box(2));
  files.mutate([](std::vector<File>& v) { v.erase(v.begin() + 2, v.begin() + 4); });
  step();
  step();
  ASSERT_TRUE(box(4).is_valid());
  EXPECT_EQ(ui.focus().focused(), box(4));
}

TEST_F(TableViewTest, RowsExistForWhatIsInViewUnderAHeaderThatStays) {
  makeTable();
  expectFilled("in the first frames");
  EXPECT_THAT(widths(), ElementsAre(140, 100, 60));
  EXPECT_FLOAT_EQ(body().get<ScrollState>().content.y, kCount * kRow);
  EXPECT_LE(rowCount(), 5U + 9U);
  scrollTo({0, 500.0F * kRow});
  expectFilled("after a jump, in that frame");
  EXPECT_LE(rowCount(), 5U + 18U);
  EXPECT_EQ(inTable(header()), glm::vec2(0.0F));
  EXPECT_FALSE(cell(0, 0).is_valid());
}

TEST_F(TableViewTest, TheFirstFrameIsComplete) {
  table = spawn(root, Transform2D{}, LayoutItem{SizeRule::fixed(300), SizeRule::fixed(140)},
                TableView{.columns = threeColumns(), .rowHeight = kRow});
  bindRows(table);
  step();
  expectFilled("in its first frame");
  EXPECT_THAT(widths(), ElementsAre(140, 100, 60));
}

TEST_F(TableViewTest, TheHeightOfTheRowsIsMeasuredWithoutOne) {
  table = spawn(root, Transform2D{}, TableView{.columns = threeColumns()});
  bindRows(table);
  step();
  step();
  const float height = listRow(table, 1).get<LayoutRect>().size.y;
  EXPECT_GT(height, 6.0F);
  EXPECT_FLOAT_EQ(body().get<ScrollState>().content.y, static_cast<float>(kCount) * height);
  EXPECT_FLOAT_EQ(table.get<LayoutRect>().size.y, 200.0F) << "without a LayoutItem";
  EXPECT_LT(rowCount(), 60U);
}

TEST_F(TableViewTest, CellsAlignAndAreCutOffAtTheirColumn) {
  files.mutate([](std::vector<File>& v) { v[0].name = std::string(200, 'x'); });
  makeTable();
  EXPECT_FLOAT_EQ(cell(0, 0).get<LayoutRect>().size.x, 140.0F);
  EXPECT_TRUE(cell(0, 0).has<ClipsChildren>());
  flecs::entity label;
  cell(1, 1).children([&](flecs::entity child) { label = child.has<TextVisual>() ? child : label; });
  EXPECT_FLOAT_EQ(label.get<Transform2D>().position.x + label.get<LayoutRect>().size.x, 100.0F - 8.0F);
}

TEST_F(TableViewTest, HeaderAndRowsScrollSidewaysTogether) {
  makeTable(TableView{.columns = {{.title = "Name", .width = SizeRule::fixed(200), .sortable = true},
                                  {.title = "Size", .width = SizeRule::fixed(200), .sortable = true},
                                  {.title = "Shared", .width = SizeRule::fixed(200), .sortable = true}},
                      .selection = {.mode = SelectionMode::Single}});
  EXPECT_FLOAT_EQ(body().get<ScrollState>().content.x, 600.0F);
  scrollTo({120, 40.0F * kRow});
  EXPECT_FLOAT_EQ(inTable(tableHeader(table, 0)).x, -120.0F) << "in the same frame";
  expectFilled("scrolled both ways");
  // Shift+wheel over the header; a plain wheel does not turn it.
  const glm::vec2 over = fromTable({20, 5});
  step({.position = over, .wheel = {0, -1}});
  EXPECT_FLOAT_EQ(body().get<ScrollState>().offset.x, 120.0F);
  step({.position = over, .wheel = {-1, 0}});
  for (int i = 0; i < 30; ++i) {
    step();
  }
  EXPECT_FLOAT_EQ(body().get<ScrollState>().offset.x, 168.0F);
  expectFilled("by the header");
  // The keyboard goes to a title out of view.
  requestFocus(world, tableHeader(table, 1));
  step();
  key(Key::End);
  for (int i = 0; i < 30; ++i) {
    step();
  }
  EXPECT_EQ(focused(), tableHeader(table, 2));
  EXPECT_FLOAT_EQ(body().get<ScrollState>().offset.x, 300.0F);
  expectFilled("by the focus");
  EXPECT_FLOAT_EQ(body().get<ScrollState>().offset.y, 40.0F * kRow) << "End is the header's there";
}

TEST_F(TableViewTest, ATableWithoutRowsScrollsSidewaysToo) {
  files.set({});
  makeTable(TableView{.columns = {{.title = "A", .width = SizeRule::fixed(400)}, {.title = "B", .width = SizeRule::fixed(400)}}});
  scrollTo({500, 0});
  EXPECT_FLOAT_EQ(body().get<ScrollState>().offset.x, 500.0F);
  EXPECT_FLOAT_EQ(inTable(tableHeader(table, 0)).x, -500.0F);
}

// The room a table gets makes its growing columns wider, which must not make it ask for more.
TEST_F(TableViewTest, BesideSomethingThatGrowsItsWidthStays) {
  const flecs::entity row = spawn(root, Transform2D{}, LayoutContainer{.direction = LayoutDirection::Row, .align = LayoutAlign::Stretch},
                                  LayoutItem{SizeRule::fixed(700), SizeRule::fixed(200)});
  table = spawn(row, LayoutItem{SizeRule::grow(), SizeRule::grow()}, TableView{.columns = threeColumns()});
  bindRows(table);
  const flecs::entity beside = spawn(row, LayoutItem{SizeRule::grow(), SizeRule::grow()});
  step();
  const float width = beside.get<LayoutRect>().size.x;
  EXPECT_FLOAT_EQ(width, 250.0F) << "the table asks for 200";
  for (int i = 0; i < 5; ++i) {
    files.mutate([](std::vector<File>& v) { v[0].name += "x"; });
    step();
  }
  EXPECT_FLOAT_EQ(beside.get<LayoutRect>().size.x, width);
  // It gets narrower again, too.
  row.ensure<LayoutItem>().width = SizeRule::fixed(300);
  step();
  EXPECT_FLOAT_EQ(table.get<LayoutRect>().size.x, body().get<ScrollState>().viewport.x);
  EXPECT_THAT(widths(), ElementsAre(90, 100, 60)) << "it asks for 200 and shares the other 100";
}

// --- Widths by the user ---

TEST_F(TableViewTest, ADividerIsDraggedAlsoInATurnedAndScaledTable) {
  makeTable(SelectionMode::None, {.position = {400, 100}, .rotation = 0.7F, .scale = {1.5F, 1.5F}});
  // 40 pixels of the table's own to the right, and across.
  const glm::vec2 from = divider(0);
  const glm::vec2 to = fromTable(inTable(header(), {0, 0}) + glm::vec2{140.0F + 40.0F, 60.0F});
  step({.position = from, .primaryDown = true});
  step({.position = to, .primaryDown = true});
  EXPECT_THAT(widths(), ElementsAre(180, 100, 60)) << "in the frame of the pointer";
  expectFilled("while it is dragged");
  step({.position = to});
  EXPECT_THAT(widths(), ElementsAre(180, 100, 60));
  EXPECT_THAT(resized, ElementsAre(Pair(0, 180.0F)));
  EXPECT_THAT(sorts, IsEmpty()) << "the header below was not clicked";
  EXPECT_FLOAT_EQ(body().get<ScrollState>().content.x, 340.0F);
}

TEST_F(TableViewTest, GrowingColumnsBeforeTheDraggedOneKeepTheirWidthAndADoubleClickGivesItsOwnBack) {
  makeTable();
  drag(divider(1), divider(1) + glm::vec2{-30, 0});
  EXPECT_THAT(widths(), ElementsAre(140, 70, 60)) << "the divider went with the pointer";
  EXPECT_THAT(table.get<TableView>().widths, ElementsAre(140, 70, 0));
  drag(divider(1), divider(1) + glm::vec2{-300, 0});
  EXPECT_THAT(widths(), ElementsAre(140, 40, 60)) << "not below its minimum";
  const glm::vec2 at = divider(1);
  for (const float t : {0.0F, 0.1F}) {
    frame({.position = at, .primaryDown = true}, {}, seconds + t);
    frame({.position = at}, {}, seconds + t + 0.05F);
  }
  EXPECT_THAT(widths(), ElementsAre(140, 100, 60));
  EXPECT_THAT(resized.back(), Pair(1, 0.0F));
  // The last column has a line, but no divider to drag.
  drag(divider(2) - glm::vec2{2, 0}, divider(2) + glm::vec2{40, 0});
  EXPECT_THAT(widths(), ElementsAre(140, 100, 60));
}

TEST_F(TableViewTest, TheHeadersKeysMoveResizeAndSort) {
  makeTable(SelectionMode::Single);
  step({}, {KeyEvent{.key = Key::Tab}});
  ASSERT_EQ(focused(), tableHeader(table, 0)) << "the header is one Tab stop";
  key(Key::Right);
  EXPECT_EQ(focused(), tableHeader(table, 1));
  key(Key::Right);
  EXPECT_EQ(focused(), tableHeader(table, 1)) << "Shared can neither be sorted nor resized";
  step({}, {KeyEvent{.key = Key::Right, .modifiers = kShift}, KeyEvent{.key = Key::Right, .modifiers = kShift}});
  EXPECT_THAT(widths(), ElementsAre(140, 132, 60));
  key(Key::Left, kShift);
  EXPECT_THAT(widths(), ElementsAre(140, 116, 60));
  key(Key::Enter);
  EXPECT_THAT(sorts, ElementsAre(Pair(1, false)));
  step({}, {KeyEvent{.key = Key::Tab}});
  EXPECT_EQ(focused(), listRow(table, 0)) << "the rows are the next one";
  step({}, {KeyEvent{.key = Key::Tab, .modifiers = kShift}});
  EXPECT_EQ(focused(), tableHeader(table, 1)) << "where it was";
}

TEST_F(TableViewTest, WidthsAndPlaceComeBackAfterARestart) {
  SettingsStore store;
  store.set("files/widths", std::vector<std::string>{"bytes", "80", "Gone", "70"});
  store.set("files/scroll", glm::vec2{0, 2000});
  ui.setSettings(&store);
  std::vector<TableColumn> columns = threeColumns();
  columns[1].key = "bytes";
  table = spawn(root, Transform2D{}, LayoutItem{SizeRule::fixed(300), SizeRule::fixed(140)},
                TableView{.columns = columns, .rowHeight = kRow}, Persist{"files"});
  bindRows(table);
  step();
  EXPECT_THAT(widths(), ElementsAre(160, 80, 60)) << "in the first frame";
  EXPECT_FLOAT_EQ(body().get<ScrollState>().offset.y, 2000.0F);
  expectFilled("in the first frame");
  drag(divider(0), divider(0) + glm::vec2{20, 0});
  EXPECT_EQ(store.get<std::vector<std::string>>("files/widths"), (std::vector<std::string>{"Name", "180", "bytes", "80"}));
  table.ensure<TableView>().widths.clear();
  table.modified<TableView>();
  scrollTo({0, 500});
  EXPECT_FALSE(store.get<std::vector<std::string>>("files/widths").has_value());
  EXPECT_EQ(store.get<glm::vec2>("files/scroll"), (glm::vec2{0, 500}));
}

// --- The order of the columns ---

TEST_F(TableViewTest, ColumnsAreShownInTheOrderGivenAndKeepTheirNumbers) {
  makeTable(TableView{.columns = threeColumns(), .widths = {0, 80}, .order = {2, 0}});
  EXPECT_THAT(shown(), ElementsAre(2, 0, 1));
  EXPECT_THAT(widths(), ElementsAre(160, 80, 60)) << "by number";
  expectFilled("in the order given");
  scrollTo({0, 300.0F * kRow});
  expectFilled("rows made later");
  scrollTo({0, 0});
  clickAt(center(tableHeader(table, 1)));
  EXPECT_THAT(sorts, ElementsAre(Pair(1, false)));
  // The growing column shown before the divider keeps its width.
  drag(divider(1) - glm::vec2{2, 0}, divider(1) - glm::vec2{32, 0});
  EXPECT_THAT(table.get<TableView>().widths, ElementsAre(160, 50, 0));
  // Fewer columns than the order knows, then as declared again.
  table.ensure<TableView>().columns.pop_back();
  table.modified<TableView>();
  step();
  EXPECT_THAT(shown(), ElementsAre(0, 1));
  EXPECT_TRUE(cell(1, 2).has<Hidden>());
  table.ensure<TableView>().columns = threeColumns();
  table.ensure<TableView>().order.clear();
  table.modified<TableView>();
  step();
  EXPECT_THAT(shown(), ElementsAre(0, 1, 2));
  expectFilled("as declared");
}

TEST_F(TableViewTest, AHeaderIsDraggedToAnotherPlaceAlsoInATurnedAndScaledTable) {
  for (const Transform2D& placement : {Transform2D{.position = {50, 50}}, Transform2D{.position = {400, 100}, .rotation = 0.7F, .scale = {1.5F, 1.5F}}}) {
    moved.clear();
    makeTable(TableView{.columns = threeColumns(), .reorderable = true}, placement);
    const int parts = childCount();
    const glm::vec2 from = center(tableHeader(table, 2));
    step({.position = from, .primaryDown = true});
    step({.position = fromTable({200, 60}), .primaryDown = true});  // past the middle of Size (190), below the header
    EXPECT_EQ(childCount(), parts) << "still after it: nothing to show";
    step({.position = fromTable({180, 60}), .primaryDown = true});
    EXPECT_EQ(childCount(), parts + 1) << "the line where it would go";
    EXPECT_NEAR(inTable(lastChild()).x, 139.0F, 0.01F);
    EXPECT_THAT(moved, IsEmpty());
    step({.position = fromTable({180, 60})});
    EXPECT_THAT(moved, ElementsAre(std::array{2, 2, 1}));
    EXPECT_THAT(table.get<TableView>().order, ElementsAre(0, 2, 1));
    EXPECT_THAT(shown(), ElementsAre(0, 2, 1)) << "in the frame of the release";
    EXPECT_EQ(childCount(), parts);
    expectFilled("after the drag");
    // To the right, past the end.
    drag(center(tableHeader(table, 0)), fromTable({900, 10}));
    EXPECT_THAT(moved.back(), ElementsAre(0, 0, 2));
    EXPECT_THAT(shown(), ElementsAre(2, 1, 0));
    EXPECT_THAT(sorts, IsEmpty()) << "a drag is no click";
    clickAt(center(tableHeader(table, 0)));
    EXPECT_THAT(sorts, ElementsAre(Pair(0, false))) << "a click still is";
    sorts.clear();
    drag(divider(1), divider(1) + (fromTable({20, 0}) - fromTable({0, 0})));
    EXPECT_THAT(resized.back(), Pair(1, 120.0F)) << "and the divider still resizes";
    EXPECT_EQ(moved.size(), 2U);
    table.destruct();
  }
}

TEST_F(TableViewTest, EscapeEndsTheDragOfAHeader) {
  makeTable(TableView{.columns = threeColumns(), .reorderable = true});
  const int parts = childCount();
  step({.position = center(tableHeader(table, 0)), .primaryDown = true});
  step({.position = fromTable({250, 10}), .primaryDown = true});
  EXPECT_EQ(childCount(), parts + 1);
  EXPECT_GT(inTable(tableHeader(table, 0)).x, 100.0F);
  step({.position = fromTable({251, 10}), .primaryDown = true}, {KeyEvent{.key = Key::Escape}});
  step({.position = fromTable({252, 10}), .primaryDown = true});
  EXPECT_EQ(childCount(), parts);
  EXPECT_FLOAT_EQ(inTable(tableHeader(table, 0)).x, 0.0F);
  step({.position = fromTable({252, 10})});
  EXPECT_THAT(moved, IsEmpty());
  EXPECT_THAT(sorts, IsEmpty());
  drag(center(tableHeader(table, 0)), fromTable({250, 10}));
  EXPECT_THAT(moved, ElementsAre(std::array{0, 0, 1})) << "the next one counts again";
}

TEST_F(TableViewTest, WithoutTheFlagHeadersStayWhereTheyAre) {
  makeTable();
  drag(center(tableHeader(table, 0)), fromTable({250, 10}));
  requestFocus(world, tableHeader(table, 1));
  step();
  key(Key::Left, {.alt = true});
  EXPECT_THAT(moved, IsEmpty());
  EXPECT_THAT(shown(), ElementsAre(0, 1, 2));
  // The program may change its mind during a drag.
  table.ensure<TableView>().reorderable = true;
  table.modified<TableView>();
  step();
  step({.position = center(tableHeader(table, 0)), .primaryDown = true});
  step({.position = fromTable({250, 10}), .primaryDown = true});
  table.ensure<TableView>().reorderable = false;
  table.modified<TableView>();
  step({.position = fromTable({250, 10}), .primaryDown = true});
  step({.position = fromTable({250, 10})});
  EXPECT_THAT(moved, IsEmpty());
  EXPECT_THAT(shown(), ElementsAre(0, 1, 2));
}

TEST_F(TableViewTest, AltAndArrowsMoveTheColumnAndTheKeysGoByWhatIsShown) {
  makeTable(TableView{.columns = threeColumns(), .reorderable = true});
  requestFocus(world, tableHeader(table, 0));
  step();
  const KeyModifiers alt{.alt = true};
  step({}, {KeyEvent{.key = Key::Right, .modifiers = alt}, KeyEvent{.key = Key::Right, .modifiers = alt}, KeyEvent{.key = Key::Right, .modifiers = alt}});
  EXPECT_THAT(moved, ElementsAre(std::array{0, 0, 1}, std::array{0, 1, 2})) << "and no further than the end";
  EXPECT_THAT(shown(), ElementsAre(1, 2, 0));
  EXPECT_EQ(focused(), tableHeader(table, 0)) << "the focus goes along";
  key(Key::Left);
  EXPECT_EQ(focused(), tableHeader(table, 2)) << "a header that can be moved takes the focus";
  key(Key::Home);
  EXPECT_EQ(focused(), tableHeader(table, 1));
  key(Key::End);
  EXPECT_EQ(focused(), tableHeader(table, 0));
}

TEST_F(TableViewTest, TheOrderComesBackAfterARestartByTheColumnsKeys) {
  SettingsStore store;
  store.set("files/order", std::vector<std::string>{"bytes", "Gone", "Name"});
  ui.setSettings(&store);
  std::vector<TableColumn> columns = threeColumns();
  columns[1].key = "bytes";
  makeTable(TableView{.columns = columns, .reorderable = true});
  EXPECT_THAT(shown(), ElementsAre(0, 1, 2)) << "without Persist";
  table.set<Persist>({"files"});
  step();
  EXPECT_THAT(shown(), ElementsAre(1, 0, 2)) << "a column the settings do not know comes last";
  requestFocus(world, tableHeader(table, 2));
  step();
  key(Key::Left, {.alt = true});
  EXPECT_EQ(store.get<std::vector<std::string>>("files/order"), (std::vector<std::string>{"bytes", "Shared", "Name"}));
  table.ensure<TableView>().order.clear();
  table.modified<TableView>();
  step();
  EXPECT_FALSE(store.get<std::vector<std::string>>("files/order").has_value());
}

// --- Frozen columns ---

class FrozenColumnsTest : public TableViewTest {
 protected:
  // 500 pixels in a table of 300: Name 100, Shared 200 (a checkbox at its left), Size 200.
  static TableView wide(int frozen) {
    return {.columns = {{.title = "Name", .width = SizeRule::fixed(100), .sortable = true},
                        {.title = "Size", .width = SizeRule::fixed(200), .sortable = true},
                        {.title = "Shared", .width = SizeRule::fixed(200), .sortable = true}},
            .order = {0, 2, 1},
            .reorderable = true,
            .frozenColumns = frozen};
  }
  float left(int column) { return inTable(tableHeader(table, column)).x; }
  flecs::entity box(int id) {
    flecs::entity found;
    cell(id, 2).children([&](flecs::entity child) { found = child.has<Checkbox>() ? child : found; });
    return found;
  }
  void settle() {
    for (int i = 0; i < 40; ++i) {
      step();
    }
  }
  void freeze(int count) {
    table.ensure<TableView>().frozenColumns = count;
    table.modified<TableView>();
    step();
  }
};

TEST_F(FrozenColumnsTest, TheyStayWhileTheOthersScrollSideways) {
  makeTable(wide(1));
  const int parts = childCount();
  EXPECT_FLOAT_EQ(body().get<ScrollState>().content.x, 500.0F) << "as without them";
  scrollTo({60, 40.0F * kRow});
  EXPECT_FLOAT_EQ(left(0), 0.0F) << "in the same frame";
  EXPECT_FLOAT_EQ(left(2), 40.0F);
  EXPECT_FLOAT_EQ(left(1), 240.0F);
  expectFilled("scrolled both ways");
  EXPECT_EQ(childCount(), parts + 1) << "a line where they end";
  scrollTo({60, 400.0F * kRow});
  expectFilled("rows made since");
  // Another number of them, by the order shown, and none.
  scrollTo({160, 0});
  freeze(2);
  EXPECT_FLOAT_EQ(left(2), -60.0F) << "Name and Shared would leave nothing to scroll in";
  table.ensure<TableView>().widths = {0, 0, 60};
  freeze(2);
  EXPECT_FLOAT_EQ(body().get<ScrollState>().offset.x, 60.0F);
  EXPECT_FLOAT_EQ(left(0), 0.0F);
  EXPECT_FLOAT_EQ(left(2), 100.0F);
  EXPECT_FLOAT_EQ(left(1), 100.0F);
  expectFilled("two of them");
  freeze(0);
  EXPECT_FLOAT_EQ(left(0), -60.0F);
  expectFilled("none");
  EXPECT_EQ(childCount(), parts);
  int left = 0;
  world.each([&](flecs::entity e, const detail::PartLayout& part) { left += part.pinned > 0 || e.has<ListRow>() ? 1 : 0; });
  world.each([&](const detail::PinnedArea&) { ++left; });
  EXPECT_EQ(left + world.count<detail::SlidesUnder>(), 0) << "nothing stays behind";
}

TEST_F(FrozenColumnsTest, WhatIsUnderThemIsNeitherDrawnNorHitAlsoInATurnedTable) {
  for (const Transform2D& placement : {Transform2D{.position = {50, 50}}, Transform2D{.position = {400, 100}, .rotation = 0.7F, .scale = {1.5F, 1.5F}}}) {
    makeTable(wide(1), placement);
    scrollTo({30, 0});
    const glm::vec2 at = inTable(box(1), box(1).get<LayoutRect>().size * 0.5F);
    ASSERT_LT(at.x, 100.0F);
    ASSERT_GT(at.x, 70.0F);
    EXPECT_EQ(pickVisual(root, fromTable(at)), cell(1, 0)) << "the frozen cell, not what slid there";
    clickAt(fromTable(at));
    EXPECT_FALSE(files.peek()[1].shared);
    clickAt(fromTable({90, 8}));
    EXPECT_THAT(sorts, ElementsAre(Pair(0, false))) << "nor its header";
    sorts.clear();
    clickAt(fromTable({110, 8}));
    EXPECT_THAT(sorts, ElementsAre(Pair(2, false))) << "beside them it is there";
    sorts.clear();
    scrollTo({0, 0});
    clickAt(center(box(1)));
    EXPECT_TRUE(files.peek()[1].shared);
    files.mutate([](std::vector<File>& v) { v[1].shared = false; });
    table.destruct();
  }
}

TEST_F(FrozenColumnsTest, TheOthersAreCutOffWhereTheFrozenOnesEnd) {
  makeTable(wide(1));
  std::vector<std::pair<std::string, float>> texts;  // and where their clip begins
  ON_CALL(renderer, drawText(::testing::_)).WillByDefault([&](const Text& text) {
    if (text.clip && (text.utf8 == "File 1" || text.utf8 == "Yes" || text.utf8 == "37")) {
      texts.emplace_back(std::string{text.utf8}, text.clip->min.x);
    }
  });
  spawn(cell(1, 2), TextVisual{.text = "Yes"});
  scrollTo({180, 0});  // Shared begins at -80, Size at 120
  ui.draw(root, renderer);
  EXPECT_THAT(texts, ::testing::UnorderedElementsAre(Pair("File 1", 50.0F), Pair("Yes", 150.0F), Pair("37", 170.0F)));
  EXPECT_FLOAT_EQ(visibleClip(tableHeader(table, 2))->min.x, 150.0F) << "a focus ring's";
  EXPECT_FLOAT_EQ(visibleClip(tableHeader(table, 0))->min.x, 50.0F);
}

TEST_F(FrozenColumnsTest, WhatGetsTheFocusComesOutFromUnderThem) {
  makeTable(wide(1));
  body().ensure<ScrollContainer>().smooth = false;
  scrollTo({150, 0});
  requestFocus(world, box(1));
  settle();
  EXPECT_NEAR(inTable(box(1)).x, 100.0F, 0.5F);
  scrollTo({150, 0});
  requestFocus(world, tableHeader(table, 0));
  settle();
  EXPECT_FLOAT_EQ(body().get<ScrollState>().offset.x, 150.0F) << "a frozen one is in view";
  key(Key::Right);
  settle();
  EXPECT_FLOAT_EQ(left(2), 100.0F) << "a header, too";
  scrollTo({0, 0});
  requestFocus(world, tableHeader(table, 1));
  step();
  requestFocus(world, tableHeader(table, 0));  // while it still scrolls there
  settle();
  EXPECT_FLOAT_EQ(body().get<ScrollState>().offset.x, 200.0F);
}

TEST_F(FrozenColumnsTest, HeadersAreDraggedInAndOutOfThem) {
  makeTable(wide(1));
  scrollTo({160, 0});  // Shared -60..140, Size 140..300
  drag(fromTable({200, 8}), fromTable({60, 8}));
  EXPECT_THAT(moved, ElementsAre(std::array{1, 2, 1})) << "after Name; Shared is under it and does not count";
  settle();
  EXPECT_THAT(shown(), ElementsAre(0, 1, 2));
  EXPECT_FLOAT_EQ(left(1), 100.0F) << "it came out from under Name";
  scrollTo({160, 0});
  drag(fromTable({250, 8}), fromTable({20, 8}));
  EXPECT_THAT(moved.back(), ElementsAre(2, 2, 0));
  settle();
  scrollTo({0, 0});
  EXPECT_THAT(shown(), ElementsAre(2, 0, 1));
  scrollTo({50, 0});
  EXPECT_FLOAT_EQ(left(2), 0.0F) << "now that one stays";
  EXPECT_FLOAT_EQ(left(0), 150.0F);
  drag(fromTable({20, 8}), fromTable({210, 8}));  // past the middle of Name
  EXPECT_THAT(shown(), ElementsAre(0, 2, 1));
  EXPECT_FLOAT_EQ(left(0), 0.0F);
}

// --- Sorting ---

TEST_F(TableViewTest, AHeaderAsksForSortingAndTheApplicationDecides) {
  makeTable(SelectionMode::Single);
  clickAt(center(listRow(table, 2)));
  clickAt(center(tableHeader(table, 1)));
  EXPECT_THAT(sorts, ElementsAre(Pair(1, false)));
  EXPECT_EQ(table.get<TableView>().sort, TableSort{}) << "nothing happens by itself";
  EXPECT_EQ(listRow(table, 2).get<ListRow>().index, 2U);
  clickAt(center(tableHeader(table, 2)));
  EXPECT_EQ(sorts.size(), 1U) << "that one cannot be sorted by";
  table.observe<TableSortRequested>([this](TableSortRequested& e) {
    files.mutate([&](std::vector<File>& v) {
      std::ranges::stable_sort(v, {}, &File::size);
      if (e.sort.descending) {
        std::ranges::reverse(v);
      }
    });
    table.ensure<TableView>().sort = e.sort;
    table.modified<TableView>();
  });
  clickAt(center(tableHeader(table, 1)));
  EXPECT_EQ(files.peek().front().size, 0);
  EXPECT_THAT(selected(), ElementsAre(2)) << "the selection is by key";
  clickAt(center(tableHeader(table, 1)));
  EXPECT_THAT(sorts.back(), Pair(1, true));
  EXPECT_EQ(files.peek().front().size, 999);
  EXPECT_EQ(listRow(table, itemKey(files.peek().front().id)).get<ListRow>().index, 0U);
  clickAt(center(tableHeader(table, 0)));
  EXPECT_THAT(sorts.back(), Pair(0, false)) << "another column starts rising";
}

// --- Selection, as in a list ---

TEST_F(TableViewTest, RowsAreSelectedByPointerAndKeyboard) {
  makeTable(SelectionMode::Multiple);
  body().ensure<ScrollContainer>().smooth = false;
  clickAt(center(cell(1, 0)));
  clickAt(center(cell(3, 1)), kShift);
  EXPECT_THAT(selected(), ElementsAre(1, 2, 3));
  EXPECT_THAT(changes, ElementsAre(1, 3));
  EXPECT_EQ(focused(), listRow(table, 3));
  EXPECT_TRUE(listRow(table, 2).has<RowSelected>());
  key(Key::End);
  EXPECT_THAT(selected(), ElementsAre(kCount - 1));
  EXPECT_EQ(focused(), listRow(table, kCount - 1));
  EXPECT_FLOAT_EQ(body().get<ScrollState>().offset.y, (kCount * kRow) - kBody);
  key(Key::Enter);
  EXPECT_THAT(activated, ElementsAre(kCount - 1));
  key(Key::PageUp);
  EXPECT_THAT(selected(), ElementsAre(kCount - 5));
  key(Key::A, {.control = true});
  EXPECT_EQ(selected().size(), static_cast<std::size_t>(kCount));
  scrollToItem(table, 300);
  for (int i = 0; i < 40; ++i) {
    step();
  }
  EXPECT_TRUE(cell(300, 0).is_valid());
}

TEST_F(TableViewTest, WhatACellWritesGoesIntoTheItemsAndItsClicksAreItsOwn) {
  makeTable(SelectionMode::Single);
  flecs::entity box;
  cell(1, 2).children([&](flecs::entity child) { box = child.has<Checkbox>() ? child : box; });
  clickAt(center(box));
  EXPECT_TRUE(files.peek()[1].shared);
  EXPECT_THAT(selected(), IsEmpty());
  files.mutate([](std::vector<File>& v) { v[1] = {.id = 1, .name = "New", .size = 5}; });
  step();
  EXPECT_EQ(text(cell(1, 0)), "New");
  EXPECT_EQ(text(cell(1, 1)), "5");
  EXPECT_FALSE(box.get<Checkbox>().checked);
}

TEST_F(TableViewTest, AFieldInASelectedRowKeepsTheFocusOfAClick) {
  table = spawn(root, Transform2D{.position = {50, 50}}, LayoutItem{SizeRule::fixed(300), SizeRule::fixed(200)},
                TableView{.columns = {{.title = "Name"}}, .selection = {.mode = SelectionMode::Single}, .rowHeight = 30});
  bindTable(table, files, &File::id, [](flecs::entity in, const State<File>&) { spawn(in, LayoutItem{SizeRule::fixed(80), SizeRule::fixed(24)}, TextField{}); });
  step();
  step();
  flecs::entity field;
  cell(1, 0).children([&](flecs::entity child) { field = child.has<TextField>() ? child : field; });
  clickAt(center(field));
  EXPECT_EQ(focused(), field);
  EXPECT_THAT(selected(), ElementsAre(1));
}

// --- The cell cursor ---

class CellCursorTest : public TableViewTest {
 protected:
  void makeCells(SelectionMode mode = SelectionMode::Multiple, Transform2D placement = {.position = {50, 50}}) {
    makeTable(TableView{.columns = threeColumns(), .selection = {.mode = mode}, .cellCursor = true}, placement);
    table.observe<TableCursorMoved>([this](TableCursorMoved& e) { visited.push_back({static_cast<int>(e.key), static_cast<int>(e.index), e.column}); });
    body().ensure<ScrollContainer>().smooth = false;
  }
  flecs::entity box(int id) {
    flecs::entity found;
    cell(id, 2).children([&](flecs::entity child) { found = child.has<Checkbox>() ? child : found; });
    return found;
  }
  // The focusable entities Tab goes through from the header on, until it is there again.
  std::vector<flecs::entity> tabStops() {
    ui.focus().focus({});
    std::vector<flecs::entity> stops;
    for (;;) {
      press(Key::Tab);
      if (!stops.empty() && focused() == stops.front()) {
        return stops;
      }
      stops.push_back(focused());
    }
  }
  void setTag(bool handedOn) { handedOn ? table.add<FocusMovesToNextRow>() : table.remove<FocusMovesToNextRow>(); }
  std::vector<std::array<int, 3>> visited;  // key, index, column
};

TEST_F(CellCursorTest, ArrowsGoByCellAndRowsAreSelectedInAsBefore) {
  makeCells();
  clickAt(center(cell(1, 1)));
  EXPECT_EQ(focused(), cell(1, 1));
  EXPECT_THAT(selected(), ElementsAre(1));
  key(Key::Left);
  EXPECT_EQ(focused(), cell(1, 0));
  key(Key::Left);
  EXPECT_EQ(focused(), cell(1, 0));
  key(Key::End);
  EXPECT_EQ(focused(), cell(1, 2));
  key(Key::Down, kShift);
  EXPECT_EQ(focused(), cell(2, 2));
  EXPECT_THAT(selected(), ElementsAre(1, 2));
  key(Key::Down, {.control = true});
  EXPECT_THAT(selected(), ElementsAre(1, 2));
  key(Key::Home);
  EXPECT_EQ(focused(), cell(3, 0));
  key(Key::Space);
  EXPECT_THAT(selected(), ElementsAre(1, 2, 3));
  key(Key::Enter);
  EXPECT_THAT(activated, ElementsAre(3)) << "no control in the cell";
  EXPECT_THAT(visited, ElementsAre(std::array{1, 1, 1}, std::array{1, 1, 0}, std::array{1, 1, 2}, std::array{2, 2, 2},
                                   std::array{3, 3, 2}, std::array{3, 3, 0}));
  EXPECT_EQ(tableCursor(table), (TableCell{3, 0}));
}

TEST_F(CellCursorTest, PagesAndEndsKeepTheColumnOrGoToTheCorners) {
  makeCells();
  clickAt(center(cell(0, 1)));
  key(Key::PageDown);
  EXPECT_EQ(focused(), cell(4, 1));
  key(Key::End, {.control = true});
  EXPECT_EQ(focused(), cell(kCount - 1, 2));
  EXPECT_THAT(selected(), ElementsAre(kCount - 1));
  EXPECT_FLOAT_EQ(body().get<ScrollState>().offset.y, (kCount * kRow) - kBody);
  key(Key::PageUp);
  EXPECT_EQ(focused(), cell(kCount - 5, 2));
  key(Key::Home, {.shift = true, .control = true});
  EXPECT_EQ(focused(), cell(0, 0));
  EXPECT_EQ(selected().size(), static_cast<std::size_t>(kCount - 4));
  // On a Mac Cmd with the arrows, as in lists and texts.
  setShortcutStyle(world, ShortcutStyle::Mac);
  key(Key::Right, {.super = true});
  EXPECT_EQ(focused(), cell(0, 2));
  key(Key::Down, {.super = true});
  EXPECT_EQ(focused(), cell(kCount - 1, 2));
  key(Key::Home, {.super = true});
  EXPECT_EQ(focused(), cell(0, 0));
}

TEST_F(CellCursorTest, SeveralKeysInAFrameAddUp) {
  makeCells();
  clickAt(center(cell(0, 0)));
  const auto down = [](Key k) { return KeyEvent{.key = k, .action = KeyAction::Press}; };
  step({}, {down(Key::Right), down(Key::Down), down(Key::Right), down(Key::Down)});
  step();
  EXPECT_EQ(focused(), cell(2, 2));
}

TEST_F(CellCursorTest, ItGoesByTheColumnsAsShownAndFollowsAMove) {
  makeTable(TableView{.columns = threeColumns(), .selection = {.mode = SelectionMode::Single}, .order = {2, 0, 1}, .reorderable = true, .cellCursor = true});
  press(Key::Tab);
  press(Key::Tab);
  EXPECT_EQ(focused(), cell(0, 2)) << "the first shown";
  key(Key::Right);
  EXPECT_EQ(focused(), cell(0, 0));
  table.ensure<TableView>().order = {0, 1, 2};
  table.modified<TableView>();
  step();
  EXPECT_EQ(focused(), cell(0, 0));
  key(Key::Right);
  EXPECT_EQ(focused(), cell(0, 1));
  // Its column goes: the first one has it, and the focus.
  key(Key::Right);
  table.ensure<TableView>().columns.pop_back();
  table.modified<TableView>();
  step();
  step();
  EXPECT_EQ(focused(), cell(0, 0));
}

TEST_F(CellCursorTest, TheTableIsOneTabStopAndEnterGoesToTheControlInACell) {
  makeCells();
  const flecs::entity before = makeButton(root, "before").set<Transform2D>({.position = {500, 0}});
  const flecs::entity after = makeButton(root, "after").set<Transform2D>({.position = {500, 300}});
  placeBefore(before, table);
  clickAt(center(cell(2, 0)));
  EXPECT_THAT(tabStops(), ElementsAre(before, tableHeader(table, 0), cell(2, 0), after));
  clickAt(center(cell(2, 2)) + glm::vec2{14, 0});
  ASSERT_EQ(focused(), cell(2, 2));
  key(Key::Enter);
  EXPECT_EQ(focused(), box(2));
  EXPECT_THAT(activated, IsEmpty());
  press(Key::Space);
  EXPECT_TRUE(files.peek()[2].shared);
  EXPECT_THAT(selected(), ElementsAre(2));
  key(Key::Escape);
  EXPECT_EQ(focused(), cell(2, 2));
  key(Key::F2);
  EXPECT_EQ(focused(), box(2));
  key(Key::Down);
  EXPECT_EQ(focused(), cell(3, 2)) << "a key the control has no use for goes on";
  key(Key::Enter);
  press(Key::Tab);
  EXPECT_EQ(focused(), after);
  press(Key::Tab, kShift);
  EXPECT_EQ(focused(), cell(3, 2));
}

TEST_F(CellCursorTest, APressPutsItThereAlsoInATurnedAndScaledTable) {
  makeCells(SelectionMode::Multiple, {.position = {400, 50}, .rotation = 0.7F, .scale = {1.5F, 1.5F}});
  // Beside the text of the cell, and on a control.
  clickAt(transformPoint(cell(3, 1).get<WorldTransform2D>().matrix, {4, 10}));
  EXPECT_EQ(focused(), cell(3, 1));
  EXPECT_THAT(selected(), ElementsAre(3));
  clickAt(center(box(1)));
  EXPECT_EQ(focused(), box(1));
  EXPECT_TRUE(files.peek()[1].shared);
  EXPECT_THAT(selected(), ElementsAre(3)) << "the control's click";
  EXPECT_EQ(tableCursor(table), (TableCell{1, 2}));
  clickAt(center(cell(4, 0)), kShift);
  EXPECT_THAT(selected(), ElementsAre(3, 4));
}

TEST_F(CellCursorTest, WithoutASelectionItGoesWhereItIsToldAndSelectsNothing) {
  makeCells(SelectionMode::None);
  EXPECT_FALSE(tableCursor(table).has_value());
  clickAt(center(cell(1, 1)));
  key(Key::Down);
  key(Key::Space);
  EXPECT_EQ(focused(), cell(2, 1));
  EXPECT_THAT(selected(), IsEmpty());
  EXPECT_THAT(changes, IsEmpty());
  key(Key::Enter);
  EXPECT_THAT(activated, ElementsAre(2));
  visited.clear();
  goToTableCell(table, 700, 0);
  for (int i = 0; i < 3; ++i) {
    step();
  }
  EXPECT_EQ(focused(), cell(700, 0));
  EXPECT_THAT(visited, IsEmpty()) << "events are for what the user did";
  const float top = inTable(cell(700, 0)).y;
  EXPECT_GE(top, 0.0F);
  EXPECT_LE(top, 200.0F);
}

TEST_F(CellCursorTest, ItStaysWithItsItemAndGoesOnFromAGoneOne) {
  makeCells();
  clickAt(center(cell(2, 1)));
  const flecs::entity at = focused();
  files.mutate([](std::vector<File>& v) { std::ranges::reverse(v); });
  step();
  EXPECT_EQ(focused(), at);
  EXPECT_EQ(cell(2, 1), at);
  key(Key::Up);
  EXPECT_EQ(focused(), cell(3, 1));
  for (const bool handedOn : {false, true}) {
    setTag(handedOn);
    const int gone = static_cast<int>(tableCursor(table)->key);
    files.mutate([gone](std::vector<File>& v) { std::erase_if(v, [gone](const File& f) { return f.id == gone; }); });
    step();
    step();
    EXPECT_EQ(focused(), cell(gone - 1, 1)) << "the one in its place";
  }
  // The focus on the control in the cell of a row that goes.
  key(Key::Right);
  key(Key::Enter);
  const int gone = static_cast<int>(tableCursor(table)->key);
  ASSERT_EQ(focused(), box(gone));
  files.mutate([gone](std::vector<File>& v) { std::erase_if(v, [gone](const File& f) { return f.id == gone; }); });
  step();
  step();
  EXPECT_EQ(focused(), box(gone - 1));
}

TEST_F(CellCursorTest, TheFocusedCellStaysWhileItIsScrolledAwayAndIsScrolledBackSideways) {
  makeTable(TableView{.columns = threeColumns(), .selection = {.mode = SelectionMode::Single}, .widths = {140, 200, 200}, .frozenColumns = 1, .cellCursor = true});
  body().ensure<ScrollContainer>().smooth = false;
  clickAt(center(cell(1, 1)));
  const flecs::entity at = focused();
  scrollTo({0, 4000});
  EXPECT_EQ(focused(), at);
  EXPECT_TRUE(at.is_alive());
  key(Key::Right);
  step();
  EXPECT_EQ(focused(), cell(1, 2));
  EXPECT_FLOAT_EQ(body().get<ScrollState>().offset.y, 20.0F);
  EXPECT_FLOAT_EQ(body().get<ScrollState>().offset.x, 200.0F) << "wider than what is left beside the frozen one: its start shows";
  key(Key::Left);
  step();
  EXPECT_NEAR(inTable(cell(1, 1)).x, 140.0F, 0.01F) << "beside the frozen column, not under it";
}

TEST_F(CellCursorTest, ItCanBeTurnedOnAndOffWhileInUse) {
  makeCells();
  clickAt(center(cell(2, 1)));
  table.ensure<TableView>().cellCursor = false;
  table.modified<TableView>();
  step();
  step();
  EXPECT_EQ(focused(), listRow(table, 2));
  EXPECT_FALSE(cell(2, 1).has<Focusable>());
  EXPECT_FALSE(cell(2, 1).has<OutOfTabOrder>());
  key(Key::Right);
  EXPECT_EQ(focused(), listRow(table, 2));
  table.ensure<TableView>().cellCursor = true;
  table.modified<TableView>();
  step();
  step();
  step();
  EXPECT_EQ(focused(), cell(2, 1));
}

TEST_F(CellCursorTest, ScreenReadersStandOnCellsWithTheirPlaces) {
  makeTable(TableView{.columns = threeColumns(), .selection = {.mode = SelectionMode::Multiple, .keys = {1}}, .order = {1, 0, 2}, .cellCursor = true});
  const auto node = [this](flecs::entity e) {
    const std::vector<AccessNode> nodes = buildAccessTree(root, 1.0F, {});
    return *std::ranges::find(nodes, e.id(), &AccessNode::id);
  };
  EXPECT_EQ(node(table).role, AccessRole::Grid);
  const AccessNode size = node(cell(1, 1));
  EXPECT_EQ(size.role, AccessRole::GridCell);
  EXPECT_EQ(size.name, "37");
  EXPECT_EQ(size.rowIndex, 3);
  EXPECT_EQ(size.columnIndex, 1);
  EXPECT_EQ(size.selected, true);
  EXPECT_THAT(size.actions, ::testing::IsSupersetOf({AccessAction::Focus, AccessAction::Click}));
  EXPECT_EQ(node(cell(2, 0)).selected, false);
  EXPECT_EQ(node(cell(2, 2)).name, "Shared") << "what holds a control is called by its column";
  EXPECT_THAT(node(listRow(table, 1)).actions, ::testing::Not(::testing::Contains(AccessAction::Focus)));
  // A press through a reader selects the row and puts the cursor there.
  applyAccessActions(root, std::vector<AccessActionRequest>{{.action = AccessAction::Click, .target = cell(3, 0).id()}});
  step();
  step();
  EXPECT_THAT(selected(), ElementsAre(3));
  EXPECT_EQ(focused(), cell(3, 0));
  applyAccessActions(root, std::vector<AccessActionRequest>{{.action = AccessAction::Focus, .target = cell(2, 2).id()}});
  step();
  step();
  EXPECT_EQ(tableCursor(table), (TableCell{2, 2}));
}

TEST_F(CellCursorTest, AnIdleTableDoesNothingAndOneWithoutItHasNoneOfItsParts) {
  makeCells();
  clickAt(center(cell(1, 1)));
  step();
  int written = 0;
  world.observer<const LayoutItem>().event(flecs::OnSet).each([&](flecs::entity, const LayoutItem&) { ++written; });
  world.observer<const TableView>().event(flecs::OnSet).each([&](flecs::entity, const TableView&) { ++written; });
  world.observer().with<OutOfTabOrder>().event(flecs::OnAdd).each([&](flecs::entity) { ++written; });
  const std::uint64_t laidOut = world.get<LayoutCacheStats>().laidOut;
  step();
  step();
  EXPECT_EQ(written, 0);
  EXPECT_EQ(world.get<LayoutCacheStats>().laidOut, laidOut);
  table.destruct();
  step();
  makeTable(SelectionMode::Multiple);
  clickAt(center(cell(1, 1)));
  EXPECT_EQ(world.count<detail::HoldsTabStops>(), 0);
  EXPECT_EQ(world.count<detail::PressFocuses>(), 0);
  EXPECT_EQ(focused(), listRow(table, 1));
}

// --- Editing in the cells ---

class CellEditingTest : public CellCursorTest {
 protected:
  // Name (any text but "bad"), Size (digits only, says why not), Shared.
  void makeEditable(TableView view, Transform2D placement = {.position = {50, 50}}) {
    view.columns = threeColumns();
    view.rowHeight = kRow;
    table = spawn(root, placement, LayoutItem{SizeRule::fixed(300), SizeRule::fixed(200)}, std::move(view));
    const auto setName = [this](File& f, const std::string& typed) {
      ++taken;
      f.name = typed;
      return typed != "bad";
    };
    const auto setSize = [this](File& f, const std::string& typed) -> std::string {
      ++taken;
      if (typed.empty() || !std::ranges::all_of(typed, [](char c) { return c >= '0' && c <= '9'; })) {
        return "Digits only";
      }
      f.size = std::stoi(typed);
      return {};
    };
    bindTable(table, files, &File::id, editable(&File::name, setName),
              editable([](const File& f) { return std::to_string(f.size); }, setSize),
              [](flecs::entity in, const State<File>&) { spawn(in, Checkbox{.textSize = 10}); });
    table.observe<ListSelectionChanged>([this](ListSelectionChanged& e) { changes.push_back(e.index); });
    table.observe<ListActivated>([this](ListActivated& e) { activated.push_back(e.key); });
    table.observe<TableCellEdited>([this](TableCellEdited& e) { edited.push_back({static_cast<int>(e.key), static_cast<int>(e.index), e.column}); });
    step();
    table.ensure<LayoutItem>().height = SizeRule::fixed(kBody + tableHeader(table, 0).get<LayoutRect>().size.y);
    step();
    body().ensure<ScrollContainer>().smooth = false;
  }
  void makeEditable(bool cursor = true, SelectionMode mode = SelectionMode::Single) {
    makeEditable(TableView{.selection = {.mode = mode}, .cellCursor = cursor});
  }
  static KeyEvent down(Key k, KeyModifiers modifiers = {}) { return {.key = k, .action = KeyAction::Press, .modifiers = modifiers}; }
  void write(const std::string& what) {
    std::vector<InputEvent> events;
    for (const char c : what) {
      events.emplace_back(TextEvent{static_cast<char32_t>(c)});
    }
    step({}, std::move(events));
  }
  void doubleClickAt(glm::vec2 at) {
    for (int i = 0; i < 2; ++i) {
      frame({.position = at, .primaryDown = true}, {}, seconds + 0.1F);
      frame({.position = at}, {}, seconds + 0.2F);
    }
    step();
  }
  // The field in the cell that is edited; invalid: none is.
  flecs::entity field() {
    flecs::entity found;
    world.each([&](flecs::entity e, const TextField&) { found = e; });
    return found;
  }
  // The cell that is edited and has the focus.
  flecs::entity open() { return field().is_valid() && field() == focused() ? field().parent() : flecs::entity{}; }
  const File& file(int id) { return *std::ranges::find(files.peek(), id, &File::id); }
  // The reason shown under the cell.
  std::string note() {
    std::string found;
    world.each([&](flecs::entity e, const TextVisual& visual) {
      if (e.parent().has<Accessible>() && e.parent().get<Accessible>().live == AccessLive::Polite) {
        found = visual.text;
      }
    });
    return found;
  }

  std::vector<std::array<int, 3>> edited;  // key, index, column
  int taken{0};
};

TEST_F(CellEditingTest, F2AndEnterOpenACellEnterTakesTheTextAndGoesDown) {
  makeEditable();
  clickAt(center(cell(1, 0)));
  key(Key::F2);
  ASSERT_EQ(open(), cell(1, 0));
  EXPECT_EQ(field().get<TextField>().text, "File 1");
  EXPECT_EQ(field().get<LayoutRect>().size, cell(1, 0).get<LayoutRect>().size) << "it has the cell, whose height stays";
  EXPECT_FLOAT_EQ(cell(1, 0).get<LayoutRect>().size.y, kRow);
  write("New");
  EXPECT_EQ(field().get<TextField>().text, "New") << "all was selected";
  EXPECT_EQ(file(1).name, "File 1") << "not yet";
  key(Key::Enter);
  EXPECT_EQ(file(1).name, "New");
  EXPECT_EQ(text(cell(1, 0)), "New");
  EXPECT_THAT(edited, ElementsAre(std::array{1, 1, 0}));
  EXPECT_FALSE(field().is_valid());
  EXPECT_EQ(focused(), cell(2, 0));
  EXPECT_THAT(selected(), ElementsAre(2));
  key(Key::Enter);
  EXPECT_EQ(open(), cell(2, 0));
  key(Key::Enter, kShift);
  EXPECT_EQ(focused(), cell(1, 0));
  EXPECT_EQ(taken, 1) << "nothing was typed there";
  EXPECT_THAT(activated, IsEmpty());
  // Where nothing is edited Enter is what it was.
  key(Key::End);
  key(Key::F2);
  EXPECT_FALSE(field().is_valid());
}

TEST_F(CellEditingTest, EscapeLeavesTheItemAsItWas) {
  makeEditable();
  clickAt(center(cell(1, 0)));
  key(Key::F2);
  write("New");
  key(Key::Escape);
  EXPECT_FALSE(field().is_valid());
  EXPECT_EQ(file(1).name, "File 1");
  EXPECT_EQ(text(cell(1, 0)), "File 1");
  cell(1, 0).children([](flecs::entity shownText) { EXPECT_FALSE(shownText.has<Hidden>()); });
  EXPECT_EQ(focused(), cell(1, 0));
  EXPECT_EQ(taken, 0);
  EXPECT_THAT(edited, IsEmpty());
}

TEST_F(CellEditingTest, TypingOnACellReplacesItsTextWithNothingLost) {
  makeEditable();
  clickAt(center(cell(1, 1)));
  write("4");
  step();
  ASSERT_EQ(open(), cell(1, 1));
  EXPECT_EQ(field().get<TextField>().text, "4");
  write("2");
  EXPECT_EQ(field().get<TextField>().text, "42");
  // All in one frame, with the key that ends it, and what is typed on.
  step({}, {down(Key::Enter), TextEvent{U'7'}, TextEvent{U'8'}});
  step();
  step();
  EXPECT_EQ(file(1).size, 42);
  EXPECT_EQ(open(), cell(2, 1));
  EXPECT_EQ(field().get<TextField>().text, "78");
  key(Key::Enter);
  EXPECT_EQ(file(2).size, 78);
  // Space selects, and is no text to start with.
  write(" ");
  step();
  EXPECT_FALSE(field().is_valid());
}

TEST_F(CellEditingTest, TabGoesThroughTheEditableCellsAsShownAndIntoTheNextRow) {
  makeEditable(TableView{.selection = {.mode = SelectionMode::Single}, .order = {1, 2, 0}, .cellCursor = true});
  clickAt(center(cell(1, 1)));
  key(Key::F2);
  write("5");
  key(Key::Tab);
  EXPECT_EQ(file(1).size, 5);
  EXPECT_EQ(open(), cell(1, 0)) << "not the checkbox between them";
  key(Key::Tab);
  EXPECT_EQ(open(), cell(2, 1));
  EXPECT_THAT(selected(), ElementsAre(2));
  key(Key::Tab, kShift);
  EXPECT_EQ(open(), cell(1, 0));
  key(Key::Escape);
  // At the last cell it stays on it.
  goToTableCell(table, kCount - 1, 0);
  step();
  step();
  key(Key::F2);
  write("Last");
  key(Key::Tab);
  EXPECT_EQ(file(kCount - 1).name, "Last");
  EXPECT_FALSE(field().is_valid());
  EXPECT_EQ(focused(), cell(kCount - 1, 0));
  // Into a row that there is none for yet, and what is typed meanwhile.
  scrollTo({0, 0});
  const int far = 700;
  EXPECT_FALSE(cell(far, 1).is_valid());
  editTableCell(table, far, 1);
  step({}, {TextEvent{U'9'}});
  step();
  step();
  ASSERT_EQ(open(), cell(far, 1));
  EXPECT_EQ(field().get<TextField>().text, "9");
}

TEST_F(CellEditingTest, ARefusedTextStaysOpenAndSaysWhy) {
  makeEditable();
  clickAt(center(cell(1, 1)));
  key(Key::F2);
  write("4x");
  key(Key::Enter);
  EXPECT_EQ(open(), cell(1, 1));
  EXPECT_EQ(note(), "Digits only");
  EXPECT_EQ(field().get<Accessible>().description, "Digits only");
  EXPECT_EQ(file(1).size, 37);
  EXPECT_THAT(edited, IsEmpty());
  key(Key::Backspace);
  step();
  EXPECT_EQ(note(), "") << "it is another text now";
  key(Key::Enter);
  EXPECT_EQ(file(1).size, 4);
  EXPECT_FALSE(field().is_valid());
  // A plain no; what the function did to the item is gone.
  clickAt(center(cell(1, 0)));
  key(Key::F2);
  write("bad");
  key(Key::Tab);
  EXPECT_EQ(open(), cell(1, 0));
  EXPECT_NE(note(), "");
  EXPECT_EQ(file(1).name, "File 1");
  // Going elsewhere does not lose it either, nor does it take the focus back.
  clickAt(center(cell(3, 0)));
  EXPECT_EQ(focused(), cell(3, 0));
  EXPECT_EQ(field().parent(), cell(1, 0));
  key(Key::F2);
  EXPECT_EQ(open(), cell(3, 0)) << "one at a time";
  EXPECT_EQ(note(), "");
}

TEST_F(CellEditingTest, LeavingTheFieldTakesTheText) {
  makeEditable();
  clickAt(center(cell(1, 0)));
  key(Key::F2);
  write("New");
  clickAt(center(cell(3, 1)));
  EXPECT_EQ(file(1).name, "New");
  EXPECT_FALSE(field().is_valid());
  EXPECT_EQ(focused(), cell(3, 1));
  EXPECT_THAT(edited, ElementsAre(std::array{1, 1, 0}));
}

TEST_F(CellEditingTest, ADoubleClickOpensTheCellUnderItAlsoInATurnedTable) {
  for (const bool cursor : {true, false}) {
    for (const SelectionMode mode : {SelectionMode::Single, SelectionMode::None}) {
      makeEditable(TableView{.selection = {.mode = mode}, .cellCursor = cursor}, {.position = {400, 50}, .rotation = 0.7F, .scale = {1.5F, 1.5F}});
      doubleClickAt(transformPoint(cell(3, 1).get<WorldTransform2D>().matrix, {4, 10}));
      EXPECT_EQ(open(), cell(3, 1)) << cursor;
      EXPECT_THAT(activated, IsEmpty());
      // Clicks in the field are its own.
      clickAt(center(field()));
      EXPECT_EQ(open(), cell(3, 1));
      write("12");
      key(Key::Escape);
      EXPECT_FALSE(field().is_valid());
      table.destruct();
    }
  }
}

TEST_F(CellEditingTest, WithoutACursorF2OpensTheRowsFirstCellAndEnterActivates) {
  makeEditable(false);
  clickAt(center(cell(1, 1)));
  ASSERT_EQ(focused(), listRow(table, 1));
  key(Key::Enter);
  EXPECT_THAT(activated, ElementsAre(1));
  key(Key::F2);
  ASSERT_EQ(open(), cell(1, 0));
  write("New");
  key(Key::Tab);
  EXPECT_EQ(open(), cell(1, 1));
  key(Key::Enter);
  EXPECT_EQ(file(1).name, "New");
  EXPECT_EQ(focused(), listRow(table, 2));
  EXPECT_THAT(selected(), ElementsAre(2));
}

TEST_F(CellEditingTest, ItGoesOnFromTheItemWhereverSortingPutsIt) {
  makeEditable();
  table.observe<TableCellEdited>([this](TableCellEdited&) {
    files.mutate([](std::vector<File>& v) { std::ranges::stable_sort(v, {}, &File::name); });
  });
  clickAt(center(cell(1, 0)));
  key(Key::F2);
  write("Zz");
  key(Key::Tab);
  EXPECT_EQ(files.peek().back().id, 1);
  ASSERT_EQ(open(), cell(1, 1));
  EXPECT_EQ(tableCursor(table), (TableCell{1, 1}));
  EXPECT_GT(body().get<ScrollState>().offset.y, kCount * kRow * 0.9F) << "in view";
  write("7");
  key(Key::Enter);
  EXPECT_EQ(file(1).size, 7);
}

TEST_F(CellEditingTest, TheItemsMayChangeWhileACellIsEdited) {
  makeEditable();
  clickAt(center(cell(1, 0)));
  key(Key::F2);
  write("New");
  // Replaced and in another order, in the frame of the key that ends it.
  files.mutate([](std::vector<File>& v) {
    std::ranges::reverse(v);
    std::ranges::find(v, 1, &File::id)->size = 555;
  });
  key(Key::Enter);
  EXPECT_EQ(file(1), (File{.id = 1, .name = "New", .size = 555}));
  EXPECT_EQ(std::ranges::count(files.peek(), std::string{"New"}, &File::name), 1);
  // Its item goes: so does the editing.
  goToTableCell(table, 5, 0);
  step();
  step();
  key(Key::F2);
  write("Lost");
  files.mutate([](std::vector<File>& v) { std::erase_if(v, [](const File& f) { return f.id == 5; }); });
  step();
  step();
  EXPECT_FALSE(field().is_valid());
  EXPECT_EQ(focused(), cell(4, 0)) << "the one in its place";
  EXPECT_EQ(std::ranges::count(files.peek(), std::string{"Lost"}, &File::name), 0);
}

TEST_F(CellEditingTest, ItLastsWhileScrolledAwayAndWhileColumnsMove) {
  makeEditable();
  clickAt(center(cell(1, 0)));
  key(Key::F2);
  write("New");
  const flecs::entity before = field();
  scrollTo({0, 4000});
  table.ensure<TableView>().order = {2, 1, 0};
  table.modified<TableView>();
  step();
  EXPECT_EQ(open(), cell(1, 0));
  EXPECT_EQ(field(), before);
  EXPECT_EQ(field().get<LayoutRect>().size, cell(1, 0).get<LayoutRect>().size);
  key(Key::Enter);
  EXPECT_EQ(file(1).name, "New");
}

TEST_F(CellEditingTest, TheFieldLooksLikeTheCellAndUndoesInItself) {
  makeEditable();
  clickAt(center(cell(1, 1)));
  const float right = inTable(cell(1, 1), cell(1, 1).get<LayoutRect>().size).x;
  key(Key::F2);
  EXPECT_EQ(field().get<TextField>().align, TextAlign::Right) << "as the column";
  EXPECT_FLOAT_EQ(inTable(field(), field().get<LayoutRect>().size).x, right);
  write("5");
  key(Key::Z, {.control = true});
  EXPECT_EQ(field().get<TextField>().text, "37");
  EXPECT_EQ(open(), cell(1, 1));
  // An input method has the keyboard until its text is there.
  step({}, {CompositionEvent{.text = "ka"}});
  key(Key::Enter);
  EXPECT_EQ(open(), cell(1, 1));
}

TEST_F(CellEditingTest, ReadersAreOfferedItAndTablesWithoutItHaveNothingOfIt) {
  makeEditable();
  const std::vector<AccessNode> nodes = buildAccessTree(root, 1.0F, {});
  const auto node = [&nodes](flecs::entity e) { return *std::ranges::find(nodes, e.id(), &AccessNode::id); };
  ASSERT_EQ(node(cell(1, 0)).customActions.size(), 1U);
  EXPECT_EQ(node(cell(1, 0)).customActions[0].name, "Edit");
  EXPECT_THAT(node(cell(1, 2)).customActions, IsEmpty());
  applyAccessActions(root, std::vector<AccessActionRequest>{{.action = AccessAction::Custom, .target = cell(1, 0).id(), .custom = node(cell(1, 0)).customActions[0].id}});
  step();
  step();
  EXPECT_EQ(open(), cell(1, 0));
  // Bound anew while a cell is edited.
  bindRows(table);
  step();
  step();
  EXPECT_FALSE(field().is_valid());
  clickAt(center(cell(1, 0)));
  key(Key::F2);
  write("x");
  EXPECT_FALSE(field().is_valid());
  key(Key::Down);
  EXPECT_EQ(focused(), cell(2, 0)) << "the keyboard is the table's again";
}

// --- Changes, copies, ends ---

TEST_F(TableViewTest, ColumnsMayChangeWhileItIsShown) {
  makeTable();
  const flecs::entity name = tableHeader(table, 0);
  TableView& view = table.ensure<TableView>();
  view.columns.pop_back();
  view.columns[0].title = "File";
  view.columns[1].width = SizeRule::fixed(120);
  view.columns[1].align = LayoutJustify::Start;
  view.textSize = 20.0F;
  table.modified<TableView>();
  step();
  EXPECT_EQ(tableHeader(table, 0), name);
  EXPECT_THAT(widths(), ElementsAre(180, 120));
  EXPECT_FLOAT_EQ(cell(1, 1).get<LayoutRect>().size.x, 120.0F);
  EXPECT_EQ(cell(1, 1).get<LayoutContainer>().justify, LayoutJustify::Start);
  EXPECT_TRUE(cell(1, 2).has<Hidden>());
  EXPECT_EQ(tableHeader(table, 2), flecs::entity{});
  table.ensure<TableView>().columns = threeColumns();
  table.modified<TableView>();
  step();
  expectFilled("with the third again");
}

TEST_F(TableViewTest, BindingAgainAndCopiesAndPartsThatAreGone) {
  makeTable(SelectionMode::Single);
  const flecs::entity old = listRow(table, 0);
  const State<std::vector<int>> numbers{std::vector{7, 8}};
  bindTable(table, numbers, [](int n) { return n; }, [](int n) { return std::to_string(n); });
  step();
  EXPECT_FALSE(old.is_alive());
  EXPECT_EQ(rowCount(), 2U);
  EXPECT_EQ(text(cell(8, 0)), "8");
  EXPECT_EQ(table.get<Bindings>().list.size(), 1U);

  const flecs::entity copy = cloneSubtree(table, root);
  step();
  EXPECT_THAT(widths(), ElementsAre(140, 100, 60));
  table = copy;
  EXPECT_THAT(widths(), ElementsAre(140, 100, 60)) << "its look is copied";
  EXPECT_EQ(rowCount(), 0U) << "its items are not";
  bindRows(table);
  step();
  expectFilled("the copy");

  body().destruct();
  step();
  step();
  EXPECT_THAT(widths(), ElementsAre(140, 100, 60));
  expectFilled("made again");
  table.destruct();
  step();
}

TEST_F(TableViewTest, ItCanComeFromATemplate) {
  const flecs::entity pattern =
      makeTemplate(world, "Files", LayoutItem{SizeRule::fixed(300), SizeRule::fixed(140)}, TableView{.columns = threeColumns(), .rowHeight = kRow});
  table = instantiate(root, pattern);
  bindRows(table);
  step();
  expectFilled("an instance");
  pattern.ensure<TableView>().columns[1].width = SizeRule::fixed(80);
  templateChanged(pattern);
  step();
  EXPECT_THAT(widths(), ElementsAre(160, 80, 60));
}

TEST_F(TableViewTest, HandlersMayDeleteTheTable) {
  makeTable(SelectionMode::Single);
  table.observe<TableSortRequested>([this](TableSortRequested&) {
    afterEvents(world, [this] { table.destruct(); });
  });
  clickAt(center(tableHeader(table, 0)));
  EXPECT_FALSE(table.is_alive());
}

TEST_F(TableViewTest, AnIdleTableMakesAndWritesNothing) {
  makeTable(TableView{.columns = threeColumns(), .selection = {.mode = SelectionMode::Multiple}, .widths = {200, 200}, .order = {2, 1}, .reorderable = true, .frozenColumns = 1});
  scrollTo({50, 0});
  clickAt(center(cell(1, 2)));
  step();
  const int before = made;
  int written = 0;
  world.observer<const LayoutItem>().event(flecs::OnSet).each([&](flecs::entity, const LayoutItem&) { ++written; });
  world.observer<const LayoutContainer>().event(flecs::OnSet).each([&](flecs::entity, const LayoutContainer&) { ++written; });
  world.observer<const TableView>().event(flecs::OnSet).each([&](flecs::entity, const TableView&) { ++written; });
  const std::uint64_t laidOut = world.get<LayoutCacheStats>().laidOut;
  step();
  step();
  EXPECT_EQ(made, before);
  EXPECT_EQ(written, 0);
  EXPECT_EQ(world.get<LayoutCacheStats>().laidOut, laidOut);
}

TEST_F(TableViewTest, ItIsDescribedForTools) {
  registerReflection(world);
  makeTable(SelectionMode::Single);
  EXPECT_TRUE(writeField<TableView>(table, "sort.column", "1"));
  EXPECT_TRUE(writeField<TableView>(table, "widths", "[0, 90]"));
  step();
  EXPECT_THAT(widths(), ElementsAre(150, 90, 60));
  EXPECT_EQ(readField<TableView>(table, "sort.column"), "1");
  EXPECT_TRUE(writeField<TableView>(table, "order", "[1, 0, 2]"));
  EXPECT_TRUE(writeField<TableView>(table, "reorderable", "true"));
  step();
  EXPECT_THAT(shown(), ElementsAre(1, 0, 2));
  EXPECT_TRUE(tableHeader(table, 0).has<Draggable>());
  EXPECT_TRUE(writeField<TableView>(table, "frozenColumns", "1"));
  step();
  EXPECT_FLOAT_EQ(body().get<detail::PinnedArea>().width, 90.0F);
  EXPECT_TRUE(writeField<TableView>(table, "cellCursor", "true"));
  EXPECT_TRUE(writeField<TableView>(table, "cursorColumn", "2"));
  step();
  EXPECT_TRUE(cell(0, 2).has<Focusable>());
  EXPECT_FALSE(cell(0, 2).has<OutOfTabOrder>());
}

// --- Screen readers ---

TEST_F(CellCursorTest, ScreenReadersGetAGridOfCellsAndGoToThem) {
  makeTable(TableView{.columns = threeColumns(), .selection = {.mode = SelectionMode::Multiple}, .order = {2, 0, 1}, .cellCursor = true});
  clickAt(center(cell(1, 1)));
  const std::vector<AccessNode> nodes = buildAccessTree(root, 1.0F, focused());
  const auto node = [&nodes](flecs::entity e) { return *std::ranges::find(nodes, e.id(), &AccessNode::id); };
  EXPECT_EQ(node(table).role, AccessRole::Grid);
  EXPECT_EQ(node(cell(1, 1)).role, AccessRole::GridCell);
  EXPECT_EQ(node(cell(1, 1)).name, "37");
  EXPECT_EQ(node(cell(1, 1)).columnIndex, 3) << "as shown";
  EXPECT_EQ(node(cell(1, 1)).rowIndex, 3) << "after the header";
  EXPECT_EQ(node(cell(1, 1)).selected, true);
  EXPECT_EQ(node(cell(2, 1)).selected, false);
  EXPECT_EQ(node(cell(1, 2)).name, "Shared") << "a cell of controls has its column's name";
  applyAccessActions(root, std::vector<AccessActionRequest>{{.action = AccessAction::Focus, .target = cell(2, 0).id()}});
  step();
  step();
  EXPECT_EQ(focused(), cell(2, 0));
  EXPECT_EQ(tableCursor(table), (TableCell{2, 0}));
}

TEST_F(TableViewTest, ScreenReadersGetTheColumnsAsTheyAreShownAndMoveThem) {
  makeTable(TableView{.columns = threeColumns(), .order = {2, 0, 1}, .reorderable = true});
  const std::vector<AccessNode> nodes = buildAccessTree(root, 1.0F, {});
  const auto node = [&nodes](flecs::entity e) { return *std::ranges::find(nodes, e.id(), &AccessNode::id); };
  EXPECT_THAT(node(header()).children, ElementsAre(tableHeader(table, 2).id(), tableHeader(table, 0).id(), tableHeader(table, 1).id()));
  EXPECT_EQ(node(tableHeader(table, 2)).columnIndex, 1);
  EXPECT_EQ(node(cell(1, 1)).columnIndex, 3);
  EXPECT_EQ(node(cell(1, 0)).columnIndex, 2);
  const std::vector<AccessCustomAction> first = node(tableHeader(table, 2)).customActions;
  ASSERT_EQ(first.size(), 1U);
  EXPECT_EQ(first[0].name, "Move right");
  EXPECT_EQ(node(tableHeader(table, 0)).customActions.size(), 2U);
  applyAccessActions(root, std::vector<AccessActionRequest>{{.action = AccessAction::Custom, .target = tableHeader(table, 2).id(), .custom = first[0].id}});
  step();
  EXPECT_THAT(moved, ElementsAre(std::array{2, 0, 1}));
  EXPECT_THAT(shown(), ElementsAre(0, 2, 1));
}

TEST_F(TableViewTest, ScreenReadersGetRowsCellsAndHeadersWithTheirPlaces) {
  makeTable(TableView{.columns = threeColumns(), .selection = {.mode = SelectionMode::Multiple, .keys = {500}, .current = 500}, .sort = {.column = 1, .descending = true}});
  for (int i = 0; i < 40; ++i) {
    step();
  }
  std::vector<AccessNode> nodes = buildAccessTree(root, 1.0F, {});
  const auto node = [&nodes](flecs::entity e) {
    const auto at = std::ranges::find(nodes, e.id(), &AccessNode::id);
    EXPECT_NE(at, nodes.end());
    return at != nodes.end() ? *at : AccessNode{};
  };
  const AccessNode grid = node(table);
  EXPECT_EQ(grid.role, AccessRole::Grid);
  EXPECT_TRUE(grid.multiselectable);
  EXPECT_EQ(grid.rowCount, kCount + 1);
  EXPECT_EQ(grid.columnCount, 3);
  ASSERT_EQ(grid.children.size(), rowCount() + 1) << "the header's row and the rows, no scroll view between";
  EXPECT_EQ(grid.children.front(), header().id());
  EXPECT_EQ(node(header()).role, AccessRole::Row);
  EXPECT_EQ(node(header()).rowIndex, 1);
  const AccessNode size = node(tableHeader(table, 1));
  EXPECT_EQ(size.role, AccessRole::ColumnHeader);
  EXPECT_EQ(size.name, "Size");
  EXPECT_EQ(size.columnIndex, 2);
  EXPECT_EQ(size.sort, AccessSort::Descending);
  EXPECT_THAT(size.actions, ::testing::Contains(AccessAction::Click));
  EXPECT_FALSE(node(tableHeader(table, 0)).sort.has_value());
  EXPECT_THAT(node(tableHeader(table, 2)).actions, IsEmpty());
  const AccessNode row = node(listRow(table, 500));
  EXPECT_EQ(row.role, AccessRole::Row);
  EXPECT_EQ(row.rowIndex, 502);
  EXPECT_EQ(row.selected, true);
  EXPECT_EQ(row.name, "File 500, 500");
  EXPECT_EQ(node(listRow(table, 499)).selected, false);
  EXPECT_EQ(row.children.size(), 3U);
  const AccessNode name = node(cell(500, 0));
  EXPECT_EQ(name.role, AccessRole::GridCell);
  EXPECT_EQ(name.name, "File 500");
  EXPECT_EQ(name.columnIndex, 1);
  EXPECT_TRUE(name.children.empty());
  EXPECT_EQ(node(cell(500, 2)).children.size(), 1U) << "the checkbox in it is a node of its own";
  // A reader's press on a header asks for sorting, on a row selects.
  const std::vector<AccessActionRequest> asked{{.action = AccessAction::Click, .target = size.id},
                                               {.action = AccessAction::Click, .target = listRow(table, 499).id()}};
  applyAccessActions(root, asked);
  EXPECT_THAT(sorts, ElementsAre(Pair(1, false)));
  EXPECT_THAT(selected(), ElementsAre(499));
  // Without a selection: cells to read.
  table.ensure<TableView>().selection = {};
  table.modified<TableView>();
  step();
  nodes = buildAccessTree(root, 1.0F, {});
  EXPECT_EQ(node(table).role, AccessRole::Table);
  EXPECT_EQ(node(cell(499, 0)).role, AccessRole::Cell);
  EXPECT_FALSE(node(listRow(table, 499)).selected.has_value());
}

}  // namespace
