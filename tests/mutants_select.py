#!/usr/bin/env python3
"""make mutants takes the modules whose tests are built from a changed file,
as the Makefile names them, through its variables too: version.h is in
$(VERSION_H) only. make mutants-ui takes the mutants a change touches
(ui_selected), each against the mwt of its own tree (ui_env). A mutant has
its place by its text as written, and white space apart where the file was
wrapped or indented anew (place, mutate). Run by make check."""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from mutants import SRC, modules_for, mutate, place, ui_env, ui_selected  # noqa: E402

MAKEFILE = open(os.path.join(SRC, 'Makefile'), encoding='utf-8').read()
CASES = [
    ({'version.h'}, {'vt.c', 'input.c', 'sel.c', 'paste.c', 'look.c', 'look.h', 'draw.c',
                     'util.c'}),
    ({'vt.h'}, {'vt.c', 'input.c', 'sel.c', 'paste.c', 'look.c', 'look.h', 'draw.c', 'util.c'}),
    ({'vt_priv.h'}, {'vt.c', 'input.c', 'sel.c', 'paste.c', 'look.c', 'look.h', 'draw.c',
                     'util.c'}),
    ({'paste.c'}, {'paste.c', 'clip.c', 'sel.c', 'shell.c', 'draw.c'}),
    ({'clip.c'}, {'clip.c'}),
    ({'clip_priv.h'}, {'clip.c'}),
    ({'shell_priv.h'}, {'shell.c', 'paste.c'}),
    ({'sel_priv.h'}, {'sel.c', 'paste.c', 'draw.c'}),
    ({'look.h'}, {'look.c', 'look.h', 'draw.c'}),
    ({'draw.h'}, {'draw.c'}),
    ({'draw_priv.h'}, {'draw.c'}),
    ({'tests/drawsim.h'}, {'draw.c'}),  # the window test_draw draws in
    ({'tests/selsame.h'}, {'sel.c', 'paste.c'}),  # how test_sel compares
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

# ui_selected finds a mutant's lines white space apart too: two's text, wrapped
# to three lines, is on lines 4 to 6
WRAPPED = {'mwt.c': 'a\nold one\nc\n\told\n\t\ttwo\nstill   two\nf\n'}
for what, hunks, want in (('wrapped, its last line', {'mwt.c': [(6, 6)]}, ['two']),
                          ('wrapped, far from it', {'mwt.c': [(9, 9)]}, [])):
    got = [m['name'] for m in ui_selected(M, WAS, {'mwt.c'}, hunks, WRAPPED)]
    if got != want:
        print('mutants_select: ui, %s: takes %s, not %s' % (what, got, want))
        bad += 1

# place and mutate: (what, the file, old, new, places, as written, the file mutated)
PLACE = [
    ('as written', 'if (a &&\n    b)\n', 'a &&\n    b', 'a', 1, True, 'if (a)\n'),
    ('as written, though it is there white space apart as well',
     'x = a  +  b;\ny = a + b;\n', 'a + b', 'a', 1, True, 'x = a  +  b;\ny = a;\n'),
    ('twice as written', 'a + b;\na + b;\n', 'a + b', 'a', 2, True, None),
    ('nowhere', 'a - b;\n', 'a + b', 'a', 0, False, None),
    ('wrapped anew', 'if (a &&\n\t\tb)\n', 'a && b', 'a', 1, False, 'if (a)\n'),
    ('joined to one line', 'if (a && b)\n', 'a &&\n    b', 'a', 1, False, 'if (a)\n'),
    ('indented anew, the white space at its ends the file\'s',
     '    if (x)\n        y = 1;\n', '\tif (x)\n\t\ty = 1;\n', '\tif (0)\n\t\ty = 1;\n', 1, False,
     '    if (0)\n\t\ty = 1;\n'),
    ('twice white space apart', 'a  + b;\na +  b;\n', 'a + b', 'a', 2, False, None),
    ('a blank where it had none', 'f (x);\n', 'f(x)', 'g(x)', 0, False, None),
    ('no part of a longer word less', 'a +b;\n', 'a + b', 'a', 0, False, None),
    ('taken out: the white space at its start the file\'s',
     'return a\n\t&& b;\n', ' && b', '', 1, False, 'return a\n\t;\n'),
    ('white space at its start: no end of a longer word', 'len = 1;\n', '\tn = 1;\n',
     '\tn = 2;\n', 0, False, None),
    ('white space at its end: no start of a longer word', 'f(a + bc);\n', 'a  + b ', 'a ',
     0, False, None),
    ('white space at its ends: the file\'s start and end', 'n = 1;', '\tn = 1;\n', '\tn = 2;\n',
     1, False, 'n = 2;'),
    ('taken out, with no white space at its ends', 'f(a  +  b, c);\n', 'a + b,', '', 1, False, 'f( c);\n'),
    ('the run without a change', 'a;\n', '', '', 0, True, 'a;\n'),
]
for what, src, old, new, n, written, want in PLACE:
    at, w = place(src, old)
    got = mutate(src, {'old': old, 'new': new}) if len(at) == 1 or not old else None
    if (len(at), w, got) != (n, written, want):
        print('mutants_select: place, %s: %d places, as written %s, mutated %r; not %d, %s, %r'
              % (what, len(at), w, got, n, written, want))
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
      'the mutants of mwt.c it touches, and runs them on their own mwt; a mutant has '
      'its place white space apart')
