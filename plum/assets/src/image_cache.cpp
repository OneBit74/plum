// SPDX-License-Identifier: MPL-2.0
#include "plum/assets/image_cache.hpp"
#include "plum/assets/library_assets.hpp"
#include "image_loader.hpp"
#include "live_entries.hpp"

#include <algorithm>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "plum/core/file.hpp"
#include "plum/core/message.hpp"
#include "plum/core/profiling.hpp"

namespace plum {
namespace {

// 16x16 magenta/black checkerboard in 4 px squares: the classic "texture missing" look.
ImageData makeMissingImage() {
  constexpr std::uint32_t kSize = 16;
  std::vector<std::uint8_t> pixels(std::size_t{kSize} * kSize * 4);
  for (std::uint32_t y = 0; y < kSize; ++y) {
    for (std::uint32_t x = 0; x < kSize; ++x) {
      const bool magenta = ((x / 4) + (y / 4)) % 2 == 0;
      std::uint8_t* p = &pixels[(std::size_t{y} * kSize + x) * 4];
      p[0] = magenta ? 255 : 0;
      p[1] = 0;
      p[2] = magenta ? 255 : 0;
      p[3] = 255;
    }
  }
  return makeImage(kSize, kSize, pixels);
}

constexpr std::string_view kDoubleScale = "@2x";

glm::uvec2 halfOf(glm::uvec2 pixels) { return (pixels + 1U) / 2U; }

}  // namespace

std::filesystem::path doubleScaleFile(const std::filesystem::path& file) {
  std::filesystem::path name = file.stem();
  name += kDoubleScale;
  name += file.extension();
  return file.parent_path() / name;
}

bool isDoubleScaleFile(const std::filesystem::path& file) {
  return pathText(file.stem()).ends_with(kDoubleScale);
}

namespace detail {

// Shared between the cache and its entries, so entries can unregister themselves.
struct ImageCacheCore {
  using State = ImageVariant::State;

  IRenderer* renderer{};  // reset when the cache is destroyed
  std::unique_ptr<ImageLoader> loader;  // null: load() loads, in the calling thread
  LiveEntries<ImageEntry> entries;
  std::weak_ptr<const ImageEntry> placeholder;

  // Gets a waiting variant, now or on the worker.
  void start(const ImageEntry& entry, std::size_t index) {
    ImageVariant& variant = entry.variants[index];
    auto job = std::make_shared<ImageJob>();
    job->file = variant.file;
    job->forLinearBlending = renderer->colorBlending() == ColorBlending::Linear;
    job->entry = &entry;
    job->variant = index;
    variant.state = State::Loading;
    variant.job = job;
    if (loader != nullptr) {
      loader->add(std::move(job));
    } else {
      loadNow(*job);
      deliver(*job);
    }
  }

  // The worker leaves it out, or its result goes nowhere.
  static void cancel(ImageVariant& variant) {
    if (variant.job != nullptr) {
      variant.job->cancelled = true;
      variant.job->entry = nullptr;
      variant.job = nullptr;
    }
  }

  // A job is done: its image to the renderer, or what is shown without it.
  void deliver(ImageJob& job) {
    if (job.entry == nullptr) {
      return;  // cancelled
    }
    const ImageEntry& entry = *job.entry;
    ImageVariant& variant = entry.variants[job.variant];
    const std::shared_ptr<ImageJob> held = std::move(variant.job);  // `job` itself
    if (job.error.empty()) {
      try {
        variant.id = renderer->addImage(job.image);  // throws for images it cannot take
        variant.state = State::Loaded;
        if (entry.size == glm::uvec2{0}) {
          const glm::uvec2 pixels{job.image.width, job.image.height};
          entry.size = job.variant == 0 ? pixels : halfOf(pixels);
        }
        return;
      } catch (const std::exception& error) {
        job.error = error.what();
      }
    }
    say(MessageLevel::Warning, "image cache", "%s", job.error.c_str());
    variant.state = State::Failed;
    const std::size_t other = 1 - job.variant;
    if (entry.variants[other].state == State::Waiting) {
      start(entry, other);
    } else if (entry.variants[other].state == State::None || entry.variants[other].state == State::Failed) {
      entry.missing = true;
      entry.placeholder = missingImage();
      entries.forget(entry);  // the next load() tries again
    }
  }

  // The missing-image look, shared by every failed load while any of them is alive.
  std::shared_ptr<const ImageEntry> missingImage() {
    std::shared_ptr<const ImageEntry> live = placeholder.lock();
    if (live == nullptr) {
      live = upload(makeMissingImage());
      live->missing = true;
      placeholder = live;
    }
    return live;
  }

