#!/bin/bash
# Host side of `make oldwayland`: builds the image (tests/Containerfile.2404) and
# runs tests/oldwayland-run.sh in it, with the sources read-only and no network.
# mwc's sources, for vinput, are those of tests/mwc.commit (tests/mwc-src.sh).
set -u
cd "$(dirname "$0")/.." || exit 1
. tests/mwc-src.sh
podman build -q -t mwt-test-2404 -f tests/Containerfile.2404 tests >/dev/null || exit 1
podman run --rm --network=none --tmpfs /tmp/.X11-unix:mode=1777 \
	-v "$PWD:/src/mwt:ro" -v "$MWC_SRC:/src/mwc:ro" mwt-test-2404 bash /src/mwt/tests/oldwayland-run.sh "$@"
