// SPDX-License-Identifier: MPL-2.0
// Text an input method is composing, drawn by the real renderer: its line lies under the
// composed characters only, in the text's color, and is gone once they are accepted.
#include <gtest/gtest.h>

#include <cstddef>

#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "text_field_parts.hpp"
#include "gpu_app.hpp"

namespace {

using namespace plum;

class GpuTextCompositionTest : public testing_support::GpuAppTest {
 protected:
  GpuTextCompositionTest() : GpuAppTest("text composition", 400, 200) {}
};

TEST_F(GpuTextCompositionTest, IsUnderlinedUntilAccepted) {
  const flecs::entity box = spawn(root, Transform2D{.position = {20, 20}}, LayoutContainer{});
  // Letters without descenders, so only the line is below them. The caret is black.
  const flecs::entity field = spawn(box, LayoutItem{SizeRule::fixed(300), SizeRule::fit()},
                                    BoxVisual{.color = {0, 0, 0, 1}},
                                    TextField{.textSize = 40, .color = glm::vec4{1}, .caretColor = glm::vec4{0, 0, 0, 1}});
  frame();
  field.ensure<TextField>().text = "nn";
  ui->focus().focus(field);
  events = {CompositionEvent{"mm", 2}};
  frame();
  frame();

  const TextField& options = field.get<TextField>();
  const TextFieldState& state = field.get<TextFieldState>();
  const float left = 20 + options.padding.x;
  const float start = left + caretX(*state.fontData, "nnmm", options.textSize, 2);
  const float end = left + caretX(*state.fontData, "nnmm", options.textSize, 4);
  const float baseline = 20 + detail::textFieldTextTop({options, state, options.textSize}, state.fontData->data(), field.get<LayoutRect>().size) +
                         (state.fontData->data().metrics.ascender * options.textSize);
  // White pixels below the baseline between two x positions, in rows of the picture.
  const auto lit = [&](const Screenshot& shot, float from, float to) {
    const float scale = window->contentScale();
    std::size_t count = 0;
    for (auto y = static_cast<std::size_t>((baseline + 2) * scale); y < static_cast<std::size_t>((baseline + 12) * scale); ++y) {
      for (auto x = static_cast<std::size_t>(from * scale); x < static_cast<std::size_t>(to * scale); ++x) {
        count += shot.rgba[((y * shot.width) + x) * 4] > 200 ? 1U : 0U;
      }
    }
    return count;
  };
  const Screenshot composing = capture();
  const auto width = static_cast<std::size_t>((end - start - 4) * window->contentScale());
  EXPECT_GE(lit(composing, start + 2, end - 2), width);  // at least one full row
  EXPECT_EQ(lit(composing, left, start - 2), 0U);
  EXPECT_EQ(lit(composing, end + 2, end + 40), 0U);

  // The second m is being converted: its line is twice as thick.
  events = {CompositionEvent{.text = "mm", .caret = 2, .clauseStart = 1, .clauseEnd = 2}};
  frame();
  const Screenshot converting = capture();
  const float middle = left + caretX(*state.fontData, "nnmm", options.textSize, 3);
  const auto rows = [&](float from, float to) {
    return static_cast<float>(lit(converting, from + 2, to - 2)) / ((to - from - 4) * window->contentScale());
  };
  EXPECT_NEAR(rows(middle, end), 2 * rows(start, middle), 1.0F);
  EXPECT_GT(rows(middle, end), rows(start, middle) * 1.5F);

  events = {CompositionEvent{}, TextEvent{U'm'}, TextEvent{U'm'}};
  frame();
  EXPECT_EQ(options.text, "nnmm");
  EXPECT_EQ(lit(capture(), left, end), 0U);
}

}  // namespace
