// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <filesystem>
#include <optional>
#include <span>

#include <flecs.h>

#include "plum/assets/font_cache.hpp"
#include "plum/assets/image_cache.hpp"
#include "plum/render/material.hpp"
#include "plum/render/renderer.hpp"

namespace plum {

/// Registers the scene components. Entities that get a Transform2D also get flecs'
/// OrderedChildren trait, so their children keep creation order (flecs otherwise groups
/// entities by component set), which the draw order relies on.
void registerSceneComponents(const flecs::world& world);

/// Lets ImageVisual::path load images through `cache` in this world. The cache must
/// outlive the world (or be re-registered). Without it, paths log a warning and draw
/// nothing.
void registerImageAssets(const flecs::world& world, IImageCache& cache);

/// Lets TextVisual::fontPath and TextField::fontPath load fonts through `cache` in this
/// world, and gives text without a font or path the font at `defaultFontPath` (if not
/// empty). The cache must outlive the world. A font that cannot be loaded leaves the
/// handle empty, and that text is not drawn.
void registerFontAssets(const flecs::world& world, IFontCache& cache,
                        const std::filesystem::path& defaultFontPath = {});

/// Adds the shaders (what plum_add_shaders() generates) to `renderer` and lets
/// MaterialVisual::material name them in this world. Can be called again with more; a name used
/// again replaces the older one. One the renderer refuses is reported and counts as missing.
void registerMaterials(const flecs::world& world, IRenderer& renderer, std::span<const MaterialShader> shaders);

/// Gives `to` the image and font caches, the default font and the materials registered in `from`
/// (with registerImageAssets(), registerFontAssets(), registerMaterials()), for a second world drawn by the same
/// renderer (the Inspector's). What `from` has not registered stays unregistered in `to`.
void shareAssets(const flecs::world& from, const flecs::world& to);

/// The caches registered in this world; null when there is none.
[[nodiscard]] IImageCache* imageCache(const flecs::world& world);
[[nodiscard]] IFontCache* fontCache(const flecs::world& world);

/// The directory asset paths are relative to in this world: the root of its image cache,
/// else of its font cache; nullopt when neither is registered.
[[nodiscard]] std::optional<std::filesystem::path> assetRoot(const flecs::world& world);

/// Computes WorldTransform2D for `root` and every entity below it. Entities without a
/// Transform2D pass their parent's transform through unchanged.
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

/// Moves `child` among its siblings to just before / after `sibling` (scene order: layout
/// order, draw order, Tab order). If `child` has another parent it is moved to
/// `sibling`'s parent first. Takes effect immediately (not deferred).
void placeBefore(flecs::entity child, flecs::entity sibling);
void placeAfter(flecs::entity child, flecs::entity sibling);

/// The outermost StackingContext around `entity` (itself included), or an invalid entity.
[[nodiscard]] flecs::entity stackingContextOf(flecs::entity entity);
/// The nearest StackingContext around `entity` (itself included), or an invalid entity.
[[nodiscard]] flecs::entity nearestStackingContext(flecs::entity entity);
/// Puts a stacking context in front of its sibling contexts (its order becomes the highest
/// among the contexts with the same parent context), and each context around it in front
/// of its siblings, so it ends up in front of everything outside its own subtree.
void bringToFront(flecs::entity context);

/// Where an entity's visuals end up in the renderer's order: the layer of the outermost
/// stacking context around it, the stack of the nearest one (or its own layer and stack 0),
/// and its own z. For overlays drawn outside
/// the scene pass, such as focus rings, so they stay with their entity's window.
struct EffectiveDrawOrder {
  std::uint8_t layer{};
  std::uint16_t stack{};
  float z{};
};
[[nodiscard]] EffectiveDrawOrder effectiveDrawOrder(flecs::entity entity);

/// drawSubtree() draws between its order's z and this much above it.
inline constexpr float kSubtreeDepth = 1000.0F;

/// How drawSubtree() draws a subtree somewhere else than where the scene draws it.
struct SubtreeView {
  /// Applied after the entities' world transforms (window pixels to where it is drawn).
  glm::mat3 transform{1.0F};
  /// Window pixels everything is cut to (nullopt: nothing more than the subtree's own clips).
  std::optional<ClipRect> clip{};
  /// Every visual is drawn on this layer and stack, with a z above this one by less than
  /// kSubtreeDepth: the subtree's own layers, stacking contexts and z become steps of z, so
  /// what is in front in the scene is in front here too.
  EffectiveDrawOrder order{};
};

/// Submits the visuals of `entity` and its subtree as submitDrawables() does, but through
/// `view` (tools: the Inspector's render view draws the selected entity on its own into its
/// own window). Uses the WorldTransform2D values from the last updateWorldTransforms() and
/// the subtree's current layout; the clips of `entity`'s ancestors, a modal's backdrop and
/// popups that belong to the subtree but are not in it are left out. Nothing is drawn for a
/// Hidden `entity`.
void drawSubtree(flecs::entity entity, IRenderer& renderer, const SubtreeView& view);

/// updateWorldTransforms() followed by submitDrawables().
void renderScene(flecs::entity root, IRenderer& renderer);

}  // namespace plum
