// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <thread>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#if !defined(__EMSCRIPTEN__)
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#endif
#endif

namespace plum::detail {

inline std::uint64_t processId() {
#if defined(_WIN32)
  return GetCurrentProcessId();
#else
  return static_cast<std::uint64_t>(::getpid());
#endif
}

/// Holds an exclusive lock on a file while it lives, against other processes and against
/// other FileLocks of this one. The system releases it when the process ends in any way, and
/// the file stays: deleting it would let two others lock different files of the same name.
///
/// Waits half a second at most (the UI thread writes settings), then it is busy(). When there
/// is no lock to be had at all (a file system without locks, no right to make the file) it is
/// neither held nor busy: the caller goes on as if alone.
class FileLock {
 public:
  enum class Make : std::uint8_t { No,
                                   Yes };  // whether to make the file when there is none

  FileLock(const std::filesystem::path& path, Make make) {
#if defined(_WIN32)
    file_ = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                        make == Make::Yes ? OPEN_ALWAYS : OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file_ != INVALID_HANDLE_VALUE) {
      wait([this] {
        OVERLAPPED start{};
        if (LockFileEx(file_, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &start) != 0) {
          return Try::Done;
        }
        return GetLastError() == ERROR_LOCK_VIOLATION ? Try::Again : Try::Done;
      });
    }
#elif !defined(__EMSCRIPTEN__)
    // For reading only: enough for a lock, also when another user (root) made the file.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
    file_ = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | (make == Make::Yes ? O_CREAT : 0), 0644);
    if (file_ >= 0) {
      wait([this] {
        return ::flock(file_, LOCK_EX | LOCK_NB) != 0 && (errno == EWOULDBLOCK || errno == EINTR) ? Try::Again
                                                                                                  : Try::Done;
      });
    }
#else
    (void)path;
    (void)make;
#endif
  }
  ~FileLock() {
#if defined(_WIN32)
    if (file_ != INVALID_HANDLE_VALUE) {
      OVERLAPPED start{};
      UnlockFileEx(file_, 0, 1, 0, &start);  // closing alone releases it "at some time"
      CloseHandle(file_);
    }
#elif !defined(__EMSCRIPTEN__)
    if (file_ >= 0) {
      ::close(file_);  // and with it the lock
    }
#endif
  }
  FileLock(const FileLock&) = delete;
  FileLock& operator=(const FileLock&) = delete;
  FileLock(FileLock&&) = delete;
  FileLock& operator=(FileLock&&) = delete;

  /// Someone else held the lock all the time.
  [[nodiscard]] bool busy() const { return busy_; }

 private:
  enum class Try : std::uint8_t { Done,
                                  Again };

  template <typename Attempt>
  void wait(const Attempt& attempt) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    while (attempt() == Try::Again) {
      if (std::chrono::steady_clock::now() >= end) {
        busy_ = true;
        return;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
  }

#if defined(_WIN32)
  HANDLE file_{INVALID_HANDLE_VALUE};
#elif !defined(__EMSCRIPTEN__)
  int file_{-1};
#endif
  bool busy_{false};
};

}  // namespace plum::detail
