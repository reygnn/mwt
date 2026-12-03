#!/bin/bash
# Host side of `make ubuntu`: the tests of tests/headless.sh under the sway of
# Ubuntu 24.04 (1.9) and 26.04 (1.11), tests/Containerfile.2404 and .2604, with
# the sources read-only and no network. tests/ubuntu.sh 2604 runs one of them,
# UBUNTU_TESTS="keys links" only those tests.
# MWC_DIR is mwc's source tree, for vinput and xdgc.
set -u
cd "$(dirname "$0")/.." || exit 1
MWC_DIR=$(readlink -f "${MWC_DIR:-../../mwc}")
[ -f "$MWC_DIR/tests/vinput.c" ] || { echo "no mwc sources in $MWC_DIR (MWC_DIR)"; exit 1; }
# bash reads the script as it goes: from a copy, so that an edit meanwhile
# does not change what a running container does
TMP=$(mktemp -d /tmp/mwt-ubuntu.XXXXXX) || exit 1
trap 'rm -rf "$TMP"' EXIT
cp tests/ubuntu-run.sh "$TMP/run.sh"
fail=0
for v in "${@:-2404 2604}"; do
	for r in $v; do
		[ -f "tests/Containerfile.$r" ] || { echo "no tests/Containerfile.$r"; exit 1; }
		podman build -q -t "mwt-test-$r" -f "tests/Containerfile.$r" tests >/dev/null || exit 1
		podman run --rm --network=none --tmpfs /tmp/.X11-unix:mode=1777 \
			-v "$PWD:/src/mwt:ro" -v "$MWC_DIR:/src/mwc:ro" -v "$TMP/run.sh:/run.sh:ro" \
			${UBUNTU_TESTS:+-e UBUNTU_TESTS} "mwt-test-$r" bash /run.sh || fail=1
	done
done
exit $fail
