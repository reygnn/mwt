#!/bin/sh
# What tests/container.sh hands to the container: each variable
# container-run.sh reads, where it is set, and nothing where it is not; and
# that PODMAN names what runs the containers. A podman of its own on PATH
# writes down its arguments, and so does a docker, with its name; no container
# runs. For make check.
cd "$(dirname "$0")/.." || exit 1
DIR=$(mktemp -d /tmp/mwt-cenv.XXXXXX) || exit 2
trap 'rm -rf "$DIR"' EXIT
mkdir -p "$DIR/bin" "$DIR/mwc/tests"
: >"$DIR/mwc/tests/vinput.c"
cat >"$DIR/bin/podman" <<'POD'
#!/bin/sh
[ "$1" = run ] && printf '%s\n' "$@" >>"$PODMAN_LOG"
exit 0
POD
cat >"$DIR/bin/docker" <<'POD'
#!/bin/sh
[ "$1" = run ] && printf '%s\n' ENGINE=docker "$@" >>"$PODMAN_LOG"
exit 0
POD
chmod +x "$DIR/bin/podman" "$DIR/bin/docker"
fails=0
# runs <want> <args of container.sh>: whether each line of want is among the
# arguments of a podman run
runs() {
	want=$1
	shift
	: >"$DIR/log"
	env PATH="$DIR/bin:$PATH" PODMAN_LOG="$DIR/log" MWC_DIR="$DIR/mwc" "$@" tests/container.sh mutants >/dev/null 2>&1
	for w in $want; do
		grep -qx -- "$w" "$DIR/log" || {
			echo "container_env: FAIL $*: no $w"
			fails=$((fails + 1))
		}
	done
}
runs "ALL=1 MUTANTS_JOBS=2 MUTANTS_BASE=x REDRAW_SECONDS=5 REDRAW_SEED=7" \
	ALL=1 MUTANTS_JOBS=2 MUTANTS_BASE=x REDRAW_SECONDS=5 REDRAW_SEED=7
runs "" ALL= MUTANTS_JOBS= MUTANTS_BASE= REDRAW_SECONDS= REDRAW_SEED=
if grep -q -- '^ALL=\|^MUTANTS_JOBS=\|^MUTANTS_BASE=\|^REDRAW_SECONDS=\|^REDRAW_SEED=' "$DIR/log"; then
	echo "container_env: FAIL a variable not set went in"
	fails=$((fails + 1))
fi
# PODMAN=docker: docker runs them, and podman without it
if grep -q '^ENGINE=docker$' "$DIR/log"; then
	echo "container_env: FAIL docker ran the container without PODMAN"
	fails=$((fails + 1))
fi
runs "ENGINE=docker ALL=1" PODMAN=docker ALL=1
[ "$fails" = 0 ] && echo "container_env: what container-run.sh reads goes in where it is set, and PODMAN runs it"
[ "$fails" = 0 ]
