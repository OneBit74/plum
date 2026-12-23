// SPDX-License-Identifier: MPL-2.0
// File dialogs of a free desktop (plum/platform/src/file_dialog_linux.cpp) without one: shell
// scripts in the place of zenity and kdialog, and a portal of our own on a private D-Bus. The
// portal tests need PLUM_TEST_DBUS_DAEMON (the program dbus-daemon) and PLUM_TEST_DBUS_LIBRARY
// (libdbus-1), else they are skipped. Nothing here is Linux's own: they run on macOS too.
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include <dlfcn.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include "dbus_library.hpp"
#include "file_dialog_linux.hpp"

extern char** environ;  // NOLINT(readability-redundant-declaration): not declared everywhere

namespace {

using namespace plum;
using namespace std::chrono_literals;
using Paths = std::vector<std::filesystem::path>;

// A variable of the environment for the length of a test.
class Variable {
 public:
  Variable(std::string name, const std::string& value) : name_(std::move(name)) {
    if (const char* old = std::getenv(name_.c_str())) {
      old_ = old;
    }
    setenv(name_.c_str(), value.c_str(), 1);
  }
  Variable(const Variable&) = delete;
  Variable& operator=(const Variable&) = delete;
  ~Variable() { old_ ? setenv(name_.c_str(), old_->c_str(), 1) : unsetenv(name_.c_str()); }

 private:
  std::string name_;
  std::optional<std::string> old_;
};

// An X11 window as NativeWindowHandle holds one: its number in the place of a pointer.
void* windowNumber(std::uintptr_t number) {
  return reinterpret_cast<void*>(number);  // NOLINT(performance-no-int-to-ptr)
}

std::filesystem::path newDirectory() {
  std::string name = (std::filesystem::temp_directory_path() / "plum-dialog-XXXXXX").string();
  return mkdtemp(name.data()) != nullptr ? name : "";
}

class DesktopDialogTest : public ::testing::Test {
 protected:
  ~DesktopDialogTest() override {
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
  }

  // A program `name` that notes its arguments, a line each, and runs `script`.
  void program(const std::string& name, const std::string& script) const {
    const std::filesystem::path file = directory / name;
    std::ofstream{file} << "#!/bin/sh\nprintf '%s\\n' \"$@\" > '" << (directory / (name + ".arguments")).string()
                        << "'\nprintf '%s' \"$WINDOWID\" > '" << (directory / "window").string() << "'\n"
                        << script << "\n";
    std::filesystem::permissions(file, std::filesystem::perms::owner_all);
  }
  [[nodiscard]] std::string contents(const std::string& name) const {
    std::ifstream file{directory / name};
    return {std::istreambuf_iterator<char>{file}, {}};
  }
  [[nodiscard]] bool ran(const std::string& name) const { return std::filesystem::exists(directory / (name + ".arguments")); }

  struct Running {
    std::unique_ptr<detail::SystemDialog> dialog;
    std::shared_ptr<std::promise<FileDialogResult>> promise;
    std::future<FileDialogResult> result;
  };
  Running start(FileDialogKind kind, FileDialogOptions options = {}, void* window = nullptr) const {
    Running running;
    running.promise = std::make_shared<std::promise<FileDialogResult>>();
    running.result = running.promise->get_future();
    running.dialog = system->open({.kind = kind, .options = std::move(options), .owner = {.window = window}},
                                  [promise = running.promise](const FileDialogResult& got) { promise->set_value(got); });
    return running;
  }
  FileDialogResult ask(FileDialogKind kind, FileDialogOptions options = {}, void* window = nullptr) const {
    Running running = start(kind, std::move(options), window);
    if (running.result.wait_for(10s) != std::future_status::ready) {
      ADD_FAILURE() << "no answer";
      return {};
    }
    return running.result.get();
  }

