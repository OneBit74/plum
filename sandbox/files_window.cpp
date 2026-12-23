// SPDX-License-Identifier: MIT-0
// The Files window (Settings > Files...): areas that take files dropped from another program.
#include "sandbox.hpp"

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "plum/core/file.hpp"
#include "plum/core/state.hpp"
#include "plum/ecs/after_events.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/widgets.hpp"

namespace sandbox {

namespace {

// The world's Files window, once one was opened.
struct OpenFiles {
  flecs::entity window;
};

// "a.png, b.txt": the names without their folders.
std::string namesOf(const std::vector<std::filesystem::path>& paths) {
  std::string names;
  for (const std::filesystem::path& path : paths) {
    names += (names.empty() ? "" : ", ") + pathText(path.filename());
  }
  return names;
}

// An area that takes what is dropped on it from a file manager and says what came.
flecs::entity dropArea(flecs::entity row, const char* text, FileDropTarget takes, const State<std::string>& status) {
  const flecs::entity area = spawn(
      row,
      LayoutContainer{.padding = glm::vec4{8}, .align = LayoutAlign::Center, .justify = LayoutJustify::Center},
      LayoutItem{SizeRule::grow(), SizeRule::fixed(64)}, surface(ThemeColor::Raised), std::move(takes));
  makeLabel(area, text, 13.0F, ThemeColor::TextDim);
  area.observe<FilesDropped>([status](FilesDropped& dropped) {
    report("files dropped %s%s%s", namesOf(dropped.paths).c_str(), dropped.others.empty() ? "" : " without ",
           namesOf(dropped.others).c_str());
    status.set("Dropped: " + namesOf(dropped.paths));
  });
  return area;
}

void makeFilesWindow(flecs::entity root) {
  const flecs::entity window = makeWindow(root, {.position = {430.0F, 230.0F}, .width = SizeRule::fixed(340.0F), .layer = 3, .title = "Files"});
  root.world().set<OpenFiles>({window});
  const State<std::string> status{"Drag files here from a file manager."};
  const flecs::entity areas =
      spawn(window, LayoutContainer{.direction = LayoutDirection::Row, .gap = 8, .align = LayoutAlign::Stretch});
  compose(dropArea(areas, "Any files", {}, status), Anchor{"DropAnything"});
  compose(dropArea(areas, "Pictures (png, jpg)", {.extensions = {"png", "jpg", "jpeg"}}, status), Anchor{"DropPictures"});
  const flecs::entity line = makeLabel(window, "", 13.0F, ThemeColor::TextDim);
  line.ensure<TextVisual>().wrap = true;
  bindText(line, [status] { return status.get(); });
  const flecs::entity buttons =
      spawn(window, LayoutContainer{.direction = LayoutDirection::Row, .gap = 6, .justify = LayoutJustify::End});
  makeButton(buttons, "Close").set<Anchor>({"FilesClose"}).observe<Click>([window](Click&) {
    report("files window closed");
    afterEvents(window.world(), [window] { window.destruct(); });
  });
  remembered(window, "files");
  logAnchorsWhenLaidOut(window);
}

}  // namespace

void openFiles(flecs::entity root) {
  if (const OpenFiles* open = root.world().try_get<OpenFiles>(); open != nullptr && open->window.is_alive()) {
    return;
  }
  report("files window opened");
  makeFilesWindow(root);
}

}  // namespace sandbox
