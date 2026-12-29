// SPDX-License-Identifier: MPL-2.0
#include "image_loader.hpp"

#include <exception>
#include <utility>

#include "plum/core/profiling.hpp"

namespace plum::detail {
namespace {

// Pixels that wait for the UI thread. It takes none while no window is visible; the worker then stops
// here instead of filling the memory with a whole folder of pictures.
constexpr std::size_t kMaxDoneBytes = std::size_t{128} * 1024 * 1024;

}  // namespace

void loadNow(ImageJob& job) {
  PLUM_ZONE_SCOPED_N("ImageCache: load a file");
  try {
    job.image = loadImage(job.file);
    if (job.forLinearBlending) {
      job.image = forLinearBlending(job.image);
    }
  } catch (const std::exception& error) {
    job.image = {};
    job.error = error.what();
  }
}

ImageLoader::~ImageLoader() {
  {
    const std::scoped_lock lock(mutex_);
    stop_ = true;
  }
  changed_.notify_all();
  if (thread_.joinable()) {
    thread_.join();
  }
}

void ImageLoader::add(std::shared_ptr<ImageJob> job) {
  {
    const std::scoped_lock lock(mutex_);
    waiting_.push_back(std::move(job));
  }
  if (!thread_.joinable()) {
    thread_ = std::thread([this] { run(); });
  }
  changed_.notify_all();
}

std::shared_ptr<ImageJob> ImageLoader::take(std::size_t maxBytes) {
  std::shared_ptr<ImageJob> job;
  {
    const std::scoped_lock lock(mutex_);
    if (done_.empty() || done_.front()->image.pixels.size() > maxBytes) {
      return nullptr;
    }
    job = std::move(done_.front());
    done_.pop_front();
    doneBytes_ -= job->image.pixels.size();
  }
  changed_.notify_all();  // there is room again
  return job;
}

std::shared_ptr<ImageJob> ImageLoader::wait() {
  {
    std::unique_lock lock(mutex_);
    changed_.wait(lock, [this] { return !done_.empty() || (waiting_.empty() && !working_); });
  }
  return take();
}

bool ImageLoader::busy() const {
  const std::scoped_lock lock(mutex_);
  return working_ || !waiting_.empty() || !done_.empty();
}

void ImageLoader::run() {
  PLUM_THREAD_NAME("Image loader");
  std::unique_lock lock(mutex_);
  for (;;) {
    changed_.wait(lock, [this] { return stop_ || (!waiting_.empty() && doneBytes_ < kMaxDoneBytes); });
    if (stop_) {
      return;
    }
    std::shared_ptr<ImageJob> job = std::move(waiting_.front());
    waiting_.pop_front();
    working_ = true;
    lock.unlock();
    const bool wanted = !job->cancelled;
    if (wanted) {
      loadNow(*job);
    }
    lock.lock();
    working_ = false;
    if (wanted) {
      doneBytes_ += job->image.pixels.size();
      done_.push_back(std::move(job));
    }
    changed_.notify_all();
  }
}

}  // namespace plum::detail
