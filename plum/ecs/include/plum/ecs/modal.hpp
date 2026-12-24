// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>

#include <flecs.h>

namespace plum {

/// A window that asks for a decision: while it is shown (not Hidden), everything drawn
/// below it takes no pointer or keyboard input. Hover, presses, clicks, the wheel and drop
/// targets behind it are blocked; Tab cycles through the focusables inside it, focus moves
/// into it when it opens, and keys bubble up to the modal but not past it (global shortcuts
/// on the root do not fire). Popups it opens (a dropdown's list) are drawn in front of it
/// and keep working.
///
/// Adding it brings a StackingContext (a new one opens in front of every window), and each
/// frame updateModals() moves the modal onto the highest layer any entity draws on, so it
/// is drawn and picked in front of everything.
///
/// Closing is the application's decision: it removes the modal (destruct it, or add
/// Hidden) from its own buttons. Escape and presses outside close nothing by default; with
/// the flags below they emit CloseRequested on the modal, whose observer does the closing.
/// When it closes, focus goes back to what was focused when it opened (FocusManager), if
/// that is still there and nothing else took focus.
struct Modal {
  bool closeOnEscape{false};        // an Escape nothing inside handled emits CloseRequested
  bool closeOnOutsideClick{false};  // a press outside the modal emits CloseRequested
  /// Dims everything behind it: a black layer of this opacity over the whole window, just
  /// below the modal (0: none; 0.3 to 0.5 is usual). Not picked: presses on it are presses
  /// outside the modal.
  float dim{0.0F};
};

/// WindowButton: the close button of a NativeWindow's OS window.
enum class CloseReason : std::uint8_t { Escape, OutsideClick, WindowButton };

/// Event on a Modal (see its flags) or a NativeWindow (its close button): the user asked to
/// leave it. Observe it to close it, or ignore it to keep it open.
struct CloseRequested {
  CloseReason reason{CloseReason::Escape};
};

/// Registers Modal (which brings a StackingContext) and CloseRequested.
/// registerInteractionComponents() calls it.
void registerModalComponents(const flecs::world& world);

/// The modal in front under `root` (or `root` itself): the visible Modal drawn last.
/// Invalid when there is none.
[[nodiscard]] flecs::entity activeModal(flecs::entity root);

/// Whether a modal keeps input from `entity`: `entity` is drawn below `modal` (an
/// invalid modal blocks nothing).
[[nodiscard]] bool blockedByModal(flecs::entity entity, flecs::entity modal);

/// Moves every visible modal onto the highest layer used by any DrawOrder in the world,
/// so it is drawn in front. Once per frame before picking (UiSystem::update does it).
void updateModals(const flecs::world& world);

}  // namespace plum
