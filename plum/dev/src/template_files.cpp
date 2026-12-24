// SPDX-License-Identifier: MPL-2.0
// Hot reload and saving of template files: see template_files.hpp. A FileWatcher's thread
// posts changed contents to the UI thread (UiPoster); everything that touches the world
// happens there.
#include "plum/dev/template_files.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string_view>
#include <system_error>
#include <utility>

#include "plum/core/file.hpp"
#include "plum/core/message.hpp"
#include "plum/core/profiling.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/template_file.hpp"
#include "plum/ecs/template_groups.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/ui_thread.hpp"
#include "file_watcher.hpp"
#include "template_merge.hpp"
#include "template_versions.hpp"

namespace plum::dev {
namespace {

namespace fs = std::filesystem;

using Contents = std::map<std::string, std::string>;  // by path below the folder

bool isTemplateFile(const fs::path& file) { return file.extension() == ".plum"; }

std::optional<std::string> readFile(const fs::path& path) {
  std::ifstream file{path, std::ios::binary};
  if (!file) {
    return std::nullopt;
  }
  std::string text{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
  return file.bad() ? std::nullopt : std::optional{std::move(text)};
}

// Through a file beside it, so a crash or a full disk leaves the old one. Empty: written.
std::string writeFile(const fs::path& path, const std::string& text) {
  std::error_code error;
  const fs::path real = fs::exists(path, error) ? fs::canonical(path, error) : path;  // not over a link
  if (error) {
    return error.message();
  }
  fs::path beside = real;
  beside += ".tmp";
  std::ofstream file{beside, std::ios::binary | std::ios::trunc};
  file << text;
  file.close();
  if (!file) {
    fs::remove(beside, error);
    return "cannot write " + pathText(beside);
  }
  if (const fs::file_status status = fs::status(real, error); !error && fs::exists(status)) {
    fs::permissions(beside, status.permissions(), error);
  }
  fs::rename(beside, real, error);
  if (error) {
    const std::string message = error.message();
    fs::remove(beside, error);
    return message;
  }
  return {};
}

// Where the first node starts: after white space and comments.
std::size_t skipComments(std::string_view text, std::size_t at) {
  while (at < text.size()) {
    if (std::string_view{" \t\r\n"}.contains(text[at])) {
      ++at;
    } else if (text.substr(at, 2) == "//") {
      at = std::min(text.find('\n', at), text.size());
    } else if (text.substr(at, 2) == "/*") {
      const std::size_t end = text.find("*/", at + 2);
      at = end == std::string_view::npos ? text.size() : end + 2;
    } else {
      break;
    }
  }
  return at;
}
bool hasComments(std::string_view text) {
  bool quoted = false;
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (quoted && text[i] == '\\') {
      ++i;
    } else if (text[i] == '"') {
      quoted = !quoted;
    } else if (!quoted && (text.substr(i, 2) == "//" || text.substr(i, 2) == "/*")) {
      return true;
    }
  }
  return false;
}

// "GalleryCard": gallery_card.plum
std::string fileNameFor(std::string_view name) {
  std::string file;
  bool wordEnded = false;
  for (const char c : name) {
    const bool upper = c >= 'A' && c <= 'Z';
    const bool plain = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
    if (upper && wordEnded) {
      file += '_';
    }
    file += upper ? static_cast<char>(c - 'A' + 'a') : plain ? c : '_';
    wordEnded = plain;
  }
  return file + ".plum";
}

class Folder : public std::enable_shared_from_this<Folder> {
 public:
  Folder(const flecs::world& world, std::string_view directory, TemplateWatchConfig config)
      : world_{world.get_world().c_ptr()}, directory_{directory}, config_{std::move(config)} {}

  [[nodiscard]] const std::string& directory() const { return directory_; }
  [[nodiscard]] const TemplateWatchConfig& config() const { return config_; }

  // A new configuration for a folder that is watched already: unsaved changes stay.
  void configure(TemplateWatchConfig config) {
    config_ = std::move(config);
    follow(false);
  }

  void start() {
    flecs::world world{world_};
    for (const flecs::entity templ : detail::allTemplatesOf(world)) {
      if (const TemplateSource* source = templ.try_get<TemplateSource>();
          source != nullptr && source->directory == directory_) {
        files_[source->file].templ = templ;
        files_[source->file].saved = writeTemplate(templ).text;
      }
    }
    follow(true);
  }

