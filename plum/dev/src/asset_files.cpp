// SPDX-License-Identifier: MPL-2.0
// Hot reload of images and fonts: see asset_files.hpp. A FileWatcher's thread posts the names
// of changed files to the UI thread, where the caches read them again.
#include "plum/dev/asset_files.hpp"

#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "plum/assets/library_assets.hpp"
#include "plum/core/message.hpp"
#include "plum/core/profiling.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/ui_thread.hpp"
#include "asset_browser.hpp"
#include "file_watcher.hpp"

namespace plum::dev {
namespace {

namespace fs = std::filesystem;

// There the files are part of the page, and it has no threads.
#if defined(__EMSCRIPTEN__)
constexpr bool kOnWeb = true;
#else
constexpr bool kOnWeb = false;
#endif

bool isLoadable(const fs::path& file) {
  const AssetKind kind = assetKind(file);
  return kind == AssetKind::Image || kind == AssetKind::Font;
}

class Assets : public std::enable_shared_from_this<Assets> {
 public:
  explicit Assets(const flecs::world& world) : world_{world.c_ptr()} {}

  // `root` is where the caches look.
  void follow(const fs::path& root, AssetWatchConfig config) {
    config_ = std::move(config);
    watchers_.clear();
    followOne(root, "");
    for (const LibraryAssets& library : libraryAssets()) {
      followOne(library.directory, library.name + "/");
    }
  }

 private:
  // The files below `directory`, which the program calls `prefix` and their path in it.
  void followOne(const fs::path& directory, const std::string& prefix) {
    watchers_.push_back(std::make_unique<FileWatcher>(
        directory, isLoadable, FileWatcher::look(directory, isLoadable), config_.interval,
        [weak = weak_from_this(), poster = uiPoster(flecs::world{world_}), directory = directory, prefix = prefix](const FileWatcher::Seen& seen) {
          std::vector<std::string> files = seen.changed;
          files.insert(files.end(), seen.gone.begin(), seen.gone.end());
          poster.post([weak, directory = directory, prefix = prefix, files = std::move(files)] {
            if (const std::shared_ptr<Assets> assets = weak.lock()) {
              assets->take(directory, prefix, files);
            }
          });
          return std::vector<std::string>{};
        }));
  }

  // An entity whose image has the size of its file.
  struct Sized {
    flecs::entity entity;
    glm::vec2 size;
  };

  void take(const fs::path& directory, const std::string& prefix, const std::vector<std::string>& files) {
    PLUM_ZONE_SCOPED;
    flecs::world world{world_};
    std::vector<Sized> sized;
    world.each([&](flecs::entity entity, const ImageVisual& visual) {
      if (visual.image && visual.size == glm::vec2{visual.image.size()}) {
        sized.push_back({entity, visual.size});
      }
    });
    std::vector<AssetReload> reports;
    for (const std::string& file : files) {
      const fs::path path = directory / pathOfName(file);
      try {
        IImageCache* const images = imageCache(world);
        IFontCache* const fonts = fontCache(world);
        const bool used = assetKind(path) == AssetKind::Font ? fonts != nullptr && fonts->reload(path)
                                                             : images != nullptr && images->reload(path);
        if (used) {
          reports.push_back({.file = prefix + file, .error = {}});
        }
      } catch (const std::exception& error) {
        reports.push_back({.file = prefix + file, .error = error.what()});
      }
    }
    for (const Sized& image : sized) {
      const glm::vec2 now{image.entity.get<ImageVisual>().image.size()};
      if (now != image.size) {
        image.entity.ensure<ImageVisual>().size = now;
        image.entity.modified<ImageVisual>();
      }
    }
    for (const AssetReload& report : reports) {
      tell(report);
    }
  }

  void tell(const AssetReload& report) const {
    if (config_.reloaded) {
      config_.reloaded(report);
    } else if (report.error.empty()) {
      detail::say(MessageLevel::Info, "assets", "%s loaded again", report.file.c_str());
    } else {
      detail::say(MessageLevel::Warning, "assets", "%s keeps what was loaded: %s", report.file.c_str(), report.error.c_str());
    }
  }

  ecs_world_t* world_;  // not a flecs::world, which would keep it alive
  AssetWatchConfig config_;
  std::vector<std::unique_ptr<FileWatcher>> watchers_;  // last: their threads end first
};

// World singleton; the watcher goes, and its thread ends, with the world.
struct WatchedAssets {
  std::shared_ptr<Assets> assets;
};

}  // namespace

void watchAssets(const flecs::world& world, AssetWatchConfig config) {
  const std::optional<fs::path> root = assetRoot(world);
  std::error_code error;
  if (kOnWeb || !root || !fs::is_directory(*root, error)) {
    return;
  }
  registerUiThreadComponents(world);
  std::shared_ptr<Assets>& assets = world.ensure<WatchedAssets>().assets;
  if (assets == nullptr) {
    assets = std::make_shared<Assets>(world);
  }
  assets->follow(*root, std::move(config));
}

}  // namespace plum::dev
