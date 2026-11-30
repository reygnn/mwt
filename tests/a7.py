#!/usr/bin/env python3
"""RESIZE.md A7: each rule of section 2 is named in a comment of vt.c or vt.h,
and in test_vt.c or test_reflow.c; by its identifier or by a range that holds
it ("V1 to V4"). J3a to J3d count as named by J3 too. The invariants of 1.3
are not rules by A7. Lists what is missing and fails for it."""
import os, re, sys

D = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')


def read(name):
    with open(os.path.join(D, name), encoding='utf-8') as f:
        return f.read()


def rules():
    doc = read('docs/RESIZE.md')
    m = re.search(r'^## 2\. .*?(?=^## 3\. )', doc, re.M | re.S)
    if not m:
        sys.exit('a7: no section 2 in docs/RESIZE.md')
    out = []
    for r in re.finditer(r'^- \*\*([A-Z]\d+)\.\*\*(.*?)(?=^- \*\*|\Z)',
                         m.group(0), re.M | re.S):
        subs = re.findall(r'^  - \(([a-z])\)', r.group(2), re.M)
        out += [r.group(1) + s for s in subs] or [r.group(1)]
    if len(out) < 40:
        sys.exit('a7: only %d rules read from docs/RESIZE.md' % len(out))
    return out


def comments(text):
    return ' '.join(re.findall(r'/\*.*?\*/|//[^\n]*', text, re.S))


def names(text):
    # "C1 controls" are the C1 set of ECMA-48, not rule C1
    text = re.sub(r'\bC1 control', '', text)
    found = set(re.findall(r'\b([A-Z]\d+[a-z]?)\b', text))
    for m in re.finditer(r'\b([A-Z])(\d+)\s+to\s+\1?(\d+)\b', text):
        found.update(m.group(1) + str(k)
                     for k in range(int(m.group(2)), int(m.group(3)) + 1))
    return found


def main():
    code = names(comments(read('vt.c')) + comments(read('vt.h')))
    test = names(read('test_vt.c') + read('test_reflow.c'))
    bad = 0
    for r in rules():
        keys = {r, r[:2]} if r.startswith('J3') else {r}
        for where, seen in (('vt.c or vt.h', code), ('test_vt.c or test_reflow.c', test)):
            if not keys & seen:
                print('a7: %s is not named in %s' % (r, where))
                bad += 1
    if bad:
        sys.exit(1)
    print('a7: every rule of RESIZE.md is named in vt.c and in a test')


if __name__ == '__main__':
    main()
