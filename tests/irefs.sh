#!/bin/bash
# Host side of make irefs. Runs tests/irefs.py in the image of make evil, which has
# valgrind, with the sources read-only and no network. BASE is as in make bench.
set -u
cd "$(dirname "$0")/.." || exit 1
podman build -q -t mwt-test -f tests/Containerfile tests >/dev/null || exit 1
# In the container, the sources belong to another user.
exec podman run --rm --network=none -e BASE="${BASE:-main}" \
	-e GIT_CONFIG_COUNT=1 -e GIT_CONFIG_KEY_0=safe.directory -e GIT_CONFIG_VALUE_0=/src/mwt \
	-v "$PWD:/src/mwt:ro" mwt-test python3 /src/mwt/tests/irefs.py
