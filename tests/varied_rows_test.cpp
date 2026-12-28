// SPDX-License-Identifier: MPL-2.0
// Rows of different heights in lists and tables: heights given by the program (rowHeights()) and
// rows as high as their content (fitRows); columns as wide as theirs (SizeRule::fit()).
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/list_view.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/table_view.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/settings/settings_store.hpp"
#include "plum/text/slug_font_data.hpp"
#include "ui_fixture.hpp"
#include "widgets/row_offsets.hpp"

namespace {

using namespace plum;
using ::testing::_;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

// --- Where rows begin ---

TEST(RowOffsetsTest, PlacesAddUpWithGapsAndUnknownRowsCountAsTheEstimate) {
  detail::RowOffsets rows;
  EXPECT_EQ(rows.size(), 0U);
  EXPECT_EQ(rows.top(0), 0.0);
  rows.setGap(2.0F);
  rows.assign({10.0F, -1.0F, 30.0F, -1.0F});
  rows.setEstimate(5.0F);
  EXPECT_EQ(rows.top(1), 12.0);
  EXPECT_EQ(rows.top(2), 19.0);
  EXPECT_EQ(rows.bottom(2), 49.0);
  EXPECT_EQ(rows.top(4), 58.0) << "where another one would begin";
  EXPECT_FALSE(rows.known(1));
  EXPECT_EQ(rows.height(1), 5.0F);
  rows.setHeight(1, 100.0F);
  EXPECT_EQ(rows.top(2), 114.0);
  rows.setEstimate(7.0F);
  EXPECT_EQ(rows.top(4), 155.0);
  EXPECT_EQ(rows.knownCount(), 3U);
  EXPECT_EQ(rows.slotAt(-5.0), 0U);
  EXPECT_EQ(rows.slotAt(12.0), 1U);
  EXPECT_EQ(rows.slotAt(113.0), 1U) << "the gap after a row is its";
  EXPECT_EQ(rows.slotAt(114.0), 2U);
  EXPECT_EQ(rows.slotAt(1.0e6), 3U);
}

TEST(RowOffsetsTest, AgreesWithAddingUpWhateverChanges) {
  std::mt19937 random{7};  // NOLINT(cert-msc51-cpp): the same each time
  for (const std::size_t count : {std::size_t{1}, std::size_t{63}, std::size_t{64}, std::size_t{65}, std::size_t{1000}}) {
    std::vector<float> heights(count, -1.0F);
    detail::RowOffsets rows;
    rows.setGap(3.0F);
    rows.assign(heights);
    float estimate = 0.0F;
    for (int i = 0; i < 300; ++i) {
      const std::size_t slot = random() % count;
      heights[slot] = static_cast<float>(random() % 60);
      rows.setHeight(slot, heights[slot]);
      if (i % 50 == 0) {
        estimate = static_cast<float>(random() % 40);
        rows.setEstimate(estimate);
      }
      const std::size_t probe = random() % (count + 1);
      double top = 0.0;
      for (std::size_t s = 0; s < probe; ++s) {
        top += static_cast<double>((heights[s] < 0.0F ? estimate : heights[s]) + 3.0F);
      }
      ASSERT_EQ(rows.top(probe), top) << count << ", " << i;
      if (probe < count) {
        ASSERT_EQ(rows.slotAt(top), probe) << count << ", " << i;
      }
    }
  }
}

// --- Lists ---

struct Note {
  int id{0};
  float height{20.0F};  // of its content
  std::string text{};
  friend bool operator==(const Note&, const Note&) = default;
};

constexpr float kView = 100.0F;
constexpr int kCount = 1000;
constexpr KeyModifiers kShift{.shift = true};

float heightOf(int id) { return 12.0F + static_cast<float>((id * 7) % 31); }

class VariedListTest : public testing_support::UiFixture {
 protected:
  void SetUp() override {
    setShortcutStyle(world, ShortcutStyle::Standard);
    font = std::make_shared<SlugFont>(FontFace{std::filesystem::path{PLUM_TEST_ASSETS_DIR "/fonts"} / "Inter-Regular.ttf"},
                                      U"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 .,-\u2026\u2303\u2304\u25B2\u25BC");
    ON_CALL(renderer, font(_)).WillByDefault([this](FontId) { return font; });
    notes.mutate([](std::vector<Note>& v) {
      for (int i = 0; i < kCount; ++i) {
        v.push_back({.id = i, .height = heightOf(i), .text = std::to_string(i)});
      }
    });
  }

  // With PLUM_VERIFY_LAYOUT (ctest sets it): no layout that was reused was out of date.
  void TearDown() override { EXPECT_EQ(world.get<LayoutCacheStats>().mismatches, 0U); }

  flecs::entity makeRow(flecs::entity parent, const State<Note>& note) {
    const flecs::entity row = spawn(parent, LayoutContainer{.direction = LayoutDirection::Column}, LayoutItem{SizeRule::grow(), SizeRule::fit()});
    const flecs::entity content = spawn(row, LayoutItem{SizeRule::fixed(50), SizeRule::fixed(note.peek().height)});
    bindWith<LayoutItem>(content, [note](LayoutItem& item) { item.height = SizeRule::fixed(note.get().height); });
    return row;
  }
  void makeList(bool given, SelectionMode mode = SelectionMode::Single, Transform2D placement = {.position = {50, 50}}, float gap = 0.0F,
                bool smooth = false) {
    list = spawn(root, placement, LayoutContainer{.direction = LayoutDirection::Column, .gap = gap, .align = LayoutAlign::Stretch},
                 LayoutItem{SizeRule::fixed(200), SizeRule::fixed(kView)}, ScrollContainer{.smooth = smooth},
                 ListView{.selection = {.mode = mode}, .fitRows = !given});
    bindRows(given);
    step();
  }
  void bindRows(bool given) {
    const auto row = [this](flecs::entity parent, const State<Note>& note) { return makeRow(parent, note); };
    const auto text = [](const Note& n) { return std::string_view{n.text}; };
    if (given) {
      bindList(list, notes, &Note::id, rowHeights([this](const Note& n) { return n.height * zoom.get(); }), row, text);
    } else {
      bindList(list, notes, &Note::id, row, text);
    }
  }

