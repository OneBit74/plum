#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Whether PLUM's binary cache spares a new project the compiling, as its README promises: makes one
# from the template, in a temporary directory, and asks Nix (a dry run: nothing is built, and of
# packages nothing is downloaded) what `nix develop` would still have to build. That may be the
# project's own shell and nothing else.
#
#   tools/new-project-check.sh [<PLUM> [<system>]]
#   tools/new-project-check.sh --cache-lines   # the settings the template's README gives, for nix.conf
#
# <PLUM> is where the template comes from: github:OneBit74/plum/release (default), or a tag. Nix has
# to be set up for the cache, and must not have PLUM's packages yet: a clean machine
# (.github/workflows/new-project.yml), or an empty store of its own:
#
#   NIX_CONFIG="$(tools/new-project-check.sh --cache-lines)" NIX_REMOTE="$PWD/build/empty-store" \
#     tools/new-project-check.sh github:OneBit74/plum/v0.3.0 x86_64-linux
set -euo pipefail

if [[ "${1:-}" == --cache-lines ]]; then
  lines="$(sed -nE 's/^    (extra-(substituters|trusted-public-keys) = )/\1/p' "$(dirname "$0")/../template/README.md")"
  [[ "$(echo "$lines" | wc -l)" -eq 2 ]] || { echo "new-project: template/README.md has not the two lines for nix.conf" >&2; exit 1; }
  echo "$lines"
  exit 0
fi
plum="${1:-github:OneBit74/plum/release}"

project="$(mktemp -d)"
trap 'rm -rf "$project"' EXIT
cd "$project"
nix flake init -t "$plum"
git init -q && git add .
echo "new-project: from $plum, with $(grep -o 'github:OneBit74/plum[^"]*' flake.nix | tail -n 1)"

system="${2:-$(nix eval --raw --impure --expr builtins.currentSystem)}"
nix build --dry-run ".#devShells.$system.default" 2>&1 | tee plan
# Nix names what it would do under "... will be built:" and "... will be fetched (...):".
section() { sed -n "/ will be $1.*:\$/,/^[^ ]/s|^  /nix/store/[a-z0-9]*-||p" plan; }

# Without this a change in Nix's wording, or a store that has PLUM already, would pass for success.
# PLUM (with dev tools, as the dev shell has it) is in one of the lists: to fetch, or to build.
planned="$(section fetched; section built)"
if ! grep -q '^plum-dev-' <<<"$planned"; then
  echo "new-project: PLUM is not in Nix's plan: this store has it already, or the plan reads differently now" >&2
  exit 1
fi
if built="$(grep '\.drv$' <<<"$planned" | grep -v '^nix-shell\.drv$')"; then
  echo "new-project: on $system a new project would have to build:" >&2
  echo "$built" >&2
  exit 1
fi
echo "new-project: $system downloads everything"
