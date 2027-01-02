#!/bin/sh
# What the scripts that run containers hand to them. tests/container.sh must pass on
# each variable that container-run.sh reads if it is set, and nothing if it is not.
# PODMAN must name what runs the containers. Each script must hand over mwc's sources of
# the commit that was asked for, and not what is checked out (tests/mwc-src.sh). No
# container runs: a podman and a docker on PATH only write down their arguments. Run by
# make check.
cd "$(dirname "$0")/.." || exit 1
DIR=$(mktemp -d /tmp/mwt-cenv.XXXXXX) || exit 2
trap 'rm -rf "$DIR"' EXIT
mkdir -p "$DIR/bin" "$DIR/mwc/tests"
: >"$DIR/mwc/tests/vinput.c"
cat >"$DIR/bin/podman" <<'POD'
#!/bin/sh
[ "$1" = run ] || exit 0
printf '%s\n' "$@" >>"$PODMAN_LOG"
# Writes down what is mounted as mwc's sources: the place, and its tests/vinput.c.
for a in "$@"; do
	case $a in
	*:/src/mwc:ro) echo "MWC_AT=${a%:/src/mwc:ro}"
		echo "MWC_MODE=$(stat -c %A "${a%:/src/mwc:ro}")"
		echo "MWC_HAS=$(cat "${a%:/src/mwc:ro}/tests/vinput.c")" ;;
	esac
done >>"$PODMAN_LOG"
exit 0
POD
cat >"$DIR/bin/docker" <<'POD'
#!/bin/sh
[ "$1" = run ] && printf '%s\n' ENGINE=docker "$@" >>"$PODMAN_LOG"
exit 0
POD
chmod +x "$DIR/bin/podman" "$DIR/bin/docker"
fails=0
# runs <want> <args of container.sh>: checks that each line of want is among the
# arguments of a podman run
runs() {
	want=$1
	shift
	: >"$DIR/log"
	env PATH="$DIR/bin:$PATH" PODMAN_LOG="$DIR/log" MWC_DIR="$DIR/mwc" MWC_COMMIT=worktree "$@" \
		tests/container.sh check >/dev/null 2>&1
	for w in $want; do
		grep -qx -- "$w" "$DIR/log" || {
			echo "container_env: FAIL $*: no $w"
			fails=$((fails + 1))
		}
	done
}
runs "REDRAW_SECONDS=5 REDRAW_SEED=7 XTERM_CASES=9 XTERM_MOST=7 XTERM_SEED=8" \
	REDRAW_SECONDS=5 REDRAW_SEED=7 XTERM_CASES=9 XTERM_MOST=7 XTERM_SEED=8
runs "" REDRAW_SECONDS= REDRAW_SEED= XTERM_CASES= XTERM_MOST= XTERM_SEED=
if grep -q -- '^REDRAW_SECONDS=\|^REDRAW_SEED=\|^XTERM_' "$DIR/log"; then
	echo "container_env: FAIL a variable not set went in"
	fails=$((fails + 1))
fi
# With PODMAN=docker, docker runs the containers, and without it podman does.
if grep -q '^ENGINE=docker$' "$DIR/log"; then
	echo "container_env: FAIL docker ran the container without PODMAN"
	fails=$((fails + 1))
fi
runs "ENGINE=docker REDRAW_SEED=7" PODMAN=docker REDRAW_SEED=7

