// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/accessibility/accessibility.hpp"

// The steps of a UI frame, and what registers the engine's components: UiSystem does all of it.
// For tests, benchmarks and programs that run a frame by hand (guide, "What a frame does").
//
// No compatibility promise: these functions, their order and what they need change with the
// engine, also in versions that keep everything else.

namespace plum {

class IClipboard;
class IRenderer;
class PointerInteraction;
class SettingsStore;
struct PointerState;

// --- Steps, about in the order UiSystem::update runs them ---

/// Runs the posted functions (and those they post meanwhile, in the next call). UiSystem::update
/// calls it first.
void runPosted(const flecs::world& world);
/// Runs every Animated callback once, in no particular order, then advances the field
/// animations (animate()). Call once per frame before layout and updateWorldTransforms(),
/// so the changes show in the same frame. `seconds` is a monotonic time; with
/// Application::seconds() it stops while the application is paused, so animations continue
/// where they were instead of jumping ahead.
void updateAnimations(const flecs::world& world, double seconds);
/// Catches the changes code made to followed fields (Transition, Spring) since
/// updateAnimations, so they start moving from the value shown instead of jumping for one
/// frame. UiSystem::update calls it after the frame's event handlers and bindings. Returns
/// whether it caught one (and put the shown value back).
bool updateAnimationTargets(const flecs::world& world);
/// Runs every binding that has something to do: fields follow changed States, States
/// follow changed fields, computed bindings whose States changed run again; repeated
/// while bindings change States (at most 8 rounds). Returns whether any binding ran or
/// wrote. UiSystem::update calls it; call it yourself when you run the frame by hand.
bool updateBindings(const flecs::world& world);
/// Runs the behaviors of entities that got (other) Behaviors, and checks the instances again
/// after a template change (see above); UiSystem::update calls it. Returns whether any was
/// run or detached. Not from event handlers.
bool updateBehaviors(const flecs::world& world);
/// Brings the instances of the templates marked changed up to date (see above); UiSystem::update
/// calls it. Returns whether any instance or template changed. Not from event handlers.
bool syncTemplates(const flecs::world& world);
/// Applies the saved state of Persist entities not restored yet. `mainRoot` and
/// `mainViewport`: the main window's root and size (restored positions stay inside it).
void restorePersisted(const flecs::world& world, const SettingsStore& store, flecs::entity mainRoot, glm::vec2 mainViewport);
/// Applies the pending scroll offsets whose content is now large enough, or whose wait
/// (kScrollWaitSeconds from `seconds` of the update that first saw them) is over; returns
/// whether any was applied (their containers need layout again).
bool applyPendingScrolls(const flecs::world& world, double seconds);
/// Writes the view state of every restored Persist entity into `store`.
void savePersisted(const flecs::world& world, SettingsStore& store);
/// Moves every visible modal onto the highest layer used by any DrawOrder in the world,
/// so it is drawn in front. Once per frame before picking (UiSystem::update does it).
void updateModals(const flecs::world& world);
/// Lays out the tree under `root`, which must have a LayoutContainer. The root's size
/// comes from its LayoutItem if it has one (Grow fills `available`), otherwise it is
/// `available`. Writes Transform2D::position (rounded to whole physical pixels, using the
/// renderer's content scale; rotation and scale are kept) and LayoutRect for every item, and LayoutRect for the root. Text is measured
/// with the fonts known to `renderer`. Always lays out everything. Call before updateWorldTransforms().
void updateLayout(flecs::entity root, glm::vec2 available, const IRenderer& renderer);
/// Compares what each laid-out entity's last layout read with its components now, and
/// marks the roots of the ones that changed. Once per frame, before
/// updateLayoutIfChanged() (UiSystem::update does both).
void detectLayoutChanges(const flecs::world& world);
/// Lays `root` out when it is new, marked dirty, or `available` or the display scale
/// changed (reusing the results of unchanged subtrees); otherwise keeps the last result. Returns whether it laid out.
bool updateLayoutIfChanged(flecs::entity root, glm::vec2 available, const IRenderer& renderer);
/// `renderer` measures and lays out text (dropdown popups).
void updateWidgets(const flecs::world& world, const IRenderer& renderer);
/// Finds what layout moved or resized in containers with a LayoutTransition and moves what is on its way on.
/// Once a frame and after every further layout: after updateLayoutIfChanged() (moves of
/// updateLayout() are not seen) and before updateWorldTransforms().
void updateLayoutTransitions(const flecs::world& world, const IRenderer& renderer);
/// Computes WorldTransform2D for `root` and every entity below it. Entities without a
/// Transform2D pass their parent's transform through unchanged; children on their way to a new
/// place (LayoutTransition) are where they are seen.
void updateWorldTransforms(flecs::entity root);
/// Same for the subtree of `entity`, whose parent's world transform is `parentWorld`
/// (e.g. after moving one entity, without recomputing the whole scene).
void updateWorldTransforms(flecs::entity entity, const glm::mat3& parentWorld);
/// Rebuilds the PathVisual of every PathThrough entity whose points moved (see
/// PathThrough). Call after the frame's last updateWorldTransforms() and
/// updateSnapAttachments(); UiSystem::update does, after its last snap attachments.
void updatePathsThrough(const flecs::world& world);
/// Submits the visuals of `root`'s subtree depth-first (per entity: box, image, text): parents before children, siblings
/// in creation order, so with equal DrawOrder later entities draw on top of earlier ones of
/// the same kind (kinds sort before scene order: boxes and strokes, text, path fills,
/// images; see DrawOrder). Skips Hidden
/// subtrees. Uses the WorldTransform2D values from the last updateWorldTransforms().
void submitDrawables(flecs::entity root, IRenderer& renderer);
/// updateWorldTransforms() followed by submitDrawables().
void renderScene(flecs::entity root, IRenderer& renderer);
/// Puts every item with (SnappedTo, point) where its anchor is on its point, keeping its
/// rotation and scale, and updates the moved items' WorldTransform2D. Skips items being
/// dragged and items laid out by a LayoutContainer (make snapped items Floating). Call after
/// updateWorldTransforms(); UiSystem::update does, after layout and again after the events.
void updateSnapAttachments(const flecs::world& world);
/// Per frame, after FocusManager::update(): wraps the text, places the caret and selection
/// from the mouse, blinks the caret and scrolls to keep it in view. With `root` (several
/// windows: the pointer is one window's), only the fields under it.
void updateTextFields(const flecs::world& world, const PointerInteraction& interaction,
                      const PointerState& pointer, double seconds, const IRenderer& renderer,
                      flecs::entity root = {});
/// Runs the queued actions (and those they queue). UiSystem::update calls it last; call it
/// yourself after the event-delivering steps when you run the frame by hand.
void runAfterEvents(const flecs::world& world);
/// The soonest requested frame since the last call, and forgets the requests.
/// UiSystem::nextFrameIn() calls it.
[[nodiscard]] float takeFrameDemand(const flecs::world& world);
/// The accessibility tree under `root`: the window node (id kAccessWindowNode, its children
/// the top-level nodes) first, then every node in depth-first order. Hidden subtrees and
/// engine overlays (focus ring, scrollbars, tooltips) are left out; entities without a role
/// pass their children up to the nearest node. A widget's parts (a checkbox's mark and
/// label) are not nodes of their own; a dropdown's list and a context menu's popups are
/// children of their owner. `focusNode` receives the node to report as focused: `focused`
/// or its nearest ancestor that is a node (else the window). `texts`: text fields get their
/// AccessNode::text; it is kept in the world and made again only for fields that changed.
[[nodiscard]] std::vector<AccessNode> buildAccessTree(flecs::entity root, float contentScale, flecs::entity focused,
                                                      std::uint64_t* focusNode = nullptr, bool texts = true);
/// Turns screen-reader requests into the input widgets already handle: Click is a click
/// (bubbling, as from the keyboard), Focus a focus request, Increment/Decrement and SetValue
/// change sliders, number fields and text fields (emitting ValueChanged / TextChanged as
/// the user's changes do), ShowContextMenu a ContextRequested, Expand/Collapse and the moves
/// of a tree item what its keys do. Requests for entities
/// behind a modal, gone or unknown are ignored. Returns whether any was applied.
bool applyAccessActions(flecs::entity root, std::span<const AccessActionRequest> requests);

// --- Registration (UiSystem's constructor) ---

void registerAccessibilityComponents(const flecs::world& world);
void registerAnimationComponents(const flecs::world& world);
/// Registers the behavior components (UiSystem does it).
void registerBehaviorComponents(const flecs::world& world);
/// Registers Bindings (UiSystem does).
void registerBindingComponents(const flecs::world& world);
void registerFocusComponents(const flecs::world& world);
/// Registers the interaction tags, Draggable and the Click and drag events.
void registerInteractionComponents(const flecs::world& world);
/// Registers the layout components. LayoutItem and LayoutContainer bring a Transform2D
/// along (flecs With), so laid-out entities need none of their own.
void registerLayoutComponents(const flecs::world& world);
/// Registers Modal (which brings a StackingContext) and CloseRequested.
/// registerInteractionComponents() calls it.
void registerModalComponents(const flecs::world& world);
void registerNamedThemes(const flecs::world& world);
void registerNativeWindowComponents(const flecs::world& world);
void registerPersistenceComponents(const flecs::world& world);
/// Registers the scene components. Entities that get a Transform2D also get flecs'
/// OrderedChildren trait, so their children keep creation order (flecs otherwise groups
/// entities by component set), which the draw order relies on.
void registerSceneComponents(const flecs::world& world);
void registerScrollComponents(const flecs::world& world);
/// Registers the template components (makeTemplate() and instantiate() do it).
void registerTemplateComponents(const flecs::world& world);
/// Registers TextField and its events, and the observers that apply KeyInput/TextInput to
/// focused fields. `clipboard` may be null (copy and paste then do nothing); it must
/// outlive the world.
void registerTextFieldComponents(const flecs::world& world, IClipboard* clipboard);
void registerThemeComponents(const flecs::world& world);
/// Registers UiTexture and ShowsUiTexture.
void registerUiTextureComponents(const flecs::world& world);
void registerUiThreadComponents(const flecs::world& world);
void registerWidgetComponents(const flecs::world& world);

}  // namespace plum