  void step(PointerState pointer = {}, std::vector<InputEvent> events = {}) {
    seconds += 1.0F;
    frame(std::move(pointer), std::move(events), seconds);
  }
  void key(Key k, KeyModifiers modifiers = {}) {
    step({}, {KeyEvent{.key = k, .action = KeyAction::Press, .modifiers = modifiers}});
    step();
    step();
  }
  void scrollTo(float y) {
    ScrollState& state = list.ensure<ScrollState>();
    state.offset.y = y;
    state.target.y = y;
    state.animating = false;
    list.modified<ScrollState>();
    step();
  }
  flecs::entity row(int id) { return listRow(list, itemKey(id)); }
  float offset() { return list.get<ScrollState>().offset.y; }
  float topOf(flecs::entity r) {
    return transformPoint(glm::inverse(list.get<WorldTransform2D>().matrix) * r.get<WorldTransform2D>().matrix, {0, 0}).y;
  }
  float bottomOf(flecs::entity r) { return topOf(r) + r.get<LayoutRect>().size.y; }
  std::vector<int> order() {
    std::vector<int> ids;
    for (const Note& n : notes.peek()) {
      ids.push_back(n.id);
    }
    return ids;
  }
  // The ids of the rows in view with their tops.
  std::vector<std::pair<int, float>> shown() {
    std::vector<std::pair<int, float>> found;
    for (const Note& n : notes.peek()) {
      const flecs::entity r = row(n.id);
      if (r.is_valid() && bottomOf(r) > 0.0F && topOf(r) < kView) {
        found.emplace_back(n.id, topOf(r));
      }
    }
    return found;
  }
  // Rows follow each other through the whole view, each as high as its content.
  // (Layout puts edges on whole pixels.)
  void expectFilled(const std::string& what, float scale = 1.0F) {
    SCOPED_TRACE(what);
    const float gap = list.get<LayoutContainer>().gap;
    const std::vector<std::pair<int, float>> rows = shown();
    ASSERT_FALSE(rows.empty());
    std::string all;
    for (const auto& [id, y] : rows) {
      all += std::to_string(id) + " at " + std::to_string(y) + ", ";
    }
    SCOPED_TRACE(all);
    EXPECT_LE(rows.front().second, gap + 0.01F);
    const std::vector<int> ids = order();
    auto at = std::ranges::find(ids, rows.front().first);
    float top = rows.front().second;
    for (const auto& [id, y] : rows) {
      ASSERT_NE(at, ids.end());
      EXPECT_EQ(id, *at++);
      EXPECT_NEAR(y, top, scale == 1.0F ? 0.01F : 1.0F) << id;
      const float height = notes.peek()[static_cast<std::size_t>(at - ids.begin()) - 1].height * scale;
      EXPECT_FLOAT_EQ(row(id).get<LayoutRect>().size.y, height) << id;
      top += height + gap;
    }
    EXPECT_TRUE(top >= kView - (scale == 1.0F ? 0.01F : 1.0F) || at == ids.end()) << top;
  }
  std::size_t rowCount() {
    std::size_t count = 0;
    list.children([&](flecs::entity child) { count += child.has<ListRow>() ? 1U : 0U; });
    return count;
  }
  std::vector<std::uint64_t> selected() { return list.get<ListView>().selection.keys; }
  void expectInView(int id) {
    ASSERT_TRUE(row(id).is_valid()) << id;
    EXPECT_GE(topOf(row(id)), -0.5F) << id;
    EXPECT_LE(bottomOf(row(id)), kView + 0.5F) << id;
  }

