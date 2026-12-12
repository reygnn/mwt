#!/bin/bash
# make gles: pixel.py and redraw.py with a build that checks each frame against a full redraw
# (-DMWT_CHECK_REDRAW), under a headless sway that draws with gles2 on the GPU.
# sway's GL renderer lets go of a buffer at once, so mwt draws into the one it
# showed last again: the path pixman, which make evil runs under, never takes.
# Needs /dev/dri/renderD128 and MWC_DIR, as make evil.
set -u
cd "$(dirname "$0")/.." || exit 1
[ -e /dev/dri/renderD128 ] || { echo "gles: no /dev/dri/renderD128"; exit 1; }
MWC_DIR=$(readlink -f "${MWC_DIR:-../../mwc}")
[ -f "$MWC_DIR/tests/vinput.c" ] || { echo "no mwc sources in $MWC_DIR (MWC_DIR)"; exit 1; }
podman build -q -t mwt-test -f tests/Containerfile tests >/dev/null || exit 1
exec podman run --rm --network=none --device /dev/dri/renderD128 --tmpfs /tmp/.X11-unix:mode=1777 \
	-e REDRAW_SECONDS="${REDRAW_SECONDS:-60}" \
	-v "$PWD:/src/mwt:ro" -v "$MWC_DIR:/src/mwc:ro" mwt-test bash -c '
mkdir -p ~/w/mwc && cp -r /src/mwt ~/w/mwt && cp -r /src/mwc/. ~/w/mwc/
cd ~/w/mwc && rm -rf build mwc .git
grep -q "<stdlib.h>" tests/vinput.c || sed -i "1i #include <stdlib.h>" tests/vinput.c
make -j"$(nproc)" build/vinput >/dev/null 2>&1 || { echo "vinput did not build"; exit 1; }
export VINPUT=$HOME/w/mwc/build/vinput
cd ~/w/mwt && make clean >/dev/null
CFLAGS="-O2 -g -DMWT_CHECK_REDRAW" make -j"$(nproc)" mwt 2>&1 | grep -E "warning|error"
MWT_RENDERER=gles2 tests/headless.sh tests/pixel.py 2>&1 | grep -E "^(FAIL|PASS|info|=== |Traceback)"
rc=${PIPESTATUS[0]}
REDRAW_SECONDS=${REDRAW_SECONDS:-60} MWT_RENDERER=gles2 tests/headless.sh tests/redraw.py 2>&1 | grep -E "^(FAIL|PASS|info|=== |Traceback|  )"
[ "${PIPESTATUS[0]}" = 0 ] && exit "$rc"
exit 1'
