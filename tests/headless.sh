#!/bin/bash
# Runs a Python test under a headless sway of its own, so that a running session is not
# touched: tests/headless.sh tests/pixel.py. tests/mwtlib.py is the other side of this.
# Needs sway, wtype, grim, tic, python3 and mwc's vinput.
set -u
cd "$(dirname "$0")/.." || exit 1
. tests/lib.sh
export MWT=${MWT:-$PWD/mwt}
export VINPUT=${VINPUT:-${MWC_DIR:-../mwc}/build/vinput}
export PYTHONDONTWRITEBYTECODE=1
for t in sway wtype grim tic python3; do
	command -v "$t" >/dev/null || { echo "FAIL: $t not installed"; exit 1; }
done
[ -x "$MWT" ] || { echo "FAIL: $MWT not built"; exit 1; }
[ -x "$VINPUT" ] || { echo "FAIL: $VINPUT not built (make build/vinput in mwc)"; exit 1; }

HARNESS_SHELL=/bin/sh harness_dir headless
# The pointer is hidden, so that it is in no screenshot.
sway_conf "seat * hide_cursor 100"
SWAY=
trap harness_cleanup EXIT
# With SWAY_WAYLAND_DEBUG sway also logs the protocol, for tests/wayland.py.
env ${SWAY_WAYLAND_DEBUG:+WAYLAND_DEBUG=server} sway -c "$DIR/sway.conf" >"$DIR/sway.log" 2>&1 &
SWAY=$!
sway_wait || { echo "FAIL: sway did not start"; exit 1; }
PYTHONPATH=$PWD/tests python3 "$@"
