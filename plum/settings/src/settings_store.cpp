// SPDX-License-Identifier: MPL-2.0
#include "plum/settings/settings_store.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <utility>

#include "plum/core/file.hpp"
#include "file_lock.hpp"

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#endif

namespace plum {
namespace {

// Escapes for the text format: backslash, newline, carriage return; in keys also '='.
std::string escape(std::string_view text, bool key) {
  std::string out;
  out.reserve(text.size());
  for (const char c : text) {
    switch (c) {
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '=':
        out += key ? "\\=" : "=";
        break;
      default: out += c;
    }
  }
  return out;
}

std::string unescape(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (std::size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    if (c != '\\' || i + 1 == text.size()) {
      out += c;
      continue;
    }
    const char next = text[++i];
    out += next == 'n' ? '\n' : next == 'r' ? '\r' : next;
  }
  return out;
}

// The first '=' not escaped by a backslash.
std::size_t separator(std::string_view line) {
  for (std::size_t i = 0; i < line.size(); ++i) {
    if (line[i] == '\\') {
      ++i;
    } else if (line[i] == '=') {
      return i;
    }
  }
  return std::string_view::npos;
}

// The file's text, empty when there is no such file; nullopt when it cannot be read.
std::optional<std::string> readFile(const std::filesystem::path& path) {
  std::FILE* file = openFile(path, "rb");
  if (file == nullptr) {
    return errno == ENOENT || errno == ENOTDIR ? std::optional{std::string{}} : std::nullopt;
  }
  std::string text;
  char buffer[4096];
  std::size_t read = 0;
  while ((read = std::fread(buffer, 1, sizeof buffer, file)) > 0) {
    text.append(buffer, read);
  }
  const bool failed = std::ferror(file) != 0;
  std::fclose(file);
  return failed ? std::nullopt : std::optional{std::move(text)};
}

class FileBackend final : public ISettingsBackend {
 public:
  explicit FileBackend(std::filesystem::path path) : path_(std::move(path)) {}

  std::optional<SettingsValues> load() override {
    // Windows does not let another copy replace a file that is open. Too long a wait does not
    // matter otherwise: the file is replaced as a whole.
    const detail::FileLock lock(lockPath(), detail::FileLock::Make::No);
    const std::optional<std::string> text = readFile(path_);
    if (!text) {
      std::fprintf(stderr, "settings: cannot read %s; it is left as it is, this run saves no settings\n",
                   pathText(path_).c_str());
      return std::nullopt;
    }
    return parseSettings(*text);
  }

  bool update(const std::function<void(SettingsValues&)>& change) override {
    std::error_code error;
    if (path_.has_parent_path()) {
      std::filesystem::create_directories(path_.parent_path(), error);
    }
    const detail::FileLock lock(lockPath(), detail::FileLock::Make::Yes);
    if (lock.busy()) {
      return false;  // not a problem to report: another copy is writing, the store tries again
    }
    const std::optional<std::string> saved = readFile(path_);
    const bool written = saved && write(*saved, change);
    if (!written && !warned_) {
      warned_ = true;  // once: a read-only directory would otherwise warn at every try
      std::fprintf(stderr, "settings: cannot write %s\n", pathText(path_).c_str());
    }
    return written;
  }

  [[nodiscard]] double flushDelay() const override { return 1.0; }
  [[nodiscard]] std::string location() const override { return pathText(path_); }

 private:
  [[nodiscard]] std::filesystem::path lockPath() const {
    std::filesystem::path path = path_;
    path += ".lock";
    return path;
  }

  [[nodiscard]] bool write(const std::string& saved, const std::function<void(SettingsValues&)>& change) const {
    SettingsValues values = parseSettings(saved);
    change(values);
    const std::string text = formatSettings(values);
    // A name of its own for every write: without locks two copies may write at the same time.
    static std::atomic<unsigned> writes{0};
    std::filesystem::path temporary = path_;
    temporary += "." + std::to_string(detail::processId()) + "-" + std::to_string(++writes) + ".tmp";
    std::FILE* file = openFile(temporary, "wb");
    if (file == nullptr) {
      return false;
    }
    bool written = std::fwrite(text.data(), 1, text.size(), file) == text.size();
    written = std::fclose(file) == 0 && written;
    std::error_code error;
    if (written) {
      std::filesystem::rename(temporary, path_, error);
      written = !error;
    }
    if (!written) {
      std::filesystem::remove(temporary, error);
    }
    return written;
  }

