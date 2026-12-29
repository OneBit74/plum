// SPDX-License-Identifier: MIT-0
// The Picture window (Settings > Picture...): textures of the program's own as images, as a video
// player would have them. own_textures.cpp makes them; here they are images like any other. And a
// large picture from a file, which takes a moment to load while everything goes on.
#include "sandbox.hpp"

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <string>
#include <system_error>

#include "own_textures.hpp"
#include "plum/core/file.hpp"
#include "plum/core/state.hpp"
#include "plum/ecs/after_events.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/widgets.hpp"

namespace sandbox {

namespace {

struct OpenPicture {
  flecs::entity window;
};

// Where the film is, on the entity that shows it: how long it has played, without the pauses, and
// the number of the picture shown.
struct Playhead {
  double seconds{0.0};
  double picture{0.0};
};

constexpr double kPicturesPerSecond = 30.0;

// Writes a picture of 4000 x 3000 pixels: a TGA file, whose runs of one color keep it small on the
// disk; decoding it is as much work as for a photo.
bool writeLargePicture(const std::filesystem::path& file) {
  constexpr int kRun = 125;
  std::string bytes(18, '\0');
  bytes[2] = 10;  // true color in runs
  bytes[12] = static_cast<char>(4000 % 256), bytes[13] = 4000 / 256, bytes[14] = static_cast<char>(3000 % 256), bytes[15] = 3000 / 256;
  bytes[16] = 24;    // bits
  bytes[17] = 0x20;  // from the top
  for (int y = 0; y < 3000; ++y) {
    for (int run = 0; run < 4000 / kRun; ++run) {
      const bool light = (run + (y / kRun)) % 2 == 0;
      bytes += static_cast<char>(0x80 | (kRun - 1));
      bytes += static_cast<char>(light ? 235 : 90 + (y / 25));  // blue, green, red
      bytes += static_cast<char>(light ? 225 : 70);
      bytes += static_cast<char>(light ? 215 : 60 + (run * 5));
    }
  }
  std::ofstream out{file, std::ios::binary};
  out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  return out.good();
}

// A place for the large picture and the button that loads it: a bar moves until it is there.
void addLargePicture(flecs::entity window, flecs::entity buttons) {
  enum class Is : std::uint8_t { Away,
                                 Loading,
                                 Here };
  const State<Is> state{Is::Away};
  const flecs::entity place = spawn(window, LayoutItem{SizeRule::grow(), SizeRule::fixed(130)},
                                    LayoutContainer{.padding = glm::vec4{20}, .align = LayoutAlign::Center, .justify = LayoutJustify::Center},
                                    surface(ThemeColor::Field, ThemeRadius::Control), ClipsChildren{});
  bindShown(place, [state] { return state.get() != Is::Away; });
  bindShown(spawn(place, ProgressBar{.indeterminate = true}), [state] { return state.get() == Is::Loading; });
  const flecs::entity picture = spawn(place, ImageVisual{.size = {144, 108}}, Anchor{"PictureLarge"});
  const flecs::entity load = makeButton(buttons, "Load a large one").set<Anchor>({"PictureLoad"});
  bindText(load, [state] { return std::string{state.get() == Is::Loading ? "Loading\u2026" : "Load a large one"}; });
  load.observe<Click>([state, picture](Click&) {
    if (state.peek() == Is::Loading) {
      return;
    }
    // A new name each time: a picture that is shown already would not be loaded again.
    static int number = 0;
    const std::filesystem::path file = std::filesystem::temp_directory_path() / ("plum-sandbox-" + std::to_string(std::random_device{}()) + "-" + std::to_string(++number) + ".tga");
    if (!writeLargePicture(file)) {
      report("large picture cannot be written");
      return;
    }
    picture.set<ImageVisual>({.path = pathText(file), .size = {144, 108}});
    const glm::uvec2 size = picture.get<ImageVisual>().image.size();  // known already
    report("large picture %ux%u loading", size.x, size.y);
    state.set(Is::Loading);
    picture.set<Animated>({.update = [state, written = std::make_shared<const std::filesystem::path>(file)](flecs::entity self, const AnimationTime&) {
      const ImageHandle& image = self.get<ImageVisual>().image;
      if (state.peek() != Is::Loading || image.isLoading()) {
        return;
      }
      state.set(Is::Here);
      self.ensure<Animated>().paused = true;
      std::error_code ignored;
      std::filesystem::remove(*written, ignored);
      report("large picture %s", image.isMissing() ? "missing" : "loaded");
    }});
  });
}

void makePictureWindow(flecs::entity root, IOwnTextures* textures) {
  const flecs::entity window = makeWindow(root, {.position = {440.0F, 160.0F}, .width = SizeRule::fixed(344.0F), .layer = 3, .title = "Picture"});
  makeLabel(window, "Textures the program fills and draws itself.", 13.0F, ThemeColor::TextDim);
  const State<bool> playing{textures != nullptr};
  if (textures == nullptr) {
    makeLabel(window, "There is no GPU to make them with.");
  } else {
    textures->showAt(0.0);
    const flecs::entity film = spawn(window, LayoutItem{SizeRule::grow(), SizeRule::fixed(180)},
                                     ImageVisual{.image = textures->film(), .cornerRadii = CornerRadii{10}}, Playhead{}, Anchor{"PictureFilm"});
    const flecs::entity stage = spawn(window, LayoutItem{SizeRule::grow(), SizeRule::fixed(130)},
                                      surface(ThemeColor::Field, ThemeRadius::Control), ClipsChildren{});
    // The same film again, turned; and what the GPU draws into a frame buffer.
    spawn(stage, Transform2D{.position = {92, 65}, .rotation = -0.2F}, ImageVisual{.image = textures->film(), .size = {150, 84}});
    spawn(stage, Transform2D{.position = {240, 65}}, ImageVisual{.image = textures->drawn(), .size = {100, 100}, .cornerRadii = CornerRadii{50}});
    // New pixels 30 times a second, however often the window is drawn. Paused it asks for no frames.
    film.set<Animated>({.update = [textures](flecs::entity self, const AnimationTime& time) {
      Playhead& head = self.ensure<Playhead>();
      head.seconds += static_cast<double>(time.delta);
      if (const double picture = std::floor(head.seconds * kPicturesPerSecond); picture != head.picture) {
        head.picture = picture;
        textures->showAt(picture / kPicturesPerSecond);
      }
    }});
    bindWith<Animated>(film, [playing](Animated& animated) { animated.paused = !playing.get(); });
  }
  const flecs::entity buttons =
      spawn(window, LayoutContainer{.direction = LayoutDirection::Row, .gap = 6, .justify = LayoutJustify::End});
  if (textures != nullptr) {
    const flecs::entity play = makeButton(buttons, "Pause");
    play.set<Anchor>({"PicturePlay"}).observe<Click>([playing](Click&) {
      playing.set(!playing.get());
      report("picture %s", playing.get() ? "plays" : "paused");
    });
    bindText(play, [playing] { return std::string{playing.get() ? "Pause" : "Play"}; });
  }
  addLargePicture(window, buttons);
  makeButton(buttons, "Close").set<Anchor>({"PictureClose"}).observe<Click>([window](Click&) {
    report("picture window closed");
    afterEvents(window.world(), [window] { window.destruct(); });
  });
  root.world().set<OpenPicture>({.window = window});
  remembered(window, "picture");
  logAnchorsWhenLaidOut(window);
}

}  // namespace

void describePicture(const flecs::world& world) {
  // Computed: the Inspector shows the values as they change, but the film sets them.
  reflect<Playhead>(world, ComponentRole::Computed).member(&Playhead::seconds, "seconds").member(&Playhead::picture, "picture");
}

void openPicture(flecs::entity root, IOwnTextures* textures) {
  if (const OpenPicture* open = root.world().try_get<OpenPicture>(); open != nullptr && open->window.is_alive()) {
    return;
  }
  report("picture window opened");
  makePictureWindow(root, textures);
}

}  // namespace sandbox
