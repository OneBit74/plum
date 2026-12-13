#!/usr/bin/env bash
# Writes the Noto fallback/RTL test fonts in assets/fonts from nixpkgs' noto-fonts (OFL-1.1):
# static Regular instances of the variable fonts, subset to the Hebrew and Arabic blocks
# (all OpenType layout features kept: Arabic needs its joining forms), so they stay small.
#
#   tools/make_test_fonts.sh
set -euo pipefail
cd "$(dirname "$0")/.."
noto="$(nix build --no-link --print-out-paths --inputs-from . nixpkgs#noto-fonts)/share/fonts/noto"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

make_font() {  # source, output, unicode ranges
  nix shell --inputs-from . nixpkgs#python3Packages.fonttools --command bash -c "
    fonttools varLib.instancer '$noto/$1' wght=400 wdth=100 -q -o '$work/$2' &&
    pyftsubset '$work/$2' --unicodes='$3' --layout-features='*' --name-IDs='*' \
      --notdef-outline --output-file='assets/fonts/$2'"
  echo "assets/fonts/$2: $(stat -c %s "assets/fonts/$2") bytes"
}
# Hebrew block + alphabetic presentation forms; spaces and punctuation the text needs.
make_font NotoSansHebrew.ttf NotoSansHebrew-Regular.ttf 'U+0020-0040,U+0590-05FF,U+FB1D-FB4F'
# Arabic block + presentation forms A/B; digits and punctuation.
make_font NotoSansArabic.ttf NotoSansArabic-Regular.ttf 'U+0020-0040,U+0600-06FF,U+FB50-FDFF,U+FE70-FEFF'

nix shell --inputs-from . --impure --expr \
  '(builtins.getFlake "nixpkgs").legacyPackages.'"$(uname -m)-linux"'.python3.withPackages (p: [ p.fonttools ])' \
  --command python3 - <<'PY'
from fontTools.ttLib import TTFont
for name in ("NotoSansHebrew-Regular.ttf", "NotoSansArabic-Regular.ttf"):
    font = TTFont(f"assets/fonts/{name}")
    print(name, "|", font["name"].getDebugName(0), "|", font["name"].getDebugName(13))
PY