  // Takes the files as they are and watches them from there on.
  void follow(bool first) {
    watcher_.reset();
    const FileStamps stamps = FileWatcher::look(pathOfName(directory_), isTemplateFile);  // before reading: a change meanwhile is seen later
    Contents contents;
    for (const auto& [file, stamp] : stamps) {
      if (std::optional<std::string> text = readFile(pathOfName(directory_) / pathOfName(file))) {
        contents.emplace(file, std::move(*text));
      }
    }
    take(contents, first);
    const flecs::world world{world_};
    watcher_ = std::make_unique<FileWatcher>(
        pathOfName(directory_), isTemplateFile, stamps, config_.interval,
        [weak = weak_from_this(), poster = uiPoster(world), folder = pathOfName(directory_)](const FileWatcher::Seen& seen) {
          Contents changed;
          std::vector<std::string> unread;
          for (const std::string& file : seen.changed) {
            if (std::optional<std::string> text = readFile(folder / pathOfName(file))) {
              changed.emplace(file, std::move(*text));
            } else {
              unread.push_back(file);
            }
          }
          if (!changed.empty()) {
            poster.post([weak, changed = std::move(changed)] {
              if (const std::shared_ptr<Folder> held = weak.lock()) {
                held->takeSeen(changed);
              }
            });
          }
          return unread;
        });
  }

  // What the watcher read. By now a file may say something else (saved again meanwhile):
  // then this is an older version, no change by somebody else, and the watcher brings the
  // newer one.
  void takeSeen(Contents contents) {
    std::erase_if(contents, [this](const auto& seen) {
      return readFile(pathOfName(directory_) / pathOfName(seen.first)) != seen.second;
    });
    take(contents, false);
  }

  [[nodiscard]] bool unsaved(flecs::entity templ) const {
    const File* file = fileOf(templ);
    return file == nullptr || writeTemplate(templ).text != file->saved;
  }
  [[nodiscard]] bool holds(flecs::entity templ) const { return fileOf(templ) != nullptr; }

  TemplateSave save(flecs::entity templ, bool force) {
    const TemplateText written = writeTemplate(templ);
    TemplateSave result;
    std::vector<std::string>& reasons = result.reasons;
    const auto known = std::ranges::find(files_, templ, [](const auto& f) { return f.second.templ; });
    result.file = known != files_.end() ? known->first : fileNameFor(templ.name().c_str());
    const fs::path path = pathOfName(directory_) / pathOfName(result.file);
    const std::optional<std::string> onDisk = readFile(path);
    std::string text = written.text;
    if (!detail::canBeRead(templ, text)) {
      reasons.emplace_back("what is written could not be read again");
    }
    if (known == files_.end()) {
      if (std::error_code error; onDisk || files_.contains(result.file) || fs::exists(path, error)) {
        reasons.emplace_back("another file has this name");  // not the template's: never by force
        return result;
      }
    } else {
      const File& file = known->second;
      if (file.problem.empty() && onDisk == file.content && written.text == file.saved) {
        result.status = SaveStatus::Unchanged;
        return result;
      }
      if (!onDisk) {
        reasons.emplace_back("the file is gone");
      } else {
        if (*onDisk != file.content) {
          reasons.emplace_back("the file was changed and not taken yet");
        } else if (!file.problem.empty()) {
          reasons.push_back("the file has an error and was not taken: " + file.problem);
        }
        // Only what changed, in the text as it is.
        const bool agreed = file.problem.empty() && *onDisk == file.content;
        if (std::optional<detail::MergedText> merged =
                detail::mergeTemplateText(templ, *onDisk, agreed ? file.saved : "", written.text)) {
          text = std::move(merged->text);
          for (const std::string& comment : merged->lost) {
            reasons.push_back("a comment in what was removed or replaced: " + comment);
          }
          result.commentsLeft = std::move(merged->left);
        } else {
          const std::size_t start = skipComments(*onDisk, 0);
          if (hasComments(std::string_view{*onDisk}.substr(start))) {
            reasons.emplace_back("comments after the start of the first node");
          }
          if (start > 0) {
            text = onDisk->substr(0, start) + text.substr(text.find('\n') + 1);  // its own first line
          }
        }
      }
    }
    std::ranges::copy(written.lost, std::back_inserter(reasons));
    if (!reasons.empty() && !force) {
      result.status = SaveStatus::Refused;
      result.commentsLeft.clear();
      return result;
    }
    if (std::string error = writeFile(path, text); !error.empty()) {
      reasons.push_back(std::move(error));
      return result;
    }
    // The watcher sees the new file too; its contents are known then.
    files_[result.file] = {.templ = templ, .content = std::move(text), .saved = written.text, .problem = {}};
    templ.set<TemplateSource>({.directory = directory_, .file = result.file});
    result.status = SaveStatus::Saved;
    return result;
  }

 private:
  struct File {
    flecs::entity templ;
    std::string content;  // as last read
    std::string saved;    // writeTemplate() when the template and the file agreed
    std::string problem;  // why `content` was not taken
  };

  [[nodiscard]] const File* fileOf(flecs::entity templ) const {
    const auto found = std::ranges::find(files_, templ, [](const auto& f) { return f.second.templ; });
    return found != files_.end() ? &found->second : nullptr;
  }

