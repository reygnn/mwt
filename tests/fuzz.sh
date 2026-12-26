#!/bin/bash
# make fuzz: tests/fuzz_vt.c under libFuzzer for FUZZ_TIME seconds (600) on all
# cores; with FUZZ=sel tests/fuzz_sel.c, its corpus in tests/fuzz/sel; with
# FUZZ=draw tests/fuzz_draw.c, its corpus in tests/fuzz/draw, starting from the
# scenes in tests/fuzz-draw-regress. An input that takes over five seconds is a
# finding (timeout-*): libFuzzer's own limit is 20 minutes. With clang and its
# fuzzer runtime on the host it runs there, otherwise in the container of make
# evil, which has both. Either way the corpus grows in tests/fuzz/corpus
# (FUZZ_DIR) and a finding is written to tests/fuzz/crash-* (or timeout-, oom-,
# leak-); ./fuzz_vt FILE replays one. Starts from tests/vt100 if make replay
# fetched it, and always from the inputs kept in tests/fuzz-regress.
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
	# The sources read-only, only the fuzz directory writable, so the corpus and
	# the findings stay on the host.
	exec podman run --rm --network=none --userns=keep-id \
		-e FUZZ_TIME="${FUZZ_TIME:-600}" -e FUZZ_DIR=/fuzz -e FUZZ="$FUZZ" \
		-v "$PWD:/src/mwt:ro" -v "$(realpath "$FUZZ_DIR"):/fuzz:rw" mwt-test \
		bash -c 'cp -r /src/mwt "$HOME/w" && exec "$HOME/w/tests/fuzz.sh"'
fi
# One process: libFuzzer's -fork crashed in its own parent with this harness
# (GlobalEnv::secondsSinceProcessStartUp, clang 23) once a job found an abort.
if [ "$FUZZ" = sel ]; then
	make -s fuzz_sel || exit 1
	exec ./fuzz_sel -max_total_time="${FUZZ_TIME:-600}" -max_len=4096 -timeout=5 \
		-dict=tests/fuzz_vt.dict -artifact_prefix="$FUZZ_DIR/sel/" \
		"$FUZZ_DIR/sel" tests/fuzz-sel-regress
fi
if [ "$FUZZ" = draw ]; then
	make -s fuzz_draw || exit 1
	# A process a core, each for itself over the one corpus and its log in
	# FUZZ_DIR (fuzz-N.log), said when it ends: -fork's parent crashed here
	# too, eight minutes into a run without a finding, and the run was over.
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
