// SPDX-License-Identifier: MIT-0
#pragma once

// The tutorial's window: the list of lessons, and the lesson with its code and running examples.
// Without the window itself, so that tests/tutorial_test.cpp runs it too; main.cpp has the rest.

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/core/state.hpp"
#include "plum/platform/clipboard.hpp"
#include "plum/platform/page_address.hpp"
#include "plum/settings/settings_store.hpp"

#include "find.hpp"

namespace tutorial {

/// Windows narrower than this (a phone, half a screen) get a menu instead of the list.
inline constexpr float kNarrowWindow = 760.0F;

struct Services {
  plum::IClipboard* clipboard{nullptr};
  plum::SettingsStore* settings{nullptr};   // the last lesson, how far it was read, the theme
  plum::IPageAddress* address{nullptr};     // #02-first-window
};

/// What the find bar found, and where the reader is in it.
struct Found {
  std::vector<Match> matches{};
  int at{-1};   // the match that is shown; -1: none yet, or the reader went to another lesson
  int steps{0};  // counts, so that the same match is shown again

  friend bool operator==(const Found&, const Found&) = default;
};

class Tutorial {
 public:
  Tutorial(flecs::entity root, const Services& services);
  Tutorial(const Tutorial&) = delete;
  Tutorial& operator=(const Tutorial&) = delete;
  ~Tutorial();

  /// Before each frame's update.
  void setWindowSize(glm::vec2 size) const { narrow_.set(size.x < kNarrowWindow); }

  /// Goes to a lesson, as a click on it does: it starts at its top.
  void go(int lesson) const;
  [[nodiscard]] int current() const { return current_.peek(); }

  /// Opens the find bar, as Ctrl+F does.
  void openFind() const;
  /// Goes to the next match, or the one before, in whatever lesson it is.
  void findNext(bool backwards = false) const;

 private:
  void buildList(flecs::entity parent) const;
  void buildMenu(flecs::entity parent) const;
  void buildLesson(flecs::entity parent, int lesson) const;
  void buildFindBar(flecs::entity parent) const;
  void search() const;
  void show(int lesson) const;

  Services services_;
  plum::State<int> current_{0};
  plum::State<bool> narrow_{false};
  plum::State<bool> light_;
  plum::State<std::string> last_;  // the id of the last lesson
  // Finding.
  plum::State<bool> finding_{false};  // the bar is open
  plum::State<int> findAsked_{0};     // counts Ctrl+F: each gives the bar the focus
  plum::State<std::string> words_;
  plum::State<Found> found_;
  std::shared_ptr<const LessonTexts> texts_;
};

/// Where a link in a lesson leads: "02-first-window.md" to "lesson:02-first-window", other files
/// to GitHub, and addresses to themselves.
[[nodiscard]] std::string linkTarget(std::string_view url);

}  // namespace tutorial
