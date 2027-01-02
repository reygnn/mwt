#!/bin/bash
# Container side of make oldwayland. Runs the cases of evil.sh that flood the compositor
# with requests, with libwayland 1.22. It is a plain build, as this is about the
# connection. Memory errors are found by make evil, which has the sanitizers.
set -u
mkdir -p ~/w
cp -r /src/mwt ~/w/mwt
. /src/mwt/tests/vinput.sh
cd ~/w/mwt || exit 1
make clean >/dev/null
CFLAGS="-O2 -g" make -j"$(nproc)" mwt 2>&1 | grep -E 'warning|error'
[ -x mwt ] || { echo "mwt did not build"; exit 1; }
echo "=== libwayland $(pkg-config --modversion wayland-client), $(sway --version) ==="
ONLY="title_flood title_flood_stalled" tests/evil.sh
