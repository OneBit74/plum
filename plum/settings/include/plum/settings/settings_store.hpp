// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <any>
#include <charconv>
#include <concepts>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <locale>
#include <sstream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <vector>

#include <fruit/fruit.h>
#include <glm/glm.hpp>

#include "plum/core/state.hpp"

namespace plum {

/// Saved settings by key, as text (see SettingsStore).
using SettingsValues = std::map<std::string, std::string, std::less<>>;

/// Where a SettingsStore keeps its values between runs.
class ISettingsBackend {
 public:
  virtual ~ISettingsBackend() = default;
  /// The values saved last time (empty when there are none); nullopt when there may be some
  /// but they cannot be read: the store then saves nothing, so they are not lost.
  [[nodiscard]] virtual std::optional<SettingsValues> load() = 0;
  /// Changes what is saved: reads it again (another running copy of the program may have
  /// written since load()), lets `change` edit the values and writes them; no other copy
  /// writes in between. `change` may run without its result being saved. False when that
  /// failed: what was saved is as it was, and the store tries again.
  [[nodiscard]] virtual bool update(const std::function<void(SettingsValues&)>& change) = 0;
  /// Seconds a change may wait before it is written (writes are batched: a window dragged
  /// for a second writes once). 0: at once.
  [[nodiscard]] virtual double flushDelay() const = 0;
  /// Where the values go, for messages (a file path, "localStorage: name").
  [[nodiscard]] virtual std::string location() const = 0;
};

/// A file in the settings text format (formatSettings), written to a temporary file next
/// to it and renamed over it, so a crash while writing keeps the old file. Missing
/// directories are made on the first write. Waits one second before writing. A file that is
/// there but cannot be read is left alone (load() gives nullopt). Processes take turns
/// through a lock on `<path>.lock`, an empty file that stays; where the file system has no
/// locks they write without.
[[nodiscard]] std::unique_ptr<ISettingsBackend> fileSettingsBackend(std::filesystem::path path);
/// The browser's localStorage, one item named `name` holding the settings text. Writes at
/// once (a closing page runs no more code). Only in the web build; elsewhere null.
[[nodiscard]] std::unique_ptr<ISettingsBackend> webSettingsBackend(const std::string& name);

/// The text form of settings: one `key=value` per line, sorted by key, after a comment
/// line. Backslash, newline and carriage return are escaped as \\, \n and \r; in keys
/// also '=' (as \=).
[[nodiscard]] std::string formatSettings(const SettingsValues& values);
/// Reads formatSettings() text. Empty lines and lines starting with '#' are skipped, and
/// so are lines without '=' (a hand-edited file keeps what it can).
[[nodiscard]] SettingsValues parseSettings(std::string_view text);

/// Converts a setting to its text and back. Built in: bool, integers, floating point,
/// std::string, enums (their number), glm vectors of float and int, and
/// std::vector<std::string>. Specialize it for other types:
///
///     template <> struct plum::SettingCodec<Volume> {
///       static std::string encode(const Volume& v) { return SettingCodec<float>::encode(v.db); }
///       static std::optional<Volume> decode(std::string_view text) { ... }
///     };
///
/// decode returns nullopt for text it cannot read (the default is used then).
template <typename T>
struct SettingCodec;

/// The values of an application's settings between runs: string keys to string values,
/// loaded from the backend when made and written back by flush(). Keys are paths by
/// convention ("window/main/size", "audio/volume"). Values are text; SettingCodec converts
/// typed values, persistent() keeps a State in the store.
///
/// Changes are kept in memory until flush(); flushIfDue() batches them by the backend's
/// delay (UiSystem::setSettings calls it every frame), and the destructor writes what is
/// left. A write that fails is tried again every kRetrySeconds and by the destructor. Without
/// a backend, or when what it saved cannot be read, the store keeps its values in memory
/// only.
///
/// Several copies of a program (or browser tabs) may share what is saved: a write changes only
/// the keys this run set or removed and keeps what others wrote meanwhile. For one key the last
/// change wins. A running store does not see the others' changes; the next run does.
///
/// Values nothing asked for in this run stay saved: they may be a dialog's that was not opened,
/// or a newer version's. removeUnused() forgets them, for a program that wants to clean up.
///
/// One thread: the UI thread, like State.
class SettingsStore {
 public:
  /// Seconds until a failed write is tried again.
  static constexpr double kRetrySeconds = 10.0;

  explicit SettingsStore(std::unique_ptr<ISettingsBackend> backend = nullptr);
  ~SettingsStore();
  SettingsStore(const SettingsStore&) = delete;
  SettingsStore& operator=(const SettingsStore&) = delete;

