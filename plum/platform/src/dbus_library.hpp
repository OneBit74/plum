// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

// libdbus's own types (it is not a dependency: its library is loaded when it is there).
struct DBusConnection;
struct DBusMessage;

namespace plum::detail {

/// A DBusMessageIter: lives on the caller's stack, larger than libdbus's (72 bytes).
struct alignas(std::max_align_t) DBusIterator {
  std::array<std::byte, 128> memory{};
};

/// The functions of libdbus-1 used here, found in the library at run time. Their names are
/// those of libdbus without "dbus_"; its dbus_bool_t is an unsigned int.
struct DBusLibrary {
  /// Null when `file` cannot be loaded or lacks one of them. Stays loaded.
  [[nodiscard]] static const DBusLibrary* load(const std::string& file);

  DBusConnection* (*connection_open_private)(const char* address, void* error);
  void (*connection_set_exit_on_disconnect)(DBusConnection*, unsigned int);
  void (*connection_close)(DBusConnection*);
  void (*connection_unref)(DBusConnection*);
  unsigned int (*connection_get_unix_fd)(DBusConnection*, int*);
  unsigned int (*connection_send)(DBusConnection*, DBusMessage*, std::uint32_t* serial);
  void (*connection_flush)(DBusConnection*);
  unsigned int (*connection_read_write)(DBusConnection*, int milliseconds);
  DBusMessage* (*connection_pop_message)(DBusConnection*);
  DBusMessage* (*message_new_method_call)(const char* destination, const char* path, const char* interface,
                                          const char* method);
  void (*message_unref)(DBusMessage*);
  int (*message_get_type)(DBusMessage*);
  std::uint32_t (*message_get_reply_serial)(DBusMessage*);
  const char* (*message_get_path)(DBusMessage*);
  const char* (*message_get_sender)(DBusMessage*);
  unsigned int (*message_is_signal)(DBusMessage*, const char* interface, const char* name);
  void (*message_iter_init_append)(DBusMessage*, DBusIterator*);
  unsigned int (*message_iter_append_basic)(DBusIterator*, int type, const void* value);
  unsigned int (*message_iter_open_container)(DBusIterator*, int type, const char* signature, DBusIterator* inside);
  unsigned int (*message_iter_close_container)(DBusIterator*, DBusIterator* inside);
  unsigned int (*message_iter_init)(DBusMessage*, DBusIterator*);
  unsigned int (*message_iter_next)(DBusIterator*);
  int (*message_iter_get_arg_type)(DBusIterator*);
  void (*message_iter_recurse)(DBusIterator*, DBusIterator* inside);
  void (*message_iter_get_basic)(DBusIterator*, void* value);
};

inline constexpr int kDBusReply = 2;  // message_get_type(): DBUS_MESSAGE_TYPE_METHOD_RETURN
inline constexpr int kDBusError = 3;

}  // namespace plum::detail
