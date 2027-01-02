#!/bin/bash
# make redraw: runs tests/redraw.py, random scenes with a build that compares each frame
# with a full redraw (-DMWT_CHECK_REDRAW), under a headless sway in Podman.
# REDRAW_SECONDS (120), REDRAW_SEED (random) and REDRAW_ONLY are passed on. mwc's
# sources are as in make evil.
set -u
cd "$(dirname "$0")/.." || exit 1
. tests/mwc-src.sh
podman build -q -t mwt-test -f tests/Containerfile tests >/dev/null || exit 1
podman run --rm --network=none --tmpfs /tmp/.X11-unix:mode=1777 \
	-e REDRAW_SECONDS="${REDRAW_SECONDS:-120}" -e REDRAW_SEED="${REDRAW_SEED:-}" -e REDRAW_ONLY="${REDRAW_ONLY:-}" \
	-v "$PWD:/src/mwt:ro" -v "$MWC_SRC:/src/mwc:ro" mwt-test bash -c '
mkdir -p ~/w/mwc; cp -r /src/mwt ~/w/mwt 2>/dev/null; cp -r /src/mwc/. ~/w/mwc/
cd ~/w/mwc && rm -rf build mwc .git
grep -q "<stdlib.h>" tests/vinput.c || sed -i "1i #include <stdlib.h>" tests/vinput.c
make -j"$(nproc)" build/vinput >/dev/null 2>&1 || { echo "vinput did not build"; exit 1; }
export VINPUT=$HOME/w/mwc/build/vinput
cd ~/w/mwt && make clean >/dev/null
CFLAGS="-O2 -g -DMWT_CHECK_REDRAW" make -j"$(nproc)" mwt 2>&1 | grep -E "warning|error"
tests/headless.sh tests/redraw.py 2>&1 | grep -E "^(FAIL|PASS|info|=== |Traceback|  )"
exit "${PIPESTATUS[0]}"'
