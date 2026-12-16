# CLAUDE.md

Project context, decisions, current state and roadmap live in HANDOFF.md:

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

## Algorithms and data structures

`docs/ALGORITHMS.md` describes the engine's data structures and algorithms, with the files
they live in. The owner asked (2026-12-16) for it to be kept current: a change to a data
structure or algorithm (new, replaced, or behaving differently) updates
`docs/ALGORITHMS.md` in the same commit.

## Commits

Commit without asking for permission, whenever it makes sense: after a finished,
tested piece of work (build warning-free, tests passing), one commit per logical change,
with the guide and HANDOFF updates that belong to it. Do not commit half-done or failing
work. This covers local commits only; pushing still needs the owner's go-ahead.

## CI

After every push, watch the CI run it starts (`.github/workflows/ci.yml`) until it
finishes, e.g. `gh run list --branch <branch> --limit 1` to find it, then
`gh run watch <id> --exit-status` (in the background; runs take several minutes). Report
the result; if it fails, read the failing step's log (`gh run view <id> --log-failed`),
fix the cause and push again. Never call work "pushed and done" while its run is pending.
