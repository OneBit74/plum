# CLAUDE.md

Project context, decisions and current state live in HANDOFF.md; the roadmap is in
`docs/ROADMAP.md` and notes per area (what was built and why) in `docs/NOTES.md`. Read the
roadmap when choosing or planning work, and the notes for an area before changing it:

@HANDOFF.md

## User documentation

`docs/GUIDE.md` is the user guide: services, frame loop, every ECS component and event,
recipes. The owner asked (2026-12-13) for it to be maintained in every future task:

- Any change to a public header, component, event, service, Fruit component or the frame
  loop updates `docs/GUIDE.md` in the same commit.
- The guide's recipes are examples in `docs/examples/guide_examples.cpp` (like the other
  pictures, see below); `tests/docs_examples_test.cpp` builds them by name and checks that
  they behave as the guide says.
- The guide's pictures come from `docs/examples/guide_examples.cpp`. After changing an
  example or anything that changes how the examples look, run
  `./build/debug/docs/examples/guide_images` (needs a GPU; the window stays hidden) and commit
  the updated `docs/images/*.png` with the guide; `tests/guide_examples_test.cpp` checks that
  the guide shows the examples' current code.

## Sandbox

The sandbox (`sandbox/`: one file per window, see `sandbox/sandbox.hpp`) demonstrates every GUI feature. The owner asked
(2026-12-16) for it to be kept in sync in every future task:

- A new or changed user-visible feature (component, widget, widget option, event-driven
  behavior, theme role, input convention) gets a demo in the sandbox in the same commit,
  one a person can try by hand. Its actions are reported with `report(...)` like the rest
  (`sandbox: ...` lines), so tests can drive them: `tests/sandbox_test.cpp`, and
  `tools/web-interaction-test.mjs` for what needs a real page.
- A removed or renamed feature is removed or renamed in the sandbox too.
- Keep the sandbox tidy: group demos by topic in windows that fit the default window size,
  and rather add a page to a tabbed window than crowd the screen.

## Best practices in examples

The owner asked (2026-12-18) that the examples, the sandbox and the guide's recipes always
demonstrate the engine's best practices; people copy from them. When a better way to do
something is added, convert them in the same piece of work. Current conventions:

- New entities: `spawn(parent, components...)` (`plum/ecs/spawn.hpp`), not
  `world.entity().child_of(parent).set<...>(...)` chains; engine bundles (`surface`,
  `floatingAt`) where they fit, own bundles (`struct X : plum::Bundle`) for combinations
  used more than once.
- Two or more components on an existing entity (e.g. what `makeButton` returns):
  `compose(entity, components...)`; a single one may stay `set<C>(...)`.

## Algorithms and data structures

`docs/ALGORITHMS.md` describes the engine's data structures and algorithms, with the files
they live in. The owner asked (2026-12-16) for it to be kept current: a change to a data
structure or algorithm (new, replaced, or behaving differently) updates
`docs/ALGORITHMS.md` in the same commit.

## Roadmap

The roadmap (`docs/ROADMAP.md`) lists open points only. The owner asked
(2026-12-17) for it to stay that way: when an item is finished, delete it from the roadmap
in the same commit (no strikethrough, no "done" markers) and describe what was built in
the area's section of `docs/NOTES.md` instead. A partly finished item keeps only its open part.

## Pointer input

Hit tests and pointer measurements (what is under the pointer, where along a widget, how
far outside it) work in the entity's own coordinates: map the pointer through the inverse
of its world transform (`glm::inverse(WorldTransform2D::matrix)`, as picking and drags do)
and compare with its `LayoutRect`, rounded corners included where they matter. Do not use
an upright bounding box (`transformedBounds`) for input: it is wrong for turned and scaled
entities. Upright bounds are fine for placing or clipping things (keep-in-view, popup and
tooltip placement, culling). Owner's rule (2026-12-17); tests for new pointer code include
a turned case.

## Commits

Commit without asking for permission, whenever it makes sense: after a finished,
tested piece of work (build warning-free, tests passing), one commit per logical change,
with the guide, HANDOFF, roadmap and notes updates that belong to it. Do not commit half-done or failing
work. This covers local commits only; pushing still needs the owner's go-ahead.

## Checks and CI

`tools/check.sh` decides whether a commit is good (guide, "Checking a commit"; owner,
2026-12-22: depend less on hosted CI). Run it on the commit before pushing to `main`, in the
background; the pre-push hook refuses commits that have not passed. Do not skip the hook
(`--no-verify`) unless the owner says so. While working, single lanes or `ctest` are enough.
A failure is a finding: look for the cause, do not just run it again.

After every push, watch the CI run it starts (`.github/workflows/ci.yml`) until it
finishes, e.g. `gh run list --branch <branch> --limit 1` to find it, then
`gh run watch <id> --exit-status` (in the background; runs take several minutes). Report
the result; if it fails, read the failing step's log (`gh run view <id> --log-failed`),
fix the cause and push again. Never call work "pushed and done" while its run is pending.
If the run could not start (billing, an outage; `gh run view <id>` says so), report that and
rely on the local check: say which of its lanes passed.
