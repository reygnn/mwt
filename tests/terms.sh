#!/bin/bash
# Host side of make terms. Compares the mwt of the working tree, that of TERMS_REF
# (main) and other terminals: throughput (tests/terms-run.sh) and CPU in daily use
# (tests/terms-daily.sh). Runs in Podman under a headless sway, with the GPU if
# /dev/dri/renderD128 is there. TERMS, LOADS and ROUNDS pick what is measured. It only
# measures, and docs/PERFORMANCE.md has the results. The keys for emacs come from mwc's
# vinput. MWC_DIR is mwc's repository, and its sources are those of tests/mwc.commit
# (tests/mwc-src.sh).
set -u
cd "$(dirname "$0")/.." || exit 1
. tests/mwc-src.sh
podman build -q -t mwt-test -f tests/Containerfile tests >/dev/null || exit 1
podman build -q -t mwt-terms -f tests/Containerfile.terms tests >/dev/null || exit 1
gpu=()
[ -e /dev/dri/renderD128 ] && gpu=(--device /dev/dri/renderD128 -e GPU=1)
run() {
	podman run --rm --network=none --tmpfs /tmp/.X11-unix:mode=1777 "${gpu[@]}" \
		-e TERMS_REF="${TERMS_REF:-main}" -e TERMS="${TERMS:-}" -e LOADS="${LOADS:-}" \
		-e ROUNDS="${ROUNDS:-}" -v "$PWD:/src/mwt:ro" -v "$MWC_SRC:/src/mwc:ro" mwt-terms bash "/src/mwt/tests/$1"
}
run terms-run.sh && run terms-daily.sh
