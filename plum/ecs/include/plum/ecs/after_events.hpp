// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <functional>
#include <vector>

#include <flecs.h>

namespace plum {

/// Runs `action` once the frame's events have been delivered (UiSystem::update runs the
/// queue at its end), outside every event handler.
///
/// Use it in event handlers (observers of Click, KeyInput, Toggled, CloseRequested, ...)
/// for anything that creates handlers or deletes entities:
///
///     button.observe<Click>([root](Click&) {
///       afterEvents(root.world(), [root] { openDialog(root); });  // builds buttons with handlers
///     });
///     ok.observe<Click>([dialog](Click&) {
///       afterEvents(dialog.world(), [dialog] { dialog.destruct(); });  // deletes the clicked button's window
///     });
///
/// Why: flecs (4.2) delivers an event while it walks its own lists of observers and the
/// emitting entity's storage. Creating an observer for the same event (e.g. a dialog's
/// buttons, built from a button's Click) or deleting an ancestor of the entity the event
/// is delivered on (e.g. closing a window from its own button) changes those lists in the
/// middle of the walk and crashes. Changing components, adding tags (Hidden) and deleting
/// through the handler's own `self` parameter are fine.
///
/// Actions run in order; actions queued by actions run in the same call. An action may use the
/// handler's `self`, but changes through it are applied at the end of the action only: to
/// delete something and go on without it, capture the entity from outside the handler.
void afterEvents(const flecs::world& world, std::function<void()> action);

/// Runs the queued actions (and those they queue). UiSystem::update calls it last; call it
/// yourself after the event-delivering steps when you run the frame by hand.
void runAfterEvents(const flecs::world& world);

/// The queue (a world singleton, registered by registerInteractionComponents()).
struct AfterEventsQueue {
  std::vector<std::function<void()>> actions;
};

}  // namespace plum
