#!/usr/bin/env python3
"""make mutants takes the modules whose tests are built from a changed file,
as the Makefile names them, through its variables too: version.h is in
$(VERSION_H) only. make mutants-ui takes the mutants a change touches
(ui_selected), each against the mwt of its own tree (ui_env). Run by make
check."""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from mutants import SRC, modules_for, ui_env, ui_selected  # noqa: E402

MAKEFILE = open(os.path.join(SRC, 'Makefile'), encoding='utf-8').read()
CASES = [
    ({'version.h'}, {'vt.c', 'vt.h', 'input.c', 'sel.c', 'paste.c'}),
    ({'vt.h'}, {'vt.c', 'vt.h', 'input.c', 'sel.c', 'paste.c', 'look.c', 'look.h'}),
    ({'paste.c'}, {'paste.c', 'sel.c', 'shell.c'}),
    ({'look.h'}, {'look.c', 'look.h'}),
    ({'README.md'}, set()),
]
bad = 0
for names, want in CASES:
    got = modules_for(names, MAKEFILE)
    if got != want:
        print('mutants_select: %s takes %s, not %s' % (' '.join(sorted(names)),
                                                    ' '.join(sorted(got)), ' '.join(sorted(want))))
        bad += 1

# ui_selected: mwt.c of six lines, a mutant on line 2, one on lines 4 and 5
SRCS = {'mwt.c': 'a\nold one\nc\nold two\nstill two\nf\n'}
ONE = {'file': 'mwt.c', 'name': 'one', 'old': 'old one', 'new': 'x', 'run': ['tests/headless.sh tests/bell.py']}
TWO = {'file': 'mwt.c', 'name': 'two', 'old': 'old two\nstill two', 'new': 'x',
       'run': ['tests/headless.sh tests/mouse.py']}
M = [ONE, TWO]
WAS = {json.dumps(m, sort_keys=True) for m in M}
UI = [
    ('nothing changed', set(), {}, WAS, []),
    ('a README', {'README.md'}, {}, WAS, []),
    ('the harness', {'tests/mwtlib.py'}, {}, WAS, ['one', 'two']),
    ('a new entry', {'tests/mutants-ui.json'}, {}, {json.dumps(ONE, sort_keys=True)}, ['two']),
    ('its test', {'tests/mouse.py'}, {}, WAS, ['two']),
    ('its line', {'mwt.c'}, {'mwt.c': [(2, 2)]}, WAS, ['one']),
    ('next to it', {'mwt.c'}, {'mwt.c': [(6, 6)]}, WAS, ['two']),
    ('far from both', {'mwt.c'}, {'mwt.c': [(8, 9)]}, WAS, []),
    ('a line removed after it', {'mwt.c'}, {'mwt.c': [(3, 2)]}, WAS, ['one']),
]
for what, names, hunks, was, want in UI:
    got = [m['name'] for m in ui_selected(M, was, names, hunks, SRCS)]
    if got != want:
        print('mutants_select: ui, %s: takes %s, not %s' % (what, got, want))
        bad += 1

# ui_env: a mutant's tests run its own mwt, also where the caller has MWT set
# to another build, which every mutant would otherwise survive or fail with
env = ui_env('/w/mwt', {'MWT': '/old/mwt', 'MWT_FAIL_FAST': '1', 'HOME': '/h'}, '-O0')
want = {'MWT': '/w/mwt/mwt', 'HOME': '/h', 'CFLAGS': '-O0'}
if env != want:
    print('mutants_select: ui_env gives %s, not %s' % (env, want))
    bad += 1
if bad:
    sys.exit(1)
print('mutants_select: each change takes the modules whose tests are built from it, '
      'the mutants of mwt.c it touches, and runs them on their own mwt')
