// SPDX-License-Identifier: MIT-0
// The Files window (Settings > Files...): areas that take files dropped from another program,
// and the system's file dialogs.
#include "sandbox.hpp"

#include <cstdio>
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
#include "plum/platform/file_dialog.hpp"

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

// What became of a dialog, reported and shown.
void showResult(const char* what, const FileDialogResult& result, const State<std::string>& status) {
  const std::string names = namesOf(result.paths);
  switch (result.outcome) {
    case FileDialogOutcome::Chosen:
      report("files %s %s", what, names.c_str());
      status.set("Chosen: " + names);
      break;
    case FileDialogOutcome::Cancelled:
      report("files %s cancelled", what);
      status.set("Cancelled.");
      break;
    case FileDialogOutcome::Busy:
      report("files %s busy", what);
      status.set("Another dialog is open.");
      break;
    case FileDialogOutcome::Unavailable:
      report("files %s unavailable: %s", what, result.message.c_str());
      status.set("No dialog: " + result.message);
      break;
  }
}

// Writes what the window says to the file the user chose.
bool writeStatus(const std::filesystem::path& path, const std::string& status) {
  std::FILE* file = openFile(path, "wb");
  if (file == nullptr) {
    return false;
  }
  const bool written = std::fwrite(status.data(), 1, status.size(), file) == status.size();
  return std::fclose(file) == 0 && written;
}

// One button per kind of dialog.
void dialogButtons(flecs::entity window, const State<std::string>& status) {
  IFileDialogs* dialogs = uiSystem->fileDialogs();
  if (dialogs == nullptr) {
    return;
  }
  const flecs::entity row = spawn(window, LayoutContainer{.direction = LayoutDirection::Row, .gap = 6});
  makeButton(row, "Open\u2026").set<Anchor>({"FilesOpen"}).observe<Click>([dialogs, status](Click&) {
    dialogs->open({.title = "Open any file", .owner = mainWindow},
                  [status](const FileDialogResult& result) { showResult("open", result, status); });
  });
  makeButton(row, "Pictures\u2026").set<Anchor>({"FilesPictures"}).observe<Click>([dialogs, status](Click&) {
    dialogs->openSeveral({.title = "Open pictures", .filters = {{"Pictures", {"png", "jpg", "jpeg"}}, {"PNG only", {"png"}}}, .owner = mainWindow},
                         [status](const FileDialogResult& result) { showResult("pictures", result, status); });
  });
  makeButton(row, "Save\u2026").set<Anchor>({"FilesSave"}).observe<Click>([dialogs, status](Click&) {
    dialogs->save({.title = "Save this window's text", .filters = {{"Text", {"txt"}}}, .suggestedName = "status.txt", .owner = mainWindow},
                  [status](const FileDialogResult& result) {
                    if (result.chosen() && !writeStatus(result.paths.front(), status.get())) {
                      report("files save failed");
                      status.set("Could not write the file.");
                      return;
                    }
                    showResult("save", result, status);
                  });
  });
  // In a browser it says that there is none.
  makeButton(row, "Folder\u2026").set<Anchor>({"FilesFolder"}).observe<Click>([dialogs, status](Click&) {
    dialogs->chooseFolder({.title = "Choose a folder", .owner = mainWindow},
                          [status](const FileDialogResult& result) { showResult("folder", result, status); });
  });
}

void makeFilesWindow(flecs::entity root) {
  const flecs::entity window = makeWindow(root, {.position = {430.0F, 230.0F}, .width = SizeRule::fixed(340.0F), .layer = 3, .title = "Files"});
  root.world().set<OpenFiles>({window});
  const State<std::string> status{"Drag files here from a file manager."};
  const flecs::entity areas =
      spawn(window, LayoutContainer{.direction = LayoutDirection::Row, .gap = 8, .align = LayoutAlign::Stretch});
  compose(dropArea(areas, "Any files", {}, status), Anchor{"DropAnything"});
  compose(dropArea(areas, "Pictures (png, jpg)", {.extensions = {"png", "jpg", "jpeg"}}, status), Anchor{"DropPictures"});
  dialogButtons(window, status);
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
