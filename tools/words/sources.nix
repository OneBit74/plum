# SPDX-License-Identifier: MPL-2.0
# ICU's dictionaries for scripts without spaces between words, and its licence file, which has the
# terms of each (tools/word-lists.sh). To update: another commit, then the hashes nix asks for.
{ pkgs }:

let
  # ICU 78.3
  base = "https://raw.githubusercontent.com/unicode-org/icu/21d1eb0f306e1141c10931e914dfc038c06121da";
  dictionary = language: hash: pkgs.fetchurl {
    url = "${base}/icu4c/source/data/brkitr/dictionaries/${language}dict.txt";
    inherit hash;
  };
in
pkgs.linkFarm "plum-word-sources" {
  "LICENSE" = pkgs.fetchurl {
    url = "${base}/LICENSE";
    hash = "sha256-5VUi2B7caHo0GkQR4HduVMplTpAUfzVKkEWKrO1BFq8=";
  };
  "thai.txt" = dictionary "thai" "sha256-MWar3kDA9Eq5HCj1zpbX0Ucst4guHAvaCnL49p26QnQ=";
  "lao.txt" = dictionary "lao" "sha256-PIdpNKP6gQMdIzNSXq+spqfJ+ELjuY8Yw4iAQgr7XTY=";
  "khmer.txt" = dictionary "khmer" "sha256-h77i0XzVFIqjaVfrBUCe78Ek3orVGbgbeJKY7z5gtdk=";
  "burmese.txt" = dictionary "burmese" "sha256-Ydirw9kQKy+b8Mn0TbDXq4mxgXLYzSaDLkyDF0vYZzs=";
}
