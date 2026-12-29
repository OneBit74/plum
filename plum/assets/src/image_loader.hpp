// SPDX-License-Identifier: MPL-2.0
#pragma once

// Reads and decodes image files on a thread of its own (internal to image_cache.cpp).

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <filesystem>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "plum/render/image_data.hpp"

namespace plum::detail {

struct ImageEntry;

/// One file to load. What the worker needs is given with it; the rest is the UI thread's alone.
struct ImageJob {
  std::filesystem::path file;
  bool forLinearBlending{false};
  std::atomic<bool> cancelled{false};  // nobody wants it any more: the worker leaves it out

  // The result, written by the worker before it hands the job back.
  ImageData image;
  std::string error;  // why there is no image

  // For the UI thread: whose it is; null once cancelled.
  const ImageEntry* entry{};
  std::size_t variant{};
};

/// The image of `job` or its error, on the calling thread.
void loadNow(ImageJob& job);

/// The worker. Its functions are for one thread, the UI thread. The thread starts with the first job
/// and ends with the loader, which waits for the file it is at. Jobs come back in their order.
class ImageLoader {
 public:
  ImageLoader() = default;
  ImageLoader(const ImageLoader&) = delete;
  ImageLoader& operator=(const ImageLoader&) = delete;
  ~ImageLoader();

  void add(std::shared_ptr<ImageJob> job);
  /// The next finished job if its pixels take at most `maxBytes`, else null.
  [[nodiscard]] std::shared_ptr<ImageJob> take(std::size_t maxBytes = std::numeric_limits<std::size_t>::max());
  /// The next finished job, waited for; null when there is none left.
  [[nodiscard]] std::shared_ptr<ImageJob> wait();
  /// Whether there are jobs that take() has not given back.
  [[nodiscard]] bool busy() const;

 private:
  void run();

  mutable std::mutex mutex_;  // for all below but thread_
  std::condition_variable changed_;
  std::deque<std::shared_ptr<ImageJob>> waiting_;
  std::deque<std::shared_ptr<ImageJob>> done_;
  std::size_t doneBytes_{0};
  bool working_{false};
  bool stop_{false};
  std::thread thread_;
};

}  // namespace plum::detail
