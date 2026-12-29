# Contributing to PLUM

Thank you for looking into this. Reports, ideas, documentation and code are all welcome.

## Reports and ideas

Open an [issue](../../issues/new/choose). For a problem, the most useful things are the smallest code that
shows it, your system and graphics card, and what the program printed. Security problems go
[another way](SECURITY.md).

Before you write a larger change, please open an issue about it first. It would be a pity if you put
work into something that does not fit, or that somebody is already doing. The
[roadmap](docs/ROADMAP.md) lists what is planned. Small fixes need no issue.

## Building and testing

You need [Nix](https://nixos.org/download/) with `experimental-features = nix-command flakes`. It brings the
compiler and all libraries. With PLUM's [binary cache](template/README.md#plums-binary-cache) you download the
libraries instead of compiling them. In a clone of the repository:

```sh
mkdir -p .nix-profiles && nix develop --profile .nix-profiles/dev
cmake --preset debug
cmake --build --preset debug
ctest --preset debug -LE gpu    # the tests that need no graphics card
ctest --preset debug -L gpu     # the others; they open windows
./build/debug/sandbox/sandbox   # every feature, to try by hand
```

While you work, run only the tests that matter: `./build/debug/tests/plum_tests --gtest_filter='ScrollTest.*'`.

Your pull request is built and tested on Linux, macOS, Windows (in Wine) and in a browser, so you do
not need all of these systems. To run such a check yourself:

| Check | Command | Runs on |
|---|---|---|
| Linux, with the GPU tests in software | `tools/check-lane.sh linux` | Linux; macOS with podman |
| Web page | `tools/check-lane.sh web` | Linux, macOS |
| Windows build, tests in Wine | `tools/check-lane.sh windows` | Linux (x86_64), macOS |
| Memory errors | `tools/check-lane.sh asan` | macOS |
| Data races between threads | `tools/check-lane.sh tsan` | macOS |

The guide's section "Checking a commit" says what each of them does.

## What belongs to a change

- **Tests.** Every fix and every feature has one. Warnings are errors.
- **The guide,** `docs/GUIDE.md`, when a component, an event or a public function changes, and the
  [tutorial](tutorial/lessons), when it affects something a lesson says.
- **A demo in the sandbox** for a feature that users see.
- **Notes,** `docs/NOTES.md`, when a decision is not obvious from the code: what was chosen, and why.

If you are not sure about one of these, open the pull request anyway and ask.

`CLAUDE.md` has the full list. PLUM is written with the help of Claude Code, an AI tool; that file has its
instructions, and `HANDOFF.md` its overview of the project. Both are useful to people too. You may use
such tools for your contribution as well, as long as you understand and can explain what you send.

## Style

- Format the lines you change with `.clang-format`, and leave the others alone. `tools/check.sh --install-hook`
  installs a hook that checks this at each commit. It also makes `git push` to `main` ask for checks that
  need a Mac; pushing other branches is not affected.
- One commit for one logical change. The first line says what is different now: "Layout: shrink 0 keeps
  the size along the container's direction only".
- Plain words in texts and comments. A comment says why, not what.
- New source files start with a licence line, like their neighbours.

## Licence of contributions

By sending a contribution you agree that it is under the licence of the file it changes. For a new file
that is the licence of its directory: MPL-2.0 for the engine, MIT-0 for code meant to be copied, as the
[README](README.md#license) lists. You keep your copyright, and there is no agreement to sign.

## Conduct

Be kind and stay with the matter. See the [code of conduct](CODE_OF_CONDUCT.md).
