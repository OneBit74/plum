# SPDX-License-Identifier: MPL-2.0
# The terms of one of ICU's dictionaries, out of its licence file: the Unicode licence for all of
# them, and what comes from others where the file names it. Run by tools/word-lists.sh.
#
#   licence.py <ICU's LICENSE> <language>
import re
import sys

SEPARATOR = "\n" + "-" * 70 + "\n"
# The words of these two are ICU's own; the other lists have sections in the file.
OWN = {"thai": "Copyright (c) 2006-2015 International Business Machines Corporation, Apple Inc., and others. All Rights Reserved.",
       "khmer": "Copyright (c) 2011-2015 International Business Machines Corporation and others. All Rights Reserved."}


def main():
    path, language = sys.argv[1:3]
    with open(path, encoding="utf-8") as file:
        sections = [section.strip("\n") for section in file.read().split(SEPARATOR)]
    unicode = sections[0]
    if not unicode.startswith("UNICODE LICENSE V3"):
        sys.exit(f"{path} does not start with the Unicode licence any more: read it")
    parts = [unicode]
    if language in OWN:
        icu = [s for s in sections if s.startswith("ICU License - ICU 1.8.1 to ICU 57.1")]
        if len(icu) != 1 or any(f"({language}dict.txt)" in s for s in sections):
            sys.exit(f"{path} has other terms for {language}: read it")
        parts += [OWN[language], icu[0]]
    else:
        of = [s for s in sections if f"({language}dict.txt)" in s]
        if len(of) != 1:
            sys.exit(f"{path} has no section for {language}")
        parts += of
    print(f"The words in {language}.words are those of {language}dict.txt of ICU (https://icu.unicode.org), in\n"
          "another file format (tools/words/word_list.py of PLUM). ICU's terms for it:\n")
    print(SEPARATOR.join(re.sub(r"[ \t]+$", "", part, flags=re.M) + "\n" for part in parts), end="")


main()
