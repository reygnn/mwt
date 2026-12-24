#!/bin/bash
# Container side of `make evil`: builds from copies of the sources, then runs the
# sections named, all of them in order without one, and fails if anything did.
# tests/container.sh runs them in several containers at once: each has its own
# pids, as evil.sh kills every mwt, sleep and yes it finds. evil_san=I/N runs
# every Nth case of evil.sh from the Ith. The layout tests need a vinput that
# takes XKB layouts as a third argument, as mwc's does.
set -u
fail=0
mkdir -p ~/w/mwc
cp -r /src/mwt ~/w/mwt
cp -r /src/mwc/. ~/w/mwc/
cd ~/w/mwc && rm -rf build mwc .git
make -j"$(nproc)" mwc build/vinput >/dev/null 2>&1 || { echo "mwc did not build"; exit 1; }
export MWC=$HOME/w/mwc/mwc VINPUT=$HOME/w/mwc/build/vinput VIN_LAYOUTS=1
cd ~/w/mwt || exit 1

SAN="-O1 -g -fsanitize=address,undefined"
built=none
# want <flags>: mwt built so, once for as long as the next section wants the same
want() {
	[ "$built" = "$1" ] && return
	local ld=
	[ "$1" = "$SAN" ] && ld="-fsanitize=address,undefined"
	make clean >/dev/null
	CFLAGS="$1" LDFLAGS="$ld" make -j"$(nproc)" 2>&1 | grep -E 'warning|error'
	[ -x mwt ] || { echo "mwt did not build"; exit 1; }
	built=$1
	if [ "$1" = "$SAN" ]; then export ASAN_OPTIONS=detect_leaks=0; else unset ASAN_OPTIONS; fi
}
# the status of what a pipe filtered
st() { [ "$1" = 0 ] || fail=1; }
headless() {
	local t
	for t in keys bell wayland pixel mouse keyboard emacs vim leaks; do
		if [ "$t" = wayland ]; then
			SWAY_WAYLAND_DEBUG=1 tests/headless.sh tests/$t.py 2>&1 | grep -E '^(FAIL|PASS|info|=== |Traceback)'
		else
			tests/headless.sh tests/$t.py 2>&1 | grep -E '^(FAIL|PASS|info|=== |Traceback)'
		fi
		st "${PIPESTATUS[0]}"
	done
}