  std::filesystem::path directory = newDirectory();
  // Only the scripts are found, and no portal, whatever this machine has.
  Variable path{"PATH", directory.string()};
  Variable bus{"DBUS_SESSION_BUS_ADDRESS", ""};
  Variable runtime{"XDG_RUNTIME_DIR", directory.string()};
  Variable desktop{"XDG_CURRENT_DESKTOP", "GNOME"};
  std::unique_ptr<detail::ISystemDialogs> system = detail::makeDesktopDialogs("no-such-library");
};

TEST_F(DesktopDialogTest, ZenityGetsWhatIsAskedForAsItIs) {
  program("zenity", "printf '/home/a b.png\\n'");
  const FileDialogResult result =
      ask(FileDialogKind::Open,
          {.title = "Pick $(touch x) \"one\"", .filters = {{"Pictures|2", {"png", ".J2k"}}, {"All", {}}}, .folder = "/home/my files"},
          windowNumber(1234));
  EXPECT_EQ(result.outcome, FileDialogOutcome::Chosen);
  EXPECT_EQ(result.paths, (Paths{"/home/a b.png"}));
  EXPECT_EQ(contents("zenity.arguments"),
            "--file-selection\n--title=Pick $(touch x) \"one\"\n--filename=/home/my files/\n"
            "--file-filter=Pictures/2 | *.[pP][nN][gG] *.[jJ]2[kK]\n--file-filter=All | *\n");
  EXPECT_EQ(contents("window"), "1234");
}

TEST_F(DesktopDialogTest, ZenitySavesAndChoosesFolders) {
  program("zenity", "printf '/x/-rf\\n'");
  EXPECT_EQ(ask(FileDialogKind::Save, {.folder = "/x", .suggestedName = "a/b.txt"}).paths, (Paths{"/x/-rf"}));
  EXPECT_EQ(contents("zenity.arguments"), "--file-selection\n--save\n--confirm-overwrite\n--filename=/x/a_b.txt\n");
  EXPECT_EQ(contents("window"), "");
  EXPECT_EQ(ask(FileDialogKind::Folder, {.filters = {{"Pictures", {"png"}}}}).outcome, FileDialogOutcome::Chosen);
  EXPECT_EQ(contents("zenity.arguments"), "--file-selection\n--directory\n");
}

TEST_F(DesktopDialogTest, SeveralFilesKeepTheirNamesWhateverIsInThem) {
  program("zenity", "printf '/a/one\\ntwo///b/th|ree///c/d\\n\\n'");
  EXPECT_EQ(ask(FileDialogKind::OpenSeveral).paths, (Paths{"/a/one\ntwo", "/b/th|ree", "/c/d\n"}));
  EXPECT_EQ(contents("zenity.arguments"), "--file-selection\n--multiple\n--separator=//\n");
}

TEST_F(DesktopDialogTest, KdialogComesFirstOnKdeAndElseWhereZenityIsNot) {
  program("kdialog", "printf '/a/b\\n/c/d e\\n'");
  const Variable home{"HOME", "/home/me"};
  EXPECT_EQ(ask(FileDialogKind::OpenSeveral, {.title = "-t", .filters = {{"C (1)", {"c", "h"}}, {"All", {}}}},
                windowNumber(7))
                .paths,
            (Paths{"/a/b", "/c/d e"}));
  EXPECT_EQ(contents("kdialog.arguments"),
            "--title=-t\n--attach=7\n--multiple\n--separate-output\n--getopenfilename\n/home/me/\nC  1  (*.c *.h)\nAll (*)\n");
  EXPECT_EQ(ask(FileDialogKind::Save, {.suggestedName = "-x"}).outcome, FileDialogOutcome::Chosen);
  EXPECT_EQ(contents("kdialog.arguments"), "--getsavefilename\n/home/me/-x\n");

  program("zenity", "printf '/z\\n'");
  EXPECT_EQ(ask(FileDialogKind::Folder).paths, (Paths{"/z"}));
  const Variable kde{"XDG_CURRENT_DESKTOP", "KDE"};
  EXPECT_EQ(ask(FileDialogKind::Folder).paths, (Paths{"/a/b\n/c/d e"}));  // one path: as it came
}

TEST_F(DesktopDialogTest, CancellingFailingAndNothingThere) {
  EXPECT_EQ(ask(FileDialogKind::Open).outcome, FileDialogOutcome::Unavailable);
  program("zenity", "exit 1");
  program("kdialog", "printf '/k\\n'");
  EXPECT_EQ(ask(FileDialogKind::Open).outcome, FileDialogOutcome::Cancelled);
  EXPECT_FALSE(ran("kdialog"));
  program("zenity", "exit 255");  // it could not: the next one
  EXPECT_EQ(ask(FileDialogKind::Open).paths, (Paths{"/k"}));
  program("kdialog", "exit 255");
  const FileDialogResult none = ask(FileDialogKind::Open);
  EXPECT_EQ(none.outcome, FileDialogOutcome::Unavailable);
  EXPECT_FALSE(none.message.empty());
}

TEST_F(DesktopDialogTest, DestroyingADialogEndsItsProgram) {
  program("zenity", "printf '%s' \"$$\" > \"${0%/*}/id.part\"\nwhile [ ! -e \"${0%/*}/go\" ]; do :; done");
  Running running = start(FileDialogKind::Open);
  const auto end = std::chrono::steady_clock::now() + 5s;
  while (contents("id.part").empty() && std::chrono::steady_clock::now() < end) {
    std::this_thread::sleep_for(5ms);
  }
  const std::string id = contents("id.part");
  ASSERT_FALSE(id.empty());
  EXPECT_EQ(kill(static_cast<pid_t>(std::stol(id)), 0), 0);
  running.dialog = nullptr;
  EXPECT_NE(kill(static_cast<pid_t>(std::stol(id)), 0), 0);
  EXPECT_EQ(running.result.wait_for(0s), std::future_status::timeout);  // no result
}

// ---- The portal ------------------------------------------------------------------------

// The functions of libdbus that a service needs beside those of a caller.
struct ServiceLibrary {
  const detail::DBusLibrary* calls{nullptr};
  DBusMessage* (*new_method_return)(DBusMessage*){nullptr};
  DBusMessage* (*new_error)(DBusMessage*, const char* name, const char* text){nullptr};
  DBusMessage* (*new_signal)(const char* path, const char* interface, const char* name){nullptr};
  const char* (*get_member)(DBusMessage*){nullptr};
  unsigned int (*set_destination)(DBusMessage*, const char*){nullptr};

