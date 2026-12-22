// SPDX-License-Identifier: MPL-2.0
#include "plum/assets/program_directory.hpp"

#include <cstdint>
#include <string>
#include <system_error>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

namespace plum {

std::filesystem::path programDirectory() {
#if defined(_WIN32)
  std::wstring name(MAX_PATH, L'\0');
  for (;;) {
    const DWORD length = GetModuleFileNameW(nullptr, name.data(), static_cast<DWORD>(name.size()));
    if (length == 0) {
      return {};
    }
    if (length < name.size()) {
      name.resize(length);
      return std::filesystem::path{name}.parent_path();
    }
    name.resize(name.size() * 2);  // cut off: a long path
  }
#elif defined(__APPLE__)
  std::uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::string name(size, '\0');
  if (_NSGetExecutablePath(name.data(), &size) != 0) {
    return {};
  }
  std::error_code error;
  const std::filesystem::path file = std::filesystem::canonical(name.c_str(), error);  // name ends with '\0'
  return error ? std::filesystem::path{} : file.parent_path();
#elif defined(__linux__) && !defined(__EMSCRIPTEN__)
  std::error_code error;
  const std::filesystem::path file = std::filesystem::read_symlink("/proc/self/exe", error);
  return error ? std::filesystem::path{} : file.parent_path();
#else
  return {};
#endif
}

}  // namespace plum
