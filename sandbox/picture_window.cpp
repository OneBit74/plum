// SPDX-License-Identifier: MIT-0
// The Picture window (Settings > Picture...): textures of the program's own as images, as a video
// player would have them. own_textures.cpp makes them; here they are images like any other.
#include "sandbox.hpp"

#include <cmath>
#include <string>

#include "own_textures.hpp"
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
