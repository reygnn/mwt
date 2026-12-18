#!/usr/bin/env python3
"""RESIZE.md A7: each rule of section 2 is named in a comment of vt.c or vt.h,
and in test_vt.c or test_resize.c; by its identifier or by a range that holds
it ("V1 to V4"). J3a to J3d count as named by J3 too. The invariants of 1.3
are not rules by A7.

RULES.md CHECK1: each rule of its section 2 is named in a comment of its
module's .c or .h and in the module's test; the VT core's in vt.c or vt.h
and in test_vt.c or test_resize.c; mwt.c's in mwt.c and in a black-box test
of tests/, and each of those in the name of a mutant of tests/mutants-ui.json.
A terminal's name (VT100) is none. Those files name no rule of their module that RULES.md does not
have. Lists what is missing and fails for it. vt.c, vt.h, sel.c, draw.c, mwt.c
and their tests name no rule of RESIZE.md that it does not have.

RULES.md CHECK8: the code of mwt.c, draw.c and sel.c, their comments apart, names no
mark of the VT core by its field (vt.dirty, vt.shift_*): they go through the
functions of VT44."""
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
    if len(out) < 30:
        sys.exit('a7: only %d rules read from docs/RESIZE.md' % len(out))
    return out


def module_rules():
    """The rules of docs/RULES.md section 2, in order: (name, module)."""
    doc = read('docs/RULES.md')
    m = re.search(r'^## 2\. .*?(?=^## 3\. )', doc, re.M | re.S)
    if not m:
        sys.exit('a7: no section 2 in docs/RULES.md')
    out = [(r.group(1) + r.group(2), r.group(1).lower())
           for r in re.finditer(r'^- \*\*([A-Z]{2,})(\d+)\.\*\*', m.group(0), re.M)]
    if len(out) < 100:
        sys.exit('a7: only %d rules read from docs/RULES.md' % len(out))
    if len(set(out)) != len(out):
        sys.exit('a7: a rule twice in docs/RULES.md')
    return out


TERMINALS = {'VT52', 'VT100', 'VT102', 'VT220', 'VT320', 'VT420', 'VT520'}


def comments(text):
    return ' '.join(re.findall(r'/\*.*?\*/|//[^\n]*', text, re.S))


def names(text):
    # "C1 controls" are the C1 set of ECMA-48, not rule C1
    text = re.sub(r'\bC1 control', '', text)
    # and VT100 a terminal, not a rule of the VT core (RULES.md 1.2)
    text = re.sub(r'\b(%s)\b' % '|'.join(TERMINALS), '', text)
    found = set(re.findall(r'\b([A-Z]+\d+[a-z]?)\b', text))
    for m in re.finditer(r'\b([A-Z]+)(\d+)\s+to\s+(?:\1)?(\d+)\b', text):
        found.update(m.group(1) + str(k)
                     for k in range(int(m.group(2)), int(m.group(3)) + 1))
    return found


MARKS = re.compile(r'(?:->|\.)\s*(dirty|shift_n|shift_top|shift_bot)\b')
LEX = re.compile(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'', re.S)


def code_only(text):
    """C text with its comments and string and character literals blanked,
    line breaks kept: a "/*" in a string starts no comment."""
    return LEX.sub(lambda m: re.sub(r'[^\n]', ' ', m.group(0)), text)


def marks_in(text):
    """CHECK8: (line, field) for each mark the code of text takes by its
    field, by -> or by ., over line breaks too; the line is the field's."""
    code = code_only(text)
    return [(code.count('\n', 0, m.start(1)) + 1, m.group(1))
            for m in MARKS.finditer(code)]


# each form a field is taken by, and what is no code
CHECK8_CASES = [
    ('vt->dirty[y] = true;', [(1, 'dirty')]),
    ('(*vt).dirty[y] = true;', [(1, 'dirty')]),
    ('t.vt[0].shift_n = 0;', [(1, 'shift_n')]),
    ('x = vt ->\n    shift_top;', [(2, 'shift_top')]),
    ('a;\nb = vt\n  .shift_bot;', [(3, 'shift_bot')]),
    ('s = "http://x"; vt->dirty[0] = 1;', [(1, 'dirty')]),
    ('s = "/*"; vt->dirty[0] = 1; /* */', [(1, 'dirty')]),
    ('c = \'"\'; vt->dirty[0] = 1; s = "";', [(1, 'dirty')]),
    ('/* vt->dirty */ // vt.shift_n\n', []),
    ('s = "vt->dirty \\" vt.shift_n";', []),
    ('vt->dirty_rows; vt_marked(vt, y);', []),
]


def marks_by_field():
    """CHECK8: (file, line, field) for each mark mwt.c, draw.c or sel.c takes
    by its field."""
    return [(f, n, field) for f in ('mwt.c', 'draw.c', 'sel.c')
            for n, field in marks_in(read(f))]


