// SPDX-License-Identifier: MIT-0
#pragma once

// The tutorial's window: the list of lessons, and the lesson with its code and running examples.
// Without the window itself, so that tests/tutorial_test.cpp runs it too; main.cpp has the rest.

#include <string>
#include <string_view>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/core/state.hpp"
#include "plum/platform/clipboard.hpp"
#include "plum/platform/page_address.hpp"
#include "plum/settings/settings_store.hpp"

namespace tutorial {

/// Windows narrower than this (a phone, half a screen) get a menu instead of the list.
inline constexpr float kNarrowWindow = 760.0F;

struct Services {
  plum::IClipboard* clipboard{nullptr};
  plum::SettingsStore* settings{nullptr};   // the last lesson, how far it was read, the theme
  plum::IPageAddress* address{nullptr};     // #02-first-window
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

 private:
  void buildList(flecs::entity parent) const;
  void buildMenu(flecs::entity parent) const;
  void buildLesson(flecs::entity parent, int lesson) const;

  Services services_;
  plum::State<int> current_{0};
  plum::State<bool> narrow_{false};
  plum::State<bool> light_;
  plum::State<std::string> last_;  // the id of the last lesson
};

/// Where a link in a lesson leads: "02-first-window.md" to "lesson:02-first-window", other files
/// to GitHub, and addresses to themselves.
[[nodiscard]] std::string linkTarget(std::string_view url);

}  // namespace tutorial
