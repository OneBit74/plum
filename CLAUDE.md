# CLAUDE.md

Project context, decisions, current state and roadmap live in HANDOFF.md:

@HANDOFF.md

## User documentation

`docs/GUIDE.md` is the user guide: services, frame loop, every ECS component and event,
recipes. The owner asked (2026-12-13) for it to be maintained in every future task:

- Any change to a public header, component, event, service, Fruit component or the frame
  loop updates `docs/GUIDE.md` in the same commit.
- The guide's recipes are compiled and run by `tests/docs_examples_test.cpp`; keep the two
  in step.

## CI

After every push, watch the CI run it starts (`.github/workflows/ci.yml`) until it
finishes, e.g. `gh run list --branch <branch> --limit 1` to find it, then
`gh run watch <id> --exit-status` (in the background; runs take several minutes). Report
the result; if it fails, read the failing step's log (`gh run view <id> --log-failed`),
fix the cause and push again. Never call work "pushed and done" while its run is pending.