  std::shared_ptr<SlugFont> font;
  State<std::vector<Note>> notes;
  State<float> zoom{1.0F};
  flecs::entity list;
  float seconds{0.0F};
};

TEST_F(VariedListTest, GivenHeightsPutEveryRowExactlyWhereItIs) {
  makeList(true, SelectionMode::None, {}, 3.0F);
  float total = -3.0F;
  std::vector<float> tops;
  for (int i = 0; i < kCount; ++i) {
    tops.push_back(total + 3.0F);
    total += heightOf(i) + 3.0F;
  }
  EXPECT_FLOAT_EQ(list.get<ScrollState>().content.y, total) << "before any of it was seen";
  expectFilled("in the first frame");
  for (const int id : {500, 20, 998, 3}) {
    scrollTo(tops[static_cast<std::size_t>(id)]);
    if (id < 990) {
      EXPECT_NEAR(topOf(row(id)), 0.0F, 0.01F) << id;
    }
    expectFilled("after a jump, in that frame");
    EXPECT_FLOAT_EQ(list.get<ScrollState>().content.y, total);
    EXPECT_LE(rowCount(), 30U);
  }
}

TEST_F(VariedListTest, ARowWithAGivenHeightDoesNotGrowWithItsContent) {
  zoom.set(0.5F);
  makeList(true);
  expectFilled("rows lower than what is in them", 0.5F);
}

TEST_F(VariedListTest, GivenHeightsFollowAStateAndTheItemsAndTheViewStays) {
  makeList(true);
  scrollTo(5000.0F);
  const auto [first, top] = shown().front();
  zoom.set(2.0F);
  step();
  expectFilled("all rows twice as high", 2.0F);
  EXPECT_EQ(shown().front().first, first);
  zoom.set(1.0F);
  step();
  EXPECT_EQ(shown().front().first, first);
  EXPECT_NEAR(shown().front().second, top, 1.0F);
  // One far above.
  const std::vector<std::pair<int, float>> before = shown();
  notes.mutate([](std::vector<Note>& v) { v[2].height += 40.0F; });
  step();
  EXPECT_EQ(shown(), before);
  expectFilled("one row higher");
}

TEST_F(VariedListTest, RowsAsHighAsTheirContentFillTheViewInTheFirstFrame) {
  makeList(false, SelectionMode::None, {}, 4.0F);
  expectFilled("in the first frame");
  EXPECT_LE(rowCount(), 60U);
  EXPECT_GT(list.get<ScrollState>().content.y, 5000.0F) << "the others count";
  scrollTo(9000.0F);
  expectFilled("after a jump, in that frame");
  scrollTo(100.0F);
  expectFilled("after a jump back");
}

// The point of it: what is in view stays there while heights turn out to be others.
TEST_F(VariedListTest, WhatIsInViewDoesNotJumpWhileScrolling) {
  makeList(false);
  list.ensure<ListView>().rowHeight = 60.0F;  // far off on purpose
  list.modified<ListView>();
  step();
  const auto scrollBy = [&](float by, const std::string& what) {
    SCOPED_TRACE(what);
    const std::vector<std::pair<int, float>> before = shown();
    scrollTo(offset() + by);
    expectFilled("then");
    int common = 0;
    for (const auto& [id, top] : shown()) {
      const auto was = std::ranges::find(before, id, &std::pair<int, float>::first);
      if (was != before.end()) {
        EXPECT_NEAR(top, was->second - by, 0.01F) << id;
        ++common;
      }
    }
    EXPECT_GT(common, 0);
  };
  for (int i = 0; i < 60; ++i) {
    scrollBy(37.0F, "down " + std::to_string(i));
  }
  // Up through rows never seen: they come in above.
  scrollTo(20000.0F);
  for (int i = 0; i < 60; ++i) {
    scrollBy(-41.0F, "up " + std::to_string(i));
  }
}

// The container scrolls along when rows above the view turn out higher or lower: no move to ease.
TEST_F(VariedListTest, RowsMeasuredWhileScrollingDoNotEaseWithALayoutTransition) {
  makeList(false);
  list.set<LayoutTransition>({.seconds = 1.0F});
  step();
  scrollTo(8000.0F);
  step();
  for (int i = 0; i < 60; ++i) {
    ScrollState& state = list.ensure<ScrollState>();
    state.offset.y -= 15.0F;
    state.target.y = state.offset.y;
    list.modified<ScrollState>();
    seconds += 0.016F;
    frame({}, {}, seconds);
    for (const auto& [id, y] : shown()) {
      ASSERT_NEAR(y, row(id).get<Transform2D>().position.y, 0.01F) << "row " << id << ", frame " << i;
    }
  }
}

// Rows measured for the first time, rows that were another item's, and the spacers.
TEST_F(VariedListTest, SizesOfRowsThatComeIntoViewDoNotEaseWithALayoutTransition) {
  makeList(false);
  list.set<LayoutTransition>({.seconds = 1.0F});
  step();
  for (const float jump : {3000.0F, 8000.0F, 100.0F}) {
    scrollTo(jump);
    for (int i = 0; i < 40; ++i) {
      ScrollState& state = list.ensure<ScrollState>();
      state.offset.y += i < 20 ? 17.0F : -23.0F;
      state.target.y = state.offset.y;
      list.modified<ScrollState>();
      seconds += 0.016F;
      frame({}, {}, seconds);
      list.children([&](flecs::entity child) {
        if (const LayoutRect* rect = child.try_get<LayoutRect>()) {
          ASSERT_EQ(seenSize(child), rect->size) << (child.has<ListRow>() ? "row" : "spacer") << ", " << jump << ", frame " << i;
        }
      });
    }
  }
}

TEST_F(VariedListTest, ARowWhoseContentChangesInViewEasesWithTheOnesBelowIt) {
  makeList(false);
  list.set<LayoutTransition>({.seconds = 1.0F, .ease = ease::linear});
  step();
  const flecs::entity changed = row(1);
  const flecs::entity below = row(2);
  const float before = heightOf(1);
  notes.mutate([](std::vector<Note>& v) { v[1].height = 60.0F; });
  seconds += 0.001F;
  frame({}, {}, seconds);
  EXPECT_EQ(changed.get<LayoutRect>().size.y, 60.0F);
  EXPECT_NEAR(seenSize(changed)->y, before, 0.5F);
  seconds += 0.5F;
  frame({}, {}, seconds);
  EXPECT_NEAR(seenSize(changed)->y, (before + 60.0F) * 0.5F, 0.5F);
  EXPECT_NEAR(topOf(changed) + seenSize(changed)->y, topOf(below), 0.02F);
  step();
  step();
  expectFilled("arrived");
}

TEST_F(VariedListTest, RowsBelowOneThatIsRemovedEaseWithALayoutTransition) {
  makeList(false);
  list.set<LayoutTransition>({.seconds = 1.0F});
  step();
  const flecs::entity below = row(2);
  const float before = topOf(below);
  notes.mutate([](std::vector<Note>& v) { v.erase(v.begin()); });
  seconds += 0.001F;
  frame({}, {}, seconds);
  EXPECT_NEAR(topOf(below), before, 0.5F);
  step();
  step();
  EXPECT_NEAR(topOf(below), before - heightOf(0), 0.01F);
}

TEST_F(VariedListTest, TheEndsAreReachedWhateverTheEstimateWas) {
  for (const float estimate : {0.0F, 5.0F, 80.0F}) {
    SCOPED_TRACE(estimate);
    makeList(false);
    list.ensure<ListView>().rowHeight = estimate;
    list.modified<ListView>();
    step();
    scrollTo(1.0e6F);
    step();
    ASSERT_TRUE(row(kCount - 1).is_valid());
    EXPECT_NEAR(bottomOf(row(kCount - 1)), kView, 0.01F);
    expectFilled("at the end");
    // Up to the first row in steps, without a jump past it.
    for (int i = 0; i < 2000 && offset() > 0.0F; ++i) {
      scrollTo(std::max(offset() - 90.0F, 0.0F));
    }
    EXPECT_NEAR(topOf(row(0)), 0.0F, 0.01F);
    expectFilled("at the top");
    list.destruct();
    step();
  }
}

TEST_F(VariedListTest, ARowThatChangesItsHeightDoesNotMoveTheOnesInView) {
  makeList(false);
  scrollTo(3000.0F);
  const auto rows = shown();
  ASSERT_GE(rows.size(), 3U);
  const int second = rows[1].first;
  notes.mutate([&](std::vector<Note>& v) { v[static_cast<std::size_t>(second)].height += 15.0F; });
  step();
  EXPECT_NEAR(topOf(row(rows[0].first)), rows[0].second, 0.01F);
  EXPECT_NEAR(topOf(row(second)), rows[1].second, 0.01F);
  expectFilled("one is higher");
  // One that is above the view but has a row still.
  const int above = rows[0].first - 2;
  ASSERT_TRUE(row(above).is_valid());
  notes.mutate([&](std::vector<Note>& v) { v[static_cast<std::size_t>(above)].height += 25.0F; });
  step();
  EXPECT_NEAR(topOf(row(rows[0].first)), rows[0].second, 0.01F);
  expectFilled("one above is higher");
}

TEST_F(VariedListTest, HeightsStayWithTheirItemsWhenTheListIsSortedFilteredOrChanged) {
  for (const bool given : {false, true}) {
    SCOPED_TRACE(given);
    makeList(given);
    for (int i = 0; i < 30; ++i) {
      scrollTo(static_cast<float>(i) * 80.0F);
    }
    scrollTo(0.0F);
    const std::vector<Note> all = notes.peek();
    notes.mutate([](std::vector<Note>& v) { std::ranges::reverse(v); });
    step();
    expectFilled("reversed");
    notes.mutate([](std::vector<Note>& v) { std::erase_if(v, [](const Note& n) { return n.id % 3 != 0; }); });
    step();
    expectFilled("filtered");
    scrollTo(1.0e6F);
    step();
    expectFilled("at the end of it");
    notes.set(all);
    step();
    expectFilled("as before");
    scrollTo(0.0F);
    const float known = topOf(row(5));
    notes.mutate([](std::vector<Note>& v) { v.insert(v.begin() + 2, {.id = 5000, .height = 33.0F}); });
    step();
    expectFilled("one more");
    EXPECT_FLOAT_EQ(topOf(row(5)), known + 33.0F);
    notes.mutate([](std::vector<Note>& v) { v.erase(v.begin() + 1); });
    step();
    expectFilled("one less");
    notes.mutate([](std::vector<Note>& v) { v.clear(); });
    step();
    EXPECT_EQ(rowCount(), 0U);
    notes.set(all);
    step();
    expectFilled("there again");
    list.destruct();
    step();
  }
}

TEST_F(VariedListTest, TheKeyboardGoesThroughRowsOfAnyHeight) {
  for (const bool given : {false, true}) {
    SCOPED_TRACE(given);
    makeList(given);
    step({.position = center(row(1)), .primaryDown = true});
    step({.position = center(row(1))});
    EXPECT_THAT(selected(), ElementsAre(1));
    for (int id = 2; id < 40; ++id) {
      key(Key::Down);
      EXPECT_THAT(selected(), ElementsAre(id));
      expectInView(id);
    }
    // A page: as many as fit, the one it left stays in view.
    for (int i = 0; i < 20; ++i) {
      const int from = static_cast<int>(selected().front());
      key(Key::PageDown);
      const int to = static_cast<int>(selected().front());
      EXPECT_GT(to, from);
      expectInView(to);
      float between = 0.0F;
      for (int id = from; id <= to; ++id) {
        between += heightOf(id);
      }
      EXPECT_LE(between, kView + 0.5F) << from << " to " << to;
      if (given) {
        EXPECT_GT(between + heightOf(to + 1), kView + 0.5F);
      }
    }
    key(Key::End);
    EXPECT_THAT(selected(), ElementsAre(kCount - 1));
    expectInView(kCount - 1);
    expectFilled("after End");
    for (int i = 0; i < 20; ++i) {
      const auto from = selected().front();
      key(Key::PageUp);
      EXPECT_LT(selected().front(), from);
      expectInView(static_cast<int>(selected().front()));
    }
    key(Key::Up);
    expectInView(static_cast<int>(selected().front()));
    key(Key::Home);
    EXPECT_THAT(selected(), ElementsAre(0));
    expectInView(0);
    list.destruct();
    step();
  }
}

TEST_F(VariedListTest, TypingAndScrollToItemReachRowsNeverSeen) {
  for (const bool given : {false, true}) {
    for (const bool smooth : {false, true}) {
      SCOPED_TRACE(::testing::Message() << given << smooth);
      makeList(given, SelectionMode::Single, {.position = {50, 50}}, 2.0F, smooth);
      const auto settle = [&] {
        for (int i = 0; i < 120; ++i) {
          seconds += 1.0F / 60.0F;
          frame({}, {}, seconds);
        }
      };
      scrollToItem(list, itemKey(700));
      settle();
      expectInView(700);
      expectFilled("far down");
      scrollToItem(list, itemKey(300));
      settle();
      expectInView(300);
      expectFilled("back up");
      ui.focus().focus(row(300));
      frame({}, {TextEvent{U'7'}, TextEvent{U'7'}, TextEvent{U'9'}}, seconds);
      settle();
      EXPECT_THAT(selected(), ElementsAre(779));
      expectInView(779);
      expectFilled("at what was typed");
      list.destruct();
      step();
    }
  }
}

TEST_F(VariedListTest, TheWheelInterruptsTheWayToAnItem) {
  makeList(false, SelectionMode::Single, {.position = {50, 50}}, 0.0F, true);
  scrollToItem(list, itemKey(900));
  for (int i = 0; i < 6; ++i) {
    seconds += 1.0F / 60.0F;
    frame({}, {}, seconds);
  }
  const float at = offset();
  EXPECT_GT(at, 0.0F);
  ScrollState& state = list.ensure<ScrollState>();
  state.animating = false;
  state.target = state.offset;
  list.modified<ScrollState>();
  const int first = shown().front().first;
  for (int i = 0; i < 60; ++i) {
    seconds += 1.0F / 60.0F;
    frame({}, {}, seconds);
  }
  EXPECT_NEAR(shown().front().first, first, 1) << "it does not go on";
}

TEST_F(VariedListTest, TheScrollbarsThumbIsHeldWhileHeightsTurnOut) {
  makeList(false);
  const glm::vec4 thumb = scrollbarThumb(list.get<ScrollContainer>(), list.get<ScrollState>(), 1);
  glm::vec2 on = glm::vec2{50.0F} + glm::vec2{thumb.x + (thumb.z * 0.5F), thumb.y + (thumb.w * 0.5F)};
  step({.position = on, .primaryDown = true});
  for (int i = 0; i < 10; ++i) {
    on.y += 4.0F;
    step({.position = on, .primaryDown = true});
    expectFilled("dragged");
    step({.position = on, .primaryDown = true});
    const auto rows = shown();
    step({.position = on, .primaryDown = true});
    EXPECT_EQ(shown(), rows) << "a pointer that rests moves nothing";
  }
  on.y = 400.0F;
  step({.position = on, .primaryDown = true});
  step({.position = on, .primaryDown = true});
  step({.position = on});
  expectInView(kCount - 1);
}

TEST_F(VariedListTest, ClicksMeetTheRowUnderThePointerInATurnedAndScaledList) {
  for (const bool given : {false, true}) {
    makeList(given, SelectionMode::Single, {.position = {400, 100}, .rotation = 0.6F, .scale = {1.5F, 1.5F}});
    scrollTo(4000.0F);
    for (const auto& [id, top] : shown()) {
      if (top < 1.0F || top + heightOf(id) > kView - 1.0F) {
        continue;
      }
      const glm::vec2 at = transformPoint(list.get<WorldTransform2D>().matrix, {150.0F, top + heightOf(id) - 1.0F});
      step({.position = at, .primaryDown = true});
      step({.position = at});
      EXPECT_THAT(selected(), ElementsAre(static_cast<std::uint64_t>(id)));
    }
    list.destruct();
    step();
  }
}

TEST_F(VariedListTest, OutsideAScrollContainerEveryItemHasARow) {
  notes.mutate([](std::vector<Note>& v) { v.resize(60); });
  for (const bool given : {false, true}) {
    list = spawn(root, Transform2D{}, ListView{.fitRows = !given}, LayoutContainer{.direction = LayoutDirection::Column});
    bindRows(given);
    step();
    EXPECT_EQ(rowCount(), 60U);
    EXPECT_FLOAT_EQ(row(59).get<LayoutRect>().size.y, heightOf(59));
    list.destruct();
    step();
  }
}

TEST_F(VariedListTest, TheWayHeightsAreFoundCanChange) {
  makeList(false);
  scrollTo(2000.0F);
  bindRows(true);
  step();
  expectFilled("given");
  ListView& view = list.ensure<ListView>();
  view.fitRows = false;
  list.modified<ListView>();
  bindRows(false);
  view.rowHeight = 50.0F;
  step();
  EXPECT_FLOAT_EQ(list.get<ScrollState>().content.y, kCount * 50.0F) << "uniform";
  list.ensure<ListView>().fitRows = true;
  list.modified<ListView>();
  step();
  step();
  expectFilled("fitted");
}

class WrappedListTest : public VariedListTest {
 protected:
  void SetUp() override {
    VariedListTest::SetUp();
    notes.mutate([](std::vector<Note>& v) {
      for (Note& n : v) {
        n.text = "Note";
        for (int i = 0; i < (n.id * 5) % 23; ++i) {
          n.text += " and more";
        }
      }
    });
  }
  void makeList() {
    list = spawn(root, Transform2D{}, LayoutContainer{.direction = LayoutDirection::Column, .align = LayoutAlign::Stretch},
                 LayoutItem{SizeRule::fixed(200), SizeRule::fixed(kView)}, ScrollContainer{.smooth = false},
                 ListView{.fitRows = true}, Persist{"notes"});
    bindList(list, notes, &Note::id, [](flecs::entity parent, const State<Note>& note) {
      const flecs::entity row = spawn(parent, LayoutContainer{}, LayoutItem{SizeRule::grow(), SizeRule::fit()});
      const flecs::entity text = spawn(row, TextVisual{.size = 12.0F, .wrap = true}, LayoutItem{SizeRule::grow(), SizeRule::fit()});
      bindText(text, [note] { return note.get().text; });
      return row;
    });
    step();
    step();
  }
  // The rows in view follow each other.
  void expectWhole(const std::string& what) {
    SCOPED_TRACE(what);
    const auto rows = shown();
    ASSERT_FALSE(rows.empty());
    EXPECT_LE(rows.front().second, 0.01F);
    for (std::size_t i = 1; i < rows.size(); ++i) {
      EXPECT_EQ(rows[i].first, rows[i - 1].first + 1);
      EXPECT_NEAR(rows[i].second, bottomOf(row(rows[i - 1].first)), 1.0F);  // on whole pixels
    }
    EXPECT_GE(bottomOf(row(rows.back().first)), kView - 0.01F);
  }
};

TEST_F(WrappedListTest, AnotherWidthOrTextSizeMeasuresRowsAnewAndTheFirstRowStays) {
  makeList();
  const float line = row(0).get<LayoutRect>().size.y;
  EXPECT_GT(row(4).get<LayoutRect>().size.y, line * 3.0F) << "it wraps";
  for (int i = 0; i < 40; ++i) {
    scrollTo(offset() + 70.0F);
  }
  const float wide = list.get<ScrollState>().content.y;
  const int first = shown().front().first;
  for (const float width : {110.0F, 300.0F, 200.0F}) {
    list.ensure<LayoutItem>().width = SizeRule::fixed(width);
    list.modified<LayoutItem>();
    step();
    step();
    expectWhole("another width");
    EXPECT_EQ(shown().front().first, first) << width;
    if (width < 200.0F) {
      EXPECT_GT(list.get<ScrollState>().content.y, wide * 1.2F) << "what is not in view counts anew too";
    }
  }
}

TEST_F(WrappedListTest, NothingGoesBackAndForthOnceTheListStands) {
  // A height at which all rows just fit or just do not.
  for (int count = 1; count < 12; ++count) {
    notes.mutate([&](std::vector<Note>& v) {
      v.resize(static_cast<std::size_t>(count));
      for (int i = 0; i < count; ++i) {
        v[static_cast<std::size_t>(i)] = {.id = i, .text = "Note and more and more and more and more"};
      }
    });
    makeList();
    const glm::vec2 content = list.get<ScrollState>().content;
    (void)ui.nextFrameIn(world);  // forgets what finding the heights asked for
    const float height = row(0).get<LayoutRect>().size.y;
    for (int i = 0; i < 5; ++i) {
      step();
      EXPECT_EQ(list.get<ScrollState>().content, content);
      EXPECT_EQ(row(0).get<LayoutRect>().size.y, height);
      EXPECT_EQ(ui.nextFrameIn(world), std::numeric_limits<float>::infinity()) << count << ", " << i;
    }
    list.destruct();
    step();
  }
}

TEST_F(WrappedListTest, ThePlaceComesBackAfterARestartByItsItem) {
  SettingsStore store;
  ui.setSettings(&store);
  makeList();
  for (int i = 0; i < 60; ++i) {
    scrollTo(offset() + 83.0F);
  }
  step();
  const auto before = shown();
  ASSERT_GT(before.front().first, 20);
  ASSERT_TRUE(store.get<std::vector<std::string>>("notes/row").has_value());
  list.destruct();
  step();
  makeList();
  step();
  EXPECT_EQ(shown().front().first, before.front().first);
  EXPECT_NEAR(shown().front().second, before.front().second, 1.01F);
  expectWhole("after the restart");
  scrollTo(0.0F);
  step();
  EXPECT_FALSE(store.get<std::vector<std::string>>("notes/row").has_value());
}

// Whatever happens to a list, the rows in view follow each other and fill it.
TEST_F(VariedListTest, RandomChangesLeaveNoHolesAndNoOverlaps) {
  int next = 10000;
  for (const bool given : {false, true}) {
    std::mt19937 random{given ? 11U : 5U};  // NOLINT(cert-msc51-cpp): the same each time
    makeList(given, SelectionMode::Single, {.position = {50, 50}}, 2.0F);
    for (int i = 0; i < 400; ++i) {
      const auto pick = [&] { return random() % notes.peek().size(); };
      switch (random() % 8) {
        case 0:
          notes.mutate([&](std::vector<Note>& v) { v.insert(v.begin() + static_cast<std::ptrdiff_t>(random() % v.size()), {.id = next++, .height = static_cast<float>(5 + (random() % 90))}); });
          break;
        case 1:
          notes.mutate([&](std::vector<Note>& v) { v.erase(v.begin() + static_cast<std::ptrdiff_t>(random() % v.size())); });
          break;
        case 2:
          notes.mutate([&](std::vector<Note>& v) { v[random() % v.size()].height = static_cast<float>(5 + (random() % 90)); });
          break;
        case 3:
          scrollTo(static_cast<float>(random() % 40000));
          break;
        case 4:
          scrollToItem(list, itemKey(notes.peek()[pick()].id));
          break;
        case 5: {
          const auto rows = shown();
          notes.mutate([&](std::vector<Note>& v) {
            for (Note& n : v) {
              if (n.id == rows.front().first) {
                n.height = static_cast<float>(5 + (random() % 90));
              }
            }
          });
          break;
        }
        default:
          scrollTo(std::max(offset() + static_cast<float>(random() % 300) - 150.0F, 0.0F));
      }
      step();
      step();
      expectFilled("step " + std::to_string(i));
      if (HasFailure()) {
        return;
      }
    }
    list.destruct();
    step();
  }
}

// --- Tables ---

class VariedTableTest : public WrappedListTest {
 protected:
  static std::vector<TableColumn> columns() {
    return {{.title = "Id", .width = SizeRule::fixed(50), .sortable = true},
            {.title = "Text", .sortable = true},
            {.title = "Size", .width = SizeRule::fixed(60), .align = LayoutJustify::End}};
  }
  void makeTable(TableView view, bool given = false, Transform2D placement = {.position = {50, 50}}) {
    table = spawn(root, placement, LayoutItem{SizeRule::fixed(300), SizeRule::fixed(200)}, std::move(view));
    const auto id = [](const Note& n) { return std::to_string(n.id); };
    const auto text = editable(&Note::text);
    const auto size = [](const Note& n) { return std::to_string(n.text.size()); };
    if (given) {
      bindTable(table, notes, &Note::id, rowHeights([](const Note& n) { return heightOf(n.id); }), id, text, size);
    } else {
      bindTable(table, notes, &Note::id, id, text, size);
    }
    step();
    step();
    list = body();
    list.ensure<ScrollContainer>().smooth = false;
  }
  flecs::entity body() {
    flecs::entity found;
    table.children([&](flecs::entity child) {
      if (child.has<ScrollContainer>() && child.get<ScrollContainer>().vertical) {
        found = child;
      }
    });
    return found;
  }
  flecs::entity cell(int id, int column) { return tableCell(table, itemKey(id), column); }
  static flecs::entity textIn(flecs::entity e) {
    flecs::entity found;
    e.children([&](flecs::entity child) { found = child.has<TextVisual>() ? child : found; });
    return found;
  }
  flecs::entity tableRow(int id) { return listRow(table, itemKey(id)); }
  float width(int column) { return tableHeader(table, column).get<LayoutRect>().size.x; }
  std::vector<int> inView() {
    std::vector<int> ids;
    for (const Note& n : notes.peek()) {
      const flecs::entity r = tableRow(n.id);
      if (r.is_valid() && bottomOf(r) > 0.0F && topOf(r) < list.get<LayoutRect>().size.y) {
        ids.push_back(n.id);
      }
    }
    return ids;
  }
  // The rows in view follow each other, and their cells stand under their headers.
  void expectTable(const std::string& what) {
    SCOPED_TRACE(what);
    const std::vector<int> ids = inView();
    ASSERT_FALSE(ids.empty());
    EXPECT_LE(topOf(tableRow(ids.front())), 0.01F);
    EXPECT_GE(bottomOf(tableRow(ids.back())), std::min(list.get<LayoutRect>().size.y, list.get<ScrollState>().content.y) - 1.0F);
    for (std::size_t i = 0; i < ids.size(); ++i) {
      if (i > 0) {
        EXPECT_NEAR(topOf(tableRow(ids[i])), bottomOf(tableRow(ids[i - 1])), 1.0F) << ids[i];
      }
      for (int c = 0; c < 3; ++c) {
        const float left = transformPoint(glm::inverse(tableHeader(table, c).get<WorldTransform2D>().matrix) * cell(ids[i], c).get<WorldTransform2D>().matrix, {0, 0}).x;
        EXPECT_NEAR(left, 0.0F, 0.01F);
        EXPECT_FLOAT_EQ(cell(ids[i], c).get<LayoutRect>().size.x, width(c));
      }
    }
  }
  void drag(glm::vec2 from, glm::vec2 to) {
    step({.position = from, .primaryDown = true});
    step({.position = (from + to) * 0.5F, .primaryDown = true});
    step({.position = to, .primaryDown = true});
    step({.position = to});
    step();
  }
  glm::vec2 divider(int column) {
    const flecs::entity title = tableHeader(table, column);
    return transformPoint(title.get<WorldTransform2D>().matrix, title.get<LayoutRect>().size * glm::vec2{1.0F, 0.5F});
  }
  flecs::entity table;
};

TEST_F(VariedTableTest, RowsAreAsHighAsTheirWrappedTexts) {
  makeTable({.columns = columns(), .fitRows = true});
  expectTable("in the first frames");
  const float line = tableRow(0).get<LayoutRect>().size.y;
  EXPECT_GT(tableRow(4).get<LayoutRect>().size.y, line * 1.8F);
  EXPECT_LT(tableRow(4).get<LayoutRect>().size.y, line * 12.0F);
  // The cells begin at the top; numbers stand at the right.
  EXPECT_NEAR(topOf(textIn(cell(4, 0))), topOf(textIn(cell(4, 1))), 0.01F);
  EXPECT_EQ(textIn(cell(4, 2)).get<TextVisual>().align, TextAlign::Right);
  scrollTo(8000.0F);
  expectTable("after a jump");
}

TEST_F(VariedTableTest, ColumnsTheUserMakesNarrowerMakeRowsHigher) {
  makeTable({.columns = columns(), .fitRows = true, .reorderable = true});
  scrollTo(3000.0F);
  const int first = inView().front();
  const float before = tableRow(first).get<LayoutRect>().size.y;
  drag(divider(1) - glm::vec2{1, 0}, divider(1) - glm::vec2{91, 0});
  EXPECT_FLOAT_EQ(width(1), 100.0F);
  expectTable("narrower");
  EXPECT_EQ(inView().front(), first) << "the first row stays";
  EXPECT_GT(tableRow(first).get<LayoutRect>().size.y, before);
  // In another order.
  drag(center(tableHeader(table, 1)), center(tableHeader(table, 0)) - glm::vec2{20, 0});
  EXPECT_THAT(table.get<TableView>().order, ElementsAre(1, 0, 2));
  expectTable("in another order");
  table.ensure<TableView>().textSize = 22.0F;
  table.modified<TableView>();
  step();
  step();
  expectTable("in larger text");
}

TEST_F(VariedTableTest, RowsOfAnotherTextSizeHaveTheirHeightsAtOnceWithALayoutTransition) {
  makeTable({.columns = columns(), .fitRows = true});
  list.set<LayoutTransition>({.seconds = 1.0F});
  step();
  const float before = tableRow(4).get<LayoutRect>().size.y;
  table.ensure<TableView>().textSize = 22.0F;
  table.modified<TableView>();
  for (int i = 0; i < 4; ++i) {
    seconds += 0.016F;
    frame({}, {}, seconds);
    for (const int id : inView()) {
      EXPECT_EQ(seenSize(tableRow(id)), tableRow(id).get<LayoutRect>().size) << "row " << id << ", frame " << i;
      EXPECT_NEAR(topOf(tableRow(id)), tableRow(id).get<Transform2D>().position.y, 0.01F) << "row " << id << ", frame " << i;
    }
  }
  EXPECT_GT(tableRow(4).get<LayoutRect>().size.y, before);
}

// Titles, cells and the rows that get higher stay with the divider.
TEST_F(VariedTableTest, ADraggedDividerIsNotEasedByALayoutTransition) {
  makeTable({.columns = columns(), .fitRows = true});
  for (const flecs::entity e : {table, list, tableHeader(table, 0).parent()}) {
    e.set<LayoutTransition>({.seconds = 1.0F});
  }
  step();
  const auto expectStill = [&](const std::string& what) {
    SCOPED_TRACE(what);
    const auto still = [](flecs::entity e) {
      EXPECT_EQ(seenSize(e), e.get<LayoutRect>().size);
      const glm::mat3 parent = e.parent().get<WorldTransform2D>().matrix;
      const glm::vec2 seen = transformPoint(glm::inverse(parent) * e.get<WorldTransform2D>().matrix, {0, 0});
      EXPECT_NEAR(glm::distance(seen, e.get<Transform2D>().position), 0.0F, 0.01F);
    };
    for (const int id : inView()) {
      still(tableRow(id));
    }
    for (int c = 0; c < 3; ++c) {
      still(tableHeader(table, c));
    }
  };
  const float height = tableRow(4).get<LayoutRect>().size.y;
  const glm::vec2 from = divider(1) - glm::vec2{1, 0};
  const auto hold = [&](float by) {
    seconds += 0.016F;
    frame({.position = from - glm::vec2{by, 0}, .primaryDown = true}, {}, seconds);
  };
  hold(0.0F);
  for (int i = 1; i <= 9; ++i) {
    hold(10.0F * static_cast<float>(i));
    expectStill("dragged by " + std::to_string(i * 10));
  }
  hold(90.0F);
  EXPECT_FLOAT_EQ(width(1), 100.0F);
  EXPECT_GT(tableRow(4).get<LayoutRect>().size.y, height);
  expectStill("held");
}

TEST_F(VariedTableTest, GivenHeightsHoldAndTheTextIsCutOff) {
  makeTable({.columns = columns(), .selection = {.mode = SelectionMode::Single}}, true);
  float total = 0.0F;
  for (int i = 0; i < kCount; ++i) {
    total += heightOf(i);
  }
  EXPECT_FLOAT_EQ(list.get<ScrollState>().content.y, total);
  expectTable("in the first frames");
  scrollTo(total / 2.0F);
  expectTable("in the middle");
  for (const int id : inView()) {
    EXPECT_FLOAT_EQ(tableRow(id).get<LayoutRect>().size.y, heightOf(id));
    EXPECT_FLOAT_EQ(cell(id, 1).get<LayoutRect>().size.y, heightOf(id)) << "and so are its cells";
  }
}

TEST_F(VariedTableTest, AColumnThatFitsIsAsWideAsTheWidestContentSeenAndDoesNotGetNarrower) {
  std::vector<TableColumn> fitting = columns();
  fitting[1].width = SizeRule::fit();
  notes.mutate([](std::vector<Note>& v) {
    for (Note& n : v) {
      n.text = std::string(static_cast<std::size_t>(5 + (n.id / 25)), 'a');
    }
  });
  makeTable({.columns = fitting, .rowHeight = 30.0F});
  expectTable("in the first frames");
  EXPECT_FLOAT_EQ(tableRow(3).get<LayoutRect>().size.y, 30.0F);
  const float first = width(1);
  // Not cut off: the text has its natural width.
  EXPECT_GE(textIn(cell(3, 1)).get<LayoutRect>().size.x, 5.0F * 5.0F);
  scrollTo(400.0F * 30.0F);
  step();
  const float wider = width(1);
  EXPECT_GT(wider, first * 1.5F);
  expectTable("further down");
  scrollTo(0.0F);
  step();
  EXPECT_FLOAT_EQ(width(1), wider) << "it stays";
    // A double click on the divider: by what is in view now.
  const glm::vec2 at = divider(1) - glm::vec2{1, 0};
  for (int i = 0; i < 2; ++i) {
    frame({.position = at, .primaryDown = true}, {}, seconds + 0.1F);
    frame({.position = at}, {}, seconds + 0.2F);
  }
  step();
  step();
  EXPECT_LT(width(1), wider);
  expectTable("fitted anew");
  // The user's width goes before.
  drag(divider(1) - glm::vec2{1, 0}, divider(1) + glm::vec2{29, 0});
  const float dragged = width(1);
  scrollTo(400.0F * 30.0F);
  step();
  EXPECT_FLOAT_EQ(width(1), dragged);
}

TEST_F(VariedTableTest, AFunctionGivesColumnsTheirWidths) {
  makeTable({.columns = columns(), .fitRows = true, .columnWidth = [](int column, float room) { return column == 0 ? room / 4.0F : 0.0F; }});
  EXPECT_FLOAT_EQ(width(0), 75.0F);
  EXPECT_FLOAT_EQ(width(1), 300.0F - 75.0F - 60.0F);
  expectTable("by the function");
  table.ensure<LayoutItem>().width = SizeRule::fixed(400);
  table.modified<LayoutItem>();
  step();
  step();
  EXPECT_FLOAT_EQ(width(0), 100.0F);
  expectTable("in a wider table");
}

TEST_F(VariedTableTest, BothFitTogether) {
  std::vector<TableColumn> fitting = columns();
  fitting[0].width = SizeRule::fit();
  makeTable({.columns = fitting, .fitRows = true});
  expectTable("in the first frames");
  scrollTo(1.0e6F);
  step();
  step();
  expectTable("at the end");
  EXPECT_NEAR(bottomOf(tableRow(kCount - 1)), list.get<LayoutRect>().size.y, 1.0F);
  EXPECT_FALSE(textIn(cell(kCount - 1, 0)).get<TextVisual>().wrap);
  EXPECT_TRUE(textIn(cell(kCount - 1, 1)).get<TextVisual>().wrap);
}

TEST_F(VariedTableTest, FrozenColumnsStayAndRowsKeepOneHeightAcross) {
  makeTable({.columns = columns(), .fitRows = true, .widths = {0, 400}, .frozenColumns = 1});
  scrollTo(2000.0F);
  table.children([&](flecs::entity child) {
    if (child.has<ScrollContainer>()) {
      child.ensure<ScrollState>().offset.x = 90.0F;
      child.modified<ScrollState>();
    }
  });
  step();
  step();
  expectTable("scrolled sideways");
}

TEST_F(VariedTableTest, TheCellCursorAndEditingWorkInRowsOfAnyHeight) {
  for (const bool given : {false, true}) {
    SCOPED_TRACE(given);
    makeTable({.columns = columns(), .selection = {.mode = SelectionMode::Single}, .fitRows = !given, .cellCursor = true}, given);
    const glm::vec2 at = transformPoint(cell(1, 1).get<WorldTransform2D>().matrix, {5, 5});
    step({.position = at, .primaryDown = true});
    step({.position = at});
    step();
    EXPECT_EQ(ui.focus().focused(), cell(1, 1));
    for (int id = 2; id < 14; ++id) {
      key(Key::Down);
      EXPECT_EQ(ui.focus().focused(), cell(id, 1)) << id;
      EXPECT_GE(topOf(tableRow(id)), -0.5F);
    }
    const float height = tableRow(13).get<LayoutRect>().size.y;
    const float top = topOf(tableRow(13));
    key(Key::F2);
    flecs::entity field;
    world.each([&](flecs::entity e, const TextField&) { field = e; });
    ASSERT_TRUE(field.is_valid());
    EXPECT_FLOAT_EQ(tableRow(13).get<LayoutRect>().size.y, height) << "the row stays as it is";
    EXPECT_NEAR(topOf(tableRow(13)), top, 1.0F);
    type(U"Short");
    key(Key::Enter);
    EXPECT_EQ(notes.peek()[13].text, "Short");
    EXPECT_EQ(ui.focus().focused(), cell(14, 1));
    if (!given) {
      EXPECT_LT(tableRow(13).get<LayoutRect>().size.y, height) << "as high as the text now";
    }
    expectTable("after the edit");
    key(Key::End, {.control = true});
    EXPECT_EQ(ui.focus().focused(), cell(kCount - 1, 2));
    EXPECT_NEAR(bottomOf(tableRow(kCount - 1)), list.get<LayoutRect>().size.y, 1.0F);
    key(Key::F2);
    key(Key::PageUp, kShift);
    expectTable("a page up");
    table.destruct();
    step();
  }
}

TEST_F(VariedTableTest, ScreenReadersGetTheRowsPlacesAndNumbers) {
  for (const bool given : {false, true}) {
    makeTable({.columns = columns(), .selection = {.mode = SelectionMode::Single}, .fitRows = !given}, given,
              {.position = {300, 100}, .rotation = 0.4F});
    scrollTo(5000.0F);
    const std::vector<AccessNode> nodes = buildAccessTree(root, 1.0F, {});
    int found = 0;
    for (const int id : inView()) {
      const flecs::entity r = tableRow(id);
      const auto node = std::ranges::find(nodes, r.id(), &AccessNode::id);
      ASSERT_NE(node, nodes.end()) << id;
      EXPECT_EQ(node->rowIndex, id + 2) << "the header is the first";
      const ClipRect box = transformedBounds(r.get<WorldTransform2D>().matrix, {0, 0}, r.get<LayoutRect>().size);
      EXPECT_NEAR(node->min.y, box.min.y, 0.01F);
      EXPECT_NEAR(node->max.y, box.max.y, 0.01F);
      ++found;
    }
    EXPECT_GE(found, 3);
    table.destruct();
    step();
  }
}

TEST_F(VariedTableTest, ClicksMeetTheCellUnderThePointerInATurnedAndScaledTable) {
  for (const bool given : {false, true}) {
    makeTable({.columns = columns(), .selection = {.mode = SelectionMode::Single}, .fitRows = !given, .cellCursor = true}, given,
              {.position = {400, 50}, .rotation = 0.6F, .scale = {1.5F, 1.5F}});
    scrollTo(4000.0F);
    for (const int id : inView()) {
      const flecs::entity r = tableRow(id);
      if (topOf(r) < 1.0F || bottomOf(r) > list.get<LayoutRect>().size.y - 1.0F) {
        continue;
      }
      const glm::vec2 at = transformPoint(cell(id, 1).get<WorldTransform2D>().matrix, cell(id, 1).get<LayoutRect>().size - glm::vec2{2, 2});
      step({.position = at, .primaryDown = true});
      step({.position = at});
      EXPECT_EQ(ui.focus().focused(), cell(id, 1)) << id;
    }
    table.destruct();
    step();
  }
}

TEST_F(VariedTableTest, TheThemesTextSizeMeasuresRowsAnew) {
  makeTable({.columns = columns(), .fitRows = true});
  scrollTo(3000.0F);
  const int first = inView().front();
  const float before = tableRow(first).get<LayoutRect>().size.y;
  Theme theme = themeOf(world);
  theme.textSize *= 1.5F;
  world.set<Theme>(theme);
  step();
  step();
  EXPECT_EQ(inView().front(), first);
  EXPECT_GT(tableRow(first).get<LayoutRect>().size.y, before * 1.3F);
  expectTable("in larger text");
}

TEST_F(VariedTableTest, ThePlaceOfATableComesBackByItsItem) {
  SettingsStore store;
  ui.setSettings(&store);
  const auto make = [this] {
    table = spawn(root, Transform2D{}, LayoutItem{SizeRule::fixed(300), SizeRule::fixed(200)}, Persist{"log"},
                  TableView{.columns = columns(), .fitRows = true});
    bindTable(table, notes, &Note::id, [](const Note& n) { return std::to_string(n.id); }, &Note::text, [](const Note&) { return "1"; });
    step();
    step();
    list = body();
  };
  make();
  for (int i = 0; i < 60; ++i) {
    scrollTo(offset() + 83.0F);
  }
  step();
  const int first = inView().front();
  const float top = topOf(tableRow(first));
  ASSERT_GT(first, 20);
  table.destruct();
  step();
  make();
  EXPECT_EQ(inView().front(), first);
  EXPECT_NEAR(topOf(tableRow(first)), top, 1.01F);
  expectTable("after the restart");
}

TEST_F(VariedTableTest, SortingKeepsHeightsWithTheirRowsAndTheHeaderFits) {
  makeTable({.columns = columns(), .fitRows = true});
  for (int i = 0; i < 30; ++i) {
    scrollTo(offset() + 90.0F);
  }
  scrollTo(0.0F);
  const float height = tableRow(3).get<LayoutRect>().size.y;
  notes.mutate([](std::vector<Note>& v) { std::ranges::stable_sort(v, std::ranges::greater{}, [](const Note& n) { return n.id % 7; }); });
  step();
  expectTable("sorted");
  scrollToItem(table, itemKey(3));
  step();
  step();
  step();
  ASSERT_TRUE(tableRow(3).is_valid());
  EXPECT_FLOAT_EQ(tableRow(3).get<LayoutRect>().size.y, height);
  expectTable("at the row looked for");
}

}  // namespace
