#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Unicode's data for the order of right-to-left text (UAX #9), from the Unicode Character
# Database of the pinned nixpkgs.
#
#   tools/bidi-data.sh          writes plum/text/src/bidi_data.inc (the classes and brackets) and
#                               tests/unicode/BidiCharacterTest.txt (an extract of Unicode's test);
#                               after nixpkgs brought another version of Unicode
#   tools/bidi-data.sh test     runs all of Unicode's tests with the debug build (seconds)
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
work="$root/build/unicode"
mkdir -p "$work"
nix build --inputs-from "$root" nixpkgs#unicode-character-database --out-link "$work/ucd"
ucd="$work/ucd/share/unicode"
case "${1:-data}" in
  data)
    python3 -I "$root/tools/unicode/bidi_data.py" "$ucd" "$root"
    ;;
  test)
    PLUM_BIDI_TEST_DATA="$ucd" "$root/build/debug/tests/plum_tests" --gtest_filter='BidiConformance.*'
    ;;
  *)
    sed -n '3,10s/^# \{0,1\}//p' "${BASH_SOURCE[0]}" >&2
    exit 2
    ;;
esac
