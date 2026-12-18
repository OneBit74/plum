// Helpers shared by the sandbox's windows.
#include "sandbox.hpp"

#include <cstdarg>
#include <cstdio>
#include <utility>
#include <vector>

#include "engine/ecs/animation.hpp"
#include "engine/ecs/widgets.hpp"

namespace sandbox {

void report(const char* format, ...) {
  std::va_list args;
  va_start(args, format);
  std::printf("sandbox: ");
  std::vprintf(format, args);
  std::printf("\n");
  std::fflush(stdout);
  va_end(args);
}

void logAnchors(flecs::world& world) {
  world.each([](const Anchor& anchor, const LayoutRect& rect, const WorldTransform2D& placement) {
    const glm::vec2 center{placement.matrix * glm::vec3{rect.size * 0.5F, 1.0F}};
    report("anchor %s %.1f %.1f %.1f %.1f", anchor.name.c_str(), center.x, center.y, rect.size.x, rect.size.y);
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
  return window.set<Home>({window.get<Transform2D>().position}).set<Persist>({std::string{"windows/"} + key});
}

flecs::entity child(flecs::entity parent) { return parent.world().entity().child_of(parent); }

flecs::entity place(flecs::entity parent, glm::vec2 position, float z, std::uint8_t layer, float rotation) {
  return parent.world()
      .entity()
      .child_of(parent)
      .set<Transform2D>({.position = position, .rotation = rotation})
      .set<DrawOrder>({.layer = layer, .z = z});
}

flecs::entity captioned(flecs::entity parent, const char* caption) {
  const flecs::entity row = child(parent).set<LayoutContainer>({.direction = LayoutDirection::Row, .gap = 8,
                                                                 .align = LayoutAlign::Center});
  makeLabel(row, caption, 14.0F, ThemeColor::TextDim).set<LayoutItem>({SizeRule::grow(), SizeRule::fit()});
  return row;
}

flecs::entity makeForm(flecs::entity parent) {
  return child(parent).set<LayoutContainer>(
      {.gap = 8, .align = LayoutAlign::Center, .columns = {SizeRule::fit(), SizeRule::grow()}});
}

flecs::entity formRow(flecs::entity form, const char* caption, LayoutAlign align, TextField field) {
  makeLabel(form, caption, 15.0F, ThemeColor::TextDim).set<LayoutItem>({.alignSelf = align});
  return child(form).set<LayoutItem>({SizeRule::grow(), SizeRule::fit()}).set<TextField>(std::move(field));
}

}  // namespace sandbox
