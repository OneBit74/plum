#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Puts PLUM's web site together from the last web build: the tutorial in tutorial/main/ with
# its menu of versions as the first page (tools/web-tutorial-versions.sh adds the releases'), the
# sandbox in sandbox/, the examples in examples/. GitHub Pages serves it at /plum/; the browser
# tests take it from the same place below their server's root.
#
#   tools/web-site.sh        # writes build/web-site/plum
#   tools/web-site.sh --pages   # prints the pages with a program in them, one a line
set -euo pipefail
cd "$(dirname "$0")/.."

examples=(calculator clock gravity paint plum tasks todo)
if [[ "${1:-}" == --pages ]]; then
  echo ""
  echo "sandbox/"
  printf 'examples/%s/\n' "${examples[@]}"
  exit 0
fi

site=build/web-site/plum
rm -rf "$site"
# page <directory of the build> <program> <directory of the site>
page() {
  local file
  mkdir -p "$site/$3"
  [[ -f "build/web/$1/$2.html" ]] || { echo "web-site: no web build in build/web/$1" >&2; exit 1; }
  cp "build/web/$1/$2.html" "$site/$3/index.html"
  for file in "build/web/$1/$2".{js,wasm,data}; do
    if [[ -f "$file" ]]; then cp "$file" "$site/$3/"; fi  # a program without assets has no .data
  done
}
page tutorial tutorial tutorial/main
cp build/web/tutorial/plum.svg build/web/tutorial/plum-small.svg "$site/tutorial/main/"
cp build/web/tutorial/plum-small.svg "$site/"
cp tutorial/web/versions.html "$site/index.html"
echo '["main"]' >"$site/tutorial/versions.json"
page sandbox sandbox sandbox
for example in "${examples[@]}"; do
  program="$example"
  if [[ "$example" == plum ]]; then program=plum_fruit; fi
  page "examples/$example" "$program" "examples/$example"
  grep -q "href=\"$example/\"" examples/web/index.html || { echo "web-site: examples/web/index.html lacks $example" >&2; exit 1; }
done
cp examples/web/index.html "$site/examples/"
# What is in the programs, for whoever downloads them with the page.
cp LICENSE "$site/"
mkdir "$site/notices"
cp build/web/notices/THIRD_PARTY.md "$site/notices/"
mkdir "$site/notices/licenses"
# shellcheck disable=SC2016  # backquotes, not a command
for text in $(grep -o '`[A-Za-z0-9.-]*\.txt`' "$site/notices/THIRD_PARTY.md" | tr -d '`' | sort -u); do
  cp "licenses/$text" "$site/notices/licenses/"
done
echo "web-site: $(du -sh "$site" | cut -f1) in $site"
