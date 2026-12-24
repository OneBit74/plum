// SPDX-License-Identifier: MIT-0
#include "lessons.hpp"

#include <algorithm>

namespace tutorial {
namespace {

constexpr unsigned char kWhatAUiIs[] = {
#embed "lessons/01-what-a-ui-is.md"
};
constexpr unsigned char kFirstWindow[] = {
#embed "lessons/02-first-window.md"
};
constexpr unsigned char kEntitiesAndComponents[] = {
#embed "lessons/03-entities-and-components.md"
};

std::string_view text(std::span<const unsigned char> bytes) {
  return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

}  // namespace

const std::vector<Lesson>& lessons() {
  static const std::vector<Lesson> all{
      {"01-what-a-ui-is", text(kWhatAUiIs), whatAUiIs()},
      {"02-first-window", text(kFirstWindow), {}},
      {"03-entities-and-components", text(kEntitiesAndComponents), entitiesAndComponents()},
  };
  return all;
}

int lessonIndex(std::string_view id) {
  const auto found = std::ranges::find(lessons(), id, &Lesson::id);
  return found == lessons().end() ? -1 : static_cast<int>(found - lessons().begin());
}

}  // namespace tutorial
