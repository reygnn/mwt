#!/usr/bin/env python3
"""RULES.md CHECK1: a rule named anywhere is one there is, and stands in one
place. A rule that goes, or gets another name, leaves its name behind in
comments, tests, mutants, KNOWN of tests/xterm.py and the other documents; this
says where. It does not ask that a rule is named.

A rule stands in RULES.md as a list item (- **VT24.**) or in a header at the
start of a line of a comment with its text behind it (SHELL8.), and all of a
module's in one of the two, RULES.md 1.2. -l lists them with their places, those
of a module with its name (-l LOOK).

A name of these (VT24) is read wherever it stands. One of RESIZE.md is a
letter and a number (J3, J3a), as much else is: it is read behind "RESIZE.md",
in the comments of the files that name them alone, and at the start of a mutant
of vt.c. Run by make check."""
import glob
import json
import os
import re
import sys

os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
TERMINAL = re.compile(r'VT(52|\d{3})')  # RULES.md 1.2: no rule's number has three digits
FILES = [f for p in ('*.c', '*.h', '*.md', 'Makefile', 'TODO', 'docs/*.md', 'tests/*.*',
                     '.github/workflows/*.yml') for f in sorted(glob.glob(p))]
ALONE = ('vt.c', 'vt.h', 'vt_priv.h', 'test_vt.c', 'test_resize.c', 'sel.c', 'test_sel.c', 'draw.c', 'mwt.c')


def read(name):
    with open(name, encoding='utf-8') as f:
        return f.read()


def module(rule):
    return rule.rstrip('0123456789')


stand = []  # each rule, its file, line and first words
for f, form in [('docs/RULES.md', r'^- \*\*([A-Z]{2,}\d+)\.(.*)')] + [
        (h, r'^(?:/\*| \*) ([A-Z]{2,}\d+)\. (?!\*/)(.*)') for h in sorted(glob.glob('*.h'))]:
    text = read(f)
    stand += [(m.group(1), f, text.count('\n', 0, m.start()) + 1, m.group(2).strip(' *'))
              for m in re.finditer(form, text, re.M)]
rules = {s[0] for s in stand}
if sys.argv[1:2] == ['-l']:
    for r, f, line, words in sorted(stand, key=lambda s: (module(s[0]), int(s[0][len(module(s[0])):]))):
        if sys.argv[2:] in ([], [module(r)]):
            print('%-8s %-20s %s' % (r, '%s:%d' % (f, line), words))
    sys.exit()
wrong = ['%s stands more than once: %s' % (r, ' and '.join(s[1] for s in stand if s[0] == r))
         for r in sorted(rules) if sum(s[0] == r for s in stand) > 1]
for m in sorted({module(r) for r in rules}):
    at = sorted({s[1] for s in stand if module(s[0]) == m})
    if len(at) > 1:
        wrong.append('the rules of %s stand in more than one file: %s' % (m, ' and '.join(at)))
    elif at[0] not in ('docs/RULES.md', m.lower() + '.h'):
        wrong.append('the rules of %s stand in %s' % (m, at[0]))
for w in wrong:
    print('rule_names: FAIL ' + w)
doc = read('docs/RESIZE.md')
resize = set(re.findall(r'^\| ([A-Z]\d+) \|', doc, re.M))
for r in re.finditer(r'^- \*\*([A-Z]\d+)\.(.*?)(?=^- \*\*|^#|\Z)', doc, re.M | re.S):
    resize |= {r.group(1)} | {r.group(1) + s for s in re.findall(r'^  - \(([a-z])\)', r.group(2), re.M)}
if len(rules) < 100 or len(resize) < 30:
    sys.exit('rule_names: %d rules read from RULES.md and the headers, %d from RESIZE.md' %
             (len(rules), len(resize)))
ours = re.compile(r'\b(?:%s)\d+\b' % '|'.join(sorted({module(r) for r in rules})))
theirs = r'[%s]\d+[a-z]?' % ''.join(sorted({r[0] for r in resize}))

stale = set()
for f in FILES:
    text = read(f)
    names = [(m.start(), m.group(0), 'RULES.md') for m in ours.finditer(text)
             if m.group(0) not in rules and not TERMINAL.fullmatch(m.group(0))]
    names += [(m.start(1), m.group(1), 'RESIZE.md')
              for m in re.finditer(r'\bRESIZE\.md[\s*#/]+(%s)\b' % theirs, text)]
    for c in re.finditer(r'/\*.*?\*/|//[^\n]*', text, re.S) if f in ALONE else ():
        # the C0 and C1 sets and bytes in hex (E0 80 9B) are no rules
        s = re.sub(r'\bC[01] control|\b[0-9A-F]{2}(?: [0-9A-F]{2})+\b',
                   lambda m: ' ' * len(m.group(0)), c.group(0))
        names += [(c.start() + m.start(), m.group(0), 'RESIZE.md')
                  for m in re.finditer(r'\b%s\b' % theirs, s)]
    stale |= {(f, text.count('\n', 0, at) + 1, n, where) for at, n, where in names
              if where == 'RULES.md' or n not in resize}
muts = read('tests/mutants.json')
for m in json.loads(muts):
    for n in m['name'].split(' ')[0].split('/'):
        if re.fullmatch(theirs, n) and n not in resize:
            at = muts.index(json.dumps(m['name'], ensure_ascii=False))
            stale.add(('tests/mutants.json', muts.count('\n', 0, at) + 1, n, 'RESIZE.md'))
for f, line, n, where in sorted(stale):
    print('rule_names: FAIL %s:%d names %s, which is not in %s' %
          (f, line, n, 'docs/RESIZE.md' if where == 'RESIZE.md' else 'docs/RULES.md or a header'))
if stale or wrong:
    sys.exit(1)
print('rule_names: every rule named is in RULES.md, RESIZE.md or a header, and once')
