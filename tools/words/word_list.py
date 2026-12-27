# SPDX-License-Identifier: MPL-2.0
# Makes a word list for plum::WordList (plum/text/word_list.hpp) from a text file: one word per
# line, "#" starts a comment, what follows a tab is ignored. Run by tools/word-lists.sh; a program
# can make one of its own words too.
#
#   word_list.py <words.txt> <output.words>
#
# The file, numbers little-endian:
#   "PLUMWRD1"
#   u32  where the first state is, counted from the first byte of the states
#   u16  how many letters, then each as u16: the most frequent ones first
#   states, to the end. A state is a list of edges, an edge
#     u8        bit 7: a word ends here; bit 6: the state's last edge; the rest: the letter's
#               number, 63: it is in the next byte
#     varint    how far before this state the next one starts, 7 bits a byte, the low ones first;
#               0: nowhere
# The states are the smallest automaton that knows the words: beginnings and endings that words
# have in common are there once.
import collections
import struct
import sys

LONGEST = 64  # characters; WordList looks no further


def read_words(path):
    words = set()
    with open(path, encoding="utf-8-sig") as file:
        for line in file:
            word = line.split("#")[0].split("\t")[0].strip()
            # Joiners are no letters: text is looked up without them.
            if word and len(word) <= LONGEST and not any(c in "\u200b\u200c\u200d" for c in word):
                words.add(word)
    if not words:
        sys.exit(f"{path}: no words")
    return sorted(words)


def automaton(words):
    """States as tuples of (letter, a word ends here, the next state), each once; children first."""
    trie = [{}]
    final = [False]
    for word in words:
        node = 0
        for letter in word:
            if letter not in trie[node]:
                trie[node][letter] = len(trie)
                trie.append({})
                final.append(False)
            node = trie[node][letter]
        final[node] = True
    states = {}
    number = [0] * len(trie)
    for node in range(len(trie) - 1, -1, -1):
        edges = tuple((letter, final[child], number[child]) for letter, child in sorted(trie[node].items()))
        number[node] = states.setdefault(edges, len(states))
    return list(states), number[0]


def encode(states, root):
    frequency = collections.Counter(letter for edges in states for letter, _, _ in edges)
    letters = [letter for letter, _ in frequency.most_common()]
    if len(letters) > 255 or any(ord(letter) > 0xFFFF for letter in letters):
        sys.exit("more letters than the format has numbers for")
    rank = {letter: i for i, letter in enumerate(letters)}
    out = bytearray()
    start = {}
    empty = next((i for i, edges in enumerate(states) if not edges), None)

    # Depth first, so that most states are close to the one that leads to them.
    stack = [(root, False)]
    while stack:
        state, children_done = stack.pop()
        if state in start or state == empty:
            continue
        if not children_done:
            stack.append((state, True))
            stack += [(child, False) for _, _, child in states[state] if child not in start]
            continue
        here = len(out)
        start[state] = here
        edges = sorted(states[state], key=lambda edge: rank[edge[0]])
        for i, (letter, ends, child) in enumerate(edges):
            flags = (0x80 if ends else 0) | (0x40 if i + 1 == len(edges) else 0)
            if rank[letter] < 63:
                out.append(flags | rank[letter])
            else:
                out += bytes([flags | 63, rank[letter]])
            distance = 0 if child == empty else here - start[child]
            while distance >= 0x80:
                out.append((distance & 0x7F) | 0x80)
                distance >>= 7
            out.append(distance)
    header = b"PLUMWRD1" + struct.pack("<IH", start[root], len(letters))
    return header + b"".join(struct.pack("<H", ord(letter)) for letter in letters) + bytes(out)


def main():
    source, output = sys.argv[1:3]
    words = read_words(source)
    data = encode(*automaton(words))
    with open(output, "wb") as file:
        file.write(data)
    print(f"{output}: {len(words)} words, {len(data)} bytes")


main()
