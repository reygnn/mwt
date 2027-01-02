#!/bin/bash
# make fuzz: runs a fuzzer with libFuzzer for FUZZ_TIME seconds (600). vt and draw
# use all cores, and sel one process.
#
#               fuzzer             corpus               begins with
#               tests/fuzz_vt.c    tests/fuzz/corpus    tests/fuzz-regress, tests/vt100
#   FUZZ=sel    tests/fuzz_sel.c   tests/fuzz/sel       tests/fuzz-sel-regress
#   FUZZ=draw   tests/fuzz_draw.c  tests/fuzz/draw      tests/fuzz-draw-regress
#
# tests/vt100 is there if make replay fetched it. FUZZ_DIR is used in place of
# tests/fuzz. Findings are named crash-*, timeout-*, oom-* or leak-*, and are in the
# corpus directory for sel and draw, and in tests/fuzz otherwise. ./fuzz_vt FILE replays
# one, and so do ./fuzz_sel and ./fuzz_draw for theirs. An input that takes more than
# five seconds is a finding too, as libFuzzer's own limit is 20 minutes.
#
# It runs on the host if that has clang with the fuzzer runtime, and otherwise in the
# container of make evil.
set -u
cd "$(dirname "$0")/.." || exit 1
FUZZ_DIR=${FUZZ_DIR:-tests/fuzz}
FUZZ=${FUZZ:-vt}
case $FUZZ in vt | sel | draw) ;; *) echo "fuzz: FUZZ is vt, sel or draw"; exit 1 ;; esac
mkdir -p "$FUZZ_DIR/corpus" "$FUZZ_DIR/sel" "$FUZZ_DIR/draw" || exit 1
has_fuzzer() {
	command -v clang >/dev/null &&
		echo 'int LLVMFuzzerTestOneInput(const char *d, unsigned long n) { return 0; }' |
		clang -x c -fsanitize=fuzzer -o /dev/null - >/dev/null 2>&1
}
if ! has_fuzzer; then
	echo "fuzz: no clang with libFuzzer here, running in the container"
	podman build -q -t mwt-test -f tests/Containerfile tests >/dev/null || exit 1
	# The sources are read-only. Only the fuzz directory is writable, so the corpus
	# and the findings stay on the host.
	exec podman run --rm --network=none --userns=keep-id \
		-e FUZZ_TIME="${FUZZ_TIME:-600}" -e FUZZ_DIR=/fuzz -e FUZZ="$FUZZ" \
		-v "$PWD:/src/mwt:ro" -v "$(realpath "$FUZZ_DIR"):/fuzz:rw" mwt-test \
		bash -c 'cp -r /src/mwt "$HOME/w" && exec "$HOME/w/tests/fuzz.sh"'
fi
# One process, as the parent of libFuzzer's -fork crashed with fuzz_sel once a job found
# an abort (GlobalEnv::secondsSinceProcessStartUp, clang 23).
if [ "$FUZZ" = sel ]; then
	make -s fuzz_sel || exit 1
	exec ./fuzz_sel -max_total_time="${FUZZ_TIME:-600}" -max_len=4096 -timeout=5 \
		-dict=tests/fuzz_vt.dict -artifact_prefix="$FUZZ_DIR/sel/" \
		"$FUZZ_DIR/sel" tests/fuzz-sel-regress
fi
if [ "$FUZZ" = draw ]; then
	make -s fuzz_draw || exit 1
	# One process for each core, all with the same corpus. Each has its log in
	# FUZZ_DIR (fuzz-N.log), which is printed when it ends. The parent of -fork
	# crashed here too, eight minutes into a run without a finding, and ended the
	# run.
	here=$PWD
	dir=$(realpath "$FUZZ_DIR")
	cd "$dir" || exit 1
	exec "$here/fuzz_draw" -jobs="$(nproc)" -workers="$(nproc)" -max_total_time="${FUZZ_TIME:-600}" \
		-max_len=2048 -timeout=5 -dict="$here/tests/fuzz_draw.dict" -artifact_prefix="$dir/draw/" \
		"$dir/draw" "$here/tests/fuzz-draw-regress"
fi
make -s fuzz_vt || exit 1
seeds=(tests/fuzz-regress)
[ -d tests/vt100/videos ] && seeds+=(tests/vt100/videos)
exec ./fuzz_vt -fork="$(nproc)" -max_total_time="${FUZZ_TIME:-600}" -max_len=4098 -timeout=5 \
	-dict=tests/fuzz_vt.dict -artifact_prefix="$FUZZ_DIR/" "$FUZZ_DIR/corpus" "${seeds[@]}"
