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
