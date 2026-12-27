#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Makes the word lists of plum/text/words (Plum::words_thai and so on, cmake/PlumWords.cmake) from
# ICU's dictionaries at the commit tools/words/sources.nix pins, each with its licence beside it.
# To run when that changes, or the file format (tools/words/word_list.py). Read the difference of
# the LICENSE.txt files before committing: whether a list may be passed on is a person's to judge.
#
#   tools/word-lists.sh
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
work="$root/build/words"
mkdir -p "$work"
nix build --impure --out-link "$work/sources" --expr "import $root/tools/words/sources.nix {
  pkgs = (builtins.getFlake \"git+file://$root\").inputs.nixpkgs.legacyPackages.\${builtins.currentSystem}; }"
for language in thai lao khmer burmese; do
  directory="$root/plum/text/words/$language"
  mkdir -p "$directory"
  python3 -I "$root/tools/words/word_list.py" "$work/sources/$language.txt" "$directory/$language.words"
  python3 -I "$root/tools/words/licence.py" "$work/sources/LICENSE" "$language" > "$directory/LICENSE.txt"
done
