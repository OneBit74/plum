// SPDX-License-Identifier: MPL-2.0
// Notices changed files below a folder (template_files.cpp, asset_files.cpp): a thread looks
// at their times and sizes.
#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace plum::dev {

struct FileStamp {
  std::filesystem::file_time_type time;
  std::uintmax_t size{0};
  bool operator==(const FileStamp&) const = default;
};
/// By path below the folder, UTF-8 with '/' between directories.
using FileStamps = std::map<std::string, FileStamp>;

/// Folder and file names are UTF-8 (on Windows a path made from a std::string is not).
[[nodiscard]] std::filesystem::path pathOfName(std::string_view name);

class FileWatcher {
 public:
  using Wanted = std::function<bool(const std::filesystem::path&)>;
  /// What a look found: files that are new or say something else than when they were last
  /// told, and stayed the same for one interval; and files that went and stayed away.
  struct Seen {
    std::vector<std::string> changed;
    std::vector<std::string> gone;
  };
  /// Called on the thread. Returns those of `changed` it could not read: they are told again.
  using Told = std::function<std::vector<std::string>(const Seen&)>;

  /// The files below `directory` that are `wanted`.
  [[nodiscard]] static FileStamps look(const std::filesystem::path& directory, const Wanted& wanted);

  /// Looks every `interval` for what differs from `known`, until it is destroyed.
  FileWatcher(std::filesystem::path directory, Wanted wanted, FileStamps known, std::chrono::milliseconds interval,
              Told told);
  ~FileWatcher();
  FileWatcher(const FileWatcher&) = delete;
  FileWatcher& operator=(const FileWatcher&) = delete;

 private:
  void run(FileStamps& known);

  std::filesystem::path directory_;
  Wanted wanted_;
  std::chrono::milliseconds interval_;
  Told told_;
  std::mutex mutex_;
  std::condition_variable wake_;
  bool stop_{false};
  std::thread thread_;  // last: starts when the rest is there
};

}  // namespace plum::dev
