// SPDX-License-Identifier: MIT-0
// Helpers shared by the sandbox's windows.
#include "sandbox.hpp"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "plum/ecs/animation.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/widgets.hpp"

namespace sandbox {

std::function<void(const std::string&)> onReport;

void report(const char* format, ...) {
  std::va_list args;
  va_start(args, format);
  std::va_list again;
  va_copy(again, args);
  std::string line(static_cast<std::size_t>(std::max(std::vsnprintf(nullptr, 0, format, args), 0)), '\0');
  std::vsnprintf(line.data(), line.size() + 1, format, again);
  va_end(again);
  va_end(args);
  if (onReport) {
    onReport(line);
    return;
  }
  std::printf("sandbox: %s\n", line.c_str());
  std::fflush(stdout);
}

void reportComposition(TextComposition& composition) {
  const std::string clause =
      composition.text.substr(composition.clauseStart, composition.clauseEnd - composition.clauseStart);
  report("composing \"%s\"%s", composition.text.c_str(), clause.empty() ? "" : (", clause \"" + clause + "\"").c_str());
}

void logAnchors(const flecs::world& world) {
  world.each([](flecs::entity self, const Anchor& anchor, const WorldTransform2D& placement) {
    const std::optional<glm::vec2> size = seenSize(self);
    if (!size) {
      return;  // not laid out yet
    }
    const glm::vec2 center{placement.matrix * glm::vec3{*size * 0.5F, 1.0F}};
    report("anchor %s %.1f %.1f %.1f %.1f", anchor.name.c_str(), center.x, center.y, size->x, size->y);
  });
}

void logAnchorsWhenLaidOut(flecs::entity window) {
  window.set<Animated>({[](flecs::entity self, const AnimationTime&) {
    bool laidOut = true;
    std::vector<flecs::entity> anchored;
    const auto visit = [&](auto&& recurse, flecs::entity e) -> void {
      if (e.has<Anchor>()) {
        anchored.push_back(e);
        laidOut = laidOut && e.has<LayoutRect>() && e.has<WorldTransform2D>();
      }
      e.children([&](flecs::entity c) { recurse(recurse, c); });
    };
    visit(visit, self);
    if (!laidOut) {
      return;
    }
    for (const flecs::entity e : anchored) {
      const glm::vec2 size = e.get<LayoutRect>().size;
      const glm::vec2 center{e.get<WorldTransform2D>().matrix * glm::vec3{size * 0.5F, 1.0F}};
      report("anchor %s %.1f %.1f %.1f %.1f", e.get<Anchor>().name.c_str(), center.x, center.y, size.x, size.y);
    }
    self.remove<Animated>();
  }});
}

flecs::entity remembered(flecs::entity window, const char* key) {
  return compose(window, Home{window.get<Transform2D>().position}, Persist{std::string{"windows/"} + key});
}

flecs::entity captioned(flecs::entity parent, const char* caption) {
  const flecs::entity row = spawn(parent, rowLayout());
  makeLabel(row, caption, 14.0F, ThemeColor::TextDim).set<LayoutItem>({SizeRule::grow(), SizeRule::fit()});
  return row;
}

flecs::entity makeForm(flecs::entity parent) {
  return spawn(parent,
               LayoutContainer{.gap = 8, .align = LayoutAlign::Center, .columns = {SizeRule::fit(), SizeRule::grow()}});
}

flecs::entity formRow(flecs::entity form, const char* caption, LayoutAlign align, TextField field) {
  makeLabel(form, caption, 15.0F, ThemeColor::TextDim).set<LayoutItem>({.alignSelf = align});
  return spawn(form, LayoutItem{SizeRule::grow(), SizeRule::fit()}, std::move(field));
}

}  // namespace sandbox
