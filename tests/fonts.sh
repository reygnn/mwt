#!/bin/bash
# Host side of `make fonts`: builds the image with fallback fonts
# (tests/Containerfile.fonts), then runs tests/fonts-run.sh
# in it, with the sources read-only and no network. mwc's sources are those of
# tests/mwc.commit (tests/mwc-src.sh).
set -u
cd "$(dirname "$0")/.." || exit 1
. tests/mwc-src.sh
podman build -q -t mwt-test-fonts -f tests/Containerfile.fonts tests >/dev/null || exit 1
podman run --rm --network=none --tmpfs /tmp/.X11-unix:mode=1777 \
	-v "$PWD:/src/mwt:ro" -v "$MWC_SRC:/src/mwc:ro" mwt-test-fonts bash /src/mwt/tests/fonts-run.sh "$@"
