#!/bin/bash
# make redraw: tests/redraw.py, random scenes with a build that checks each frame
# against a full redraw (-DMWT_CHECK_REDRAW), under a headless sway in Podman, as
# make evil. REDRAW_SECONDS (120), REDRAW_SEED (random) and REDRAW_ONLY go through. Needs MWC_DIR.
set -u
cd "$(dirname "$0")/.." || exit 1
MWC_DIR=$(readlink -f "${MWC_DIR:-../../mwc}")
[ -f "$MWC_DIR/tests/vinput.c" ] || { echo "no mwc sources in $MWC_DIR (MWC_DIR)"; exit 1; }
podman build -q -t mwt-test -f tests/Containerfile tests >/dev/null || exit 1
exec podman run --rm --network=none --tmpfs /tmp/.X11-unix:mode=1777 \
	-e REDRAW_SECONDS="${REDRAW_SECONDS:-120}" -e REDRAW_SEED="${REDRAW_SEED:-}" -e REDRAW_ONLY="${REDRAW_ONLY:-}" \
	-v "$PWD:/src/mwt:ro" -v "$MWC_DIR:/src/mwc:ro" mwt-test bash -c '
mkdir -p ~/w/mwc; cp -r /src/mwt ~/w/mwt 2>/dev/null; cp -r /src/mwc/. ~/w/mwc/
cd ~/w/mwc && rm -rf build mwc .git
grep -q "<stdlib.h>" tests/vinput.c || sed -i "1i #include <stdlib.h>" tests/vinput.c
make -j"$(nproc)" build/vinput >/dev/null 2>&1 || { echo "vinput did not build"; exit 1; }
export VINPUT=$HOME/w/mwc/build/vinput
cd ~/w/mwt && make clean >/dev/null
CFLAGS="-O2 -g -DMWT_CHECK_REDRAW" make -j"$(nproc)" mwt 2>&1 | grep -E "warning|error"
tests/headless.sh tests/redraw.py 2>&1 | grep -E "^(FAIL|PASS|info|=== |Traceback|  )"
exit "${PIPESTATUS[0]}"'
