// SPDX-License-Identifier: MPL-2.0
#pragma once

// The Inspector's Assets panel: the files below the application's asset root as a tree,
// and a preview of the selected one (an image over a checkered backdrop, a font as sample
// lines in several sizes, the start of a text). It loads through the application's caches, with the paths the
// application would use.
//
// Folders are read when they are expanded, and again at most once a second while frames
// are drawn (no thread, no waking up for it); a previewed file that changed is loaded again.

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/assets/font_cache.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/platform/clipboard.hpp"
#include "plum/render/renderer.hpp"

namespace plum::dev {

enum class AssetKind : std::uint8_t { Image, Font, Sound, Other };
/// What a file is, by its extension (any case): PNG, JPEG, TGA and BMP images, TTF and OTF
/// fonts, and the usual sound files (WAV, OGG, MP3, FLAC, Opus, M4A, AAC, AIFF).
[[nodiscard]] AssetKind assetKind(const std::filesystem::path& file);

/// The start of a file as text to show: at most `maxBytes` of it and `maxLines` lines, without
/// a byte order mark and carriage returns, tabs as spaces; nullopt when it is no UTF-8 text
/// or cannot be read. `cut`: there is more in the file.
struct TextStart {
  std::string text;
  bool cut{false};
};
[[nodiscard]] std::optional<TextStart> readTextStart(const std::filesystem::path& file, std::size_t maxBytes = 16384,
                                                     int maxLines = 200);

/// The panel's tree icons: one per AssetKind, in its order, then the folder's.
[[nodiscard]] std::vector<TreeIcon> assetIcons();

/// What the panel shows, kept by the Inspector while its window is closed. Paths are UTF-8,
/// relative to the asset root, with '/' between the folders.
struct AssetBrowserState {
  std::set<std::string> expanded;
  std::string selected;  // empty: none
  std::string filter;    // typed above the tree
  bool changed{true};    // the tree is to be made again

  /// Selects `path` ("": nothing) and expands the folders around it; a filter that would
  /// hide it goes.
  void select(std::string_view path);
};

class AssetBrowser {
 public:
  /// Builds the panel as children of `parent` (in the Inspector's world). `root`: the asset
  /// root (nullopt: the application has no caches). `state` outlives the browser;
  /// `clipboard` (null: none) takes copied paths.
  AssetBrowser(flecs::entity parent, std::optional<std::filesystem::path> root, AssetBrowserState& state,
               IClipboard* clipboard, float textSize);
  AssetBrowser(const AssetBrowser&) = delete;
  AssetBrowser& operator=(const AssetBrowser&) = delete;
  AssetBrowser(AssetBrowser&&) = delete;
  AssetBrowser& operator=(AssetBrowser&&) = delete;
  ~AssetBrowser();

  /// Before the Inspector's update: reads the folders and loads the preview when needed.
  /// Nothing while the panel's tab is in the background.
  void refresh(double seconds);
  /// After the Inspector's update: fits the image into its area.
  void fit();
  /// After the Inspector's draw, with the surface that shows the panel current: the
  /// backdrop of the image (under it: it is part of the Inspector's scene).
  void draw(IRenderer& renderer) const;

  /// A file being dragged out of the tree (Inspector window pixels), as of the last update;
  /// taken once. A drag ends with `released`, or with `cancelled` (Escape: no drop).
  struct Drag {
    std::string path;
    glm::vec2 position{0.0F};
    bool released{false};
    bool cancelled{false};
  };
  [[nodiscard]] std::optional<Drag> takeDrag() { return std::exchange(drag_, std::nullopt); }

  [[nodiscard]] flecs::entity tree() const { return tree_; }
  /// The preview pane: the image, the sample lines or a note are in it.
  [[nodiscard]] flecs::entity preview() const { return preview_; }

  /// How much a small image is enlarged at most.
  static constexpr float kMaxZoom = 16.0F;
  /// A filter looks at so many files and folders at most.
  static constexpr int kMaxSearched = 10000;

 private:
  struct Stamp {
    std::filesystem::file_time_type time;
    std::uintmax_t size{0};
    // The image's file with twice the pixels (name@2x.png), if there is one.
    std::filesystem::file_time_type doubleTime{};
    std::uintmax_t doubleSize{0};
    bool operator==(const Stamp&) const = default;
  };

  void readFolders();
  // Appends the entries of `folder` that show; returns whether there are any.
  bool list(const std::string& folder, int depth, std::vector<TreeItem>& items);
  [[nodiscard]] bool expandedNow(const std::string& path) const;
  void connectMenu(flecs::entity scroll, float textSize);
  [[nodiscard]] std::uint64_t keyOf(const std::string& path);
  [[nodiscard]] std::filesystem::path fileOf(const std::string& path) const;
  [[nodiscard]] std::optional<Stamp> stampOf(const std::string& path) const;
  void load();
  void clear();
  void showNote(const std::string& text);
  void loadImage();
  void loadFont();
  void showSample();
  void loadText();

  std::optional<std::filesystem::path> root_;
  AssetBrowserState& state_;
  IClipboard* clipboard_;
  flecs::entity split_;
  flecs::entity filter_;
  flecs::entity found_;    // what the filter field cannot show in the tree
  flecs::entity tree_;
  flecs::entity preview_;
  flecs::entity nameRow_;
  flecs::entity name_;     // the path
  flecs::entity facts_;
  flecs::entity area_;     // the image, or the note
  flecs::entity note_;
  flecs::entity image_;
  flecs::entity fontPane_;
  flecs::entity lines_;    // the sample lines are its children
  std::vector<flecs::entity> samples_;
  flecs::entity textPane_;
  flecs::entity text_;     // the start of a text file
  std::string sample_;     // what the samples say by default (characters the font has)
  std::string typed_;      // what the user typed instead
  bool typedChanged_{false};
  std::map<std::string, std::uint64_t> keys_;  // tree item keys, one per path seen
  std::vector<std::string> paths_;             // by key - 1
  std::set<std::string> closed_;               // folders closed by hand while a filter opens all
  int searched_{0};                            // files and folders the filter looked at
  std::optional<double> readAt_;               // when the folders were last read
  std::string loaded_;                         // what the preview shows
  std::optional<Stamp> loadedStamp_;
  FontId loadedFont_{kNoFont};  // another one once the font was loaded again
  std::optional<Drag> drag_;
};

}  // namespace plum::dev
