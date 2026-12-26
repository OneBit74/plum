// SPDX-License-Identifier: MIT-0
// Rigid bodies in two dimensions, as four steps of flecs systems: weigh, fall, collide, move.
// Contacts are solved with impulses (Erin Catto's "Box2D Lite" is where to read about the method).
#include "gravity.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <vector>

#include "plum/ecs/components.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/render/affine2d.hpp"

namespace gravity {

namespace {

using namespace plum;

constexpr float kStep = 1.0F / 240;      // seconds; small steps keep a stack stiff
constexpr int kIterations = 15;          // over all contacts, in each step
constexpr float kFriction = 0.5F;
constexpr float kOverlap = 0.5F;         // pixels that touching bodies may overlap, so they stay in touch
constexpr float kPushApart = 48.0F;      // the share of a deeper overlap that is undone per second
constexpr float kStillSpeed = 3.0F;      // pixels per second; what is slower stays where it is
constexpr float kStillSeconds = 0.5F;    // nothing moved for so long: no more frames
constexpr float kGrabSpeed = 25.0F;      // the share of the way to the pointer covered per second
constexpr float kGrabStrength = 20000;   // the acceleration the pointer can give, pixels per second squared

float cross(glm::vec2 a, glm::vec2 b) { return a.x * b.y - a.y * b.x; }
// How a point at `r` from the center moves when the body turns.
glm::vec2 turned(glm::vec2 r) { return {-r.y, r.x}; }

// From the entity's coordinates to the room's.
glm::mat3 placeOf(const Transform2D& transform) { return affine2D(transform.position, transform.rotation); }

std::array<glm::vec2, 4> cornersOf(const Transform2D& transform, glm::vec2 size) {
  const glm::mat3 place = placeOf(transform);
  return {transformPoint(place, {0, 0}), transformPoint(place, {size.x, 0}), transformPoint(place, size), transformPoint(place, {0, size.y})};
}

// Whether a body still falls into the room from above. Not one that only hit the ceiling hard.
bool isAbove(const std::array<glm::vec2, 4>& corners) {
  return std::ranges::any_of(corners, [](glm::vec2 corner) { return corner.y < -20; });
}

// ---- Weigh ---------------------------------------------------------------------------

// Adds `mass` at the point `at`.
void addMass(Body& body, float mass, glm::vec2 at) {
  const glm::vec2 offset = at - body.center;
  const float total = body.mass + mass;
  body.inertia += body.mass * mass / total * glm::dot(offset, offset);
  body.center += offset * (mass / total);
  body.mass = total;
}

void weighWindow(Body& body, const LayoutRect& rect) {
  body.mass = rect.size.x * rect.size.y / 10000;
  body.inertia = body.mass * glm::dot(rect.size, rect.size) / 12;
  body.center = rect.size * 0.5F;
}

void weighPart(flecs::entity part, const Weight& weight, const WorldTransform2D& transform) {
  flecs::entity window = part.parent();
  while (window.id() != 0 && !window.has<Body>()) {
    window = window.parent();
  }
  const std::optional<VisualArea> area = visualArea(part);
  if (window.id() == 0 || !area || !window.has<LayoutRect>()) {
    return;
  }
  const glm::mat3 toWindow = glm::inverse(window.get<WorldTransform2D>().matrix) * transform.matrix;
  addMass(window.get_mut<Body>(), weight.mass, transformPoint(toWindow, area->center));
}

// ---- Collide -------------------------------------------------------------------------

struct Solid {
  flecs::entity_t id;
  Body* body;
  glm::vec2 center;                  // of mass, in the room
  std::array<glm::vec2, 4> corners;  // in the room, clockwise
};

struct Contact {
  Solid* a;
  Solid* b;
  glm::vec2 at;
  glm::vec2 normal;   // from a to b
  float depth;
  std::array<flecs::entity_t, 3> id;
  float push{0.0F};  // the impulses so far, along the normal and across it
  float rub{0.0F};
};

struct Grab {
  Solid* solid;
  glm::vec2 at;
  glm::vec2 target;
  glm::vec2 pull{0.0F};  // the impulse so far
};

glm::vec2 velocityAt(const Solid& solid, glm::vec2 at) {
  return solid.body->velocity + solid.body->spin * turned(at - solid.center);
}

void applyImpulse(Solid& solid, glm::vec2 impulse, glm::vec2 at) {
  solid.body->velocity += impulse / solid.body->mass;
  solid.body->spin += cross(at - solid.center, impulse) / solid.body->inertia;
}

// From where to where the solid reaches along `axis`.
struct Extent {
  float min{std::numeric_limits<float>::max()};
  float max{std::numeric_limits<float>::lowest()};
};
Extent extentOf(const Solid& solid, glm::vec2 axis) {
  Extent extent;
  for (const glm::vec2 corner : solid.corners) {
    extent.min = std::min(extent.min, glm::dot(corner, axis));
    extent.max = std::max(extent.max, glm::dot(corner, axis));
  }
  return extent;
}

std::array<glm::vec2, 2> axesOf(const Solid& solid) {
  return {glm::normalize(solid.corners[1] - solid.corners[0]), glm::normalize(solid.corners[2] - solid.corners[1])};
}

bool contains(const Solid& solid, glm::vec2 point) {
  return std::ranges::all_of(axesOf(solid), [&](glm::vec2 axis) {
    const Extent extent = extentOf(solid, axis);
    const float at = glm::dot(point, axis);
    return at >= extent.min - kOverlap && at <= extent.max + kOverlap;
  });
}

// Two boxes overlap unless they are apart along a side of one of them. The side with the least
// overlap is where they touch, at the corners that are inside the other box.
void findContacts(Solid& a, Solid& b, std::vector<Contact>& contacts) {
  float least = std::numeric_limits<float>::max();
  glm::vec2 normal{0.0F};
  for (const Solid* solid : {&a, &b}) {
    for (const glm::vec2 axis : axesOf(*solid)) {
      const Extent ofA = extentOf(a, axis);
      const Extent ofB = extentOf(b, axis);
      const float forward = ofA.max - ofB.min;
      const float backward = ofB.max - ofA.min;
      if (forward <= 0 || backward <= 0) {
        return;
      }
      if (std::min(forward, backward) < least) {
        least = std::min(forward, backward);
        normal = forward < backward ? axis : -axis;
      }
    }
  }
  const float endOfA = extentOf(a, normal).max;
  const float startOfB = extentOf(b, normal).min;
  for (std::size_t i = 0; i < 8; ++i) {
    const bool ofA = i < 4;
    const glm::vec2 corner = ofA ? a.corners[i] : b.corners[i - 4];
    const float along = glm::dot(corner, normal);
    const float depth = ofA ? along - startOfB : endOfA - along;
    if (depth > 0 && contains(ofA ? b : a, corner)) {
      contacts.push_back({.a = &a, .b = &b, .at = corner, .normal = normal, .depth = depth, .id = {a.id, b.id, i}});
    }
  }
}

// The impulse along `direction` after which the bodies part there with `speed`.
float impulseFor(const Contact& contact, glm::vec2 direction, float speed) {
  float yielding = 0;
  for (const Solid* solid : {contact.a, contact.b}) {
    const float lever = cross(contact.at - solid->center, direction);
    yielding += 1 / solid->body->mass + lever * lever / solid->body->inertia;
  }
  const glm::vec2 parting = velocityAt(*contact.b, contact.at) - velocityAt(*contact.a, contact.at);
  return (speed - glm::dot(parting, direction)) / yielding;
}

// Changes the total impulse along `direction` to `wanted`.
void changeImpulse(const Contact& contact, glm::vec2 direction, float& total, float wanted) {
  const glm::vec2 impulse = (wanted - total) * direction;
  total = wanted;
  applyImpulse(*contact.a, -impulse, contact.at);
  applyImpulse(*contact.b, impulse, contact.at);
}

void solve(Contact& contact) {
  const glm::vec2 across = turned(contact.normal);
  const float grip = kFriction * contact.push;
  changeImpulse(contact, across, contact.rub, std::clamp(contact.rub + impulseFor(contact, across, 0), -grip, grip));
  const float apart = std::min(kPushApart * std::max(contact.depth - kOverlap, 0.0F), 200.0F);
  // Bodies push each other, but never pull.
  changeImpulse(contact, contact.normal, contact.push,
                std::max(contact.push + impulseFor(contact, contact.normal, apart), 0.0F));
}

// The held point is pinned to the pointer and the rest hangs from it: pulling anywhere but at the
// center of mass turns the body.
void solve(Grab& grab) {
  const Body& body = *grab.solid->body;
  const glm::vec2 r = grab.at - grab.solid->center;
  const glm::mat2 yielding{1 / body.mass + r.y * r.y / body.inertia, -r.x * r.y / body.inertia,
                           -r.x * r.y / body.inertia, 1 / body.mass + r.x * r.x / body.inertia};
  const glm::vec2 wanted = (grab.target - grab.at) * kGrabSpeed;
  glm::vec2 pull = grab.pull + glm::inverse(yielding) * (wanted - velocityAt(*grab.solid, grab.at));
  pull *= std::min(1.0F, body.mass * kGrabStrength * kStep / std::max(glm::length(pull), 1e-6F));
  applyImpulse(*grab.solid, pull - grab.pull, grab.at);
  grab.pull = pull;
}

void collide(flecs::iter& it) {
  Physics& physics = it.world().get_mut<Physics>();
  const glm::vec2 room = physics.room;
  // The floor, the sides and the ceiling: bodies too heavy to move. The sides go on far above the
  // ceiling, which lets in what comes from there.
  constexpr float kInfinite = std::numeric_limits<float>::infinity();
  constexpr float kThick = 1000;
  constexpr float kHigh = -5000;
  constexpr std::size_t kCeiling = 3;
  constexpr std::size_t kWalls = 4;
  Body wall{.mass = kInfinite, .inertia = kInfinite};
  const auto box = [&wall](flecs::entity_t id, glm::vec2 min, glm::vec2 max) {
    return Solid{.id = id, .body = &wall, .center = {}, .corners = {min, {max.x, min.y}, max, {min.x, max.y}}};
  };
  std::vector<Solid> solids{box(0, {-kThick, room.y}, room + kThick),
                            box(1, {-kThick, kHigh}, {0, room.y}),
                            box(2, {room.x, kHigh}, {room.x + kThick, room.y}),
                            box(kCeiling, {-kThick, -kThick}, {room.x + kThick, 0})};
  struct Held {
    std::size_t solid;
    glm::vec2 at;
    glm::vec2 target;
  };
  std::vector<Held> held;
  while (it.next()) {
    const auto bodies = it.field<Body>(0);
    const auto transforms = it.field<const Transform2D>(1);
    const auto rects = it.field<const LayoutRect>(2);
    for (const auto i : it) {
      const glm::mat3 place = placeOf(transforms[i]);
      if (it.is_set(3)) {
        const Grabbed& grabbed = it.field<const Grabbed>(3)[i];
        held.push_back({solids.size(), transformPoint(place, grabbed.point), glm::clamp(grabbed.target, glm::vec2{0}, room)});
      }
      solids.push_back({.id = it.entity(i).id(),
                        .body = &bodies[i],
                        .center = transformPoint(place, bodies[i].center),
                        .corners = cornersOf(transforms[i], rects[i].size)});
    }
  }

  std::vector<Contact> contacts;
  for (std::size_t b = kWalls; b < solids.size(); ++b) {
    for (std::size_t a = 0; a < b; ++a) {
      if (a != kCeiling || !isAbove(solids[b].corners)) {
        findContacts(solids[a], solids[b], contacts);
      }
    }
  }
  std::vector<Grab> grabs;
  for (const auto& [solid, at, target] : held) {
    grabs.push_back({.solid = &solids[solid], .at = at, .target = target});
  }
  // Solving one contact disturbs the others; going over them again and again settles all. Starting
  // with what they bore in the last step, bodies that rest need next to nothing of it.
  for (Contact& contact : contacts) {
    if (const auto last = physics.impulses.find(contact.id); last != physics.impulses.end()) {
      changeImpulse(contact, contact.normal, contact.push, last->second.x);
      changeImpulse(contact, turned(contact.normal), contact.rub, last->second.y);
    }
  }
  for (int i = 0; i < kIterations; ++i) {
    for (Grab& grab : grabs) {
      solve(grab);
    }
    for (Contact& contact : contacts) {
      solve(contact);
    }
  }
  physics.impulses.clear();
  for (const Contact& contact : contacts) {
    physics.impulses[contact.id] = {contact.push, contact.rub};
  }
}

// ---- Fall and move -------------------------------------------------------------------

void fall(flecs::iter& it, std::size_t, Body& body, const Transform2D& transform, const LayoutRect& rect, const Grabbed* grabbed) {
  const float time = it.delta_time();
  // What is above the room falls into it, wherever the gravity points.
  const bool above = isAbove(cornersOf(transform, rect.size));
  body.velocity += (above ? Physics{}.gravity : it.world().get<Physics>().gravity) * time;
  const float air = grabbed != nullptr ? 3.0F : 0.5F;  // so that one that is held does not swing for long
  body.velocity *= 1 - air * time;
  body.spin *= 1 - air * time;
}

// A body slower than kStillSpeed is not moved: its Transform2D stays exactly the same, and so does
// everything it draws, which is how partial redraws know that there is nothing to draw again.
// It keeps its speed, so one that begins to tip gets faster in each step until it does move.
void move(flecs::iter& it, std::size_t, Body& body, Transform2D& transform, const LayoutRect& rect) {
  const float speed = glm::length(body.velocity) + std::abs(body.spin) * glm::length(rect.size) * 0.5F;
  if (speed < kStillSpeed) {
    return;
  }
  // It turns around its center of mass; a Transform2D turns around the top left corner.
  const glm::vec2 center = transformPoint(placeOf(transform), body.center) + body.velocity * it.delta_time();
  transform.rotation += body.spin * it.delta_time();
  transform.position = center - transformPoint(affine2D({}, transform.rotation), body.center);
  it.world().get_mut<Physics>().still = 0;
}

}  // namespace

void registerPhysics(flecs::world& world) {
  world.set<Physics>({});
  // They run in this order in world.progress(). The engine has no systems there: all are ours.
  world.system<Body, const LayoutRect>("Weigh windows").each(weighWindow);
  world.system<const Weight, const WorldTransform2D>("Weigh parts").each(weighPart);
  world.system<Body, const Transform2D, const LayoutRect, const Grabbed*>("Fall").each(fall);
  world.system<Body, const Transform2D, const LayoutRect, const Grabbed*>("Collide").run(collide);
  world.system<Body, Transform2D, const LayoutRect>("Move").each(move);
  world.system<const Body, Transform2D>("Mark centers")
      .term_at(0)
      .parent()
      .with<MarksCenter>()
      .each([](const Body& body, Transform2D& mark) { mark.position = body.center; });

  // Whatever gets a Body can be taken by the pointer: these come with it, and tell where it is held.
  world.component<Body>().add(flecs::With, world.component<Interactive>()).add(flecs::With, world.component<TracksPointer>());
  world.observer().with(flecs::Any).event<PointerHeld>().each([](flecs::iter& it, std::size_t i) {
    const flecs::entity window = it.entity(i);
    const PointerHeld& held = *it.param<PointerHeld>();
    if (held.released) {
      window.remove<Grabbed>();
    } else if (window.has<Body>()) {
      const Grabbed* grabbed = window.try_get<Grabbed>();
      window.set<Grabbed>({.point = grabbed != nullptr ? grabbed->point : held.local, .target = held.position});
    }
  });
}

void simulate(const flecs::world& world, glm::vec2 room, double seconds) {
  Physics& physics = world.get_mut<Physics>();
  if (physics.still > kStillSeconds) {
    physics.still = 0;  // nothing moved and no frame was asked for, so this one has a reason: look again
  }
  physics.room = room;
  // At most 1/30 s at once: after a rest the clock is far ahead.
  physics.seconds = std::max(physics.seconds, seconds - 1.0 / 30);
  for (; physics.seconds + kStep <= seconds; physics.seconds += kStep) {
    physics.still += kStep;
    world.progress(kStep);
  }
  if (physics.still <= kStillSeconds) {
    requestFrame(world);
  }
}

}  // namespace gravity
