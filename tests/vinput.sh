# tests/vinput.sh - sourced by the container side of make oldwayland and make
# fonts: mwc's vinput, built from a copy of /src/mwc by mwc's own Makefile,
# and VINPUT. A recipe of its own here went stale when vinput grew. Their
# images have no wlroots, and mwc's Makefile asks for all of mwc's
# dependencies before any target: PKGS= leaves it wayland-protocols and
# wayland-scanner to ask for, and vinput names its own (VINPUT_PKGS: libei and
# libsystemd, in both Containerfiles).
mkdir -p ~/w/mwc && cp -r /src/mwc/. ~/w/mwc/ || exit 1
(cd ~/w/mwc && rm -rf build mwc .git &&
	make -j"$(nproc)" PKGS= build/vinput 2>&1 | grep -E 'warning|error|\*\*\*')
[ -x ~/w/mwc/build/vinput ] || { echo "vinput did not build"; exit 1; }
export VINPUT=$HOME/w/mwc/build/vinput