  static ServiceLibrary load(const char* file) {
    ServiceLibrary found{.calls = detail::DBusLibrary::load(file)};
    void* library = dlopen(file, RTLD_NOW | RTLD_LOCAL);
    const auto find = [library](auto& function, const char* name) {
      function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(dlsym(library, name));
    };
    find(found.new_method_return, "dbus_message_new_method_return");
    find(found.new_error, "dbus_message_new_error");
    find(found.new_signal, "dbus_message_new_signal");
    find(found.get_member, "dbus_message_get_member");
    find(found.set_destination, "dbus_message_set_destination");
    return found;
  }
};

// What the values from `at` on are, as text: "a" 3 true [..] {key: value}.
std::string described(const detail::DBusLibrary& api, detail::DBusIterator& at) {
  std::string text;
  for (int type = 0; (type = api.message_iter_get_arg_type(&at)) != 0; api.message_iter_next(&at)) {
    text += text.empty() ? "" : " ";
    if (type == 's' || type == 'o') {
      const char* value = nullptr;
      api.message_iter_get_basic(&at, static_cast<void*>(&value));
      text += value;
    } else if (type == 'u' || type == 'b') {
      std::uint32_t value = 0;
      api.message_iter_get_basic(&at, &value);
      text += type == 'u' ? std::to_string(value) : value != 0 ? "true"
                                                               : "false";
    } else if (type == 'y') {
      unsigned char value = 0;
      api.message_iter_get_basic(&at, &value);
      text += value == 0 ? "0" : std::string(1, static_cast<char>(value));
    } else {
      detail::DBusIterator inside;
      api.message_iter_recurse(&at, &inside);
      const std::string values = described(api, inside);
      text += type == 'v' ? values : type == 'e' ? "{" + values + "}"
                                                 : "[" + values + "]";
    }
  }
  return text;
}

// A portal on the bus at `address`, on a thread of its own.
class FakePortal {
 public:
  struct Behavior {
    std::uint32_t version{4};
    bool refuses{false};            // answers calls with an error
    bool answers{true};             // else the dialog stays open
    bool answersFirst{false};       // the response before the reply to the call
    std::uint32_t response{0};
    std::vector<std::string> uris{};
    bool liarFirst{false};          // another program sends a response of its own before
    bool leaves{false};             // goes away with the dialog open
  };

