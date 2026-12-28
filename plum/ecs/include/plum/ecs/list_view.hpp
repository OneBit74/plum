// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#include <flecs.h>

#include "plum/core/state.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/linked.hpp"
#include "plum/ecs/selection.hpp"

namespace plum {

/// A long list: one row per item of a State<std::vector<T>>, as bindEach() makes them, but
/// rows exist only for what a scroll container shows and a few more on each side. Bind its
/// items with bindList(). The entity becomes a column (unless it has a LayoutContainer) and
/// may be the ScrollContainer itself or be anywhere in one, with other things before and
/// after its rows; outside a vertical ScrollContainer every item has a row.
///
/// All rows have one height, unless `fitRows` says that each is as high as its content, or the
/// program gives every row its height (rowHeights()). A row that has or holds the focus or the press stays while it is
/// scrolled away, and so does the current item's; any other row is deleted then and made
/// again when it comes back, so what is to last belongs into the item, not into the row.
///
/// With a selection mode other than None, rows take part in the list: a click selects (Ctrl
/// or Cmd adds or removes, Shift takes a range), a double click or Enter activates
/// (ListActivated), and the list is one Tab stop in which Up, Down, PageUp, PageDown, Home and
/// End move, with Shift taking the items on the way, with Ctrl (not on a Mac) only moving;
/// Space selects the current item or adds and removes it, Ctrl+A (Cmd+A) selects all, and with
/// bindList()'s `text` typing jumps to an item. Clicks
/// and keys that a control in a row handles are its own. Selected rows have RowSelected and a
/// tint; hovered ones a lighter one.
struct ListView {
  ItemSelection selection{};  // by itemKey(); a new current item set from code is scrolled into view
  /// The rows' height in pixels, gaps not included; 0: as high as the first rows turn out.
  float rowHeight{0.0F};
  /// Each row is as high as its content: give it a height that fits, and wrapping texts. Rows are
  /// measured when they come into view, and one that turns out higher or lower does not move the
  /// others there. The rest counts as `rowHeight`, or as the average of the first rows if that is 0,
  /// so the scrollbar may correct itself a little. Without effect where rowHeights() gives them.
  bool fitRows{false};
};

/// On each row of a ListView: its item's key (itemKey()) and its index in the list.
struct ListRow {
  std::uint64_t key{0};
  std::size_t index{0};
};
/// Tag on the rows of selected items, for rows with a look of their own.
struct RowSelected {};

/// Emitted on a ListView when the user changed what is selected (ListView::selection has it).
/// `key`, `index`: the item that was clicked or gone to.
struct ListSelectionChanged {
  std::uint64_t key{0};
  std::size_t index{0};
};
/// Emitted on a ListView when the user activated an item (Enter, double click): open it.
struct ListActivated {
  std::uint64_t key{0};
  std::size_t index{0};
};

/// Scrolls the item with `key` into view, whether it has a row now or not (nothing happens
/// when it is not in the list). Works on ListViews.
void scrollToItem(flecs::entity list, std::uint64_t key);
/// The row of the (first) item with `key`; invalid while it has none.
[[nodiscard]] flecs::entity listRow(flecs::entity list, std::uint64_t key);

namespace detail {

/// What a list (or a table) shows: bindList() makes one, the widget's step in updateWidgets()
/// asks it.
/// It is a binding too: that is how rows write back and how a changed list is noticed.
class ListItems : public Binding {
 public:
  explicit ListItems(flecs::entity list) : list_(list) {}
  void ended() override;