  std::filesystem::path path_;
  bool warned_{false};
};

#if defined(__EMSCRIPTEN__)
// localStorage may be unavailable (blocked storage, some private modes): the length is -2
// then (-1: no such item), and writes fail (also when it is full).
EM_JS(int, plum_settings_length, (const char* name), {
  try {
    const text = window.localStorage.getItem(UTF8ToString(name));
    return text === null ? -1 : lengthBytesUTF8(text);
  } catch (e) {
    return -2;
  }
});
EM_JS(void, plum_settings_read, (const char* name, char* buffer, int size), {
  try {
    stringToUTF8(window.localStorage.getItem(UTF8ToString(name)) || String(), buffer, size);
  } catch (e) {
  }
});
EM_JS(int, plum_settings_write, (const char* name, const char* text), {
  try {
    window.localStorage.setItem(UTF8ToString(name), UTF8ToString(text));
    return 1;
  } catch (e) {
    return 0;
  }
});

class WebBackend final : public ISettingsBackend {
 public:
  explicit WebBackend(std::string name) : name_(std::move(name)) {}

  std::optional<SettingsValues> load() override {
    const int length = plum_settings_length(name_.c_str());
    if (length < 0) {
      return length == -1 ? std::optional{SettingsValues{}} : std::nullopt;
    }
    std::string text(static_cast<std::size_t>(length) + 1, '\0');
    plum_settings_read(name_.c_str(), text.data(), length + 1);
    text.resize(static_cast<std::size_t>(length));
    return parseSettings(text);
  }
  // Reading and writing are one step for other tabs: they run no code of this page in between,
  // and browsers have no lock that a closing page could wait for.
  bool update(const std::function<void(SettingsValues&)>& change) override {
    std::optional<SettingsValues> values = load();
    if (!values) {
      return false;
    }
    change(*values);
    return plum_settings_write(name_.c_str(), formatSettings(*values).c_str()) != 0;
  }
  [[nodiscard]] double flushDelay() const override { return 0.0; }
  [[nodiscard]] std::string location() const override { return "localStorage: " + name_; }

