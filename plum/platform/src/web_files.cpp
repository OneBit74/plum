// SPDX-License-Identifier: MPL-2.0
// Files a browser hands to the page: copied into the page's file system (in memory), so the
// program reads them by path like anywhere else.
#include "web_files.hpp"

#include <cstdlib>
#include <map>
#include <utility>
#include <vector>

#include <emscripten/emscripten.h>

#include "plum/core/file.hpp"

namespace {

std::vector<std::filesystem::path> arrived;  // of the drop or dialog being reported

std::map<const void*, std::function<void(plum::FileDrop)>>& listeners() {
  static std::map<const void*, std::function<void(plum::FileDrop)>> all;
  return all;
}

}  // namespace

extern "C" {
// One file or folder of a drop or a dialog, in memory from the page's stringToNewUTF8().
EMSCRIPTEN_KEEPALIVE void plum_file_arrived(char* path) {
  arrived.push_back(plum::pathFromText(path));
  std::free(path);
}
EMSCRIPTEN_KEEPALIVE void plum_files_dropped(const void* window, double x, double y) {
  plum::FileDrop drop{.paths = plum::detail::takeArrivedFiles(), .position = {static_cast<float>(x), static_cast<float>(y)}};
  if (const auto listener = listeners().find(window); listener != listeners().end() && !drop.paths.empty()) {
    listener->second(std::move(drop));
  }
}
}

EM_JS_DEPS(plum_web_files, "$FS,$stringToNewUTF8");

// clang-format off: it takes the scripts for C++ and breaks them (=== becomes == =)
// Module.plumFiles: folder() makes a new empty folder; keep(files) copies `files`, a list of
// { file, folder } (a File, or null for an empty folder; the names of the folders it was in), into a new
// one and gives the paths of what lies directly in it.
EM_JS(void, plum_files_prepare, (), {
  if (Module['plumFiles']) {
    return;
  }
  const state = { folders: 0 };
  Module['plumFiles'] = state;
  const plain = (name) => {
    const one = name.split('/').join('_');
    return one === String() || one === '.' || one === '..' ? '_' : one;
  };
  state.folder = () => {
    const path = '/plum_files/' + (++state.folders);
    FS.mkdirTree(path);
    return path;
  };
  state.keep = async (files) => {
    const base = state.folder();
    const tops = new Set();
    for (const entry of files) {
      const names = entry.folder.map(plain);
      try {
        const data = entry.file ? new Uint8Array(await entry.file.arrayBuffer()) : null;
        if (entry.file) {
          names.push(plain(entry.file.name));
        }
        // Two files of one name (from different folders): the second in a folder of its own.
        let into = base;
        for (let i = 2; data && FS.analyzePath(into + '/' + names.join('/')).exists; ++i) {
          into = base + '/' + i;
        }
        const path = into + '/' + names.join('/');
        FS.mkdirTree(data ? path.substring(0, path.lastIndexOf('/')) : path);
        if (data) {
          FS.writeFile(path, data);
        }
        tops.add(into + '/' + names[0]);
      } catch (error) {
        console.error('cannot read the file ' + (entry.file ? entry.file.name : names.join('/')) + ': ' + error);
      }
    }
    return Array.from(tops);
  };
});

EM_JS(void, plum_files_listen, (const void* window), {
  const canvas = Module['canvas'];
  const files = Module['plumFiles'];
  const carriesFiles = (event) => event.dataTransfer && Array.from(event.dataTransfer.types).includes('Files');
  const over = (event) => {
    if (carriesFiles(event)) {
      event.preventDefault();  // else the browser does not drop here
      event.dataTransfer.dropEffect = 'copy';
    }
  };
  // Everything inside a dropped folder.
  const walk = async (entry, folder, found) => {
    if (entry.isFile) {
      found.push({ file: await new Promise((resolve, reject) => entry.file(resolve, reject)), folder: folder });
      return;
    }
    const inside = folder.concat([entry.name]);
    const reader = entry.createReader();
    let count = 0;
    for (;;) {  // it gives a few at a time
      const some = await new Promise((resolve, reject) => reader.readEntries(resolve, reject));
      if (some.length === 0) {
        break;
      }
      count += some.length;
      for (const child of some) {
        await walk(child, inside, found);
      }
    }
    if (count === 0) {
      found.push({ file: null, folder: inside });
    }
  };
  const drop = async (event) => {
    if (!carriesFiles(event)) {
      return;
    }
    event.preventDefault();  // else the browser opens the file instead of the page
    const at = canvas.getBoundingClientRect();
    const x = event.clientX - at.left;
    const y = event.clientY - at.top;
    // All of it before the first wait: the event's data is gone afterwards.
    const dropped = Array.from(event.dataTransfer.items)
      .filter((item) => item.kind === 'file')
      .map((item) => ({
        entry: item.webkitGetAsEntry ? item.webkitGetAsEntry() : null,
        file: item.getAsFile()
      }));
    const found = [];
    for (const item of dropped) {
      try {
        if (item.entry && item.entry.isDirectory) {
          await walk(item.entry, [], found);
        } else if (item.file) {
          found.push({ file: item.file, folder: [] });
        }
      } catch (error) {
        console.error('cannot read what was dropped: ' + error);
      }
    }
    for (const path of await files.keep(found)) {
      _plum_file_arrived(stringToNewUTF8(path));
    }
    _plum_files_dropped(window, x, y);
  };
  canvas.addEventListener('dragover', over);
  canvas.addEventListener('drop', drop);
  files.stop = () => {
    canvas.removeEventListener('dragover', over);
    canvas.removeEventListener('drop', drop);
  };
});

EM_JS(char*, plum_files_folder, (), { return stringToNewUTF8(Module['plumFiles'].folder()); });
EM_JS(void, plum_files_stop, (), { Module['plumFiles'].stop(); });
// clang-format on

namespace plum::detail {

std::vector<std::filesystem::path> takeArrivedFiles() { return std::exchange(arrived, {}); }

void prepareFiles() { plum_files_prepare(); }

std::filesystem::path newFileFolder() {
  plum_files_prepare();
  char* name = plum_files_folder();
  const std::filesystem::path folder = pathFromText(name);
  std::free(name);
  return folder;
}

void listenForDroppedFiles(const void* window, std::function<void(FileDrop)> dropped) {
  listeners()[window] = std::move(dropped);
  plum_files_prepare();
  plum_files_listen(window);
}

void stopListeningForDroppedFiles(const void* window) {
  listeners().erase(window);
  plum_files_stop();
}

}  // namespace plum::detail
