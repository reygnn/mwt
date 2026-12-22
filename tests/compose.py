#!/usr/bin/env python3
"""compose.h, the letters a base and a mark make (RULES.md VT47), against the
Unicode data Python has. Run by make check; with --write it writes the file.

In it is each character of the BMP whose canonical decomposition is a character
and a mark of U+0300 to U+036F and which NFC makes of the two again. Unicode
promises that no such pair is ever added for characters there are, nor one
changed, so another version of Python's data gives the same."""
import os
import sys
import unicodedata

PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'compose.h')
HEAD = """/* The letters a base and a mark of U+0300 to U+036F make (RULES.md VT47): in
 * composed by base and mark, as base, mark, letter; in apart by letter, as
 * letter, base, mark. Made by tests/compose.py --write from Unicode's canonical
 * decompositions; make check compares. */
#ifndef COMPOSE_H
#define COMPOSE_H

#include <stdint.h>

/* the most parts a letter comes apart into, base and marks */
#define COMPOSE_PARTS %d

static const uint16_t composed[][3] = {
"""
MID = """};

static const uint16_t apart[][3] = {
"""
TAIL = """};

#endif
"""


def pairs():
    for cp in range(0x80, 0x10000):
        d = unicodedata.decomposition(chr(cp)).split()
        if len(d) != 2 or d[0].startswith('<'):
            continue
        base, mark = (int(x, 16) for x in d)
        if 0x300 <= mark <= 0x36f and unicodedata.normalize('NFC', chr(base) + chr(mark)) == chr(cp):
            yield base, mark, cp


def parts(cp, of):
    """how many characters cp comes apart into"""
    return parts(of[cp][0], of) + 1 if cp in of else 1


def rows(triples):
    cells = ['{0x%04x,0x%04x,0x%04x},' % p for p in triples]
    return ''.join('\t' + ' '.join(cells[i:i + 4]) + '\n' for i in range(0, len(cells), 4))


def text():
    p = sorted(pairs())
    of = {c: (b, m) for b, m, c in p}
    return (HEAD % max(parts(c, of) for c in of) + rows(p) + MID +
            rows(sorted((c, b, m) for b, m, c in p)) + TAIL)


if sys.argv[1:] == ['--write']:
    with open(PATH, 'w') as f:
        f.write(text())
elif open(PATH).read() != text():
    sys.exit('compose: FAIL compose.h is not what Unicode %s gives; tests/compose.py --write'
             % unicodedata.unidata_version)
else:
    print('compose: compose.h has the %d pairs of Unicode' % len(list(pairs())))