# mwc's sources: a repository with two commits, and a change that is in neither.
REPO=$DIR/repo
mkdir -p "$REPO/tests"
: >"$REPO/Makefile"
git -C "$REPO" init -q 2>/dev/null || { echo "container_env: FAIL no git"; exit 1; }
commit() {
	echo "$1" >"$REPO/tests/vinput.c"
	git -C "$REPO" add -A
	git -C "$REPO" -c user.name=t -c user.email=t@t commit -q -m "$1"
}
commit one
ONE=$(git -C "$REPO" rev-parse HEAD)
commit two
echo three >"$REPO/tests/vinput.c"
mkdir -p "$DIR/badtar"
printf '#!/bin/sh\n%s "$@"\nexit 1\n' "$(command -v tar)" >"$DIR/badtar/tar"
chmod +x "$DIR/badtar/tar"
# src <script> <want> <MWC_COMMIT=...>: checks the vinput.c in what the script mounts
src() {
	: >"$DIR/log"
	env PATH="$DIR/bin:$PATH" PODMAN_LOG="$DIR/log" MWC_DIR="$REPO" "$3" "tests/$1" >"$DIR/out" 2>&1
	grep -qx "MWC_HAS=$2" "$DIR/log" || {
		echo "container_env: FAIL $1 with $3: mwc's sources are not those of $2: $(grep '^MWC_HAS=' "$DIR/log" | head -1) $(head -1 "$DIR/out")"
		fails=$((fails + 1))
	}
}
SCRIPTS="container.sh oldwayland.sh fonts.sh redraw.sh terms.sh"
[ -e /dev/dri/renderD128 ] && SCRIPTS="$SCRIPTS gles.sh"
for s in $SCRIPTS; do
	src "$s" one "MWC_COMMIT=$ONE"
	at=$(sed -n 's/^MWC_AT=//p' "$DIR/log" | head -1)
	if [ -z "$at" ] || [ -e "$at" ]; then
		echo "container_env: FAIL $s: the commit's sources stay behind in ${at:-no directory}"
		fails=$((fails + 1))
	fi
	grep -q '^MWC_MODE=d......r.x' "$DIR/log" || {
		echo "container_env: FAIL $s: the commit's sources are not for others to read: $(grep '^MWC_MODE=' "$DIR/log")"
		fails=$((fails + 1))
	}
	src "$s" three MWC_COMMIT=worktree
	# The user's own checkout must still be there after the script.
	grep -qx three "$REPO/tests/vinput.c" 2>/dev/null || {
		echo "container_env: FAIL $s with MWC_COMMIT=worktree: MWC_DIR is not left as it was"
		fails=$((fails + 1))
		echo three >"$REPO/tests/vinput.c"
	}
	# A tree that was cut short must not be used. This tar ends with an error after
	# it took some of it out.
	: >"$DIR/log"
	if env PATH="$DIR/badtar:$DIR/bin:$PATH" PODMAN_LOG="$DIR/log" MWC_DIR="$REPO" MWC_COMMIT="$ONE" \
		"tests/$s" >"$DIR/out" 2>&1 || [ -s "$DIR/log" ] || ! grep -q "could not be taken out" "$DIR/out"; then
		echo "container_env: FAIL $s: mwc's sources cut short go in: $(head -1 "$DIR/out")"
		fails=$((fails + 1))
	fi
	# Without MWC_COMMIT, the commit is that of tests/mwc.commit, which this
	# repository does not have. The caller may have set MWC_COMMIT, so it is unset.
	: >"$DIR/log"
	if env -u MWC_COMMIT PATH="$DIR/bin:$PATH" PODMAN_LOG="$DIR/log" MWC_DIR="$REPO" "tests/$s" >"$DIR/out" 2>&1 ||
		[ -s "$DIR/log" ] || ! grep -q "$(cat tests/mwc.commit) is not in the repository" "$DIR/out"; then
		echo "container_env: FAIL $s: a container without the commit of tests/mwc.commit: $(head -1 "$DIR/out")"
		fails=$((fails + 1))
	fi
done
case $(cat tests/mwc.commit) in
*[!0-9a-f]* | "") echo "container_env: FAIL tests/mwc.commit is no commit's full name"; fails=$((fails + 1)) ;;
esac
[ "$(wc -c <tests/mwc.commit)" = 41 ] || { echo "container_env: FAIL tests/mwc.commit is no commit's full name"; fails=$((fails + 1)); }
[ "$fails" = 0 ] && echo "container_env: what container-run.sh reads goes in where it is set, PODMAN runs it, and mwc's sources are those of the commit asked for"
[ "$fails" = 0 ]