  // Makes the templates what the files say, whatever the order they need. Files that use a
  // changed template are taken again: what they change in its instances may have gone and
  // come back, or fit no longer.
  void take(const Contents& contents, bool first) {
    PLUM_ZONE_SCOPED;
    std::set<std::string> edited;
    for (auto& [name, file] : files_) {
      if (file.templ.is_valid() && file.templ.is_alive() && unsaved(file.templ)) {
        edited.insert(name);
      }
    }
    std::set<std::string> changed;
    std::vector<std::string> left;
    for (const auto& [name, text] : contents) {
      File& file = files_[name];
      if (first || text != file.content) {
        file.content = text;
        changed.insert(name);
        left.push_back(name);
      }
    }
    if (left.empty()) {
      return;  // what was just saved
    }
    std::map<std::string, std::string> problemsBefore;
    for (const auto& [name, file] : files_) {
      if (!file.problem.empty()) {
        problemsBefore.emplace(name, file.problem);
        if (!changed.contains(name)) {
          left.push_back(name);
        }
      }
    }
    std::map<std::string, TemplateReload> reports;
    for (bool progress = true; progress && !left.empty();) {
      progress = false;
      std::vector<std::string> next;
      for (const std::string& name : std::exchange(left, {})) {
        File& file = files_[name];
        const std::string before = file.templ.is_valid() && file.templ.is_alive() ? writeTemplate(file.templ).text : "";
        const std::optional<TemplateFileError> error = takeOne(name, file);
        const bool cause = changed.contains(name) || problemsBefore.contains(name);
        if (error) {
          file.problem = (error->line > 0 ? "line " + std::to_string(error->line) + ": " : "") + error->message;
          reports[name] = {.file = name, .line = error->line, .error = error->message};
          if (!std::ranges::contains(next, name)) {
            next.push_back(name);
          }
          continue;
        }
        progress = true;
        file.problem.clear();
        const bool differs = file.saved != before;
        if (cause && (!first || differs)) {
          reports[name] = {.file = name, .line = 0, .error = {}, .replacedChanges = !first && edited.contains(name)};
        } else {
          reports.erase(name);
        }
        if (!cause || !differs) {
          continue;
        }
        for (const auto& [other, user] : files_) {
          if (other != name && user.problem.empty() && !edited.contains(other) && user.templ.is_valid() &&
              user.templ.is_alive() && !std::ranges::contains(next, other) && detail::usesAnyVersion(user.templ, file.templ)) {
            next.push_back(other);
          }
        }
      }
      left = std::move(next);
    }
    for (const auto& [name, report] : reports) {
      const auto before = problemsBefore.find(name);
      if (!report.error.empty() && !changed.contains(name) && before != problemsBefore.end() &&
          before->second == files_[name].problem) {
        continue;  // said already
      }
      tell(report);
    }
  }

  std::optional<TemplateFileError> takeOne(const std::string& name, File& file) {
    flecs::world world{world_};
    std::optional<TemplateFileError> error;
    if (file.templ.is_valid() && file.templ.is_alive() && file.templ.has<Template>()) {
      if (const auto updated = updateTemplate(file.templ, file.content); !updated) {
        error = updated.error();
      }
    } else if (const auto made = readNew(world, file.content)) {
      file.templ = *made;
      made->set<TemplateSource>({.directory = directory_, .file = name});
    } else {
      return made.error();
    }
    syncTemplates(world);
    file.saved = writeTemplate(file.templ).text;
    return error;
  }
  // A folder defined into a template group: new files go there too.
  std::expected<flecs::entity, TemplateFileError> readNew(const flecs::world& world, const std::string& text) const {
    const detail::IntoTemplateGroup into{detail::groupOfFolder(world, directory_)};
    return readTemplate(world, text);
  }

  void tell(const TemplateReload& report) const {
    if (config_.reloaded) {
      config_.reloaded(report);
    } else if (report.error.empty()) {
      detail::say(MessageLevel::Info, "templates", "%s taken%s", report.file.c_str(),
                  report.replacedChanges ? " (over changes that were not saved)" : "");
    } else {
      detail::say(MessageLevel::Warning, "templates", "%s/%s:%d: %s", directory_.c_str(), report.file.c_str(), report.line,
                  report.error.c_str());
    }
  }

