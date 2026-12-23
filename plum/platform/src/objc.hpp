// SPDX-License-Identifier: MPL-2.0
#pragma once

// macOS from plain C++: messages to Objective-C objects through the runtime.

#include <string>

#include <objc/message.h>
#include <objc/runtime.h>

namespace plum::detail {

/// [object selector args...]. Not for methods that return a large struct (x86_64).
template <typename Result = void, typename... Args>
Result send(id object, const char* selector, Args... args) {
  return reinterpret_cast<Result (*)(id, SEL, Args...)>(objc_msgSend)(object, sel_registerName(selector), args...);
}
inline id type(const char* name) { return reinterpret_cast<id>(objc_getClass(name)); }
inline constexpr signed char kYes = 1;  // BOOL is a signed char or a bool, passed alike
inline constexpr signed char kNo = 0;

/// What is made meanwhile and belongs to nobody goes at the end.
class AutoreleasePool {
 public:
  AutoreleasePool() : pool_(send<id>(send<id>(type("NSAutoreleasePool"), "alloc"), "init")) {}
  AutoreleasePool(const AutoreleasePool&) = delete;
  AutoreleasePool& operator=(const AutoreleasePool&) = delete;
  ~AutoreleasePool() { send(pool_, "drain"); }

 private:
  id pool_;
};

/// An NSString; null for text that is not UTF-8.
inline id nsString(const std::string& utf8) {
  return send<id>(type("NSString"), "stringWithUTF8String:", utf8.c_str());
}

}  // namespace plum::detail