  /// Counts the changes of the list.
  [[nodiscard]] virtual std::uint64_t version() const = 0;
  /// Writes what rows changed in their items into the list. Whether there was any.
  virtual bool writeBack() = 0;
  /// The keys of all items; rows follow the list as it is now from here on.
  virtual std::vector<std::uint64_t> takeKeys() = 0;
  /// The keys as takeKeys() gives them, without that.
  [[nodiscard]] virtual std::vector<std::uint64_t> keysNow() const = 0;
  /// The key of the item a row shows, as it is in the row; nullopt: no row of these items.
  [[nodiscard]] virtual std::optional<std::uint64_t> keyOf(flecs::entity row) const = 0;
  /// Runs `change`, which changes the State of a row's item, and writes it into the list, also
  /// when that has changed since the rows followed it. The item's key after that; nullopt: the item
  /// is gone and nothing ran.
  virtual std::optional<std::uint64_t> changeItem(flecs::entity row, const std::function<void()>& change) = 0;
  /// A new row for an item, a child of `parent` (invalid: the application made none).
  virtual flecs::entity makeRow(flecs::entity parent, std::size_t index) = 0;
  /// Brings a row's States up to its item. Whether one changed.
  virtual bool showItem(flecs::entity row, std::size_t index) = 0;
  /// Whether items have a text to jump to by typing (bindList()'s `text`).
  [[nodiscard]] virtual bool hasText() const { return false; }
  /// Whether an item's text starts with `typed` (its ASCII letters in lower case), whatever the
  /// case of its own.
  [[nodiscard]] virtual bool textStartsWith(std::size_t /*index*/, std::string_view /*typed*/) const { return false; }
  /// The row is about to be deleted.
  virtual void forget(flecs::entity row) = 0;
  /// Whether the program gives the rows' heights (rowHeights()).
  [[nodiscard]] virtual bool givesHeights() const { return false; }
  /// The height of each item's row, by index.
  virtual std::vector<float> heights() { return {}; }
  /// Whether these may be others by now although the list is the same: a State the function reads
  /// changed.
  [[nodiscard]] virtual bool heightsChanged() const { return false; }

 protected:
  flecs::entity list_;
};

/// What rowHeights() makes.
template <typename Fn>
struct RowHeights {
  Fn fn;
};

/// The items a list shows now.
struct ListSource {
  std::shared_ptr<ListItems> items;
};

[[nodiscard]] bool textStartsWithTyped(std::string_view text, std::string_view typed);

/// Makes `items` what `list` shows, instead of what it showed.
void showItems(flecs::entity list, std::shared_ptr<ListItems> items);

/// `TextFn`: nullptr_t without a text to jump to by typing. `HeightFn`: nullptr_t when the program
/// gives no heights.
template <typename T, typename KeyFn, typename MakeRow, typename TextFn = std::nullptr_t, typename HeightFn = std::nullptr_t>
class StateListItems final : public ListItems {
 public:
  StateListItems(flecs::entity list, State<std::vector<T>> items, KeyFn key, MakeRow make, TextFn text = {}, HeightFn height = {})
      : ListItems(list), items_(std::move(items)), key_(std::move(key)), make_(std::move(make)), text_(std::move(text)), height_(std::move(height)) {}

  bool update(flecs::entity /*list*/) override {
    const bool wrote = writeBack();
    return std::exchange(noticed_, items_.version()) != items_.version() || wrote || heightsChanged();
  }

  [[nodiscard]] std::uint64_t version() const override { return items_.version(); }

  bool writeBack() override {
    if (items_.version() != followed_) {
      return false;  // the list itself changed: it wins, as code does in bind()
    }
    bool wrote = false;
    for (auto& [entity, row] : rows_) {
      if (row.item.version() != row.given) {
        row.given = row.item.version();
        items_.mutate([&](std::vector<T>& v) { v[row.index.peek()] = row.item.peek(); });
        wrote = true;
      }
    }
    if (wrote) {
      followed_ = items_.version();
      for (auto& [entity, row] : rows_) {
        row.seen = followed_;
      }
    }
    return wrote;
  }

  [[nodiscard]] std::vector<std::uint64_t> keysNow() const override {
    const std::vector<T>& items = items_.peek();
    std::vector<std::uint64_t> keys;
    keys.reserve(items.size());
    for (const T& item : items) {
      keys.push_back(itemKey(std::invoke(key_, item)));
    }
    return keys;
  }

  [[nodiscard]] std::optional<std::uint64_t> keyOf(flecs::entity entity) const override {
    const auto at = rows_.find(entity.id());
    return at != rows_.end() ? std::optional{itemKey(std::invoke(key_, at->second.item.peek()))} : std::nullopt;
  }