 private:
  std::string name_;
};
#endif

}  // namespace

std::unique_ptr<ISettingsBackend> fileSettingsBackend(std::filesystem::path path) {
  return std::make_unique<FileBackend>(std::move(path));
}

std::unique_ptr<ISettingsBackend> webSettingsBackend([[maybe_unused]] const std::string& name) {
#if defined(__EMSCRIPTEN__)
  return std::make_unique<WebBackend>(name);
#else
  return nullptr;
#endif
}

std::string formatSettings(const SettingsValues& values) {
  std::string text = "# Settings, written by the program (one key=value per line)\n";
  for (const auto& [key, value] : values) {
    text += escape(key, true);
    text += '=';
    text += escape(value, false);
    text += '\n';
  }
  return text;
}

SettingsValues parseSettings(std::string_view text) {
  SettingsValues values;
  while (!text.empty()) {
    const std::size_t end = text.find('\n');
    std::string_view line = text.substr(0, end);
    text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
    if (!line.empty() && line.back() == '\r') {
      line.remove_suffix(1);  // a file edited on Windows
    }
    if (line.empty() || line.front() == '#') {
      continue;
    }
    const std::size_t at = separator(line);
    if (at == std::string_view::npos) {
      continue;
    }
    values.insert_or_assign(unescape(line.substr(0, at)), unescape(line.substr(at + 1)));
  }
  return values;
}

std::string SettingCodec<std::vector<std::string>>::encode(const std::vector<std::string>& items) {
  std::string text;
  for (const std::string& item : items) {
    for (const char c : item) {
      if (c == ',' || c == '\\') {
        text += '\\';
      }
      text += c;
    }
    text += ',';
  }
  return text;
}

std::optional<std::vector<std::string>> SettingCodec<std::vector<std::string>>::decode(std::string_view text) {
  std::vector<std::string> items;
  std::string item;
  bool open = false;  // an item started and not yet ended by ','
  for (std::size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    if (c == '\\' && i + 1 < text.size()) {
      item += text[++i];
      open = true;
    } else if (c == ',') {
      items.push_back(std::move(item));
      item.clear();
      open = false;
    } else {
      item += c;
      open = true;
    }
  }
  if (open) {
    return std::nullopt;  // the last item has no ',': not text this codec wrote
  }
  return items;
}

SettingsStore::SettingsStore(std::unique_ptr<ISettingsBackend> backend) : backend_(std::move(backend)) {
  if (backend_ != nullptr) {
    if (std::optional<SettingsValues> saved = backend_->load()) {
      values_ = std::move(*saved);
    } else {
      backend_.reset();  // memory only: saving would replace what could not be read
    }
  }
}

SettingsStore::~SettingsStore() {
  try {
    sync();
    flush();
  } catch (...) {  // e.g. an application's codec: the program ends in order without the last changes
    std::fputs("settings: the last changes were not saved (an exception)\n", stderr);
  }
}

std::optional<std::string> SettingsStore::value(std::string_view key) const {
  if (!used_.contains(key)) {
    used_.emplace(key);
  }
  const auto it = values_.find(key);
  return it != values_.end() ? std::optional<std::string>{it->second} : std::nullopt;
}

bool SettingsStore::setValue(std::string_view key, std::string_view text) {
  if (forgotten_) {
    return false;
  }
  if (!used_.contains(key)) {
    used_.emplace(key);
  }
  const auto it = values_.find(key);
  if (it != values_.end()) {
    if (it->second == text && !dropped_.contains(key)) {
      return false;  // else it is saved no more (unused until now) and has to be again
    }
    it->second = text;
  } else {
    values_.emplace(std::string{key}, std::string{text});
  }
  changed_.emplace(key);
  dirty_ = true;
  return true;
}

void SettingsStore::remove(std::string_view key) {
  if (forgotten_) {
    return;
  }
  const auto it = values_.find(key);
  if (it != values_.end()) {
    changed_.insert(it->first);
    values_.erase(it);
    dirty_ = true;
  }
}

void SettingsStore::removePrefix(std::string_view prefix) {
  for (auto it = values_.lower_bound(prefix); it != values_.end() && it->first.starts_with(prefix);) {
    changed_.insert(it->first);
    it = values_.erase(it);
    dirty_ = true;
  }
}

std::vector<std::string> SettingsStore::keys(std::string_view prefix) const {
  std::vector<std::string> found;
  for (auto it = values_.lower_bound(prefix); it != values_.end() && it->first.starts_with(prefix); ++it) {
    found.push_back(it->first);
  }
  return found;
}

void SettingsStore::clear() {
  if (!values_.empty()) {
    values_.clear();
    changed_.clear();
    dropped_.clear();
    cleared_ = true;
    dirty_ = true;
  }
}

void SettingsStore::forget() {
  values_.clear();
  changed_.clear();
  dropped_.clear();
  cleared_ = true;
  dirty_ = true;
  flush();
  forgotten_ = true;
}

void SettingsStore::sync() {
  for (Tracked& tracked : tracked_) {
    const std::uint64_t version = tracked.version();
    if (version != tracked.seen) {
      tracked.seen = version;
      setValue(tracked.key, tracked.encode());
    }
  }
}

// What this run changed, on top of what is saved now. Keys this run neither used nor found
// when it began are another copy's, or a newer version's: they stay.
void SettingsStore::applyChanges(SettingsValues& saved) const {
  if (cleared_) {
    saved.clear();
  }
  for (const std::string& key : changed_) {
    if (const auto it = values_.find(key); it != values_.end()) {
      saved.insert_or_assign(key, it->second);
    } else {
      saved.erase(key);
    }
  }
  for (const auto& [key, text] : values_) {
    const bool dropped = dropped_.contains(key);
    if (used_.contains(key)) {
      if (dropped) {
        saved.emplace(key, text);  // used after an earlier write dropped it
      }
    } else if (!dropped) {
      // Unused so far: as it was loaded. Another value was saved by another copy.
      if (const auto it = saved.find(key); it != saved.end() && it->second == text) {
        saved.erase(it);
      }
    }
  }
}

void SettingsStore::flush() {
  dirtySince_.reset();
  if (!dirty_) {
    return;
  }
  dirty_ = false;
  if (backend_ != nullptr) {
    dirty_ = !backend_->update([this](SettingsValues& saved) { applyChanges(saved); });
  }
  if (!dirty_) {
    changed_.clear();
    cleared_ = false;
    for (const auto& [key, text] : values_) {
      if (!used_.contains(key)) {
        dropped_.insert(key);
      } else {
        dropped_.erase(key);
      }
    }
  }
  writeFailed_ = dirty_;
}

double SettingsStore::flushIfDue(double now) {
  if (!dirty_) {
    dirtySince_.reset();
    return std::numeric_limits<double>::infinity();
  }
  if (!dirtySince_) {
    dirtySince_ = now;
  }
  double delay = backend_ != nullptr ? backend_->flushDelay() : 0.0;
  if (writeFailed_) {
    delay = std::max(delay, kRetrySeconds);
  }
  const double left = *dirtySince_ + delay - now;
  if (left <= 0.0) {
    flush();
    if (writeFailed_) {
      dirtySince_ = now;
      return std::max(delay, kRetrySeconds);
    }
    return std::numeric_limits<double>::infinity();
  }
  return left;
}

std::string SettingsStore::location() const {
  return backend_ != nullptr ? backend_->location() : std::string{};
}

std::filesystem::path defaultSettingsPath(std::string_view application) {
  std::string name;
  for (const char c : application) {
    const bool bad = c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' ||
                     c == '>' || c == '|' || static_cast<unsigned char>(c) < 32;
    name += bad ? '_' : c;
  }
  if (name.empty() || name == "." || name == "..") {
    name = "PLUM";
  }
  std::filesystem::path directory;
#if defined(_WIN32)
  // The wide variable: a user name may have characters outside the system's code page.
  if (const wchar_t* appData = _wgetenv(L"APPDATA"); appData != nullptr) {
    directory = appData;
  }
#else
  const auto env = [](const char* variable) -> std::filesystem::path {
    const char* value = std::getenv(variable);
    return value != nullptr && *value != '\0' ? std::filesystem::path{value} : std::filesystem::path{};
  };
#if defined(__APPLE__)
  if (const std::filesystem::path home = env("HOME"); !home.empty()) {
    directory = home / "Library" / "Application Support";
  }
#else
  directory = env("XDG_CONFIG_HOME");
  if (directory.empty()) {
    if (const std::filesystem::path home = env("HOME"); !home.empty()) {
      directory = home / ".config";
    }
  }
#endif
#endif
  return directory / name / "settings.txt";
}

std::unique_ptr<ISettingsBackend> settingsBackend(const SettingsConfig& config) {
  if (const char* overridden = std::getenv("PLUM_SETTINGS_PATH"); overridden != nullptr && *overridden != '\0') {
    if (std::string_view{overridden} == "none") {
      return nullptr;
    }
    return fileSettingsBackend(overridden);
  }
  if (!config.saveBetweenRuns) {
    return nullptr;  // opt in: no file, no localStorage
  }
#if defined(__EMSCRIPTEN__)
  return webSettingsBackend(config.application + " settings");
#else
  return fileSettingsBackend(config.path.empty() ? defaultSettingsPath(config.application) : config.path);
#endif
}

fruit::Component<fruit::Required<SettingsConfig>, SettingsStore> getSettingsComponent() {
  return fruit::createComponent().registerProvider(
      [](const SettingsConfig& config) { return new SettingsStore(settingsBackend(config)); });
}

}  // namespace plum
