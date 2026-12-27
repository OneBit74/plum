#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Adds the tutorials of the releases to the web site (tools/web-site.sh, which has only `main`'s),
# for the menu of its first page (tutorial/web/versions.html). The release that new projects use
# comes first, the one template/flake.nix names: the lessons on `main` may need the next one. Of
# older minor versions there is the last patch each. Each is built from its tag with its own dev
# shell and passes its own browser test; its links go to the files as they are at the tag.
# Then the menu is tested. Needs nix, and `origin` for the tags.
#
#   tools/web-tutorial-versions.sh   # after tools/web-site.sh, which the web lane runs
set -euo pipefail
cd "$(dirname "$0")/.."

site="$PWD/build/web-site/plum"
[[ -d "$site/tutorial/main" ]] || { echo "web-tutorial-versions: no web site in $site: run tools/web-site.sh first" >&2; exit 1; }
current="$(sed -n 's|.*"github:OneBit74/plum/\(v[0-9.]*\)".*|\1|p' template/flake.nix)"
[[ -n "$current" ]] || { echo "web-tutorial-versions: template/flake.nix names no release" >&2; exit 1; }

# Newest first, one of each minor version, none newer than `current` (its tag may be there already).
tags="$(git ls-remote --refs --tags origin 'v*' | sed 's|.*refs/tags/||' | grep -E '^v[0-9]+\.[0-9]+\.[0-9]+$')"
versions="$(echo "$tags" | sort -Vr | awk -v current="$current" '
  $0 == current { from = 1 }
  from { split($0, n, "."); if (!((n[1] "." n[2]) in seen)) { seen[n[1] "." n[2]] = 1; print } }')"
[[ -n "$versions" ]] || { echo "web-tutorial-versions: origin has no tag $current" >&2; exit 1; }

for tag in $versions; do
  git rev-parse -q --verify "refs/tags/$tag" >/dev/null || git fetch -q --depth 1 origin "refs/tags/$tag:refs/tags/$tag"
  # In one place for every run: what was built before stays (here by ninja, in CI by ccache).
  source="$PWD/build/tutorial-versions/$tag"
  if [[ ! -d "$source" ]]; then
    rm -rf "$source.new"
    mkdir -p "$source.new"
    git archive "refs/tags/$tag" | tar -x -C "$source.new"
    sed -i.bak "s|OneBit74/plum/blob/main/|OneBit74/plum/blob/$tag/|g" "$source.new/tutorial/tutorial.cpp" "$source.new/tutorial/web/shell.html"
    # 0.2.0's lesson copied the project template from `main`, which may need a newer PLUM by now.
    sed -i.bak "s|init -t github:OneBit74/plum\$|&/release|" "$source.new/tutorial/lessons/02-first-window.md"
    # A repository of its own: this one ignores the folder, and flakes only see files git knows.
    git -C "$source.new" init -q
    git -C "$source.new" add -A
    mv "$source.new" "$source"
  fi
  (
    cd "$source"
    nix develop .#web --command bash -euo pipefail -c '
      cmake --preset web
      cmake --build --preset web --target tutorial'
    # Where the release's own browser test looks for it: up to 0.2 the first page.
    pages=build/web-site/plum
    if grep -q 'page=plum/tutorial/main/' tools/web-interaction-test.sh; then pages+=/tutorial/main; fi
    rm -rf build/web-site
    mkdir -p "$pages"
    cp build/web/tutorial/tutorial.html "$pages/index.html"
    cp build/web/tutorial/tutorial.{js,wasm,data} build/web/tutorial/plum.svg build/web/tutorial/plum-small.svg "$pages/"
    grep -q "blob/$tag/tutorial/lessons" "$pages/index.html" || { echo "web-tutorial-versions: the links do not go to $tag" >&2; exit 1; }
    nix develop .#web --command tools/web-interaction-test.sh "$source/build/tutorial.png" tutorial
    rm -rf "$site/tutorial/$tag"
    cp -R "$pages" "$site/tutorial/$tag"
  )
done
# shellcheck disable=SC2086  # one word each
printf '%s\n' $versions main | sed 's/.*/"&"/' | paste -sd, - | sed 's/.*/[&]/' >"$site/tutorial/versions.json"
echo "web-tutorial-versions: $(cat "$site/tutorial/versions.json")"
nix develop .#web --command tools/web-interaction-test.sh "$PWD/build/web/web-tutorial-versions.png" versions
