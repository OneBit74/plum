// SPDX-License-Identifier: MPL-2.0
#include "file_dialog_linux.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cinttypes>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <dlfcn.h>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include "dbus_library.hpp"

extern char** environ;  // NOLINT(readability-redundant-declaration): not declared everywhere

namespace plum::detail {

const DBusLibrary* DBusLibrary::load(const std::string& file) {
  // Local, and never unloaded: libdbus keeps state of its own.
  void* library = dlopen(file.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (library == nullptr) {
    return nullptr;
  }
  auto found = std::make_unique<DBusLibrary>();
  bool complete = true;
  const auto find = [&](auto& function, const char* name) {
    function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(dlsym(library, name));
    complete = complete && function != nullptr;
  };
  find(found->connection_open_private, "dbus_connection_open_private");
  find(found->connection_set_exit_on_disconnect, "dbus_connection_set_exit_on_disconnect");
  find(found->connection_close, "dbus_connection_close");
  find(found->connection_unref, "dbus_connection_unref");
  find(found->connection_get_unix_fd, "dbus_connection_get_unix_fd");
  find(found->connection_send, "dbus_connection_send");
  find(found->connection_flush, "dbus_connection_flush");
  find(found->connection_read_write, "dbus_connection_read_write");
  find(found->connection_pop_message, "dbus_connection_pop_message");
  find(found->message_new_method_call, "dbus_message_new_method_call");
  find(found->message_unref, "dbus_message_unref");
  find(found->message_get_type, "dbus_message_get_type");
  find(found->message_get_reply_serial, "dbus_message_get_reply_serial");
  find(found->message_get_path, "dbus_message_get_path");
  find(found->message_get_sender, "dbus_message_get_sender");
  find(found->message_is_signal, "dbus_message_is_signal");
  find(found->message_iter_init_append, "dbus_message_iter_init_append");
  find(found->message_iter_append_basic, "dbus_message_iter_append_basic");
  find(found->message_iter_open_container, "dbus_message_iter_open_container");
  find(found->message_iter_close_container, "dbus_message_iter_close_container");
  find(found->message_iter_init, "dbus_message_iter_init");
  find(found->message_iter_next, "dbus_message_iter_next");
  find(found->message_iter_get_arg_type, "dbus_message_iter_get_arg_type");
  find(found->message_iter_recurse, "dbus_message_iter_recurse");
  find(found->message_iter_get_basic, "dbus_message_iter_get_basic");
  using Initialize = unsigned int (*)();
  Initialize initialize = nullptr;
  find(initialize, "dbus_threads_init_default");
  if (!complete || initialize() == 0) {
    return nullptr;
  }
  return found.release();
}

namespace {

using Clock = std::chrono::steady_clock;

std::string environment(const char* name) {
  const char* value = std::getenv(name);
  return value != nullptr ? value : "";
}

// What the thread needs of its surroundings, read on the UI thread.
struct Surroundings {
  std::string dbusLibrary;
  std::string bus;      // the session bus's address
  std::string desktop;  // XDG_CURRENT_DESKTOP
  std::string home;
};

// Tells the thread of a dialog to stop: a pipe, so that it can wait for that and for others.
class StopSignal {
 public:
  StopSignal() {
    std::array<int, 2> ends{-1, -1};
    if (pipe(ends.data()) == 0) {
      read_ = ends[0];
      write_ = ends[1];
      fcntl(read_, F_SETFD, FD_CLOEXEC);
      fcntl(write_, F_SETFD, FD_CLOEXEC);
    }
  }
  StopSignal(const StopSignal&) = delete;
  StopSignal& operator=(const StopSignal&) = delete;
  ~StopSignal() {
    stop();
    if (read_ >= 0) {
      close(read_);
    }
  }
  void stop() {
    stopped_.store(true);
    if (write_ >= 0) {
      close(write_);  // read_ is at its end now: poll() reports it from here on
      write_ = -1;
    }
  }
  [[nodiscard]] bool stopped() const { return stopped_.load(); }

  /// Until `fd` can be read, the end of `patience` or the stop.
  void wait(int fd, std::chrono::milliseconds patience) const {
    std::array<pollfd, 2> waiting{pollfd{.fd = read_, .events = POLLIN, .revents = 0},
                                  pollfd{.fd = fd, .events = POLLIN, .revents = 0}};
    poll(waiting.data(), waiting.size(), static_cast<int>(patience.count()));  // a negative fd is left out
  }

 private:
  int read_{-1};
  int write_{-1};
  std::atomic<bool> stopped_{false};
};

FileDialogResult cancelledResult() { return {.outcome = FileDialogOutcome::Cancelled}; }
FileDialogResult chosenResult(std::vector<std::filesystem::path> paths) {
  return {.outcome = FileDialogOutcome::Chosen, .paths = std::move(paths)};
}

// "png" as a pattern for either case, since the desktops compare it with it.
std::string anyCase(std::string_view extension) {
  std::string pattern = "*.";
  for (const char c : extension.substr(extension.starts_with('.') ? 1 : 0)) {
    const auto byte = static_cast<unsigned char>(c);
    if (std::isalpha(byte) != 0 && byte < 0x80) {
      pattern += {'[', static_cast<char>(std::tolower(byte)), static_cast<char>(std::toupper(byte)), ']'};
    } else {
      pattern += c;
    }
  }
  return pattern;
}

// ---- The desktop portal ----------------------------------------------------------------

constexpr const char* kPortal = "org.freedesktop.portal.Desktop";
constexpr const char* kPortalPath = "/org/freedesktop/portal/desktop";
constexpr const char* kFileChooser = "org.freedesktop.portal.FileChooser";
constexpr const char* kRequest = "org.freedesktop.portal.Request";
constexpr const char* kBus = "org.freedesktop.DBus";
constexpr const char* kBusPath = "/org/freedesktop/DBus";
// The portal may have to be started first.
constexpr std::chrono::seconds kReplyPatience{25};

// libdbus ends the program when it is given text that is not UTF-8.
std::string validUtf8(std::string_view text) {
  std::string valid;
  for (std::size_t i = 0; i < text.size() && text[i] != '\0';) {
    const auto first = static_cast<unsigned char>(text[i]);
    const std::size_t length = first < 0x80 ? 1 : first >= 0xC2 && first < 0xE0 ? 2
                                              : first >= 0xE0 && first < 0xF0   ? 3
                                              : first >= 0xF0 && first < 0xF5   ? 4
                                                                                : 0;
    bool good = length > 0 && i + length <= text.size();
    for (std::size_t k = 1; good && k < length; ++k) {
      good = (static_cast<unsigned char>(text[i + k]) & 0xC0U) == 0x80U;
    }
    if (good && length > 2) {  // too long a form, surrogates, beyond U+10FFFF
      const auto second = static_cast<unsigned char>(text[i + 1]);
      good = (first != 0xE0 || second >= 0xA0) && (first != 0xED || second < 0xA0) && (first != 0xF0 || second >= 0x90) &&
             (first != 0xF4 || second < 0x90);
    }
    if (good) {
      valid += text.substr(i, length);
      i += length;
    } else {
      valid += "\uFFFD";
      ++i;
    }
  }
  return valid;
}

std::optional<int> hexDigit(char c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  const char lower = static_cast<char>(c | 0x20);
  return lower >= 'a' && lower <= 'f' ? std::optional{lower - 'a' + 10} : std::nullopt;
}

// The path of a file:// address on this computer.
std::optional<std::filesystem::path> localPath(std::string_view uri) {
  constexpr std::string_view kScheme = "file://";
  if (!uri.starts_with(kScheme)) {
    return std::nullopt;
  }
  uri.remove_prefix(kScheme.size());
  const std::size_t slash = uri.find('/');
  if (slash == std::string_view::npos || (slash != 0 && uri.substr(0, slash) != "localhost")) {
    return std::nullopt;
  }
  std::string path;
  for (std::size_t i = slash; i < uri.size(); ++i) {
    if (uri[i] != '%') {
      path += uri[i];
      continue;
    }
    const std::optional<int> high = i + 2 < uri.size() ? hexDigit(uri[i + 1]) : std::nullopt;
    const std::optional<int> low = high ? hexDigit(uri[i + 2]) : std::nullopt;
    if (!low || (*high == 0 && *low == 0)) {
      return std::nullopt;
    }
    path += static_cast<char>((*high * 16) + *low);
    i += 2;
  }
  return path;
}

using Message = std::unique_ptr<DBusMessage, void (*)(DBusMessage*)>;

// Puts values into a message, or into a container inside it.
class Writer {
 public:
  Writer(const DBusLibrary& api, DBusMessage* message) : api_(&api) {
    api.message_iter_init_append(message, &at_);
  }

  void text(const std::string& value) {
    const std::string valid = validUtf8(value);
    const char* characters = valid.c_str();
    api_->message_iter_append_basic(&at_, 's', static_cast<const void*>(&characters));
  }
  void number(std::uint32_t value) { api_->message_iter_append_basic(&at_, 'u', &value); }
  void byte(char value) { api_->message_iter_append_basic(&at_, 'y', &value); }
  void truth(bool value) {
    const unsigned int wide = value ? 1U : 0U;  // dbus_bool_t
    api_->message_iter_append_basic(&at_, 'b', &wide);
  }
  // 'a' and 'v' with the signature of what is inside; 'r' (a struct) and 'e' (a dictionary's
  // entry) with none.
  template <typename Fill>
  void container(int type, const char* signature, const Fill& fill) {
    Writer inside{*api_};
    api_->message_iter_open_container(&at_, type, signature, &inside.at_);
    fill(inside);
    api_->message_iter_close_container(&at_, &inside.at_);
  }
  // One entry of the options, an a{sv}.
  template <typename Fill>
  void option(const char* name, const char* signature, const Fill& fill) {
    container('e', nullptr, [&](Writer& entry) {
      entry.text(name);
      entry.container('v', signature, fill);
    });
  }

 private:
  explicit Writer(const DBusLibrary& api) : api_(&api) {}

  const DBusLibrary* api_;
  DBusIterator at_;
};

// Reads values from a message, or from a container inside it.
class Reader {
 public:
  Reader(const DBusLibrary& api, DBusMessage* message) : api_(&api) {
    some_ = api.message_iter_init(message, &at_) != 0;
  }

  [[nodiscard]] int type() { return some_ ? api_->message_iter_get_arg_type(&at_) : 0; }
  void next() { some_ = some_ && api_->message_iter_next(&at_) != 0; }
  std::string text() {
    const char* value = nullptr;
    if (type() == 's' || type() == 'o') {
      api_->message_iter_get_basic(&at_, static_cast<void*>(&value));
    }
    return value != nullptr ? value : "";
  }
  std::uint32_t number() {
    std::uint32_t value = 0;
    if (type() == 'u') {
      api_->message_iter_get_basic(&at_, &value);
    }
    return value;
  }
  Reader inside() {  // of an array, a struct, an entry or a variant
    Reader inner{*api_};
    if (const int container = type(); container == 'a' || container == 'r' || container == 'e' || container == 'v') {
      api_->message_iter_recurse(&at_, &inner.at_);
      inner.some_ = true;  // an empty one has the type 0
    }
    return inner;
  }

 private:
  explicit Reader(const DBusLibrary& api) : api_(&api) {}

  const DBusLibrary* api_;
  DBusIterator at_;
  bool some_{false};
};

// A connection to the session bus of its own, used by one thread. Every wait ends with the
// stop signal.
class Bus {
 public:
  Bus(const DBusLibrary& api, const std::string& address, const StopSignal& stop) : api_(&api), stop_(&stop) {
    connection_ = api.connection_open_private(address.c_str(), nullptr);
    if (connection_ == nullptr) {
      return;
    }
    api.connection_set_exit_on_disconnect(connection_, 0);
    api.connection_get_unix_fd(connection_, &fd_);
    if (const Message hello = ask(call(kBus, kBusPath, kBus, "Hello")); hello != nullptr) {
      name_ = Reader{api, hello.get()}.text();
    }
  }
  Bus(const Bus&) = delete;
  Bus& operator=(const Bus&) = delete;
  ~Bus() {
    if (connection_ != nullptr) {
      signals_.clear();
      api_->connection_flush(connection_);
      api_->connection_close(connection_);
      api_->connection_unref(connection_);
    }
  }

  [[nodiscard]] const std::string& name() const { return name_; }  // empty: not connected

  [[nodiscard]] Message call(const char* destination, const char* path, const char* interface, const char* method) const {
    return own(api_->message_new_method_call(destination, path, interface, method));
  }
  // Without waiting for an answer.
  void send(const Message& message) { api_->connection_send(connection_, message.get(), nullptr); }

  // The answer to `message`; null: an error, none in time, or stopped. Signals that arrive
  // meanwhile are kept for nextSignal().
  Message ask(const Message& message) {
    std::uint32_t serial = 0;
    if (message == nullptr || api_->connection_send(connection_, message.get(), &serial) == 0) {
      return own(nullptr);
    }
    const Clock::time_point end = Clock::now() + kReplyPatience;
    while (Message arrived = next(end)) {
      const int type = api_->message_get_type(arrived.get());
      if ((type == kDBusReply || type == kDBusError) && api_->message_get_reply_serial(arrived.get()) == serial) {
        return type == kDBusReply ? std::move(arrived) : own(nullptr);
      }
      signals_.push_back(std::move(arrived));
    }
    return own(nullptr);
  }

  // Null: stopped or the connection is gone.
  Message nextSignal() {
    if (!signals_.empty()) {
      Message first = std::move(signals_.front());
      signals_.erase(signals_.begin());
      return first;
    }
    return next(std::nullopt);
  }

  void listen(const std::string& rule) {
    const Message match = call(kBus, kBusPath, kBus, "AddMatch");
    Writer{*api_, match.get()}.text(rule);
    ask(match);
  }

 private:
  [[nodiscard]] Message own(DBusMessage* message) const { return {message, api_->message_unref}; }

  Message next(const std::optional<Clock::time_point>& end) {
    api_->connection_flush(connection_);
    while (!stop_->stopped()) {
      if (DBusMessage* message = api_->connection_pop_message(connection_)) {
        return own(message);
      }
      if (!open_) {
        break;
      }
      std::chrono::milliseconds patience{-1};
      if (end) {
        patience = std::chrono::ceil<std::chrono::milliseconds>(*end - Clock::now());
        if (patience.count() <= 0) {
          break;
        }
      }
      stop_->wait(fd_, patience);
      open_ = api_->connection_read_write(connection_, 0) != 0;
    }
    return own(nullptr);
  }

  const DBusLibrary* api_;
  const StopSignal* stop_;
  DBusConnection* connection_{nullptr};
  int fd_{-1};
  bool open_{true};
  std::string name_;
  std::vector<Message> signals_;
};

// The arguments of FileChooser.OpenFile and .SaveFile: window, title, options.
void writeChooserCall(Writer& call, const DialogRequest& request, const std::string& token) {
  const FileDialogOptions& options = request.options;
  std::array<char, 32> window{};
  if (request.owner.window != nullptr) {
    std::snprintf(window.data(), window.size(), "x11:%" PRIxPTR, reinterpret_cast<std::uintptr_t>(request.owner.window));
  }
  call.text(window.data());
  call.text(options.title);
  call.container('a', "{sv}", [&](Writer& all) {
    all.option("handle_token", "s", [&](Writer& value) { value.text(token); });
    if (request.kind == FileDialogKind::OpenSeveral) {
      all.option("multiple", "b", [](Writer& value) { value.truth(true); });
    }
    if (request.kind == FileDialogKind::Folder) {
      all.option("directory", "b", [](Writer& value) { value.truth(true); });
    }
    if (request.kind == FileDialogKind::Save && !options.suggestedName.empty()) {
      all.option("current_name", "s", [&](Writer& value) { value.text(options.suggestedName); });
    }
    if (!options.folder.empty()) {
      all.option("current_folder", "ay", [&](Writer& value) {  // bytes, with a zero at the end
        value.container('a', "y", [&](Writer& bytes) {
          for (const char c : options.folder.string()) {
            bytes.byte(c);
          }
          bytes.byte('\0');
        });
      });
    }
    if (!options.filters.empty() && request.kind != FileDialogKind::Folder) {
      all.option("filters", "a(sa(us))", [&](Writer& value) {
        value.container('a', "(sa(us))", [&](Writer& filters) {
          for (const FileFilter& filter : options.filters) {
            filters.container('r', nullptr, [&](Writer& one) {
              one.text(filter.name);
              one.container('a', "(us)", [&](Writer& patterns) {
                const auto pattern = [&patterns](const std::string& glob) {
                  patterns.container('r', nullptr, [&](Writer& pair) {
                    pair.number(0);  // a glob; 1 would be a MIME type
                    pair.text(glob);
                  });
                };
                for (const std::string& extension : filter.extensions) {
                  pattern(anyCase(extension));
                }
                if (filter.extensions.empty()) {
                  pattern("*");
                }
              });
            });
          }
        });
      });
    }
  });
}

// The arguments of Request.Response: how it ended and an a{sv} with the "uris".
FileDialogResult readResponse(Reader response) {
  if (response.number() != 0) {
    return cancelledResult();  // 1: by the user; 2: closed otherwise
  }
  response.next();
  std::vector<std::filesystem::path> paths;
  for (Reader entry = response.inside(); entry.type() == 'e'; entry.next()) {
    Reader pair = entry.inside();
    if (pair.text() != "uris") {
      continue;
    }
    pair.next();
    for (Reader uri = pair.inside().inside(); uri.type() == 's'; uri.next()) {
      if (const std::optional<std::filesystem::path> path = localPath(uri.text())) {
        paths.push_back(*path);
      }
    }
  }
  if (paths.empty()) {
    return {.outcome = FileDialogOutcome::Unavailable, .message = "what was chosen is not a file on this computer"};
  }
  return chosenResult(std::move(paths));
}

// Nothing: there is no portal that can do it (or it was stopped).
std::optional<FileDialogResult> askPortal(const DialogRequest& request, const Surroundings& around, const StopSignal& stop) {
  const DBusLibrary* api = around.bus.empty() ? nullptr : DBusLibrary::load(around.dbusLibrary);
  if (api == nullptr) {
    return std::nullopt;
  }
  Bus bus{*api, around.bus, stop};
  if (bus.name().empty()) {
    return std::nullopt;
  }
  if (request.kind == FileDialogKind::Folder) {
    // Older portals ignore the option "directory" and would let choose a file.
    constexpr std::uint32_t kFirstWithFolders = 3;
    const Message version = bus.call(kPortal, kPortalPath, "org.freedesktop.DBus.Properties", "Get");
    Writer arguments{*api, version.get()};
    arguments.text(kFileChooser);
    arguments.text("version");
    const Message reply = bus.ask(version);
    if (reply == nullptr || Reader{*api, reply.get()}.inside().number() < kFirstWithFolders) {
      return std::nullopt;
    }
  }
  bus.listen(std::string{"type='signal',sender='"} + kPortal + "',interface='" + kRequest + "',member='Response'");
  bus.listen(std::string{"type='signal',sender='"} + kBus + "',member='NameOwnerChanged',arg0='" + kPortal + "'");

  static std::atomic<unsigned int> requests{0};
  const std::string token = "plum" + std::to_string(getpid()) + "_" + std::to_string(++requests);
  const Message chooser = bus.call(kPortal, kPortalPath, kFileChooser,
                                   request.kind == FileDialogKind::Save ? "SaveFile" : "OpenFile");
  Writer arguments{*api, chooser.get()};
  writeChooserCall(arguments, request, token);
  const Message reply = bus.ask(chooser);
  if (reply == nullptr) {
    return std::nullopt;  // none, one without file dialogs, or stopped: it closes the request with our connection
  }
  const std::string handle = Reader{*api, reply.get()}.text();
  const char* sender = api->message_get_sender(reply.get());
  const std::string portal = sender != nullptr ? sender : "";
  while (const Message signal = bus.nextSignal()) {
    if (api->message_is_signal(signal.get(), kBus, "NameOwnerChanged") != 0) {
      Reader change{*api, signal.get()};
      change.next();
      if (change.text() == portal) {
        return cancelledResult();  // it ended, and the dialog with it
      }
      continue;
    }
    const char* path = api->message_get_path(signal.get());
    const char* from = api->message_get_sender(signal.get());
    // Anyone on the bus can send us a signal: only the portal's counts.
    if (api->message_is_signal(signal.get(), kRequest, "Response") != 0 && path != nullptr && path == handle &&
        from != nullptr && from == portal) {
      return readResponse(Reader{*api, signal.get()});
    }
  }
  if (stop.stopped()) {
    bus.send(bus.call(kPortal, handle.c_str(), kRequest, "Close"));
    return std::nullopt;
  }
  return cancelledResult();  // the bus went, and the dialog with it
}

// ---- zenity and kdialog ----------------------------------------------------------------

struct Ended {
  int code{-1};  // -1: killed, or not known
  std::string output;
};

// Runs a program without a shell: its arguments arrive as they are. Nothing: there is no such
// program (or it was stopped).
std::optional<Ended> run(const std::vector<std::string>& arguments, const std::vector<std::string>& variables,
                         const StopSignal& stop) {
  std::array<int, 2> output{-1, -1};
  if (pipe(output.data()) != 0) {
    return std::nullopt;
  }
  fcntl(output[0], F_SETFD, FD_CLOEXEC);
  fcntl(output[1], F_SETFD, FD_CLOEXEC);
  posix_spawn_file_actions_t files{};
  posix_spawn_file_actions_init(&files);
  posix_spawn_file_actions_addopen(&files, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
  posix_spawn_file_actions_adddup2(&files, output[1], STDOUT_FILENO);
  posix_spawn_file_actions_addopen(&files, STDERR_FILENO, "/dev/null", O_WRONLY, 0);  // the toolkit's warnings
  const auto pointers = [](const std::vector<std::string>& strings) {
    std::vector<char*> all;
    for (const std::string& string : strings) {
      all.push_back(const_cast<char*>(string.c_str()));  // NOLINT(cppcoreguidelines-pro-type-const-cast): not written
    }
    all.push_back(nullptr);
    return all;
  };
  pid_t child = -1;
  const int failed = posix_spawnp(&child, arguments.front().c_str(), &files, nullptr, pointers(arguments).data(),
                                  pointers(variables).data());
  posix_spawn_file_actions_destroy(&files);
  close(output[1]);
  if (failed != 0) {
    close(output[0]);
    return std::nullopt;
  }

  Ended ended;
  std::array<char, 4096> buffer{};
  while (!stop.stopped()) {
    stop.wait(output[0], std::chrono::milliseconds{-1});
    if (stop.stopped()) {
      break;
    }
    const ssize_t got = read(output[0], buffer.data(), buffer.size());
    if (got <= 0 && !(got < 0 && errno == EINTR)) {
      break;
    }
    ended.output.append(buffer.data(), static_cast<std::size_t>(std::max<ssize_t>(got, 0)));
  }
  close(output[0]);
  int status = 0;
  pid_t waited = 0;
  if (!stop.stopped()) {
    while ((waited = waitpid(child, &status, WNOHANG)) == 0 && !stop.stopped()) {
      stop.wait(-1, std::chrono::milliseconds{10});
    }
  }
  if (waited == 0) {
    kill(child, SIGTERM);
    for (int round = 0; round < 50 && (waited = waitpid(child, &status, WNOHANG)) == 0; ++round) {
      std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    if (waited == 0) {
      kill(child, SIGKILL);
      waitpid(child, &status, 0);
    }
    return std::nullopt;
  }
  if (waited == child && WIFEXITED(status)) {
    ended.code = WEXITSTATUS(status);
  } else if (waited < 0 && !ended.output.empty()) {
    ended.code = 0;  // the program does not care for its children (SIGCHLD ignored): it has answered
  }
  return ended;
}

// The environment for the dialog's program. zenity belongs to the window WINDOWID names.
std::vector<std::string> variablesFor(const std::string& window) {
  std::vector<std::string> variables;
  for (char** variable = environ; *variable != nullptr; ++variable) {
    if (!std::string_view{*variable}.starts_with("WINDOWID=")) {
      variables.emplace_back(*variable);
    }
  }
  if (!window.empty()) {
    variables.push_back("WINDOWID=" + window);
  }
  return variables;
}

// Where the dialog starts: a folder with a "/" at its end, or a file to save as.
std::string startOf(const DialogRequest& request) {
  std::string start = request.options.folder.string();
  if (!start.empty() && !start.ends_with('/')) {
    start += '/';
  }
  if (request.kind == FileDialogKind::Save) {
    std::string name = request.options.suggestedName;
    std::ranges::replace(name, '/', '_');
    start += name;
  }
  return start;
}

// Between several files zenity puts a "//", which no path has inside. With the "/" that every
// path starts with, "///" is where one ends, whatever characters the names have.
constexpr const char* kZenitySeparator = "//";

std::vector<std::string> zenityCall(const DialogRequest& request) {
  const FileDialogOptions& options = request.options;
  std::vector<std::string> call{"zenity", "--file-selection"};
  if (!options.title.empty()) {
    call.push_back("--title=" + options.title);
  }
  if (request.kind == FileDialogKind::OpenSeveral) {
    call.insert(call.end(), {"--multiple", std::string{"--separator="} + kZenitySeparator});
  } else if (request.kind == FileDialogKind::Folder) {
    call.emplace_back("--directory");
  } else if (request.kind == FileDialogKind::Save) {
    call.insert(call.end(), {"--save", "--confirm-overwrite"});
  }
  if (const std::string start = startOf(request); !start.empty()) {
    call.push_back("--filename=" + start);
  }
  for (const FileFilter& filter : request.kind == FileDialogKind::Folder ? std::vector<FileFilter>{} : options.filters) {
    std::string name = filter.name;
    std::ranges::replace(name, '|', '/');
    std::string argument = "--file-filter=" + name + " |";
    for (const std::string& extension : filter.extensions) {
      argument += " " + anyCase(extension);
    }
    call.push_back(argument + (filter.extensions.empty() ? " *" : ""));
  }
  return call;
}

std::vector<std::string> kdialogCall(const DialogRequest& request, const std::string& window, const std::string& home) {
  const FileDialogOptions& options = request.options;
  std::vector<std::string> call{"kdialog"};
  if (!options.title.empty()) {
    call.push_back("--title=" + options.title);
  }
  if (!window.empty()) {
    call.push_back("--attach=" + window);
  }
  if (request.kind == FileDialogKind::OpenSeveral) {
    call.insert(call.end(), {"--multiple", "--separate-output"});
  }
  call.emplace_back(request.kind == FileDialogKind::Folder ? "--getexistingdirectory"
                    : request.kind == FileDialogKind::Save ? "--getsavefilename"
                                                           : "--getopenfilename");
  std::string start = startOf(request);
  if (!start.starts_with('/')) {  // the filter comes second; and no name is taken for an option
    start.insert(0, home.starts_with('/') ? home + "/" : "/");
  }
  call.push_back(start);
  std::string filters;
  for (const FileFilter& filter : request.kind == FileDialogKind::Folder ? std::vector<FileFilter>{} : options.filters) {
    std::string name = filter.name;
    std::ranges::replace_if(name, [](char c) { return c == '(' || c == ')' || c == '\n' || c == '|'; }, ' ');
    std::string patterns;
    for (const std::string& extension : filter.extensions) {
      patterns += (patterns.empty() ? "*." : " *.") + extension.substr(extension.starts_with('.') ? 1 : 0);
    }
    filters += (filters.empty() ? "" : "\n") + name + " (" + (patterns.empty() ? "*" : patterns) + ")";
  }
  if (!filters.empty()) {
    call.push_back(filters);
  }
  return call;
}

// The paths in what a dialog printed. `separator` ends with the "/" of the next path.
std::vector<std::filesystem::path> pathsIn(std::string output, std::string_view separator) {
  if (output.ends_with('\n')) {
    output.pop_back();
  }
  std::vector<std::filesystem::path> paths;
  std::string_view rest = output;
  while (rest.starts_with('/')) {
    const std::size_t end = separator.empty() ? std::string_view::npos : rest.find(separator);
    paths.emplace_back(rest.substr(0, end));
    if (end == std::string_view::npos) {
      break;
    }
    rest.remove_prefix(end + separator.size() - 1);
  }
  return paths;
}

std::optional<FileDialogResult> askPrograms(const DialogRequest& request, const Surroundings& around, const StopSignal& stop) {
  const std::string window =
      request.owner.window != nullptr ? std::to_string(reinterpret_cast<std::uintptr_t>(request.owner.window)) : "";
  const std::vector<std::string> variables = variablesFor(window);
  const bool several = request.kind == FileDialogKind::OpenSeveral;
  struct Program {
    std::vector<std::string> call;
    std::string separator;
  };
  std::array<Program, 2> programs{Program{zenityCall(request), several ? std::string{kZenitySeparator} + "/" : ""},
                                  Program{kdialogCall(request, window, around.home), several ? "\n/" : ""}};
  if (around.desktop.find("KDE") != std::string::npos) {
    std::swap(programs[0], programs[1]);
  }
  for (const Program& program : programs) {
    const std::optional<Ended> ended = run(program.call, variables, stop);
    if (stop.stopped()) {
      return std::nullopt;
    }
    if (ended && ended->code == 0) {
      std::vector<std::filesystem::path> paths = pathsIn(ended->output, program.separator);
      return paths.empty() ? cancelledResult() : chosenResult(std::move(paths));
    }
    if (ended && ended->code == 1) {
      return cancelledResult();
    }
    // Not there, or it failed: the next one.
  }
  return std::nullopt;
}

class DesktopDialog final : public SystemDialog {
 public:
  DesktopDialog(DialogRequest request, Surroundings around, ISystemDialogs::Done done)
      : thread_([this, request = std::move(request), around = std::move(around), done = std::move(done)] {
          std::optional<FileDialogResult> result = askPortal(request, around, stop_);
          if (!result && !stop_.stopped()) {
            result = askPrograms(request, around, stop_);
          }
          if (stop_.stopped()) {
            return;
          }
          done(result.value_or(
              FileDialogResult{.outcome = FileDialogOutcome::Unavailable,
                               .message = "no file dialog: neither a desktop portal nor zenity or kdialog is there"}));
        }) {}
  ~DesktopDialog() override {
    stop_.stop();
    thread_.join();
  }

 private:
  StopSignal stop_;
  std::thread thread_;  // last: it uses the others
};

class DesktopDialogs final : public ISystemDialogs {
 public:
  explicit DesktopDialogs(std::string dbusLibrary) : dbusLibrary_(std::move(dbusLibrary)) {}

  [[nodiscard]] bool supports(FileDialogKind /*kind*/) const override { return true; }

  [[nodiscard]] std::unique_ptr<SystemDialog> open(const DialogRequest& request, Done done) override {
    Surroundings around{.dbusLibrary = dbusLibrary_,
                        .bus = environment("DBUS_SESSION_BUS_ADDRESS"),
                        .desktop = environment("XDG_CURRENT_DESKTOP"),
                        .home = environment("HOME")};
    if (const std::string runtime = environment("XDG_RUNTIME_DIR"); around.bus.empty() && !runtime.empty()) {
      const std::string socket = runtime + "/bus";  // where it is on every system with systemd
      if (access(socket.c_str(), F_OK) == 0) {
        around.bus = "unix:path=" + socket;
      }
    }
    return std::make_unique<DesktopDialog>(request, std::move(around), std::move(done));
  }

 private:
  std::string dbusLibrary_;
};

}  // namespace

std::unique_ptr<ISystemDialogs> makeDesktopDialogs(std::string dbusLibrary) {
  return std::make_unique<DesktopDialogs>(std::move(dbusLibrary));
}

#if defined(__linux__)
std::unique_ptr<ISystemDialogs> makeSystemDialogs() { return makeDesktopDialogs("libdbus-1.so.3"); }
#endif

}  // namespace plum::detail
