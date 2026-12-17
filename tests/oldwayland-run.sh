#!/bin/bash
# Container side of `make oldwayland`: evil.sh's cases that flood the compositor
# with requests, against libwayland 1.22. A plain build: what fails here is the
# connection, not memory, and make evil has the sanitizers.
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