  /// The text stored under `key`, if any. Marks the key as used (see used()).
  [[nodiscard]] std::optional<std::string> value(std::string_view key) const;
  /// Whether `key` was read (value, get, persistent, a Persist entity restored) or set in this
  /// run.
  [[nodiscard]] bool used(std::string_view key) const { return used_.contains(key); }
  /// The value under `key` decoded as T, if there is one and it can be read.
  template <typename T>
  [[nodiscard]] std::optional<T> get(std::string_view key) const {
    const std::optional<std::string> text = value(key);
    return text ? SettingCodec<T>::decode(*text) : std::nullopt;
  }
  /// Stores `text` under `key`. Returns whether that changes what is saved (only then the
  /// store is dirty).
  bool setValue(std::string_view key, std::string_view text);
  template <typename T>
  bool set(std::string_view key, const T& value) {
    return setValue(key, SettingCodec<T>::encode(value));
  }
  /// Forgets `key`.
  void remove(std::string_view key);
  /// Forgets every key starting with `prefix`.
  void removePrefix(std::string_view prefix);
  /// Forgets every key starting with `prefix` that is not used() so far: those of things that
  /// no longer exist, but also of anything this run merely has not made yet (a dialog not
  /// opened), so call it once all that is to be kept was made. Returns how many.
  std::size_t removeUnused(std::string_view prefix = {});
  /// The keys starting with `prefix`, sorted (listing does not count as use).
  [[nodiscard]] std::vector<std::string> keys(std::string_view prefix = {}) const;
  /// Forgets every value, also those other running copies saved (persistent States keep
  /// theirs; they are written again when they change). Written by the next flush.
  void clear();
  /// Forgets every value, writes that, and keeps nothing more until the program ends: the
  /// next run starts with the defaults ("forget my layout"). Without stopping, the values
  /// the UI shows would be saved again in the next frame.
  void forget();
  /// Whether forget() was called (setValue does nothing then).
  [[nodiscard]] bool forgotten() const { return forgotten_; }
  [[nodiscard]] const SettingsValues& values() const { return values_; }

  /// Keeps `state` in the store under `key`: sync() writes its value whenever it changed.
  /// See persistent(), which also reads the saved value.
  template <typename T>
  void track(std::string key, State<T> state) {
    Tracked tracked;
    tracked.key = std::move(key);
    tracked.state = state;
    tracked.version = [state] { return state.version(); };
    tracked.encode = [state] { return SettingCodec<T>::encode(state.peek()); };
    tracked.seen = state.version();
    tracked_.push_back(std::move(tracked));
  }
  /// The State a persistent() call made for `key` before, if its type is T.
  template <typename T>
  [[nodiscard]] std::optional<State<T>> tracked(std::string_view key) const {
    for (const Tracked& t : tracked_) {
      if (t.key == key) {
        if (const auto* state = std::any_cast<State<T>>(&t.state); state != nullptr) {
          return *state;
        }
      }
    }
    return std::nullopt;
  }
  /// Writes the values of tracked States that changed since the last sync.
  void sync();

  /// Whether there are changes not written yet (or not successfully).
  [[nodiscard]] bool dirty() const { return dirty_; }
  /// Writes the changes to the backend now (if there are any).
  void flush();
  /// Writes once the backend's delay has passed since the first change not written yet, or
  /// kRetrySeconds since a failed write;
  /// `now` is a monotonic time in seconds. Returns the seconds until it will write
  /// (infinity: nothing to write), for on-demand frames.
  double flushIfDue(double now);
  /// Where the values are kept (empty: memory only).
  [[nodiscard]] std::string location() const;

 private:
  struct Tracked {
    std::string key;
    std::any state;  // the State<T>, for tracked()
    std::function<std::uint64_t()> version;
    std::function<std::string()> encode;
    std::uint64_t seen{0};
  };

  using Keys = std::set<std::string, std::less<>>;
  void applyChanges(SettingsValues& saved) const;

