// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "plum/platform/input.hpp"
#include "text_input.hpp"

namespace plum::detail {

/// The text an input method composes, as X11's protocol (XIM) tells it: changes to a buffer
/// kept here, with positions and lengths in characters and a feedback (how to show it) per
/// character. Reports it as CompositionEvents. Knows nothing of X11 itself (that is in
/// text_input_x11.cpp).
class XimPreedit {
 public:
  using Feedback = unsigned long;
  // XIMReverse and XIMHighlight: how input methods mark the clause being converted. The
  // rest of the text is underlined or plain.
  static constexpr Feedback kReverse = 1UL << 0U;
  static constexpr Feedback kHighlight = 1UL << 2U;

  /// XIMCaretDirection, as far as it means something in one line of text.
  enum class CaretMove : std::uint8_t { Forward = 0,
                                        Backward = 1,
                                        LineStart = 8,
                                        LineEnd = 9,
                                        Absolute = 10 };

  /// A composition starts, or it is over.
  void clear(std::vector<InputEvent>& events) {
    reset();
    report(events);
  }

  /// `removed` characters from `first` on give way to `text`. `feedback`: one per new
  /// character, or fewer (the rest is plain).
  void draw(int first, int removed, std::u32string_view text, std::span<const Feedback> feedback, int caret,
            std::vector<InputEvent>& events) {
    // Input methods count from what they sent last, which a cancelled composition has not got
    // any more: nothing outside the text.
    const std::size_t from = clamped(first, text_.size());
    const std::size_t count = clamped(removed, text_.size() - from);
    text_.replace(from, count, text);
    std::vector<Feedback> added(text.size(), 0);
    std::ranges::copy(feedback.first(std::min(feedback.size(), added.size())), added.begin());
    const auto at = feedback_.erase(feedback_.begin() + offset(from), feedback_.begin() + offset(from + count));
    feedback_.insert(at, added.begin(), added.end());
    caret_ = clamped(caret, text_.size());
    if (!text_.empty()) {
      cancelled_.clear();
    }
    report(events);
  }

  /// The characters from `first` on are shown differently.
  void mark(int first, std::span<const Feedback> feedback, int caret, std::vector<InputEvent>& events) {
    const std::size_t from = clamped(first, text_.size());
    const std::size_t count = std::min(feedback.size(), text_.size() - from);
    std::ranges::copy(feedback.first(count), feedback_.begin() + offset(from));
    caret_ = clamped(caret, text_.size());
    report(events);
  }

  /// `direction`: XIMCaretDirection; other moves than CaretMove's leave the caret. Returns
  /// its new position.
  int moveCaret(int direction, int position, std::vector<InputEvent>& events) {
    switch (static_cast<CaretMove>(direction)) {
      case CaretMove::Forward:
        caret_ = std::min(caret_ + 1, text_.size());
        break;
      case CaretMove::Backward:
        caret_ -= caret_ > 0 ? 1 : 0;
        break;
      case CaretMove::LineStart:
        caret_ = 0;
        break;
      case CaretMove::LineEnd:
        caret_ = text_.size();
        break;
      case CaretMove::Absolute:
        caret_ = clamped(position, text_.size());
        break;
      default:
        break;
    }
    report(events);
    return static_cast<int>(caret_);
  }

  /// Text was accepted and is about to arrive as TextEvents: what was composed ends first.
  /// What the input method goes on composing it draws again. False: leave the text out; it is
  /// what cancel() dropped, which some input methods (Korean ones) accept when told to stop.
  bool accept(std::u32string_view text, std::vector<InputEvent>& events) {
    const std::u32string cancelled = std::exchange(cancelled_, {});
    if (!cancelled.empty() && text == cancelled) {
      return false;
    }
    if (reported_ != CompositionEvent{}) {
      reported_ = {};
      events.emplace_back(CompositionEvent{});
    }
    return true;
  }

  /// Drops the composition without an event.
  void cancel() {
    cancelled_ = text_;
    reset();
    reported_ = {};
  }

  [[nodiscard]] bool composing() const { return !text_.empty(); }

 private:
  static std::size_t clamped(int value, std::size_t most) {
    return value > 0 ? std::min(static_cast<std::size_t>(value), most) : 0;
  }
  static std::ptrdiff_t offset(std::size_t index) { return static_cast<std::ptrdiff_t>(index); }

  void reset() {
    text_.clear();
    feedback_.clear();
    caret_ = 0;
  }

  void report(std::vector<InputEvent>& events) {
    CompositionEvent event = current();
    if (event != reported_) {
      reported_ = event;
      events.emplace_back(std::move(event));
    }
  }

  [[nodiscard]] CompositionEvent current() const {
    const auto isTarget = [](Feedback feedback) { return (feedback & (kReverse | kHighlight)) != 0; };
    const auto first = std::ranges::find_if(feedback_, isTarget);
    const auto last = std::find_if_not(first, feedback_.end(), isTarget);
    const auto clauseStart = static_cast<std::size_t>(first - feedback_.begin());
    const auto clauseEnd = static_cast<std::size_t>(last - feedback_.begin());
    CompositionEvent event;
    for (std::size_t i = 0; i <= text_.size(); ++i) {
      if (i == caret_) {
        event.caret = event.text.size();
      }
      if (clauseStart < clauseEnd && i == clauseStart) {
        event.clauseStart = event.text.size();
      }
      if (clauseStart < clauseEnd && i == clauseEnd) {
        event.clauseEnd = event.text.size();
      }
      if (i < text_.size()) {
        const char32_t c = text_[i];
        const bool valid = c <= 0x10FFFF && (c < 0xD800 || c > 0xDFFF);
        appendUtf8(event.text, valid ? c : U'\uFFFD');
      }
    }
    return event;
  }

  std::u32string text_;
  std::vector<Feedback> feedback_;  // as many as characters
  std::size_t caret_{0};
  CompositionEvent reported_;  // last
  std::u32string cancelled_;  // by cancel(), until the input method goes on
};

}  // namespace plum::detail