  FakePortal(const char* library, const std::string& address, Behavior behavior)
      : library_(ServiceLibrary::load(library)), behavior_(std::move(behavior)) {
    connection_ = connect(address);
    liar_ = connect(address);
    DBusMessage* name = busCall("RequestName");
    detail::DBusIterator arguments;
    api().message_iter_init_append(name, &arguments);
    append(arguments, "org.freedesktop.portal.Desktop");
    const std::uint32_t flags = 0;
    api().message_iter_append_basic(&arguments, 'u', &flags);
    send(connection_, name);
    // The name is there once it was answered.
    for (int i = 0; i < 500 && !named_; ++i) {
      serveOne();
    }
    EXPECT_TRUE(named_) << "the bus does not answer";
    thread_ = std::thread([this] {
      while (!stop_.load() && !left_) {
        serveOne();
      }
    });
  }
  FakePortal(const FakePortal&) = delete;
  FakePortal& operator=(const FakePortal&) = delete;
  ~FakePortal() {
    stop_.store(true);
    thread_.join();
    if (!left_) {
      disconnect(connection_);
    }
    disconnect(liar_);
  }

  // Until it was asked for a dialog; then what for: the method and its arguments.
  std::string request() { return requested_.get_future().get(); }
  [[nodiscard]] bool closed() const { return closed_.load(); }

 private:
  [[nodiscard]] const detail::DBusLibrary& api() const { return *library_.calls; }

  DBusConnection* connect(const std::string& address) {
    DBusConnection* made = api().connection_open_private(address.c_str(), nullptr);
    api().connection_set_exit_on_disconnect(made, 0);
    send(made, busCall("Hello"));
    return made;
  }
  void disconnect(DBusConnection* connection) const {
    api().connection_close(connection);
    api().connection_unref(connection);
  }
  [[nodiscard]] DBusMessage* busCall(const char* method) const {
    return api().message_new_method_call("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", method);
  }
  void append(detail::DBusIterator& to, const std::string& text, int type = 's') const {
    const char* value = text.c_str();
    api().message_iter_append_basic(&to, type, static_cast<const void*>(&value));
  }
  void send(DBusConnection* connection, DBusMessage* message) const {
    api().connection_send(connection, message, nullptr);
    api().connection_flush(connection);
    api().message_unref(message);
  }

  void respond(DBusConnection* from, const std::string& to, const std::string& handle, std::uint32_t response,
               const std::vector<std::string>& uris) const {
    DBusMessage* signal = library_.new_signal(handle.c_str(), "org.freedesktop.portal.Request", "Response");
    library_.set_destination(signal, to.c_str());
    detail::DBusIterator arguments;
    api().message_iter_init_append(signal, &arguments);
    api().message_iter_append_basic(&arguments, 'u', &response);
    std::array<detail::DBusIterator, 4> in;
    api().message_iter_open_container(&arguments, 'a', "{sv}", &in[0]);
    if (!uris.empty()) {
      api().message_iter_open_container(&in[0], 'e', nullptr, &in[1]);
      append(in[1], "uris");
      api().message_iter_open_container(&in[1], 'v', "as", &in[2]);
      api().message_iter_open_container(&in[2], 'a', "s", &in[3]);
      for (const std::string& uri : uris) {
        append(in[3], uri);
      }
      api().message_iter_close_container(&in[2], &in[3]);
      api().message_iter_close_container(&in[1], &in[2]);
      api().message_iter_close_container(&in[0], &in[1]);
    }
    api().message_iter_close_container(&arguments, &in[0]);
    send(from, signal);
  }

  void serveOne() {
    api().connection_read_write(connection_, 10);
    while (DBusMessage* message = left_ ? nullptr : api().connection_pop_message(connection_)) {
      serve(message);
      api().message_unref(message);
    }
  }
  void serve(DBusMessage* message) {
    named_ = named_ || (api().message_get_type(message) == detail::kDBusReply && api().message_get_reply_serial(message) == 2);
    const char* member = library_.get_member(message);
    const std::string_view method = member != nullptr ? member : "";
    if (method == "Close") {
      closed_.store(true);
    } else if (method == "Get" || method == "OpenFile" || method == "SaveFile") {
      const char* sender = api().message_get_sender(message);
      const std::string caller = sender != nullptr ? sender : "";
      if (behavior_.refuses) {
        send(connection_, library_.new_error(message, "org.freedesktop.DBus.Error.UnknownMethod", "no file dialogs"));
        return;
      }
      DBusMessage* reply = library_.new_method_return(message);
      detail::DBusIterator to;
      api().message_iter_init_append(reply, &to);
      if (method == "Get") {
        detail::DBusIterator variant;
        api().message_iter_open_container(&to, 'v', "u", &variant);
        api().message_iter_append_basic(&variant, 'u', &behavior_.version);
        api().message_iter_close_container(&to, &variant);
        send(connection_, reply);
        return;
      }
      const std::string handle = "/org/freedesktop/portal/desktop/request/test/" + std::to_string(++handles_);
      append(to, handle, 'o');
      if (behavior_.answers && behavior_.answersFirst) {
        respond(connection_, caller, handle, behavior_.response, behavior_.uris);
      }
      send(connection_, reply);
      if (behavior_.liarFirst) {
        respond(liar_, caller, handle, 0, {"file:///from/a/liar"});
        std::this_thread::sleep_for(50ms);
      }
      if (behavior_.answers && !behavior_.answersFirst) {
        respond(connection_, caller, handle, behavior_.response, behavior_.uris);
      }
      detail::DBusIterator arguments;
      api().message_iter_init(message, &arguments);
      requested_.set_value(std::string{method} + " " + described(api(), arguments));
      if (behavior_.leaves) {
        disconnect(connection_);
        left_ = true;
      }
    }
  }

