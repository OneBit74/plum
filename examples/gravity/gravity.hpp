// SPDX-License-Identifier: MIT-0
// Windows that fall, stack and tip over: PLUM's windows are entities, so a program can give them
// components of its own, and flecs systems that work on those and the engine's together.
// physics.cpp has the systems, windows.cpp the windows, dial.hpp a control for the gravity, main.cpp
// the program.
#pragma once

#include <array>
#include <map>

#include <flecs.h>
#include <glm/glm.hpp>

namespace gravity {

/// Makes a laid-out entity solid: it falls and collides. Its place is its Transform2D, its shape
/// its LayoutRect; the rest is here. Lengths are logical pixels, angles radians.
struct Body {
  glm::vec2 velocity{0.0F};  // of the center of mass, per second
  float spin{0.0F};          // per second, clockwise

  // Written by the systems, from the size and the Weights inside:
  float mass{0.0F};
  float inertia{0.0F};      // about the center of mass
  glm::vec2 center{0.0F};  // the center of mass, in the entity's coordinates
};

/// Makes any entity inside a Body heavy: a label, an image, a slider's knob. A window without any
/// weighs 1 for each 10000 square pixels.
struct Weight {
  float mass{1.0F};
};

/// While the pointer holds a Body: which point of it (in its coordinates), and where that is to be.
struct Grabbed {
  glm::vec2 point{0.0F};
  glm::vec2 target{0.0F};
};

/// Tag for a child of a Body: it is moved to the center of mass.
struct MarksCenter {};

/// World singleton.
struct Physics {
  glm::vec2 gravity{0.0F, 2000.0F};  // pixels per second squared, y down
  glm::vec2 room{0.0F};  // the window's size: its edges are solid
  double seconds{0.0};   // when it was simulated last
  float still{0.0F};     // for how long nothing has moved
  /// What each touching corner bore in the last step (along the contact's normal and across it),
  /// by the two bodies and the corner's number.
  std::map<std::array<flecs::entity_t, 3>, glm::vec2> impulses;
};

/// Registers the components and systems. Call it once, after making the UiSystem.
void registerPhysics(flecs::world& world);

/// Moves the bodies on to `seconds`, and asks for the next frame unless all of them rest. Call it
/// before UiSystem::update().
void simulate(const flecs::world& world, glm::vec2 room, double seconds);

/// The windows the program starts with, and one more.
void buildWindows(flecs::entity root);
flecs::entity dropCrate(flecs::entity root, int number, glm::vec2 position);

}  // namespace gravity
