# tests/vinput.sh - builds mwc's vinput from a copy of /src/mwc and sets VINPUT. Sourced
# by the container side of make oldwayland and make fonts. It uses mwc's own Makefile,
# as a recipe here was soon out of date. These images have no wlroots, and mwc's
# Makefile asks for all of mwc's dependencies before any target. With PKGS= it asks only
# for wayland-protocols and wayland-scanner, and for what vinput needs (VINPUT_PKGS:
# libei and libsystemd, which both Containerfiles have).
mkdir -p ~/w/mwc && cp -r /src/mwc/. ~/w/mwc/ || exit 1
(cd ~/w/mwc && rm -rf build mwc .git &&
	make -j"$(nproc)" PKGS= build/vinput 2>&1 | grep -E 'warning|error|\*\*\*')
[ -x ~/w/mwc/build/vinput ] || { echo "vinput did not build"; exit 1; }
export VINPUT=$HOME/w/mwc/build/vinput
