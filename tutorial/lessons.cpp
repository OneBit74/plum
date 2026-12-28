// SPDX-License-Identifier: MIT-0
#include "lessons.hpp"

#include <algorithm>
#include <span>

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
constexpr unsigned char kBoxesTextColors[] = {
#embed "lessons/04-boxes-text-and-colors.md"
};
constexpr unsigned char kLayout[] = {
#embed "lessons/05-layout.md"
};
constexpr unsigned char kClicksAndEvents[] = {
#embed "lessons/06-clicks-and-events.md"
};
constexpr unsigned char kStateAndBindings[] = {
#embed "lessons/07-state-and-bindings.md"
};
constexpr unsigned char kTextFieldsAndKeyboard[] = {
#embed "lessons/08-text-fields-and-keyboard.md"
};
constexpr unsigned char kListsAndScrolling[] = {
#embed "lessons/09-lists-and-scrolling.md"
};
constexpr unsigned char kThemes[] = {
#embed "lessons/10-themes.md"
};
constexpr unsigned char kFinishedApp[] = {
#embed "lessons/11-the-finished-app.md"
};
constexpr unsigned char kTheTools[] = {
#embed "lessons/12-the-tools.md"
};
constexpr unsigned char kKeepingData[] = {
#embed "lessons/13-keeping-data.md"
};
constexpr unsigned char kUndo[] = {
#embed "lessons/14-undo.md"
};
constexpr unsigned char kImages[] = {
#embed "lessons/15-images.md"
};
constexpr unsigned char kBuildingBlocks[] = {
#embed "lessons/16-building-blocks.md"
};
constexpr unsigned char kTemplates[] = {
#embed "lessons/17-templates.md"
};
constexpr unsigned char kBehaviors[] = {
#embed "lessons/18-behaviors.md"
};
constexpr unsigned char kTemplateFiles[] = {
#embed "lessons/19-template-files.md"
};
constexpr unsigned char kAnimation[] = {
#embed "lessons/20-animation.md"
};
constexpr unsigned char kForEveryone[] = {
#embed "lessons/21-for-everyone.md"
};
constexpr unsigned char kTesting[] = {
#embed "lessons/22-testing.md"
};
constexpr unsigned char kShipping[] = {
#embed "lessons/23-shipping.md"
};

std::string_view text(std::span<const unsigned char> bytes) {
  return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

}  // namespace

const std::vector<Lesson>& lessons() {
  static const std::vector<Lesson> all{
      {"01-what-a-ui-is", text(kWhatAUiIs), whatAUiIs()},
      {"02-first-window", text(kFirstWindow), firstWindow()},
      {"03-entities-and-components", text(kEntitiesAndComponents), entitiesAndComponents()},
      {"04-boxes-text-and-colors", text(kBoxesTextColors), boxesTextColors()},
      {"05-layout", text(kLayout), layout()},
      {"06-clicks-and-events", text(kClicksAndEvents), clicksAndEvents()},
      {"07-state-and-bindings", text(kStateAndBindings), stateAndBindings()},
      {"08-text-fields-and-keyboard", text(kTextFieldsAndKeyboard), textFieldsAndKeyboard()},
      {"09-lists-and-scrolling", text(kListsAndScrolling), listsAndScrolling()},
      {"10-themes", text(kThemes), themes()},
      {"11-the-finished-app", text(kFinishedApp), finishedApp()},
      {"12-the-tools", text(kTheTools), {}},
      {"13-keeping-data", text(kKeepingData), keepingData()},
      {"14-undo", text(kUndo), undoAndRedo()},
      {"15-images", text(kImages), images()},
      {"16-building-blocks", text(kBuildingBlocks), buildingBlocks()},
      {"17-templates", text(kTemplates), templates()},
      {"18-behaviors", text(kBehaviors), behaviors()},
      {"19-template-files", text(kTemplateFiles), templateFiles()},
      {"20-animation", text(kAnimation), animation()},
      {"21-for-everyone", text(kForEveryone), forEveryone()},
      {"22-testing", text(kTesting), {}},
      {"23-shipping", text(kShipping), {}},
  };
  return all;
}

int lessonIndex(std::string_view id) {
  const auto found = std::ranges::find(lessons(), id, &Lesson::id);
  return found == lessons().end() ? -1 : static_cast<int>(found - lessons().begin());
}

}  // namespace tutorial