  std::unique_ptr<ISettingsBackend> backend_;
  SettingsValues values_;
  mutable Keys used_;    // keys read or set in this run
  Keys changed_;         // keys set or removed and not written yet
  bool cleared_{false};  // everything was forgotten and that is not written yet
  std::vector<Tracked> tracked_;
  bool dirty_{false};
  bool forgotten_{false};
  bool writeFailed_{false};
  std::optional<double> dirtySince_;
};

/// A State kept in `store` under `key`: it starts with the saved value (else `fallback`),
/// and every change is saved (written by store.sync(), which UiSystem::update calls).
/// Bind it to widgets like any State:
///
///     State<bool> sound = persistent(store, "audio/sound", true);
///     bind(soundSwitch, &ToggleSwitch::on, sound);
///
/// Calling it again with the same key and type returns the same State.
template <typename T>
[[nodiscard]] State<T> persistent(SettingsStore& store, std::string key, T fallback) {
  if (std::optional<State<T>> existing = store.tracked<T>(key)) {
    return *existing;
  }
  State<T> state{store.get<T>(key).value_or(std::move(fallback))};
  store.track(std::move(key), state);
  return state;
}

/// Which settings a program keeps and where.
struct SettingsConfig {
  /// Whether settings are kept between runs at all (opt in): only then is the settings
  /// file made (desktop) or the localStorage item written (web). Off: the store keeps its
  /// values in memory for the run, and Persist and persistent() still work within it.
  bool saveBetweenRuns{false};
  /// The program's name: the directory of its settings file (desktop), the localStorage
  /// item (web).
  std::string application{"PLUM"};
  /// The settings file; empty: `settings.txt` in the platform's directory for per-user
  /// settings (defaultSettingsPath).
  std::filesystem::path path{};
};

/// `settings.txt` in the per-user settings directory of `application`:
/// ~/Library/Application Support/<application>/ on macOS, %APPDATA%\<application>\ on
/// Windows, $XDG_CONFIG_HOME/<application>/ (default ~/.config) elsewhere. Characters
/// that cannot be in a file name become '_'.
[[nodiscard]] std::filesystem::path defaultSettingsPath(std::string_view application);

/// The backend `config` asks for: none (memory only) unless `saveBetweenRuns`; then the web
/// build's localStorage, else the file. The environment variable PLUM_SETTINGS_PATH
/// overrides that: a file path saves there (even without `saveBetweenRuns`), "none" keeps
/// the values in memory only (nothing is read or written: tests, a fresh start).
[[nodiscard]] std::unique_ptr<ISettingsBackend> settingsBackend(const SettingsConfig& config);

/// Binds SettingsStore to the backend settingsBackend() chooses. Needs a SettingsConfig.
fruit::Component<fruit::Required<SettingsConfig>, SettingsStore> getSettingsComponent();

// ---- Built-in codecs -------------------------------------------------------------------

template <>
struct SettingCodec<std::string> {
  static std::string encode(const std::string& value) { return value; }
  static std::optional<std::string> decode(std::string_view text) { return std::string{text}; }
};

template <>
struct SettingCodec<bool> {
  static std::string encode(bool value) { return value ? "true" : "false"; }
  static std::optional<bool> decode(std::string_view text) {
    if (text == "true" || text == "1") {
      return true;
    }
    if (text == "false" || text == "0") {
      return false;
    }
    return std::nullopt;
  }
};

namespace detail {
template <typename T>
std::string encodeNumber(T value) {
  char buffer[64];
  const std::to_chars_result result = std::to_chars(buffer, buffer + sizeof buffer, value);
  return std::string{buffer, result.ptr};
}
template <typename T>
std::optional<T> decodeNumber(std::string_view text) {
  if constexpr (std::floating_point<T>) {
    // Floating-point from_chars is missing from older Apple system libraries; a stream in
    // the classic locale reads the same text whatever locale the program set.
    if (text.empty() || text.front() == ' ' || text.front() == '+') {
      return std::nullopt;
    }
    std::istringstream stream{std::string{text}};
    stream.imbue(std::locale::classic());
    T value{};
    stream >> value;
    if (stream.fail() || stream.peek() != std::char_traits<char>::eof()) {
      return std::nullopt;
    }
    return value;
  } else {
    T value{};
    const std::from_chars_result result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size()) {
      return std::nullopt;
    }
    return value;
  }
}
}  // namespace detail

template <typename T>
  requires(std::integral<T> || std::floating_point<T>) && (!std::same_as<T, bool>)
struct SettingCodec<T> {
  static std::string encode(T value) { return detail::encodeNumber(value); }
  static std::optional<T> decode(std::string_view text) { return detail::decodeNumber<T>(text); }
};

template <typename T>
  requires std::is_enum_v<T>
struct SettingCodec<T> {
  using Underlying = std::underlying_type_t<T>;
  static std::string encode(T value) { return detail::encodeNumber(static_cast<Underlying>(value)); }
  static std::optional<T> decode(std::string_view text) {
    const std::optional<Underlying> number = detail::decodeNumber<Underlying>(text);
    return number ? std::optional<T>{static_cast<T>(*number)} : std::nullopt;
  }
};

/// Vectors: their components separated by spaces ("120 80").
template <glm::length_t N, typename T, glm::qualifier Q>
struct SettingCodec<glm::vec<N, T, Q>> {
  using Vector = glm::vec<N, T, Q>;
  static std::string encode(const Vector& value) {
    std::string text;
    for (glm::length_t i = 0; i < N; ++i) {
      if (i > 0) {
        text += ' ';
      }
      text += detail::encodeNumber(value[i]);
    }
    return text;
  }
  static std::optional<Vector> decode(std::string_view text) {
    Vector value{};
    for (glm::length_t i = 0; i < N; ++i) {
      const std::size_t end = text.find(' ');
      const std::optional<T> component = detail::decodeNumber<T>(text.substr(0, end));
      if (!component || (i + 1 < N) == (end == std::string_view::npos)) {
        return std::nullopt;
      }
      value[i] = *component;
      text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
    }
    return value;
  }
};

/// Lists of strings: each item followed by ',' ("General,Paths,"; no items: empty text),
/// with ',' and '\' inside items escaped by '\'.
template <>
struct SettingCodec<std::vector<std::string>> {
  static std::string encode(const std::vector<std::string>& items);
  static std::optional<std::vector<std::string>> decode(std::string_view text);
};

}  // namespace plum