  std::optional<std::uint64_t> changeItem(flecs::entity entity, const std::function<void()>& change) override {
    const std::optional<std::uint64_t> key = keyOf(entity);
    if (!key) {
      return std::nullopt;
    }
    if (items_.version() == followed_) {
      change();
      writeBack();
      return keyOf(entity);
    }
    // The row is behind the list: it gets its item as that is now, wherever it went.
    const std::vector<T>& items = items_.peek();
    const auto found = std::ranges::find_if(items, [&](const T& item) { return itemKey(std::invoke(key_, item)) == *key; });
    if (found == items.end()) {
      return std::nullopt;
    }
    const auto index = static_cast<std::size_t>(found - items.begin());
    const State<T> item = rows_.at(entity.id()).item;
    item.set(*found);
    const std::uint64_t given = item.version();
    change();
    if (item.version() != given && index < items_.peek().size()) {
      items_.mutate([&](std::vector<T>& v) { v[index] = item.peek(); });
    }
    if (const auto at = rows_.find(entity.id()); at != rows_.end()) {
      at->second.given = item.version();
    }
    return itemKey(std::invoke(key_, item.peek()));
  }

  std::vector<std::uint64_t> takeKeys() override {
    std::vector<std::uint64_t> keys = keysNow();
    followed_ = items_.version();
    // Rows someone else deleted: what is written to their items now would go to a wrong place.
    std::erase_if(rows_, [this](const auto& row) { return !list_.world().is_alive(row.first); });
    return keys;
  }

  flecs::entity makeRow(flecs::entity parent, std::size_t index) override {
    if (index >= items_.peek().size()) {
      return {};  // another row's making took items away: the next update follows
    }
    Row row{.item = State<T>{items_.peek()[index]}, .index = State<std::size_t>{index}, .given = 0, .seen = items_.version()};
    row.given = row.item.version();
    flecs::entity entity;
    if constexpr (std::invocable<MakeRow, flecs::entity, State<T>, State<std::size_t>>) {
      entity = make_(parent, row.item, row.index);
    } else {
      entity = make_(parent, row.item);
    }
    if (entity.id() == 0 || !entity.is_alive()) {
      return {};
    }
    rows_.insert_or_assign(entity.id(), std::move(row));
    return entity;
  }

  bool showItem(flecs::entity entity, std::size_t index) override {
    const auto at = rows_.find(entity.id());
    if (at == rows_.end() || index >= items_.peek().size()) {
      return false;
    }
    Row& row = at->second;
    const std::uint64_t before = row.item.version() + row.index.version();
    if (row.seen != items_.version() || row.index.peek() != index) {
      if constexpr (std::equality_comparable<T>) {
        row.item.set(items_.peek()[index]);  // unchanged items wake nothing in their row
      } else {
        row.item.mutate([&](T& v) { v = items_.peek()[index]; });
      }
      row.index.set(index);
      row.given = row.item.version();
      row.seen = items_.version();
    }
    return row.item.version() + row.index.version() != before;
  }

  [[nodiscard]] bool hasText() const override { return !std::is_null_pointer_v<TextFn>; }
  [[nodiscard]] bool textStartsWith(std::size_t index, std::string_view typed) const override {
    if constexpr (!std::is_null_pointer_v<TextFn>) {
      if (index < items_.peek().size()) {
        const auto& text = std::invoke(text_, items_.peek()[index]);
        return textStartsWithTyped(text, typed);
      }
    }
    return false;
  }

  void forget(flecs::entity row) override { rows_.erase(row.id()); }

  [[nodiscard]] bool givesHeights() const override { return !std::is_null_pointer_v<HeightFn>; }
  std::vector<float> heights() override {
    std::vector<float> heights;
    if constexpr (!std::is_null_pointer_v<HeightFn>) {
      heightReads_.clear();
      const StateReadScope scope(heightReads_);
      heights.reserve(items_.peek().size());
      for (const T& item : items_.peek()) {
        heights.push_back(static_cast<float>(std::invoke(height_, item)));
      }
    }
    return heights;
  }
  [[nodiscard]] bool heightsChanged() const override { return !readsCurrent(heightReads_); }

 private:
  struct Row {
    State<T> item;
    State<std::size_t> index;
    std::uint64_t given{0};  // the item State's version after the list last wrote it
    std::uint64_t seen{0};   // the list's version it was written from
  };

