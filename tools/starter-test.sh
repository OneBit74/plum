#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Builds the project templates (template/, widget-template/) as someone who just copied them
# would, but against this PLUM: in a copy outside the repository, the dev shell with the debug
# preset (PLUM with dev tools) and then the nix package or check (PLUM without). Needs nix; nothing is started.
#
#   tools/starter-test.sh
set -euo pipefail

plum="$(cd "$(dirname "$0")/.." && pwd)"
project="$(mktemp -d)"
trap 'rm -rf "$project"' EXIT
cp -R "$plum/template/." "$project"
chmod -R u+w "$project"
cd "$project"
rm -rf build
git init -q && git add -A  # flakes only see files git knows

# shallow=1: CI checks the repository out without its history, which nix refuses otherwise.
override=(--override-input plum "git+file://$plum?shallow=1" --no-write-lock-file)
nix develop "${override[@]}" --command bash -c 'cmake --preset debug && cmake --build --preset debug'
# The dev shell's tip appears without PLUM's binary cache in Nix's settings, and only then.
tip="To download it instead"
without="$(NIX_CONFIG="substituters = https://cache.nixos.org
extra-substituters =" nix develop "${override[@]}" --command true 2>&1)"
with="$(NIX_CONFIG="extra-substituters = https://plum.cachix.org" nix develop "${override[@]}" --command true 2>&1)"
if [[ "$without" != *"$tip"* || "$with" == *"$tip"* ]]; then
  echo "starter: the dev shell's tip about the binary cache is wrong" >&2
  exit 1
fi
grep -q "PLUM_DEV_TOOLS=1" build/debug/compile_commands.json || {
  echo "starter: the dev shell's PLUM has no dev tools" >&2
  exit 1
}
nix build -L "${override[@]}"
# The dev build has the Inspector, the released program does not. Told by the name of one of its
# profiling zones, which the program refers to by address: GCC may put a text that is copied, such
# as a label, into the code in pieces of 16 bytes.
inspector="Inspector entity tree"
if ! grep -aq "$inspector" build/debug/my_app; then
  echo "starter: the dev build has no Inspector" >&2
  exit 1
fi
if grep -aqr "$inspector" result/bin; then
  echo "starter: the package was built with dev tools" >&2
  exit 1
fi

# The template for widget libraries: the gallery and the test in its dev shell, `nix flake check`.
cd "$plum"
widgets="$(mktemp -d)"
trap 'rm -rf "$project" "$widgets"' EXIT
cp -R "$plum/widget-template/." "$widgets"
chmod -R u+w "$widgets"
cd "$widgets"
rm -rf build
git init -q && git add -A
nix develop "${override[@]}" --command bash -c 'cmake --preset debug && cmake --build --preset debug && ctest --test-dir build/debug --output-on-failure --no-tests=error'
nix flake check -L "${override[@]}"
echo "starter: ok"
