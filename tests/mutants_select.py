#!/usr/bin/env python3
"""make mutants takes the modules whose tests are built from a changed file,
as the Makefile names them, through its variables too: version.h is in
$(VERSION_H) only. Run by make check."""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from mutants import SRC, modules_for  # noqa: E402

MAKEFILE = open(os.path.join(SRC, 'Makefile'), encoding='utf-8').read()
CASES = [
    ({'version.h'}, {'vt.c', 'input.c', 'sel.c', 'link.c', 'paste.c'}),
    ({'vt.h'}, {'vt.c', 'input.c', 'sel.c', 'link.c', 'paste.c', 'look.c'}),
    ({'paste.c'}, {'paste.c', 'sel.c', 'link.c', 'shell.c'}),
    ({'rc.c'}, {'rc.c', 'look.c'}),
    ({'README.md'}, set()),
]
bad = 0
for names, want in CASES:
    got = modules_for(names, MAKEFILE)
    if got != want:
        print('mutants_select: %s takes %s, not %s' % (' '.join(sorted(names)),
                                                    ' '.join(sorted(got)), ' '.join(sorted(want))))
        bad += 1
if bad:
    sys.exit(1)
print('mutants_select: each change takes the modules whose tests are built from it')
