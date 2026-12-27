#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Moves the branch `release` on `origin` to a published release. `nix flake init` copies the
# project templates from there (README, guide, lesson 2), so new projects get the templates that
# fit the release, whatever `main` needs by then. .github/workflows/release-branch.yml runs it when
# a release is published; by hand it does the same.
#
#   tools/release-branch.sh v0.3.0
#
# Stays where it is when the branch has a newer version already (a patch for an older one).
set -euo pipefail
cd "$(dirname "$0")/.."

tag="${1:?usage: tools/release-branch.sh <tag>}"
branch=refs/heads/release
fail() { echo "release-branch: $1" >&2; exit 1; }

git fetch -q --depth 1 origin "refs/tags/$tag" || fail "origin has no tag $tag"
commit="$(git rev-parse 'FETCH_HEAD^{commit}')"
# 0.2.0's own templates followed `main`: such a tag must not get here.
for flake in template/flake.nix widget-template/flake.nix; do
  git show "$commit:$flake" | grep -qF "\"github:OneBit74/plum/$tag\"" || fail "$flake at $tag does not use PLUM $tag"
done

old="$(git ls-remote origin "$branch" | cut -f1)"
if [[ "$old" == "$commit" ]]; then
  echo "release-branch: at $tag already"
  exit 0
fi
if [[ -n "$old" ]]; then
  git fetch -q --depth 1 origin "$branch"
  version="v$(git show "$old:plum/core/include/plum/core/version.hpp" |
    sed -n 's/^#define PLUM_VERSION_[A-Z]* \([0-9]*\)$/\1/p' | paste -sd. -)"
  if [[ "$version" != "$tag" && "$(printf '%s\n' "$version" "$tag" | sort -V | tail -n 1)" == "$version" ]]; then
    echo "release-branch: stays at $version, which is newer than $tag"
    exit 0
  fi
fi
# A patch release need not descend from the last one, so by force, but only from the state just seen.
git push --force-with-lease="$branch:$old" origin "$commit:$branch"
echo "release-branch: at $tag now"
