// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>

// What the engine has to say about a program it runs in: a font that is missing, settings that
// cannot be written, a template file that was taken. It goes to stderr, or where the program
// wants it: a log file, a console of its own, a test that expects none.
//
//     plum::setMessageHandler([&log, &logMutex](const plum::Message& message) {
//       const std::scoped_lock lock(logMutex);  // messages can come from several threads
//       log.write(message.level, message.source, message.text);
//     });

namespace plum {

enum class MessageLevel : std::uint8_t {
  Info,     // how it is: the graphics API in use, a file loaded again
  Warning,  // something is missing or wrong, and the program goes on without it
  Error,    // something was lost, or the program ends
};

/// The texts are valid during the handler's call. They are for people and may change; decide by
/// what functions return, not by them.
struct Message {
  MessageLevel level{MessageLevel::Info};
  std::string_view source{};  // the part of the engine: "renderer", "settings", "image cache"...
  std::string_view text{};    // without a line break at its end
};

using MessageHandler = std::function<void(const Message&)>;

namespace detail {
struct MessageSink {
  std::mutex mutex;
  std::shared_ptr<const MessageHandler> handler;
};
// Never destroyed: destructors of static objects may have something to say.
inline MessageSink& messageSink() {
  static auto* sink = new MessageSink;
  return *sink;
}
}  // namespace detail

/// From now on `handler` gets the engine's messages instead of stderr; an empty one gives them
/// back to stderr. One for the whole program, so set it first thing in main(). It is called on
/// the thread that has the message, in the middle of the engine's work: keep the message or
/// write it, and do not call the engine or throw. Several threads can be in it at once, so what
/// it writes to needs a lock. Safe from any thread, but a thread may still be in the handler set
/// before when this returns: what a handler uses must live until those threads are done.
inline void setMessageHandler(MessageHandler handler) {
  auto next = handler ? std::make_shared<const MessageHandler>(std::move(handler)) : nullptr;
  detail::MessageSink& sink = detail::messageSink();
  const std::lock_guard lock{sink.mutex};
  sink.handler.swap(next);
}

/// Sends a message where the engine's go (the engine does; a program's own can go along).
/// Safe from any thread.
inline void sendMessage(const Message& message) {
  std::shared_ptr<const MessageHandler> handler;
  {
    detail::MessageSink& sink = detail::messageSink();
    const std::lock_guard lock{sink.mutex};
    handler = sink.handler;  // not called under the lock: it may take its time
  }
  if (handler != nullptr) {
    (*handler)(message);
    return;
  }
  std::fprintf(stderr, "%.*s: %.*s\n", static_cast<int>(message.source.size()), message.source.data(),
               static_cast<int>(message.text.size()), message.text.data());
}

namespace detail {
/// sendMessage() with a text as printf makes it.
[[gnu::format(printf, 3, 4)]] inline void say(MessageLevel level, std::string_view source, const char* format, ...) {
  std::va_list arguments;
  va_start(arguments, format);
  std::va_list again;
  va_copy(again, arguments);
  const int length = std::vsnprintf(nullptr, 0, format, arguments);
  va_end(arguments);
  std::string text(length > 0 ? static_cast<std::size_t>(length) : 0, '\0');
  std::vsnprintf(text.data(), text.size() + 1, format, again);
  va_end(again);
  sendMessage({.level = level, .source = source, .text = text});
}
}  // namespace detail

}  // namespace plum