section() {
	case $1 in
	check)
		echo "=== make check ==="
		make check 2>&1 | grep -E 'checks passed|inputs passed|FAIL|fuzz_vt:|ERROR'
		st "${PIPESTATUS[0]}"
		built=check ;;
	msan)
		# The unit tests and the kept fuzz findings under clang's
		# MemorySanitizer: a value read that was never set. Not test_input:
		# xkbcommon is not built with it, and what it sets counts as unset.
		# Its objects are cleaned away after, so no other section links them.
		echo "=== unit tests, MemorySanitizer ==="
		make clean >/dev/null
		local t=(test_vt test_look test_paste test_clip test_sel test_shell test_util test_box test_draw test_resize)
		make -j"$(nproc)" CC=clang SAN="-fsanitize=memory -fsanitize-memory-track-origins \
			-fno-sanitize-recover=all" "${t[@]}" fuzz_regress fuzz_sel_regress fuzz_draw_regress 2>&1 |
			grep -E 'error'
		for b in "${t[@]}"; do
			"./$b" 2>&1 | grep -E 'checks passed|rounds|FAIL|MemorySanitizer|^    #|SUMMARY'
			st "${PIPESTATUS[0]}"
		done
		./fuzz_regress tests/fuzz-regress/* 2>&1 | grep -E 'inputs passed|MemorySanitizer|^    #'
		st "${PIPESTATUS[0]}"
		./fuzz_sel_regress tests/fuzz-sel-regress/* 2>&1 | grep -E 'inputs passed|MemorySanitizer|^    #'
		st "${PIPESTATUS[0]}"
		./fuzz_draw_regress tests/fuzz-draw-regress/* 2>&1 | grep -E 'inputs passed|MemorySanitizer|^    #'
		st "${PIPESTATUS[0]}"
		make clean >/dev/null
		built=none ;;
	mutants)
		# those of the modules changed since the branch left main, all with ALL=1
		echo "=== mutants${ALL:+, all} ==="
		make mutants ${ALL:+ALL=1} 2>&1 | grep -vE '^caught'
		st "${PIPESTATUS[0]}" ;;
	mutants-ui)
		# those a change takes (ui_selected in tests/mutants.py), all with ALL=1
		echo "=== mutants of mwt.c against the black-box tests${ALL:+, all} ==="
		changed=-c
		[ -n "${ALL:-}" ] && changed=
		# shellcheck disable=SC2086 # no word when all
		MUTANTS_JSON=tests/mutants-ui.json MUTANTS_JOBS=${MUTANTS_JOBS:-4} \
			python3 tests/mutants.py $changed
		st $? ;;
	replay)
		# No network in here: the files come with the sources if
		# `tests/replay.sh --fetch` ran on the host, otherwise this is skipped.
		echo "=== replay ==="
		if [ -d tests/vt100/videos ]; then
			make test_replay >/dev/null && tests/replay.sh 2>&1 | grep -E '^(FAIL|replay:)|ERROR'
			st "${PIPESTATUS[0]}"
		else
			echo "skipped: no tests/vt100 (tests/replay.sh --fetch on the host)"
		fi ;;
	xterm)
		# The image's xterm is newer than the 390 KNOWN was made with: not
		# among the sections of make evil.
		echo "=== make xterm ==="
		make xterm 2>&1 | grep -vE '^cc '
		st "${PIPESTATUS[0]}" ;;
	test)
		want "-O2 -g"
		echo "=== make test ==="
		tests/run.sh 2>&1 | grep -E '^(FAIL|PASS|info|=== |Traceback)'
		st "${PIPESTATUS[0]}" ;;
	timing)
		want "-O2 -g"
		echo "=== evil: timing, without sanitizers ==="
		ONLY="flood_ctrl_c flood_rss rep_flood paste_integrity paste_over_16mb low_memory soak" tests/evil.sh
		st $? ;;
	test_san)
		want "$SAN"
		echo "=== make test, sanitizers ==="
		tests/run.sh 2>&1 | grep -E '^(FAIL|PASS|info|=== |Traceback)'
		st "${PIPESTATUS[0]}" ;;
	evil_san | evil_san=*)
		want "$SAN"
		local shard=${1#evil_san}
		echo "=== evil under sway, sanitizers${shard:+, cases ${shard#=}} ==="
		EVIL_SHARD=${shard#=} tests/evil.sh
		st $? ;;
	evil_mwc)
		want "$SAN"
		echo "=== evil under mwc, sanitizers ==="
		tests/evil-mwc.sh
		st $? ;;
	headless)
		want "$SAN"
		echo "=== terminfo, programs, keys, bell, wayland, pixel, mouse, keyboard, emacs, vim, leaks, sanitizers ==="
		make terminfo 2>&1 | grep -E '^(FAIL|PASS|=== )'
		st "${PIPESTATUS[0]}"
		make programs 2>&1 | grep -E '^(FAIL|PASS|info|=== )'
		st "${PIPESTATUS[0]}"
		headless ;;
	width)
		# Known gaps in character widths are only reported. A crash or a
		# width.sh that could not run (its messages start with "width:")
		# fails the run.
		want "$SAN"
		echo "=== width, sanitizers (GAPs report only) ==="
		tests/width.sh >"$HOME/width.log" 2>&1
		grep -E '^(GAP|CRASH|width:|===)' "$HOME/width.log"
		grep -qE '^(CRASH|width:)' "$HOME/width.log" && fail=1 ;;
	redraw)
		# A build that checks each frame against a full redraw, see
		# draw_check in draw.c.
		want "-O2 -g -DMWT_CHECK_REDRAW"
		echo "=== pixel, each frame against a full redraw ==="
		tests/headless.sh tests/pixel.py 2>&1 | grep -E '^(FAIL|PASS|info|=== |Traceback)'
		st "${PIPESTATUS[0]}"
		echo "=== random scenes, each frame against a full redraw ==="
		REDRAW_SECONDS=${REDRAW_SECONDS:-120} tests/headless.sh tests/redraw.py 2>&1 |
			grep -E '^(FAIL|PASS|info|=== |Traceback|  )'
		st "${PIPESTATUS[0]}" ;;
	py=*)
		# one of the Python tests alone: tests/container.sh py=mouse
		want "$SAN"
		echo "=== ${1#py=}, sanitizers ==="
		tests/headless.sh "tests/${1#py=}.py" 2>&1 | grep -E '^(FAIL|PASS|info|=== |Traceback)'
		st "${PIPESTATUS[0]}" ;;
	esctest)
		# A report: much of what esctest covers mwt leaves out. Fails only if
		# it did not run. Like the replay, it needs `tests/esctest.sh --fetch`
		# on the host first.
		echo "=== esctest (report only) ==="
		if [ -d tests/esctest ]; then
			# mwt-esctest takes the objects there are, all but mwt.o: draw.o
			# as the section before built it, with -DMWT_CHECK_REDRAW, called
			# a way callback this mwt.c does not set
			want "-O2 -g"
			make mwt-esctest >/dev/null && tests/esctest.sh
			st $?
		else
			echo "skipped: no tests/esctest (tests/esctest.sh --fetch on the host)"
		fi ;;
	*)
		echo "FAIL: no section $1"
		fail=1 ;;
	esac
}

# width before redraw: it takes the sanitizer build the sections before have
[ $# = 0 ] && set -- check mutants replay test timing test_san evil_san evil_mwc msan headless width redraw esctest
for s in "$@"; do
	t=$SECONDS
	section "$s"
	echo "--- $s: $((SECONDS - t)) s" # where the time of make evil goes
done
[ "$fail" = 0 ] && echo "ALL PASS" || echo "SOMETHING FAILED"
exit "$fail"
