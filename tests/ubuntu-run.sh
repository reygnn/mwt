#!/bin/bash
# Container side of `make ubuntu`: the tests of tests/headless.sh, with the
# sanitizers as in make evil, under the distribution's sway. What fails there
# because of that sway, not of mwt, is said at the test.
set -u
fail=0
mkdir -p ~/w/mwc
cp -r /src/mwt ~/w/mwt
cp -r /src/mwc/. ~/w/mwc/
# vinput and xdgc alone; MISSING= passes over the check for what mwc itself
# needs (wlroots, cairo, pango), which the image does not have.
cd ~/w/mwc && rm -rf build mwc .git || exit 1
make MISSING= build/vinput build/xdgc >/dev/null 2>&1 || { echo "FAIL: vinput or xdgc did not build"; exit 1; }
export VINPUT=$HOME/w/mwc/build/vinput XDGC=$HOME/w/mwc/build/xdgc
cd ~/w/mwt || exit 1
make clean >/dev/null
CFLAGS="-O1 -g -fsanitize=address,undefined" LDFLAGS="-fsanitize=address,undefined" \
	make -j"$(nproc)" mwt 2>&1 | grep -E 'warning|error'
[ -x mwt ] || { echo "FAIL: mwt did not build"; exit 1; }
export ASAN_OPTIONS=detect_leaks=0
. /etc/os-release
echo "=== $PRETTY_NAME, $(sway --version), libwayland $(pkg-config --modversion wayland-client) ==="
for t in ${UBUNTU_TESTS:-keys bell links wayland pixel mouse keyboard notice leaks}; do
	if [ "$t" = wayland ]; then
		SWAY_WAYLAND_DEBUG=1 tests/headless.sh tests/$t.py 2>&1 | grep -E '^(FAIL|PASS|info|=== |Traceback)'
	else
		tests/headless.sh tests/$t.py 2>&1 | grep -E '^(FAIL|PASS|info|=== |Traceback)'
	fi
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "FAIL: $t"; fail=1; }
done
exit $fail