  [[nodiscard]] std::shared_ptr<const ImageEntry> upload(const ImageData& image) const;
  std::weak_ptr<ImageCacheCore> self;
};

std::shared_ptr<const ImageEntry> ImageCacheCore::upload(const ImageData& image) const {
  auto entry = std::make_shared<ImageEntry>();
  entry->core = self.lock();
  entry->variants[0] = {.state = State::Loaded, .file = {}, .id = renderer->addImage(image)};
  entry->size = {image.width, image.height};
  return entry;
}

ImageEntry::~ImageEntry() {
  for (ImageVariant& variant : variants) {
    ImageCacheCore::cancel(variant);
  }
  if (core == nullptr) {
    return;  // never finished registering, or borrowed
  }
  if (core->renderer != nullptr) {
    for (const ImageVariant& variant : variants) {
      if (variant.state == ImageVariant::State::Loaded) {
        core->renderer->removeImage(variant.id);
      }
    }
  }
  core->entries.release(*this);
}

ImageId ImageEntry::idFor(float contentScale) const {
  using State = ImageVariant::State;
  const std::size_t wanted = contentScale > 1.0F ? 1 : 0;
  for (const std::size_t index : {wanted, 1 - wanted}) {
    // The other one is loaded only when the wanted one cannot be (deliver() starts it then).
    if (variants[index].state == State::Waiting && core->renderer != nullptr &&
        (index == wanted || variants[wanted].state == State::None || variants[wanted].state == State::Failed)) {
      core->start(*this, index);
    }
    if (variants[index].state == State::Loaded) {
      return variants[index].id;
    }
  }
  return placeholder != nullptr ? placeholder->variants[0].id : kNoImage;
}

bool ImageEntry::loading() const {
  using State = ImageVariant::State;
  const auto is = [this](State state) { return std::ranges::any_of(variants, [state](const ImageVariant& v) { return v.state == state; }); };
  return is(State::Loading) && !is(State::Loaded);
}

}  // namespace detail

ImageHandle ImageHandle::borrowed(ImageId image, glm::uvec2 size) {
  auto entry = std::make_shared<detail::ImageEntry>();  // without a core: it removes nothing
  entry->variants[0] = {.state = detail::ImageVariant::State::Loaded, .file = {}, .id = image};
  entry->size = size;
  return ImageHandle{std::move(entry)};
}

class ImageCache final : public IImageCache {
 public:
  INJECT(ImageCache(IRenderer* renderer, AssetConfig* config))
      : core_(std::make_shared<detail::ImageCacheCore>()), root_(config->root) {
    core_->renderer = renderer;
    core_->self = core_;
#if !defined(__EMSCRIPTEN__)  // no threads
    if (config->imagesInBackground) {
      core_->loader = std::make_unique<detail::ImageLoader>();
    }
#endif
  }

  ImageCache(const ImageCache&) = delete;
  ImageCache& operator=(const ImageCache&) = delete;
  ~ImageCache() override {
    core_->loader = nullptr;  // waits for the file it is at
    core_->renderer = nullptr;
  }

  ImageHandle load(const std::filesystem::path& path) override {
    PLUM_ZONE_SCOPED_N("ImageCache::load");
    PLUM_ZONE_TEXT(pathText(path).c_str(), pathText(path).size());
    const std::string asked = pathText(path);
    if (auto live = core_->entries.findAsked(asked)) {
      return ImageHandle{std::move(live)};
    }
    const std::filesystem::path file = fileOf(path);
    const std::string key = pathText(file);
    if (auto live = core_->entries.findFile(key)) {
      core_->entries.remember(asked, live);
      return ImageHandle{std::move(live)};
    }
    auto entry = std::make_shared<detail::ImageEntry>();
    entry->core = core_;
    entry->key = key;
    findFiles(file, *entry);
    const float scale = core_->renderer->contentScale();
    if (core_->loader != nullptr && !knowSize(*entry, scale)) {
      return ImageHandle{core_->missingImage()};  // the reason was logged
    }
    // The likely one of the files; the other when a window needs it.
    (void)entry->idFor(scale);
    if (entry->missing) {
      return ImageHandle{core_->missingImage()};
    }
    core_->entries.remember(asked, entry);
    return ImageHandle{std::move(entry)};
  }

  ImageHandle add(const ImageData& image) override {
    try {
      return ImageHandle{core_->upload(image)};
    } catch (const std::exception& error) {
      detail::say(MessageLevel::Warning, "image cache", "%s", error.what());
      return ImageHandle{core_->missingImage()};
    }
  }