  State<std::vector<T>> items_;
  KeyFn key_;
  MakeRow make_;
  TextFn text_;
  HeightFn height_;
  std::vector<StateRead> heightReads_;  // what the heights were worked out from
  std::unordered_map<flecs::entity_t, Row> rows_;
  std::uint64_t followed_{0};  // the list's version the rows were last matched with
  std::uint64_t noticed_{0};   // the list's version updateBindings() last saw
};

}  // namespace detail

/// For bindList() and bindTable(), after the key: how high the row of each item is, in pixels
/// without the gap.
///
///     bindList(list, messages, &Message::id, rowHeights([](const Message& m) { return m.photo ? 160.0F : 32.0F; }), makeRow);
///
/// Every place in the list is exact then, however long it is, and a row is just as high as this says:
/// what needs more is cut off in a table, and reaches out of the row in a list. `height(item)` is
/// called for every item when the list changes, and again when a State it reads changes (a zoom, say).
template <typename Fn>
[[nodiscard]] detail::RowHeights<Fn> rowHeights(Fn height) {
  return {std::move(height)};
}

/// bindEach() for long lists: the same call with the same rows, which exist only while they
/// are in view (see ListView, added if missing):
///
///     bindList(list, tasks, [](const Task& t) { return t.id; },
///              [](flecs::entity list, State<Task> task) {
///                flecs::entity row = makeButton(list, "", {.justify = LayoutJustify::Start});
///                bindText(row, [=] { return task.get().title; });
///                return row;
///              });
///
/// `makeRow(list, item)` or `makeRow(list, item, index)` creates a row and returns it; its
/// bindings run at once, so it is complete in the frame it comes into view. A row that changes
/// its `item` writes the change into the list, as in bindEach(); do so from the row, not
/// later (after a request, say): the row may be gone, then change the list. `key(item)` is
/// anything itemKey() takes. Rows are made while widgets are updated, so with a UiSystem or
/// updateWidgets() only. Binding again replaces what the list showed. FocusMovesToNextRow on the
/// list works as with bindEach().
///
/// `text(item)`, optional, is what an item is found by when the user types: in a list that can be
/// selected in, typing goes to the next item whose text starts with the typed letters (within a
/// second of each other), rows out of view included. `&Task::title` does; a function should return
/// a reference or a string_view where it can, as it is called for many items.
template <typename T, typename KeyFn, typename MakeRow, typename TextFn = std::nullptr_t>
  requires std::invocable<KeyFn, const T&> &&
           (std::is_null_pointer_v<TextFn> || std::is_invocable_r_v<std::string_view, const TextFn&, const T&>) &&
           (std::invocable<MakeRow, flecs::entity, State<T>> ||
            std::invocable<MakeRow, flecs::entity, State<T>, State<std::size_t>>)
void bindList(flecs::entity list, State<std::vector<T>> items, KeyFn key, MakeRow makeRow, TextFn text = {}) {
  if (!list.has<ListView>()) {
    list.add<ListView>();
  }
  detail::showItems(list, std::make_shared<detail::StateListItems<T, KeyFn, MakeRow, TextFn>>(
                              list, std::move(items), std::move(key), std::move(makeRow), std::move(text)));
}
/// The same with a height for each row; see rowHeights().
template <typename T, typename KeyFn, typename HeightFn, typename MakeRow, typename TextFn = std::nullptr_t>
  requires std::invocable<KeyFn, const T&> && std::is_invocable_r_v<float, const HeightFn&, const T&> &&
           (std::is_null_pointer_v<TextFn> || std::is_invocable_r_v<std::string_view, const TextFn&, const T&>) &&
           (std::invocable<MakeRow, flecs::entity, State<T>> ||
            std::invocable<MakeRow, flecs::entity, State<T>, State<std::size_t>>)
void bindList(flecs::entity list, State<std::vector<T>> items, KeyFn key, detail::RowHeights<HeightFn> heights, MakeRow makeRow, TextFn text = {}) {
  if (!list.has<ListView>()) {
    list.add<ListView>();
  }
  detail::showItems(list, std::make_shared<detail::StateListItems<T, KeyFn, MakeRow, TextFn, HeightFn>>(
                              list, std::move(items), std::move(key), std::move(makeRow), std::move(text), std::move(heights.fn)));
}

}  // namespace plum
