# SPDX-License-Identifier: MPL-2.0
# Writes the tables of plum/text/src/bidi.cpp and the extract of Unicode's test in
# tests/unicode. Run by tools/bidi-data.sh.
#
#   bidi_data.py <Unicode Character Database> <repository>
import os
import re
import sys

# In the order of BidiClass (plum/text/src/bidi.cpp). The names the @missing lines use come second.
CLASSES = ["L", "R", "AL", "EN", "ES", "ET", "AN", "CS", "NSM", "BN", "B", "S", "WS", "ON",
           "LRE", "LRO", "RLE", "RLO", "PDF", "LRI", "RLI", "FSI", "PDI"]
LONG_NAMES = {"Left_To_Right": "L", "Right_To_Left": "R", "Arabic_Letter": "AL", "European_Terminator": "ET",
              "Boundary_Neutral": "BN"}
# Of the test's permutations of brackets and letters every so many-th is enough for each build.
EVERY = 150


def lines(path):
    with open(path, encoding="utf-8") as file:
        return file.read().splitlines()


def code_points(field):
    first, _, last = field.strip().partition("..")
    return range(int(first, 16), int(last or first, 16) + 1)


def classes(path):
    of = ["L"] * 0x110000
    rows = lines(path)
    # What unassigned characters have first, then the assigned ones over it.
    for missing in (True, False):
        for row in rows:
            match = re.match(r"# @missing: ([^;]+); (\w+)", row) if missing else re.match(r"([0-9A-F.]+)\s*; (\w+)", row)
            if match:
                name = LONG_NAMES.get(match.group(2), match.group(2))
                for c in code_points(match.group(1)):
                    of[c] = name
    return of


def table(values, per_line):
    return "\n".join("    " + " ".join(f"{v}," for v in values[i : i + per_line]) for i in range(0, len(values), per_line))


def main():
    ucd, root = sys.argv[1:3]
    of = classes(os.path.join(ucd, "extracted/DerivedBidiClass.txt"))
    starts = [c for c in range(0x110000) if c == 0 or of[c] != of[c - 1]]
    ranges = [f"0x{(c << 8) | CLASSES.index(of[c]):X}" for c in starts]

    brackets = []
    for row in lines(os.path.join(ucd, "BidiBrackets.txt")):
        match = re.match(r"([0-9A-F]+); ([0-9A-F]+); ([oc]) ", row)
        if match:
            bracket, other, kind = int(match.group(1), 16), int(match.group(2), 16), match.group(3)
            opening = bracket if kind == "o" else other
            opening = {0x2329: 0x3008}.get(opening, opening)  # canonically the same: either closes the other
            brackets.append(f"{{0x{bracket:04X}, 0x{opening:04X}, {'true' if kind == 'o' else 'false'}}}")
            assert bracket <= 0xFFFF and other <= 0xFFFF

    version = re.search(r"-([\d.]+)\.txt", lines(os.path.join(ucd, "BidiBrackets.txt"))[0]).group(1)
    with open(os.path.join(root, "plum/text/src/bidi_data.inc"), "w", encoding="utf-8") as file:
        file.write(f"""// Written by tools/bidi-data.sh from Unicode {version}'s DerivedBidiClass.txt and BidiBrackets.txt.
// Copyright © 1991-2026 Unicode, Inc. (Unicode License v3, licenses/unicode.txt)
// clang-format off

// The first character of each range << 8 | its BidiClass; a range ends where the next starts.
constexpr std::uint32_t kClassRanges[] = {{
{table(ranges, 12)}
}};

// Paired brackets, in order: the bracket, the opening one of its pair, whether it is that.
constexpr Bracket kBrackets[] = {{
{table(brackets, 4)}
}};
""")

    kept, count, permutations = [], 0, False
    for row in lines(os.path.join(ucd, "BidiCharacterTest.txt")):
        permutations = permutations or "Permutations of sequences" in row
        if not permutations:
            kept.append(row)
        elif row and not row.startswith("#"):
            count += 1
            if count % EVERY == 0:
                kept.append(row)
    with open(os.path.join(root, "tests/unicode/BidiCharacterTest.txt"), "w", encoding="utf-8") as file:
        file.write("# An extract of Unicode's file, written by tools/bidi-data.sh: of the permutations at the end only\n"
                   f"# every {EVERY}th. Licence: licenses/unicode.txt. Unicode's own words:\n#\n" + "\n".join(row.rstrip() for row in kept) + "\n")
    print(f"Unicode {version}: {len(ranges)} ranges, {len(brackets)} brackets, {len(kept)} lines of the test")


main()
