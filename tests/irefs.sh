#!/bin/bash
# Host side of `make irefs`: tests/irefs.py in the image `make evil` uses, which
# has valgrind, with the sources read-only and no network. BASE as make bench.
set -u
cd "$(dirname "$0")/.." || exit 1
podman build -q -t mwt-test -f tests/Containerfile tests >/dev/null || exit 1
# the sources are another user's in the container
exec podman run --rm --network=none -e BASE="${BASE:-main}" \
	-e GIT_CONFIG_COUNT=1 -e GIT_CONFIG_KEY_0=safe.directory -e GIT_CONFIG_VALUE_0=/src/mwt \
	-v "$PWD:/src/mwt:ro" mwt-test python3 /src/mwt/tests/irefs.py