def black_box():
    """The black-box tests, where mwt.c's rules are held: those a UI mutant
    runs, the last script of its command; not the harness around them."""
    import json
    out = set()
    for m in json.loads(read('tests/mutants-ui.json')):
        for cmd in m['run']:
            found = re.findall(r'tests/[\w-]+\.(?:py|sh)\b', cmd)
            if found:
                out.add(found[-1])
    return tuple(sorted(out))


def places(mod):
    """Where a rule of mod is named: (files, comments only) for its code and
    for its test."""
    if mod == 'vt':
        return ((('vt.c', 'vt.h'), True), (('test_vt.c', 'test_resize.c'), False))
    if mod == 'mwt':
        return ((('mwt.c',), True), (black_box(), False))
    return (((mod + '.c', mod + '.h'), True), (('test_' + mod + '.c',), False))


def main():
    code = names(comments(read('vt.c')) + comments(read('vt.h')))
    test = names(read('test_vt.c') + read('test_resize.c'))
    bad = 0
    for r in rules():
        keys = {r, r[:2]} if r.startswith('J3') else {r}
        for where, seen in (('vt.c or vt.h', code), ('test_vt.c or test_resize.c', test)):
            if not keys & seen:
                print('a7: %s is not named in %s' % (r, where))
                bad += 1
    cache = {}

    def seen(files, only_comments):
        key = (files, only_comments)
        if key not in cache:
            text = ''
            for f in files:
                if not os.path.exists(os.path.join(D, f)):
                    continue
                t = read(f)
                text += comments(t) if only_comments else t
            cache[key] = names(text)
        return cache[key]
    import json
    ui = [m['name'].split(' ')[0].split('/') for m in json.loads(read('tests/mutants-ui.json'))]
    for r, mod in module_rules():
        for files, only_comments in places(mod):
            if r not in seen(files, only_comments):
                print('a7: %s is not named in %s' % (r, ' or '.join(files) if mod != 'mwt' else
                                                      files[0] if only_comments else 'a black-box test'))
                bad += 1
        # make mutants checks the headless modules' (CHECK2); mwt.c's are UI mutants
        if mod == 'mwt' and not any(r in head for head in ui):
            print('a7: no mutant of tests/mutants-ui.json breaks %s' % r)
            bad += 1
    # and no name of a rule that RULES.md does not have, a typo or a stale one
    known = set(r for r, _ in module_rules())
    mods = sorted(set(m for _, m in module_rules()))
    for mod in mods:
        files = [f for fs, _ in places(mod) for f in fs]
        files += ['tests/mutants-ui.json'] if mod == 'mwt' else []
        for f in files:
            if not os.path.exists(os.path.join(D, f)):
                continue
            for n in sorted(set(re.findall(r'\b(%s\d+)\b' % mod.upper(), read(f)))):
                if n not in known and n not in TERMINALS:
                    print('a7: %s names %s, which docs/RULES.md does not have' % (f, n))
                    bad += 1
    # and no name of a rule that RESIZE.md does not have, a typo or a stale one
    doc = read('docs/RESIZE.md')
    have = set(re.findall(r'\*\*([A-Z]\d+)\.\*\*', doc)) | set(rules())
    have |= set(re.findall(r'^\| (S\d+) \|', doc, re.M))
    fam = ''.join(sorted(set(r[0] for r in have)))
    for f in ('vt.c', 'vt.h', 'test_vt.c', 'test_resize.c', 'sel.c', 'test_sel.c', 'draw.c',
              'mwt.c'):
        # in comments; the C0 and C1 sets and bytes in hex (E0 80 9B) are no rules
        text = re.sub(r'\bC[01] control', '', comments(read(f)))
        text = re.sub(r'\b[0-9A-F]{2}(?: [0-9A-F]{2})*(?: [0-9]{2})(?: [0-9A-F]{2})*\b', '', text)
        for n in sorted(set(re.findall(r'\b([%s]\d+[a-z]?)\b' % fam, text))):
            if n not in have:
                print('a7: %s names %s, which docs/RESIZE.md does not have' % (f, n))
                bad += 1
    for text, want in CHECK8_CASES:
        got = marks_in(text)
        if got != want:
            print('a7: CHECK8 finds %r in %r, not %r' % (got, text, want))
            bad += 1
    for f, n, field in marks_by_field():
        print('a7: %s:%d takes vt.%s by the field, not as VT44 says (CHECK8)' % (f, n, field))
        bad += 1
    if bad:
        sys.exit(1)
    print('a7: every rule of RESIZE.md is named in vt.c and in a test, '
          'every rule of RULES.md in its module and its test; mwt.c, draw.c and sel.c '
          'take the marks through their functions')


if __name__ == '__main__':
    main()
