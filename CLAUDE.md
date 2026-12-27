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

## Tutorial

`tutorial/lessons/` teaches people with a solid understanding of C++, about a year of experience
(owner, 2026-12-25), who know nothing about UI programming. The owner
asked (2026-12-24) for it to be kept in sync in every future task:

- A change that affects something a lesson says or shows updates the lesson in the same commit.
- A new feature gets a lesson, or a place in one, only if a beginner needs it to build a UI;
  otherwise the guide is enough. Lessons for later are listed in the roadmap.
- Code in a lesson comes from `tutorial/lessons/*.cpp`, never typed into the text. After
  changing it, or how the examples look, run `./build/debug/tutorial/tutorial_images` (needs a
  GPU), then build again, and commit the lessons and `tutorial/lessons/images/*.png` with it;
  `tests/tutorial_test.cpp` checks that they agree.
- Lessons are direct and use plain words; each new one is explained where it first appears, and
  so is C++ that a reader with a year of experience may not have met. A lesson starts with what
  the reader will have at its end, says what they should see and what to check when they do not,
  gives the reason for a surprising choice, and ends with compiled answers to "Try it", each folded
  away (`<details>`) until the reader opens it (owner, 2026-12-25).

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

Every open point has one priority tag (owner, 2026-12-23): `P1` next, `P2` after that, `P3`
when someone needs it; the roadmap's head says what counts as which (desktop before games).
New points get a tag too. Existing item numbers stay: notes and design documents refer to them.

The owner tries new features by hand in the desktop sandbox on the Mac but does not track it
(2026-12-23). Do not record "not tried by hand" for those, in the roadmap, HANDOFF or notes.
Instead, end a task that adds a user-visible feature with one or two lines on what to try in
the sandbox; only problems the owner reports go into the roadmap. Checks the sandbox on the
Mac does not cover (other systems and browsers, input methods, screen readers) are recorded.

## Pointer input

Hit tests and pointer measurements (what is under the pointer, where along a widget, how
far outside it) work in the entity's own coordinates: map the pointer through the inverse
of its world transform (`plum::toLocal(entity, point)`, `plum/ecs/scene.hpp`, as picking and drags do)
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

## Checks

Run the full check (`tools/check.sh`, every lane; guide, "Checking a commit") only for a
`git push` (owner, 2026-12-22): on the commit to be pushed, in the background, before pushing
to `main`; the pre-push hook refuses commits that have not passed. Do not skip the hook
(`--no-verify`) unless the owner says so.

Otherwise, also before local commits and at the end of a task, build incrementally in the nix
dev shell and run the unit tests:

    nix develop .nix-profiles/dev -c cmake --build --preset debug
    nix develop .nix-profiles/dev -c ctest --preset debug

While iterating, only the tests concerned
(`./build/debug/tests/plum_tests --gtest_filter=...`). Run a single lane
(`tools/check.sh linux`) only when the change strictly needs it, i.e. the local build cannot
show the problem: code for one platform, a GCC-only error, the web page. In a worktree the
profile is the main checkout's (`<main checkout>/.nix-profiles/dev`).

Hosted CI (GitHub Actions) is part of verifying work (owner, 2026-12-27): after a push to `main`,
watch its runs for that commit in the background until they end, and report how they went. The
push itself needs only the local check.

A failure, here or there, is a finding: look for the cause, do not just run it again. When GitHub
had no machine for a job ("not acquired by Runner"), nothing was tested: say so and run it again.

The pre-commit hook checks staged lines (clang-format, shellcheck, whitespace; guide, same
section). Fix what it reports; do not reformat lines a change does not touch.