  bool reload(const std::filesystem::path& path) override {
    PLUM_ZONE_SCOPED_N("ImageCache::reload");
    core_->entries.forgetAsked();
    const std::filesystem::path file = fileOf(path);
    const std::string name = pathText(file);
    std::vector<std::pair<std::shared_ptr<const detail::ImageEntry>, std::size_t>> users;  // and which variant it is
    core_->entries.each([&](const std::shared_ptr<const detail::ImageEntry>& entry) {
      const std::filesystem::path own = pathFromText(entry->key);
      const std::size_t index = isDoubleScaleFile(own) || entry->key != name ? 1 : 0;
      if (entry->key != name && (isDoubleScaleFile(own) || pathText(doubleScaleFile(own)) != name)) {
        return;
      }
      detail::ImageVariant& variant = entry->variants[index];
      if (index == 1 && variant.state == State::Waiting) {
        // Read when a window needs it; until then there may be none.
        std::error_code error;
        variant.state = std::filesystem::exists(file, error) ? State::Waiting : State::None;
        return;
      }
      users.emplace_back(entry, index);
    });
    if (users.empty()) {
      return false;
    }
    const ImageData image = loadImage(file);
    std::vector<ImageId> ids;
    try {
      for (std::size_t i = 0; i < users.size(); ++i) {
        ids.push_back(core_->renderer->addImage(image));
      }
    } catch (...) {
      for (const ImageId id : ids) {
        core_->renderer->removeImage(id);
      }
      throw;
    }
    // A new id for the new pixels: what draws them differs from the last frame's.
    const glm::uvec2 pixels{image.width, image.height};
    for (std::size_t i = 0; i < users.size(); ++i) {
      const auto& [entry, index] = users[i];
      detail::ImageVariant& variant = entry->variants[index];
      if (variant.state == State::Loaded) {
        core_->renderer->removeImage(variant.id);
      }
      detail::ImageCacheCore::cancel(variant);  // what was being read is out of date
      variant = {.state = State::Loaded, .file = file, .id = ids[i]};
      if (index == 0) {
        entry->size = pixels;
      } else if (entry->variants[0].state == State::None || entry->variants[0].state == State::Failed) {
        entry->size = halfOf(pixels);
      }
    }
    return true;
  }

  void finishLoading() override {
    PLUM_ZONE_SCOPED_N("ImageCache::finishLoading");
    while (core_->loader != nullptr) {
      const std::shared_ptr<detail::ImageJob> job = core_->loader->wait();
      if (job == nullptr) {
        return;
      }
      core_->deliver(*job);
    }
  }

  [[nodiscard]] bool isLoading() const override { return core_->loader != nullptr && core_->loader->busy(); }

  bool uploadLoaded() override {
    if (core_->loader == nullptr) {
      return false;
    }
    std::shared_ptr<detail::ImageJob> job = core_->loader->take();
    const bool any = job != nullptr;
    for (std::size_t room = kUploadBytes; job != nullptr; job = core_->loader->take(room)) {
      PLUM_ZONE_SCOPED_N("ImageCache: upload");
      core_->deliver(*job);
      room -= std::min(room, job->image.pixels.size());
    }
    return any;
  }

  [[nodiscard]] std::size_t loadedCount() const override { return core_->entries.size(); }

  [[nodiscard]] const std::filesystem::path& root() const override { return root_; }

 private:
  using State = detail::ImageVariant::State;

  static constexpr std::size_t kUploadBytes = std::size_t{16} * 1024 * 1024;  // per uploadLoaded()

  [[nodiscard]] std::filesystem::path fileOf(const std::filesystem::path& path) const {
    return detail::assetFile(root_, path);
  }

  // Which files `file` stands for, and the image's size where it takes a look at both.
  static void findFiles(const std::filesystem::path& file, detail::ImageEntry& entry) {
    if (isDoubleScaleFile(file)) {
      entry.variants[1] = {.state = State::Waiting, .file = file};
      return;
    }
    std::error_code error;
    const std::filesystem::path doubled = doubleScaleFile(file);
    const bool hasDoubled = std::filesystem::is_regular_file(doubled, error);
    if (!hasDoubled || std::filesystem::exists(file, error)) {
      entry.variants[0] = {.state = State::Waiting, .file = file};
    }
    if (!hasDoubled) {
      return;
    }
    entry.variants[1] = {.state = State::Waiting, .file = doubled};
    if (entry.variants[0].state == State::Waiting) {
      try {
        entry.size = imageFileSize(file);  // whichever of the two is loaded first
      } catch (const std::exception& unreadable) {
        detail::say(MessageLevel::Warning, "image cache", "%s", unreadable.what());
        entry.variants[0].state = State::Failed;
      }
    }
  }

  // The size of an image whose pixels come later, from the start of its file: of the one that a
  // window of that scale shows, else of the other. False when neither is an image.
  static bool knowSize(detail::ImageEntry& entry, float contentScale) {
    const std::size_t wanted = contentScale > 1.0F ? 1 : 0;
    for (const std::size_t index : {wanted, 1 - wanted}) {
      detail::ImageVariant& variant = entry.variants[index];
      if (variant.state != State::Waiting) {
        continue;
      }
      if (entry.size != glm::uvec2{0}) {
        return true;  // findFiles() looked at the pair
      }
      try {
        const glm::uvec2 pixels = imageFileSize(variant.file);
        entry.size = index == 0 ? pixels : halfOf(pixels);
        return true;
      } catch (const std::exception& unreadable) {
        detail::say(MessageLevel::Warning, "image cache", "%s", unreadable.what());
        variant.state = State::Failed;
      }
    }
    return false;
  }

  std::shared_ptr<detail::ImageCacheCore> core_;
  std::filesystem::path root_;
};

fruit::Component<fruit::Required<IRenderer, AssetConfig>, IImageCache> getImageCacheComponent() {
  return fruit::createComponent().bind<IImageCache, ImageCache>();
}

}  // namespace plum