  ecs_world_t* world_;  // not a flecs::world, which would keep it alive
  std::string directory_;
  TemplateWatchConfig config_;
  std::map<std::string, File> files_;
  std::unique_ptr<FileWatcher> watcher_;  // last: its thread ends first
};

// World singleton; the folders go, and their threads end, with the world.
struct WatchedFolders {
  std::vector<std::shared_ptr<Folder>> folders;
};

std::vector<std::shared_ptr<Folder>> foldersOf(flecs::entity templ) {
  if (!templ.is_valid() || !templ.is_alive() || !templ.has<Template>()) {
    return {};
  }
  const WatchedFolders* watched = templ.world().try_get<WatchedFolders>();
  return watched != nullptr ? watched->folders : std::vector<std::shared_ptr<Folder>>{};
}
std::shared_ptr<Folder> folderOf(const std::vector<std::shared_ptr<Folder>>& folders, flecs::entity templ) {
  const auto found = std::ranges::find_if(folders, [&](const auto& f) { return f->holds(templ); });
  return found != folders.end() ? *found : nullptr;
}

// The first template of a group that has no folder yet: makes one beside that of the regular
// templates and watches it.
TemplateSave saveInNewFolder(const std::vector<std::shared_ptr<Folder>>& folders, flecs::entity templ, flecs::entity group,
                             const SaveOptions& options) {
  const flecs::world world = templ.world();
  const auto regular =
      std::ranges::find_if(folders, [&](const auto& f) { return !detail::groupOfFolder(world, f->directory()).is_valid(); });
  if (regular == folders.end()) {
    return {.status = SaveStatus::Failed, .file = {}, .reasons = {"only folders of other template groups are watched"}};
  }
  std::string directory = (*regular)->directory();
  while (directory.size() > 1 && directory.ends_with('/')) {
    directory.pop_back();
  }
  directory += "_" + pathText(fs::path{fileNameFor(group.name().c_str())}.stem());
  std::error_code error;
  if (fs::exists(pathOfName(directory), error)) {
    // Not taken: its files may be anything.
    return {.status = SaveStatus::Failed,
            .file = {},
            .reasons = {"the template group has no folder of files, and " + directory +
                        " is there already: the program has to define it for the group "
                        "(defineTemplates(world, folder, group)) and watch it"}};
  }
  if (!fs::create_directory(pathOfName(directory), error)) {
    return {.status = SaveStatus::Failed, .file = {}, .reasons = {"cannot make " + directory + ": " + error.message()}};
  }
  detail::setGroupOfFolder(group, directory);
  watchTemplates(world, {.directory = directory, .files = {}}, (*regular)->config());
  for (const std::shared_ptr<Folder>& folder : foldersOf(templ)) {
    if (folder->directory() == directory) {
      TemplateSave saved = folder->save(templ, options.force);
      saved.newFolder = directory;
      return saved;
    }
  }
  return {.status = SaveStatus::Failed, .file = {}, .reasons = {"cannot watch " + directory}};
}

}  // namespace

void watchTemplates(const flecs::world& world, const TemplateFolder& folder, TemplateWatchConfig config) {
  std::error_code error;
  if (folder.directory.empty() || !fs::is_directory(pathOfName(folder.directory), error)) {
    return;  // the web, or the program runs where its source is not
  }
  registerUiThreadComponents(world);
  std::vector<std::shared_ptr<Folder>>& folders = world.ensure<WatchedFolders>().folders;
  const auto same = std::ranges::find_if(folders, [&](const auto& f) { return f->directory() == folder.directory; });
  if (same != folders.end()) {
    (*same)->configure(std::move(config));
    return;
  }
  const auto made = std::make_shared<Folder>(world, folder.directory, std::move(config));
  folders.push_back(made);
  made->start();
}

TemplateSave saveTemplate(flecs::entity templ, const SaveOptions& options) {
  const std::vector<std::shared_ptr<Folder>> folders = foldersOf(templ);
  if (folders.empty()) {
    return {.status = SaveStatus::Failed, .file = {}, .reasons = {"not a template, or no folder is watched"}};
  }
  const detail::RegularTemplates regular{templ};
  if (const std::shared_ptr<Folder> own = folderOf(folders, templ)) {
    return own->save(templ, options.force);
  }
  // A new file: beside those of the template's group, or of the regular templates. In
  // another folder it would be read as something else.
  const flecs::entity group = templateGroupOf(templ);
  const auto folder = std::ranges::find_if(
      folders, [&](const auto& f) { return detail::groupOfFolder(templ.world(), f->directory()) == group; });
  if (folder == folders.end()) {
    if (!group.is_valid()) {
      return {.status = SaveStatus::Failed, .file = {}, .reasons = {"only folders of template groups are watched"}};
    }
    return saveInNewFolder(folders, templ, group, options);
  }
  return (*folder)->save(templ, options.force);
}

bool hasUnsavedChanges(flecs::entity templ) {
  const std::vector<std::shared_ptr<Folder>> folders = foldersOf(templ);
  if (folders.empty()) {
    return false;
  }
  const std::shared_ptr<Folder> own = folderOf(folders, templ);
  return own == nullptr || own->unsaved(templ);
}

}  // namespace plum::dev
