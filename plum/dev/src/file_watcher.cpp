// SPDX-License-Identifier: MPL-2.0
#include "file_watcher.hpp"

#include <algorithm>
#include <system_error>
#include <utility>

#include "plum/core/profiling.hpp"

namespace plum::dev {

namespace fs = std::filesystem;

fs::path pathOfName(std::string_view name) { return {std::u8string{name.begin(), name.end()}}; }

FileStamps FileWatcher::look(const fs::path& directory, const Wanted& wanted) {
  FileStamps found;
  std::error_code error;
  for (fs::recursive_directory_iterator at{directory, error}, end; !error && at != end; at.increment(error)) {
    std::error_code gone;  // a file can go while it is looked at
    if (!wanted(at->path()) || !at->is_regular_file(gone)) {
      continue;
    }
    const FileStamp stamp{.time = at->last_write_time(gone), .size = at->file_size(gone)};
    if (!gone) {
      const std::u8string name = at->path().lexically_relative(directory).generic_u8string();
      found.emplace(std::string{name.begin(), name.end()}, stamp);
    }
  }
  return found;
}

FileWatcher::FileWatcher(fs::path directory, Wanted wanted, FileStamps known, std::chrono::milliseconds interval,
                         Told told)
    : directory_{std::move(directory)}, wanted_{std::move(wanted)}, interval_{interval}, told_{std::move(told)}, thread_{[this, stamps = std::move(known)]() mutable { run(stamps); }} {}

FileWatcher::~FileWatcher() {
  {
    const std::scoped_lock lock{mutex_};
    stop_ = true;
  }
  wake_.notify_all();
  thread_.join();
}

void FileWatcher::run(FileStamps& known) {
  PLUM_THREAD_NAME("File watcher");
  FileStamps last = known;
  std::unique_lock lock{mutex_};
  while (!wake_.wait_for(lock, interval_, [this] { return stop_; })) {
    FileStamps now = look(directory_, wanted_);
    Seen seen;
    for (const auto& [file, stamp] : now) {
      const auto before = known.find(file);
      const auto previous = last.find(file);
      if ((before == known.end() || before->second != stamp) && previous != last.end() && previous->second == stamp) {
        seen.changed.push_back(file);  // else the same, or perhaps still being written
      }
    }
    for (const auto& [file, stamp] : known) {
      if (!now.contains(file) && !last.contains(file)) {
        seen.gone.push_back(file);  // not one an editor is just replacing
      }
    }
    if (!seen.changed.empty() || !seen.gone.empty()) {
      const std::vector<std::string> again = told_(seen);
      for (const std::string& file : seen.changed) {
        if (!std::ranges::contains(again, file)) {
          known[file] = now[file];
        }
      }
      for (const std::string& file : seen.gone) {
        known.erase(file);
      }
    }
    last = std::move(now);
  }
}

}  // namespace plum::dev
