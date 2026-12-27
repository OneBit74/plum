#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Writes fonts in assets/fonts from nixpkgs' packages (OFL-1.1): Inter in semibold for headings
# (Latin letters and punctuation), and the Noto fallback/RTL test fonts:
# static Regular instances of the variable fonts, subset to the Hebrew, Arabic and Thai blocks
# (all OpenType layout features kept: Arabic needs its joining forms), and the common
# characters of Noto Sans CJK, so they stay small. Works on Linux and macOS.
#
#   tools/make_test_fonts.sh [Inter] [Hebrew] [Arabic] [Thai] [CJK]     (default: all)
set -euo pipefail
cd "$(dirname "$0")/.."
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
store() { nix build --no-link --print-out-paths --inputs-from . "nixpkgs#$1"; }
wanted=" ${*:-Inter Hebrew Arabic Thai CJK} "

fonttools="$(nix build --no-link --print-out-paths --impure --inputs-from . --expr \
  '(builtins.getFlake (toString ./.)).inputs.nixpkgs.legacyPackages.${builtins.currentSystem}.python3.withPackages (p: [ p.fonttools ])')/bin"

make_font() {  # source, output, unicode ranges
  "$fonttools/fonttools" varLib.instancer "$noto/$1" wght=400 wdth=100 -q -o "$work/$2"
  "$fonttools/pyftsubset" "$work/$2" --unicodes="$3" --layout-features='*' --name-IDs='*' \
    --notdef-outline --output-file="assets/fonts/$2"
}
if [[ "$wanted" == *" Inter "* ]]; then
  "$fonttools/fonttools" varLib.instancer "$(store inter)/share/fonts/truetype/InterVariable.ttf" wght=600 opsz=14 \
    --update-name-table -q -o "$work/InterSemiBold.ttf"
  "$fonttools/pyftsubset" "$work/InterSemiBold.ttf" --unicodes='U+0020-007E,U+00A0-017F,U+2010-2026,U+20AC,U+2190-2193,U+2212' \
    --layout-features='kern,mark,mkmk,ccmp,locl,tnum' --name-IDs='*' --notdef-outline --output-file=assets/fonts/Inter-SemiBold.ttf
fi
if [[ "$wanted" == *" Hebrew "* || "$wanted" == *" Arabic "* || "$wanted" == *" Thai "* ]]; then
  noto="$(store noto-fonts)/share/fonts/noto"
fi
if [[ "$wanted" == *" Hebrew "* ]]; then
  # Hebrew block + alphabetic presentation forms; spaces and punctuation the text needs.
  make_font NotoSansHebrew.ttf NotoSansHebrew-Regular.ttf 'U+0020-0040,U+0590-05FF,U+FB1D-FB4F'
fi
if [[ "$wanted" == *" Arabic "* ]]; then
  # Arabic block + presentation forms A/B; digits and punctuation.
  make_font NotoSansArabic.ttf NotoSansArabic-Regular.ttf 'U+0020-0040,U+0600-06FF,U+FB50-FDFF,U+FE70-FEFF'
fi
if [[ "$wanted" == *" Thai "* ]]; then
  make_font NotoSansThai.ttf NotoSansThai-Regular.ttf 'U+0020-0040,U+0E01-0E3A,U+0E3F-0E5B'
fi
if [[ "$wanted" == *" CJK "* ]]; then
  # The characters of everyday text, as the national standards list them: the first level
  # of JIS X 0208 (Japanese, 2965 kanji) and of GB 2312 (simplified Chinese, 3755), and the
  # 2350 Korean syllables of KS X 1001; with kana, bopomofo, Korean letters, punctuation and full-width
  # forms. Shared characters have their Japanese shapes (font 0 of the collection).
  "$fonttools/python3" - > "$work/cjk.txt" <<'PY'
def rows(codec, first, last):
    for row in range(first, last + 1):
        for cell in range(1, 95):
            try:
                yield ord(bytes([row + 0xA0, cell + 0xA0]).decode(codec))
            except (UnicodeDecodeError, TypeError):
                pass
wanted = {*rows("euc_jp", 16, 47), *rows("gb2312", 16, 55), *rows("euc_kr", 16, 40),
          *range(0x3000, 0x3130), *range(0x3131, 0x318F), *range(0xFF01, 0xFFE7)}
print(",".join(f"U+{c:04X}" for c in sorted(wanted)))
PY
  "$fonttools/pyftsubset" "$(store noto-fonts-cjk-sans-static)/share/fonts/opentype/noto-cjk/NotoSansCJK-Regular.ttc" \
    --font-number=0 --unicodes-file="$work/cjk.txt" --layout-features='' --name-IDs='*' \
    --notdef-outline --output-file=assets/fonts/NotoSansCJK-Regular.otf
fi

"$fonttools/python3" - <<'PY'
import os
from fontTools.ttLib import TTFont
for name in ("Inter-SemiBold.ttf", "NotoSansHebrew-Regular.ttf", "NotoSansArabic-Regular.ttf", "NotoSansThai-Regular.ttf",
             "NotoSansCJK-Regular.otf"):
    path = f"assets/fonts/{name}"
    font = TTFont(path)
    print(name, "|", os.path.getsize(path), "bytes |", len(font.getGlyphOrder()), "glyphs |",
          font["name"].getDebugName(0), "|", font["name"].getDebugName(13))
PY