  ServiceLibrary library_;
  Behavior behavior_;
  DBusConnection* connection_{nullptr};
  DBusConnection* liar_{nullptr};
  bool named_{false};
  std::atomic<bool> left_{false};
  int handles_{0};
  std::promise<std::string> requested_;
  std::atomic<bool> closed_{false};
  std::atomic<bool> stop_{false};
  std::thread thread_;
};

class PortalDialogTest : public DesktopDialogTest {
 protected:
  void SetUp() override {
    const char* daemon = std::getenv("PLUM_TEST_DBUS_DAEMON");
    library = std::getenv("PLUM_TEST_DBUS_LIBRARY");
    if (daemon == nullptr || library == nullptr) {
      GTEST_SKIP() << "needs PLUM_TEST_DBUS_DAEMON and PLUM_TEST_DBUS_LIBRARY";
    }
    ASSERT_NE(ServiceLibrary::load(library).calls, nullptr) << "cannot load " << library;
    const std::filesystem::path configuration = directory / "bus.conf";
    std::ofstream{configuration} << "<busconfig><type>session</type><listen>unix:path=" << (directory / "s").string()
                                 << "</listen><auth>EXTERNAL</auth><policy context=\"default\"><allow send_destination=\"*\"/><allow eavesdrop=\"true\"/>"
                                    "<allow own=\"*\"/></policy></busconfig>";
    std::array<int, 2> ready{-1, -1};
    ASSERT_EQ(pipe(ready.data()), 0);
    posix_spawn_file_actions_t files{};
    posix_spawn_file_actions_init(&files);
    posix_spawn_file_actions_adddup2(&files, ready[1], STDOUT_FILENO);
    std::array<std::string, 4> words{daemon, "--config-file=" + configuration.string(), "--nofork", "--print-address"};
    std::array<char*, 5> arguments{words[0].data(), words[1].data(), words[2].data(), words[3].data(), nullptr};
    ASSERT_EQ(posix_spawn(&daemon_, daemon, &files, nullptr, arguments.data(), environ), 0);
    posix_spawn_file_actions_destroy(&files);
    close(ready[1]);
    std::array<char, 512> printed{};
    const ssize_t length = read(ready[0], printed.data(), printed.size());  // once it listens
    close(ready[0]);
    ASSERT_GT(length, 0);
    address = std::string_view{printed.data(), static_cast<std::size_t>(length)}.substr(
        0, std::string_view{printed.data(), static_cast<std::size_t>(length)}.find('\n'));
    setenv("DBUS_SESSION_BUS_ADDRESS", address.c_str(), 1);
    system = detail::makeDesktopDialogs(library);
  }
  void TearDown() override {
    if (daemon_ > 0) {
      kill(daemon_, SIGTERM);
      waitpid(daemon_, nullptr, 0);
    }
  }

  const char* library{nullptr};
  std::string address;

