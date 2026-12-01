#!/bin/bash
# Container side of `make evil`: builds from copies of the sources, then runs
# everything and fails if anything did. The layout tests need a vinput that takes
# XKB layouts as a third argument, as mwc's does since 584f35d.
set -u
fail=0
mkdir -p ~/w/mwc
cp -r /src/mwt ~/w/mwt
cp -r /src/mwc/. ~/w/mwc/
cd ~/w/mwc && rm -rf build mwc .git
# An older vinput would ignore the layout, and the layout tests would pass with "us".
grep -q 'WIDTH HEIGHT \[LAYOUTS\]' tests/vinput.c ||
	{ echo "FAIL: mwc's vinput takes no layouts (mwc 584f35d or later)"; exit 1; }
grep -q '<stdlib.h>' tests/vinput.c || sed -i '1i #include <stdlib.h>' tests/vinput.c
make -j"$(nproc)" mwc build/vinput build/xdgc >/dev/null 2>&1 || { echo "mwc did not build"; exit 1; }
export MWC=$HOME/w/mwc/mwc VINPUT=$HOME/w/mwc/build/vinput XDGC=$HOME/w/mwc/build/xdgc VIN_LAYOUTS=1
cd ~/w/mwt || exit 1
# make mutants-ui: only the mutants of mwt.c against the black-box tests
if [ "${1:-}" = mutants-ui ]; then
	MUTANTS_JSON=tests/mutants-ui.json MUTANTS_JOBS=${MUTANTS_JOBS:-2} python3 tests/mutants.py
	exit
fi
SAN="-O1 -g -fsanitize=address,undefined"
build() {
	make clean >/dev/null
	CFLAGS="$1" LDFLAGS="$2" make -j"$(nproc)" 2>&1 | grep -E 'warning|error'
	[ -x mwt ] || { echo "mwt did not build"; exit 1; }
}
echo "=== make check ==="
make check 2>&1 | grep -E 'checks passed|inputs passed|FAIL|fuzz_vt:|ERROR|^a7:'
[ "${PIPESTATUS[0]}" = 0 ] || fail=1
# No network in here: the files come with the sources if `tests/replay.sh
# --fetch` ran on the host, otherwise this is skipped.
echo "=== mutants, all ==="
make mutants ALL=1 2>&1 | grep -vE '^caught'
[ "${PIPESTATUS[0]}" = 0 ] || fail=1
echo "=== replay ==="
if [ -d tests/vt100/videos ]; then
	make test_replay >/dev/null && tests/replay.sh 2>&1 | grep -E '^(FAIL|replay:)|ERROR'
	[ "${PIPESTATUS[0]}" = 0 ] || fail=1
else
	echo "skipped: no tests/vt100 (tests/replay.sh --fetch on the host)"
fi
build "-O2 -g" ""
echo "=== make test ==="
tests/run.sh 2>&1 | grep -E '^(FAIL|PASS|info|=== |Traceback)'
[ "${PIPESTATUS[0]}" = 0 ] || fail=1
echo "=== evil: timing, without sanitizers ==="
ONLY="flood_ctrl_c flood_rss rep_flood paste_integrity paste_over_16mb low_memory soak" tests/evil.sh || fail=1
build "$SAN" "-fsanitize=address,undefined"
export ASAN_OPTIONS=detect_leaks=0
echo "=== make test, sanitizers ==="
tests/run.sh 2>&1 | grep -E '^(FAIL|PASS|info|=== |Traceback)'
[ "${PIPESTATUS[0]}" = 0 ] || fail=1
echo "=== evil under sway, sanitizers ==="
tests/evil.sh || fail=1
echo "=== evil under mwc, sanitizers ==="
tests/evil-mwc.sh || fail=1
echo "=== terminfo, keys, bell, links, wayland, pixel, mouse, keyboard, leaks, sanitizers ==="
make terminfo 2>&1 | grep -E '^(FAIL|PASS|=== )'
[ "${PIPESTATUS[0]}" = 0 ] || fail=1
tests/headless.sh tests/keys.py 2>&1 | grep -E '^(FAIL|PASS|info|=== |Traceback)'
[ "${PIPESTATUS[0]}" = 0 ] || fail=1
tests/headless.sh tests/bell.py 2>&1 | grep -E '^(FAIL|PASS|info|=== |Traceback)'
[ "${PIPESTATUS[0]}" = 0 ] || fail=1
tests/headless.sh tests/links.py 2>&1 | grep -E '^(FAIL|PASS|info|=== |Traceback)'
[ "${PIPESTATUS[0]}" = 0 ] || fail=1
SWAY_WAYLAND_DEBUG=1 tests/headless.sh tests/wayland.py 2>&1 | grep -E '^(FAIL|PASS|info|=== |Traceback)'
[ "${PIPESTATUS[0]}" = 0 ] || fail=1
tests/headless.sh tests/pixel.py 2>&1 | grep -E '^(FAIL|PASS|info|=== |Traceback)'
[ "${PIPESTATUS[0]}" = 0 ] || fail=1
tests/headless.sh tests/mouse.py 2>&1 | grep -E '^(FAIL|PASS|info|=== |Traceback)'
[ "${PIPESTATUS[0]}" = 0 ] || fail=1
tests/headless.sh tests/keyboard.py 2>&1 | grep -E '^(FAIL|PASS|info|=== |Traceback)'
[ "${PIPESTATUS[0]}" = 0 ] || fail=1
tests/headless.sh tests/leaks.py 2>&1 | grep -E '^(FAIL|PASS|info|=== |Traceback)'
[ "${PIPESTATUS[0]}" = 0 ] || fail=1
# A build that checks each frame against a full redraw, see check_redraw in mwt.c.
echo "=== pixel, each frame against a full redraw ==="
build "-O2 -g -DMWT_CHECK_REDRAW" ""
tests/headless.sh tests/pixel.py 2>&1 | grep -E '^(FAIL|PASS|info|=== |Traceback)'
[ "${PIPESTATUS[0]}" = 0 ] || fail=1
echo "=== random scenes, each frame against a full redraw ==="
REDRAW_SECONDS=${REDRAW_SECONDS:-120} tests/headless.sh tests/redraw.py 2>&1 | grep -E '^(FAIL|PASS|info|=== |Traceback|  )'
[ "${PIPESTATUS[0]}" = 0 ] || fail=1
# A report: much of what esctest covers mwt leaves out. Fails only if it did not
# run. Like the replay, it needs `tests/esctest.sh --fetch` on the host first.
echo "=== esctest (report only) ==="
if [ -d tests/esctest ]; then
	make mwt-esctest >/dev/null && tests/esctest.sh
	[ $? = 0 ] || fail=1
else
	echo "skipped: no tests/esctest (tests/esctest.sh --fetch on the host)"
fi
build "$SAN" "-fsanitize=address,undefined"
# Known gaps in character widths are only reported. A crash or a width.sh that
# could not run (its messages start with "width:") fails the run.
echo "=== width, sanitizers (GAPs report only) ==="
tests/width.sh >"$HOME/width.log" 2>&1
grep -E '^(GAP|CRASH|width:|===)' "$HOME/width.log"
grep -qE '^(CRASH|width:)' "$HOME/width.log" && fail=1
[ "$fail" = 0 ] && echo "ALL PASS" || echo "SOMETHING FAILED"
exit "$fail"
