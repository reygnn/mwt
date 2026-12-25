#!/bin/bash
# Host side of `make evil`: builds the image and runs tests/container-run.sh in
# it, with the sources read-only and no network. mwc's sources are those of
# tests/mwc.commit (tests/mwc-src.sh).
# PODMAN is what builds and runs the containers, podman; the CI has docker.
#
# With sections given (tests/container.sh headless redraw) one
# container runs them. Without, the timing cases run first and alone, as other load would change
# what they measure; then the rest in four containers at once, each with pids
# of its own. EVIL_JOBS=1 runs everything in one container, in order.
set -u
cd "$(dirname "$0")/.." || exit 1
. tests/mwc-src.sh
PODMAN=${PODMAN:-podman}
"$PODMAN" build -q -t mwt-test -f tests/Containerfile tests >/dev/null || exit 1
box() {
	"$PODMAN" run --rm --network=none --tmpfs /tmp/.X11-unix:mode=1777 "$@"
}
# bash reads container-run.sh as it goes: from a copy, so that an edit to the
# sources meanwhile does not change what a running container does
LOGS=$(mktemp -d /tmp/mwt-evil.XXXXXX) || exit 1
trap 'rm -rf "$LOGS" "$MWC_TMP"' EXIT # mwc-src.sh's too
cp tests/container-run.sh "$LOGS/run.sh"
# What container-run.sh reads goes in where it is set here:
# REDRAW_SECONDS, REDRAW_SEED, XTERM_CASES, XTERM_MOST, XTERM_SEED.
PASS=()
for v in REDRAW_SECONDS REDRAW_SEED XTERM_CASES XTERM_MOST XTERM_SEED; do
	[ -n "${!v:-}" ] && PASS+=(-e "$v=${!v}")
done
ENVS=("${PASS[@]}")
in_box_copy() {
	box -v "$PWD:/src/mwt:ro" -v "$MWC_SRC:/src/mwc:ro" -v "$LOGS/run.sh:/run.sh:ro" \
		"${ENVS[@]}" mwt-test bash /run.sh "$@"
}
if [ $# -gt 0 ] || [ "${EVIL_JOBS:-4}" = 1 ]; then
	in_box_copy "$@"
	exit
fi
t0=$SECONDS
echo "##### alone: timing"
in_box_copy timing
fail=$?
SHARDS=("check replay" "test test_san evil_san=0/2" "evil_san=1/2 evil_mwc msan" "headless width redraw esctest")
pids=()
for i in "${!SHARDS[@]}"; do
	# shellcheck disable=SC2086 # the sections are words
	in_box_copy ${SHARDS[$i]} >"$LOGS/$i.log" 2>&1 &
	pids+=($!)
done
for i in "${!SHARDS[@]}"; do
	wait "${pids[$i]}" || fail=1
	echo "##### ${SHARDS[$i]}"
	cat "$LOGS/$i.log"
done
echo "##### $(((SECONDS - t0) / 60)) min"
[ "$fail" = 0 ] && echo "ALL PASS" || echo "SOMETHING FAILED"
exit "$fail"
