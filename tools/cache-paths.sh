#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Builds what the public binary cache (plum.cachix.org) offers for this system, tests included,
# and prints its store paths: PLUM, PLUM with dev tools, and the dev shell, which refers to
# every library and tool a build needs. Uploads nothing; .github/workflows/cache.yml does.
#
#   tools/cache-paths.sh <directory>   # gets links that keep the paths from being collected
set -euo pipefail

if [ $# -ne 1 ]; then
  echo "usage: tools/cache-paths.sh <directory>" >&2
  exit 2
fi
mkdir -p "$1"
links="$(cd "$1" && pwd)"
cd "$(dirname "$0")/.."

nix develop --profile "$links/shell" --command true >&2
nix build -L .#default --out-link "$links/plum" >&2
nix build -L .#dev --out-link "$links/plum-dev" >&2
nix path-info "$links/shell" "$links/plum" "$links/plum-dev"
