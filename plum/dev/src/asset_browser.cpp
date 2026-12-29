// SPDX-License-Identifier: MPL-2.0
#include "asset_browser.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <system_error>
#include <tuple>
#include <utility>

#include "plum/assets/image_cache.hpp"
#include "plum/core/file.hpp"
#include "plum/core/profiling.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/render/image_data.hpp"
#include "plum/text/slug_font_data.hpp"
#include "plum/text/utf8.hpp"
#include "entity_tree_walk.hpp"
#include "panel_parts.hpp"
#include "ascii.hpp"

namespace plum::dev {
namespace {

namespace fs = std::filesystem;

constexpr float kReadInterval = 1.0F;  // seconds between two looks at the folders
constexpr float kMargin = 12.0F;       // around the fitted image
constexpr float kBackdropZ = 0.5F;     // between the pane's box (0) and the image (1)
constexpr float kPaneTop = 4.0F;       // between the filter field and the tree
constexpr std::array kSampleSizes{12.0F, 16.0F, 24.0F, 36.0F, 56.0F};

// Tried in order: the first a font has every character of.
constexpr std::array<std::string_view, 11> kSamples{
    "The quick brown fox jumps over the lazy dog 0123456789",
    "The quick brown fox jumps over the lazy dog",
    "דג סקרן שט בים מאוכזב ולפתע מצא חברה",
    "نص حكيم له سر قاطع وذو شأن عظيم",
    "Ξεσκεπάζω την ψυχοφθόρα βδελυγμία",
    "Съешь же ещё этих мягких французских булок",
    // Without spaces: a font of these characters only may have none.
    "日本語の文字、简体中文、한국어",
    "吾輩は猫である。名前はまだ無い。",
    "视野无限广，窗外有蓝天",
    "視野無限廣，窗外有藍天",
    "다람쥐 헌 쳇바퀴에 타고파",
};

// File names are UTF-8 (on Windows a path made from a std::string is not).
fs::path pathOf(std::string_view name) { return {std::u8string{name.begin(), name.end()}}; }

std::string sizeText(std::uintmax_t bytes) {
  char text[32];
  if (bytes < 1024) {
    std::snprintf(text, sizeof text, "%d bytes", static_cast<int>(bytes));
  } else if (bytes < std::uintmax_t{1024} * 1024) {
    std::snprintf(text, sizeof text, "%.1f KB", static_cast<double>(bytes) / 1024.0);
  } else {
    std::snprintf(text, sizeof text, "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
  }
  return text;
}

// Its pixels and its size on the disk.
std::string imageFacts(const fs::path& file, std::uintmax_t bytes) {
  try {
    const glm::uvec2 pixels = imageFileSize(file);
    return std::to_string(pixels.x) + " x " + std::to_string(pixels.y) + " pixels, " + sizeText(bytes);
  } catch (const std::exception&) {
    return "not readable, " + sizeText(bytes);  // the other one of the pair is
  }
}

bool covers(const SlugFont& font, std::string_view text) {
  return std::ranges::all_of(decodeUtf8(text), [&font](char32_t c) { return font.hasGlyph(c); });
}

// Characters that show nothing by themselves: control characters, spaces, joiners, accents.
bool drawsNothing(char32_t c) {
  struct Range {
    char32_t first, last;
  };
  constexpr std::array<Range, 11> kRanges{{{0x00, 0x20},
                                           {0x7F, 0xA0},
                                           {0xAD, 0xAD},
                                           {0x300, 0x36F},
                                           {0x2000, 0x200F},
                                           {0x2028, 0x202F},
                                           {0x205F, 0x206F},
                                           {0x3000, 0x3000},
                                           {0xD800, 0xDFFF},
                                           {0xFE00, 0xFE0F},
                                           {0xFEFF, 0xFEFF}}};
  return std::ranges::any_of(kRanges, [c](Range range) { return c >= range.first && c <= range.last; });
}

// The first characters a font has, for one that no sample fits: icons, other scripts. ASCII comes
// last: icon fonts often have some of it, which says little about them. Empty if it has none.
std::string firstCharacters(const SlugFont& font) {
  constexpr int kCount = 40;
  std::string text;
  int found = 0;
  const auto look = [&](char32_t first, char32_t last) {
    for (char32_t c = first; c <= last && found < kCount; ++c) {
      if (!drawsNothing(c) && font.hasGlyph(c)) {
        appendUtf8(text, c);
        ++found;
      }
    }
  };
  look(0xA1, 0x2FFFF);
  look(0xF0000, 0x10FFFD);  // private use: large icon fonts
  look(0x21, 0x7E);
  return text;
}

}  // namespace

AssetKind assetKind(const fs::path& file) {
  const std::string extension = detail::lowerAscii(pathText(file.extension()));
  if (extension == ".png" || extension == ".jpg" || extension == ".jpeg" || extension == ".tga" || extension == ".bmp") {
    return AssetKind::Image;
  }
  if (extension == ".ttf" || extension == ".otf") {
    return AssetKind::Font;
  }
  constexpr std::array<std::string_view, 9> kSounds{".wav", ".ogg", ".mp3", ".flac", ".opus", ".m4a", ".aac", ".aif", ".aiff"};
  return std::ranges::contains(kSounds, std::string_view{extension}) ? AssetKind::Sound : AssetKind::Other;
}

std::optional<TextStart> readTextStart(const fs::path& file, std::size_t maxBytes, int maxLines) {
  std::FILE* in = openFile(file, "rb");
  if (in == nullptr) {
    return std::nullopt;
  }
  std::string bytes(maxBytes + 1, '\0');  // one more: is there more?
  bytes.resize(std::fread(bytes.data(), 1, bytes.size(), in));
  const bool failed = std::ferror(in) != 0;
  (void)std::fclose(in);
  if (failed) {
    return std::nullopt;
  }
  TextStart start;
  if (bytes.size() > maxBytes) {
    start.cut = true;
    // Not in the middle of a character: back to before its first byte.
    std::size_t end = maxBytes;
    while (end > 0 && maxBytes - end < 3 && (static_cast<unsigned char>(bytes[end]) & 0xC0U) == 0x80U) {
      --end;
    }
    bytes.resize(end);
  }
  std::string_view rest{bytes};
  if (rest.starts_with("\xEF\xBB\xBF")) {
    rest.remove_prefix(3);
  }
  int lines = 1;
  for (const char c : rest) {
    if (c == '\n' && ++lines > maxLines) {
      start.cut = true;
      break;
    }
    if (c == '\t') {
      start.text += "    ";
    } else if (c == '\n' || static_cast<unsigned char>(c) >= 0x20U) {
      start.text += c;
    } else if (c != '\r') {
      return std::nullopt;  // control characters: no text
    }
  }
  // Decoding writes U+FFFD for what is no UTF-8 (a file that has that character itself is text).
  std::string again;
  for (const char32_t c : decodeUtf8(start.text)) {
    appendUtf8(again, c);
  }
  return again == start.text ? std::optional{std::move(start)} : std::nullopt;
}

// Told apart by shape and by color.
std::vector<TreeIcon> assetIcons() {
  Path image;  // a picture of hills under a sun
  image.addRoundedRect({1.5F, 2.5F}, {14.5F, 13.5F}, 1.5F);
  image.moveTo({2.0F, 12.0F}).lineTo({6.0F, 7.5F}).lineTo({9.0F, 10.5F}).lineTo({11.0F, 8.5F}).lineTo({14.0F, 11.5F});
  image.addCircle({10.8F, 5.6F}, 0.7F);
  Path font;  // an A
  font.moveTo({2.5F, 13.5F}).lineTo({8.0F, 2.5F}).lineTo({13.5F, 13.5F});
  font.moveTo({4.6F, 9.5F}).lineTo({11.4F, 9.5F});
  Path sound;  // two notes under a beam
  sound.moveTo({6.0F, 12.0F}).lineTo({6.0F, 3.5F}).lineTo({13.5F, 2.0F}).lineTo({13.5F, 10.5F});
  sound.addCircle({4.2F, 12.0F}, 1.8F).addCircle({11.7F, 10.5F}, 1.8F);
  Path other;  // a page with a folded corner
  other.moveTo({9.5F, 1.5F}).lineTo({3.5F, 1.5F}).lineTo({3.5F, 14.5F}).lineTo({12.5F, 14.5F}).lineTo({12.5F, 4.5F})
      .lineTo({9.5F, 1.5F}).lineTo({9.5F, 4.5F}).lineTo({12.5F, 4.5F});
  Path folder;
  folder.moveTo({1.5F, 3.0F}).lineTo({6.0F, 3.0F}).lineTo({7.5F, 4.8F}).lineTo({14.5F, 4.8F}).lineTo({14.5F, 13.0F})
      .lineTo({1.5F, 13.0F}).close();
  constexpr float kLine = 1.4F;
  return {{.path = image, .stroke = kLine, .color = glm::vec4{0.45F, 0.80F, 0.55F, 1.0F}},
          {.path = font, .stroke = kLine, .color = glm::vec4{0.50F, 0.70F, 1.0F, 1.0F}},
          {.path = sound, .stroke = kLine, .color = glm::vec4{0.95F, 0.60F, 0.40F, 1.0F}},
          {.path = other, .stroke = kLine},
          {.path = folder, .color = glm::vec4{0.85F, 0.72F, 0.42F, 1.0F}}};
}

void AssetBrowserState::select(std::string_view path) {
  const std::u8string normal = pathOf(path).lexically_normal().generic_u8string();
  selected.assign(normal.begin(), normal.end());
  if (!containsText(selected, filter)) {
    filter.clear();
  }
  for (std::size_t at = selected.find('/'); at != std::string::npos; at = selected.find('/', at + 1)) {
    expanded.insert(selected.substr(0, at));
  }
  changed = true;
}

AssetBrowser::AssetBrowser(flecs::entity parent, std::optional<fs::path> root, AssetBrowserState& state,
                           IClipboard* clipboard, float textSize)
    : root_(std::move(root)), state_(state), clipboard_(clipboard) {
  state_.changed = true;
  split_ = spawn(parent, SplitPane{.vertical = true, .ratios = {3.0F, 2.0F}, .minPane = 80.0F},
                 LayoutItem{SizeRule::grow(), SizeRule::grow()}, Persist{"plum-dev/assets"});
  // Sideways too, as the entity tree: a long name must not push the panel wider.
  const flecs::entity top = spawn(
      split_, LayoutContainer{.direction = LayoutDirection::Column, .gap = kPaneTop, .align = LayoutAlign::Stretch});
  filter_ = spawn(top, TextField{.textSize = textSize, .placeholder = "Filter files"},
                  Tooltip{.text = "Shows the files with this in their path, in all folders"});
  filter_.observe<TextChanged>([this](flecs::entity field) {
    state_.filter = field.get<TextField>().text;
    closed_.clear();
    state_.changed = true;
    requestFrame(tree_.world());
  });
  found_ = makeLabel(top, "", textSize, ThemeColor::TextDim);
  found_.ensure<TextVisual>().wrap = true;
  found_.add<Hidden>();
  const flecs::entity scroll =
      spawn(top, LayoutContainer{.direction = LayoutDirection::Column, .align = LayoutAlign::Stretch},
            LayoutItem{SizeRule::grow(), SizeRule::grow()}, ScrollContainer{.horizontal = true},
            surface(ThemeColor::Surface, ThemeRadius::Control));
  tree_ = spawn(scroll, TreeView{.textSize = textSize, .dragOut = true, .icons = assetIcons()});
  if (root_) {
    std::error_code error;
    const fs::path absolute = fs::absolute(*root_, error);
    tree_.set<Tooltip>({.text = "The files in " + pathText(error ? *root_ : absolute) +
                                  ". Drag an image or a font onto Details or Render to use it; right click to copy "
                                  "a path"});
  }
  connectMenu(scroll, textSize);
  // The tree's handlers only note what to do: loading happens in refresh(), outside the
  // delivery of events.
  tree_.observe<TreeToggled>([this](TreeToggled& event) {
    if (event.key == 0 || event.key > paths_.size()) {
      return;
    }
    const std::string& path = paths_[event.key - 1];
    if (!state_.filter.empty()) {  // for as long as this filter stays
      if (event.expanded) {
        closed_.erase(path);
      } else {
        closed_.insert(path);
      }
    } else if (event.expanded) {
      state_.expanded.insert(path);
    } else {
      state_.expanded.erase(path);
    }
    state_.changed = true;
    requestFrame(tree_.world());
  });
  tree_.observe<TreeSelectionChanged>([this](TreeSelectionChanged& event) {
    if (event.key != 0 && event.key <= paths_.size()) {
      state_.selected = paths_[event.key - 1];
      requestFrame(tree_.world());
    }
  });

  tree_.observe<TreeItemDragged>([this](TreeItemDragged& event) {
    if (event.key != 0 && event.key <= paths_.size()) {
      drag_ = Drag{.path = paths_[event.key - 1],
                   .position = event.position,
                   .released = event.released,
                   .cancelled = event.cancelled};
    }
  });

  preview_ = spawn(split_, LayoutContainer{.direction = LayoutDirection::Column, .gap = 4, .align = LayoutAlign::Stretch},
                   LayoutItem{SizeRule::grow(), SizeRule::grow()});
  // A path has no spaces to wrap at: one line, cut at the pane's edge, whole in the tooltip.
  nameRow_ = spawn(preview_, LayoutContainer{.direction = LayoutDirection::Row},
                   LayoutItem{.width = SizeRule::grow(), .minSize = {0.0F, -1.0F}}, ClipsChildren{});
  name_ = makeLabel(nameRow_, "", textSize);
  facts_ = makeLabel(preview_, "", textSize, ThemeColor::TextDim);
  facts_.ensure<TextVisual>().wrap = true;
  area_ = spawn(preview_,
                LayoutContainer{.direction = LayoutDirection::Column, .align = LayoutAlign::Center,
                                .justify = LayoutJustify::Center},
                LayoutItem{.width = SizeRule::grow(), .height = SizeRule::grow(), .minSize = {0.0F, 40.0F}},
                surface(ThemeColor::Surface, ThemeRadius::Control), ClipsChildren{});
  note_ = compose(makeLabel(area_, "", textSize, ThemeColor::TextDim),
                  LayoutItem{SizeRule::fit(), SizeRule::fit()});
  note_.ensure<TextVisual>().wrap = true;

  fontPane_ = spawn(preview_, LayoutContainer{.direction = LayoutDirection::Column, .gap = 4, .align = LayoutAlign::Stretch},
                    LayoutItem{.width = SizeRule::grow(), .height = SizeRule::grow(), .minSize = {0.0F, 40.0F}}, Hidden{});
  spawn(fontPane_, TextField{.textSize = textSize, .placeholder = "Type a sample text"})
      .observe<TextChanged>([this](flecs::entity field) {
        typed_ = field.get<TextField>().text;
        typedChanged_ = true;
        requestFrame(tree_.world());
      });
  lines_ = spawn(fontPane_,
                 LayoutContainer{.direction = LayoutDirection::Column, .padding = {10.0F, 8.0F, 10.0F, 8.0F}, .gap = 10,
                                 .align = LayoutAlign::Stretch},
                 LayoutItem{.width = SizeRule::grow(), .height = SizeRule::grow(), .minSize = {0.0F, 0.0F}},
                 ScrollContainer{}, surface(ThemeColor::Surface, ThemeRadius::Control));
  textPane_ = spawn(preview_,
                    LayoutContainer{.direction = LayoutDirection::Column, .padding = {10.0F, 8.0F, 10.0F, 8.0F},
                                    .align = LayoutAlign::Stretch},
                    LayoutItem{.width = SizeRule::grow(), .height = SizeRule::grow(), .minSize = {0.0F, 40.0F}},
                    ScrollContainer{}, surface(ThemeColor::Surface, ThemeRadius::Control), Hidden{});
  text_ = makeLabel(textPane_, "", textSize);
  text_.ensure<TextVisual>().wrap = true;
  clear();
}

// A right click selects the row under it and offers its path.
void AssetBrowser::connectMenu(flecs::entity scroll, float textSize) {
  scroll.set<ContextMenu>({.items = {{.label = "Copy path"}}, .textSize = textSize});
  tree_.observe<ContextRequested>([this, scroll](ContextRequested& request) {
    if (const flecs::entity row = treeRowAt(tree_, request.position); row.is_valid()) {
      if (const std::uint64_t key = row.get<TreeRow>().key; key != 0 && key <= paths_.size()) {
        state_.selected = paths_[key - 1];
        state_.changed = true;
        requestFrame(tree_.world());
      }
    }
    scroll.ensure<ContextMenu>().items.front().enabled = clipboard_ != nullptr && !state_.selected.empty();
    scroll.modified<ContextMenu>();
  });
  scroll.observe<MenuChosen>([this](MenuChosen&) {
    if (clipboard_ != nullptr && !state_.selected.empty()) {
      clipboard_->setClipboardText(state_.selected);
    }
  });
}

AssetBrowser::~AssetBrowser() {
  if (split_.is_alive()) {
    split_.destruct();
  }
}

fs::path AssetBrowser::fileOf(const std::string& path) const { return root_.value_or(fs::path{}) / pathOf(path); }

std::optional<AssetBrowser::Stamp> AssetBrowser::stampOf(const std::string& path) const {
  std::error_code error;
  const fs::path file = fileOf(path);
  if (!root_ || !fs::is_regular_file(file, error)) {
    return std::nullopt;
  }
  std::error_code gone;  // it can go in between
  Stamp stamp{.time = fs::last_write_time(file, gone), .size = fs::file_size(file, error)};
  std::error_code alone;
  if (const fs::path doubled = doubleScaleFile(file); assetKind(file) == AssetKind::Image && fs::is_regular_file(doubled, alone)) {
    stamp.doubleTime = fs::last_write_time(doubled, gone);
    stamp.doubleSize = fs::file_size(doubled, error);
  }
  return gone || error ? std::nullopt : std::optional{stamp};
}

std::uint64_t AssetBrowser::keyOf(const std::string& path) {
  const auto [at, added] = keys_.try_emplace(path, paths_.size() + 1);
  if (added) {
    paths_.push_back(path);
  }
  return at->second;
}

// A filter opens every folder that holds a match, until it is closed by hand.
bool AssetBrowser::expandedNow(const std::string& path) const {
  return state_.filter.empty() ? state_.expanded.contains(path) : !closed_.contains(path);
}

// The entries of `folder` ("": the root), folders first, and those of its expanded folders;
// with a filter the matches in all folders instead, and the folders that hold them.
bool AssetBrowser::list(const std::string& folder, int depth, std::vector<TreeItem>& items) {
  struct Entry {
    std::string name;
    std::string sortedBy;
    bool isFolder{false};
    bool isLink{false};
  };
  std::vector<Entry> entries;
  std::error_code error;
  const fs::path directory = folder.empty() && root_->empty() ? fs::path{"."} : fileOf(folder);
  const bool filtered = !state_.filter.empty();
  for (fs::directory_iterator at{directory, error}, end; !error && at != end; at.increment(error)) {
    if (filtered && ++searched_ > kMaxSearched) {
      break;
    }
    std::string name = pathText(at->path().filename());
    if (name.starts_with('.')) {
      continue;  // .DS_Store, .git...
    }
    std::error_code unknown;
    const bool isFolder = at->is_directory(unknown);
    entries.push_back({.name = name, .sortedBy = detail::lowerAscii(name), .isFolder = isFolder, .isLink = at->is_symlink(unknown)});
  }
  // name@2x.png beside name.png is the same image with twice the pixels: one row for both.
  std::set<std::string> doubles;
  for (const Entry& entry : entries) {
    if (!entry.isFolder && assetKind(pathOf(entry.name)) == AssetKind::Image) {
      doubles.insert(pathText(doubleScaleFile(pathOf(entry.name))));
    }
  }
  std::erase_if(entries, [&doubles](const Entry& entry) { return !entry.isFolder && doubles.contains(entry.name); });
  std::ranges::sort(entries, [](const Entry& a, const Entry& b) {
    return a.isFolder != b.isFolder ? a.isFolder : std::tie(a.sortedBy, a.name) < std::tie(b.sortedBy, b.name);
  });
  constexpr int kFolderIcon = static_cast<int>(AssetKind::Other) + 1;
  const std::size_t before = items.size();
  for (Entry& entry : entries) {
    const int icon = entry.isFolder ? kFolderIcon : static_cast<int>(assetKind(pathOf(entry.name)));
    const std::string path = folder.empty() ? entry.name : folder + "/" + entry.name;
    items.push_back({.key = keyOf(path), .label = std::move(entry.name), .depth = depth, .hasChildren = entry.isFolder,
                     .icon = icon});
    if (!filtered) {
      if (entry.isFolder && state_.expanded.contains(path)) {
        list(path, depth + 1, items);
      }
      continue;
    }
    // A linked folder can lead back to one around it: it is not searched.
    const bool holds = entry.isFolder && !entry.isLink && list(path, depth + 1, items);
    if (!holds && !containsText(path, state_.filter)) {
      items.pop_back();
    }
  }
  return items.size() > before;
}

void AssetBrowser::readFolders() {
  PLUM_ZONE_SCOPED_N("Inspector asset folders");
  std::error_code error;
  if (!state_.selected.empty() && !fs::exists(fileOf(state_.selected), error)) {
    state_.selected.clear();  // deleted or renamed
  }
  std::vector<TreeItem> items;
  searched_ = 0;
  const bool any = list({}, 0, items);
  if (filter_.get<TextField>().text != state_.filter) {  // cleared by a selection from code
    filter_.ensure<TextField>().text = state_.filter;
    filter_.modified<TextField>();
  }
  setText(found_, searched_ > kMaxSearched ? "Only the first " + std::to_string(kMaxSearched) + " files were searched"
                                           : "No file has this in its path");
  setShown(found_, !state_.filter.empty() && (!any || searched_ > kMaxSearched));
  std::vector<std::uint64_t> expanded;
  for (const TreeItem& item : items) {
    if (item.hasChildren && expandedNow(paths_[item.key - 1])) {
      expanded.push_back(item.key);
    }
  }
  std::optional<std::uint64_t> selected;
  if (!state_.selected.empty()) {
    selected = keyOf(state_.selected);
  }
  const TreeView& view = tree_.get<TreeView>();
  if (items != view.items || expanded != view.expanded || selected != view.selected) {
    TreeView& changed = tree_.ensure<TreeView>();
    changed.items = std::move(items);
    changed.expanded = std::move(expanded);
    changed.selected = selected;
    tree_.modified<TreeView>();
  }
}

void AssetBrowser::refresh(double seconds) {
  if (!isShown(split_)) {
    return;
  }
  if (!root_) {
    showNote("No asset folder: the application registers no image or font cache");
    return;
  }
  const bool look = state_.changed || !readAt_ || seconds < *readAt_ || seconds - *readAt_ >= kReadInterval;
  if (look) {
    state_.changed = false;
    readAt_ = seconds;
    readFolders();
  }
  const bool fontChanged = !samples_.empty() && samples_.front().get<TextVisual>().font.id() != loadedFont_;
  if (state_.selected != loaded_ || fontChanged || (look && !loaded_.empty() && stampOf(loaded_) != loadedStamp_)) {
    load();
  }
  if (typedChanged_) {
    typedChanged_ = false;
    showSample();
  }
}

// Back to the note alone. The preview's shares of the image or font go with its entities.
void AssetBrowser::clear() {
  if (detail::alive(image_)) {
    image_.destruct();
  }
  image_ = {};
  for (const flecs::entity sample : samples_) {
    sample.destruct();
  }
  samples_.clear();
  setShown(nameRow_, false);
  setShown(facts_, false);
  showNote("Select an image, a font or a text to see it here");
}

void AssetBrowser::showNote(const std::string& text) {
  setText(note_, text);
  setShown(note_, true);
  setShown(area_, true);
  setShown(fontPane_, false);
  setShown(textPane_, false);
}

void AssetBrowser::load() {
  PLUM_ZONE_SCOPED_N("Inspector asset preview");
  clear();
  loaded_ = state_.selected;
  loadedStamp_ = stampOf(loaded_);
  if (loaded_.empty()) {
    return;
  }
  setText(name_, loaded_);
  nameRow_.set<Tooltip>({.text = loaded_});
  setShown(nameRow_, true);
  if (!loadedStamp_) {
    return;  // a folder
  }
  setText(facts_, sizeText(loadedStamp_->size));
  setShown(facts_, true);
  switch (assetKind(pathOf(loaded_))) {
    case AssetKind::Image: loadImage(); break;
    case AssetKind::Font: loadFont(); break;
    case AssetKind::Sound: showNote("A sound file: it cannot be played here"); break;
    case AssetKind::Other: loadText(); break;
  }
}

void AssetBrowser::loadImage() {
  if (imageCache(area_.world()) == nullptr) {  // the application's (shareAssets)
    showNote("No preview: this program does not load images (registerImageAssets)");
    return;
  }
  image_ = spawn(area_, floatingAt({0.0F, 0.0F}), DrawOrder{.z = 1.0F}, ImageVisual{.path = loaded_});
  const ImageHandle handle = image_.get<ImageVisual>().image;
  if (!handle || handle.isMissing()) {
    image_.destruct();
    image_ = {};
    showNote("This file cannot be read as an image");
    return;
  }
  std::string facts = imageFacts(fileOf(loaded_), loadedStamp_->size);
  if (loadedStamp_->doubleSize > 0) {
    facts += "; @2x: " + imageFacts(doubleScaleFile(fileOf(loaded_)), loadedStamp_->doubleSize);
  }
  setText(facts_, facts);
  setShown(note_, false);
  fit();
}

void AssetBrowser::fit() {
  const LayoutRect* rect = area_.is_alive() ? area_.try_get<LayoutRect>() : nullptr;
  if (!image_.is_valid() || rect == nullptr || !isShown(area_)) {
    return;
  }
  const glm::vec2 full{image_.get<ImageVisual>().image.size()};
  const glm::vec2 room = glm::max(rect->size - (2.0F * kMargin), glm::vec2{1.0F});
  const glm::vec2 size = full * std::min({room.x / full.x, room.y / full.y, kMaxZoom});
  const glm::vec2 center = rect->size * 0.5F;
  if (image_.get<ImageVisual>().size == size && image_.get<Transform2D>().position == center) {
    return;
  }
  image_.ensure<ImageVisual>().size = size;
  image_.modified<ImageVisual>();
  image_.ensure<Transform2D>().position = center;
  image_.modified<Transform2D>();
  requestFrame(image_.world());  // placed by the next update
}

void AssetBrowser::loadFont() {
  const auto add = [this](float size) {
    const flecs::entity sample = makeLabel(lines_, "", size);  // stretched, wraps at the pane's width
    samples_.push_back(sample);
    return sample;
  };
  // The first line loads the font, the others share it.
  FontHandle font;
  for (const float size : kSampleSizes) {
    const flecs::entity sample = add(size);
    TextVisual& text = sample.ensure<TextVisual>();
    text.wrap = true;
    if (font) {
      text.font = font;
    } else {
      text.font = {};  // not the default font, should the path fail
      text.fontPath = loaded_;
    }
    sample.modified<TextVisual>();
    if (!font) {
      font = sample.get<TextVisual>().font;
      if (!font || font.font() == nullptr) {
        for (const flecs::entity made : samples_) {
          made.destruct();
        }
        samples_.clear();
        showNote("This file cannot be read as a font");
        return;
      }
    }
  }
  const auto found = std::ranges::find_if(kSamples, [&font](std::string_view text) { return covers(*font.font(), text); });
  loadedFont_ = font.id();
  sample_ = found != kSamples.end() ? std::string{*found} : firstCharacters(*font.font());
  setShown(area_, false);
  setShown(fontPane_, true);
  lines_.ensure<ScrollState>().offset = {};
  showSample();
}

void AssetBrowser::loadText() {
  const std::optional<TextStart> start = readTextStart(fileOf(loaded_));
  if (!start) {
    showNote("No preview for this kind of file");
    return;
  }
  if (start->text.empty()) {
    showNote("An empty file");
    return;
  }
  setText(text_, start->text);
  if (start->cut) {
    setText(facts_, sizeText(loadedStamp_->size) + ", its start:");
  }
  setShown(area_, false);
  setShown(textPane_, true);
  textPane_.ensure<ScrollState>().offset = {};
}

void AssetBrowser::showSample() {
  for (const flecs::entity sample : samples_) {
    setText(sample, typed_.empty() ? sample_ : typed_);
  }
}

void AssetBrowser::draw(IRenderer& renderer) const {
  if (!image_.is_valid() || !isShown(area_)) {
    return;
  }
  const LayoutRect* rect = area_.try_get<LayoutRect>();
  const WorldTransform2D* placed = area_.try_get<WorldTransform2D>();
  const WorldTransform2D* image = image_.try_get<WorldTransform2D>();
  if (rect == nullptr || placed == nullptr || image == nullptr) {
    return;
  }
  const glm::vec2 half = image_.get<ImageVisual>().size * 0.5F;
  EffectiveDrawOrder order = effectiveDrawOrder(area_);
  order.z += kBackdropZ;
  drawCheckers(renderer, themeOf(area_.world()), transformedBounds(image->matrix, -half, half),
               transformedBounds(placed->matrix, glm::vec2{0.0F}, rect->size), order);
}

}  // namespace plum::dev