 private:
  pid_t daemon_{-1};
};

TEST_F(PortalDialogTest, ThePortalComesFirstAndGetsEverything) {
  program("zenity", "printf '/z\\n'");
  FakePortal portal{library, address, {.uris = {"file:///home/a%20b/%E6%97%A5%25.png"}}};
  const FileDialogResult result = ask(FileDialogKind::Open,
                                      {.title = "Pick \xFF one", .filters = {{"Pictures", {"png"}}, {"All", {}}}, .folder = "/x y"},
                                      windowNumber(0x4a));
  EXPECT_EQ(result.outcome, FileDialogOutcome::Chosen);
  EXPECT_EQ(result.paths, (Paths{"/home/a b/\u65E5%.png"}));
  const std::string request = portal.request();
  EXPECT_TRUE(request.starts_with("OpenFile x11:4a Pick \uFFFD one [{handle_token plum")) << request;
  EXPECT_NE(request.find("{current_folder [/ x   y 0]}"), std::string::npos) << request;
  EXPECT_NE(request.find("{filters [[Pictures [[0 *.[pP][nN][gG]]]] [All [[0 *]]]]}"), std::string::npos) << request;
  EXPECT_FALSE(ran("zenity"));
}

TEST_F(PortalDialogTest, SeveralFilesAndSaving) {
  {
    FakePortal portal{library, address, {.answersFirst = true, .uris = {"file:///a", "https://example.org/b", "file://localhost/c", "file://other/d", "file:///e%00f"}}};
    EXPECT_EQ(ask(FileDialogKind::OpenSeveral).paths, (Paths{"/a", "/c"}));
    EXPECT_NE(portal.request().find("{multiple true}"), std::string::npos);
  }
  FakePortal portal{library, address, {.uris = {"file:///new.txt"}}};
  EXPECT_EQ(ask(FileDialogKind::Save, {.suggestedName = "new.txt"}).paths, (Paths{"/new.txt"}));
  const std::string request = portal.request();
  EXPECT_TRUE(request.starts_with("SaveFile ")) << request;
  EXPECT_NE(request.find("{current_name new.txt}"), std::string::npos) << request;
}

TEST_F(PortalDialogTest, FoldersNeedAPortalThatKnowsThem) {
  program("zenity", "printf '/z\\n'");
  {
    FakePortal portal{library, address, {.version = 3, .uris = {"file:///folder"}}};
    EXPECT_EQ(ask(FileDialogKind::Folder).paths, (Paths{"/folder"}));
    EXPECT_NE(portal.request().find("{directory true}"), std::string::npos);
  }
  const FakePortal old{library, address, {.version = 2, .uris = {"file:///a/file"}}};
  EXPECT_EQ(ask(FileDialogKind::Folder).paths, (Paths{"/z"}));
}

TEST_F(PortalDialogTest, WithoutAPortalForFilesTheProgramsAreTried) {
  program("zenity", "printf '/z\\n'");
  EXPECT_EQ(ask(FileDialogKind::Open).paths, (Paths{"/z"}));  // nobody has the name
  const FakePortal portal{library, address, {.refuses = true}};
  EXPECT_EQ(ask(FileDialogKind::Open).paths, (Paths{"/z"}));
}

TEST_F(PortalDialogTest, CancelledByTheUserOrWithThePortal) {
  {
    const FakePortal portal{library, address, {.response = 1}};
    EXPECT_EQ(ask(FileDialogKind::Open).outcome, FileDialogOutcome::Cancelled);
  }
  {
    const FakePortal portal{library, address, {.uris = {"sftp://host/a"}}};
    EXPECT_EQ(ask(FileDialogKind::Open).outcome, FileDialogOutcome::Unavailable);
  }
  const FakePortal portal{library, address, {.answers = false, .leaves = true}};
  EXPECT_EQ(ask(FileDialogKind::Open).outcome, FileDialogOutcome::Cancelled);
}

TEST_F(PortalDialogTest, OnlyThePortalsOwnResponseCounts) {
  const FakePortal portal{library, address, {.uris = {"file:///right"}, .liarFirst = true}};
  EXPECT_EQ(ask(FileDialogKind::Open).paths, (Paths{"/right"}));
}

TEST_F(PortalDialogTest, DestroyingADialogClosesItInThePortal) {
  FakePortal portal{library, address, {.answers = false}};
  Running running = start(FileDialogKind::Open);
  (void)portal.request();
  std::this_thread::sleep_for(50ms);  // until the reply was taken
  const auto before = std::chrono::steady_clock::now();
  running.dialog = nullptr;
  EXPECT_LT(std::chrono::steady_clock::now() - before, 2s);
  for (int i = 0; i < 200 && !portal.closed(); ++i) {
    std::this_thread::sleep_for(10ms);
  }
  EXPECT_TRUE(portal.closed());
  EXPECT_EQ(running.result.wait_for(0s), std::future_status::timeout);
}

}  // namespace
