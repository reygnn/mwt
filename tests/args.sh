#!/bin/sh
# What mwt's command line does before it needs a compositor: -v, -h, bad options and
# geometries, font sizes out of range, a font that is not monospaced, no display, and a
# start without memory. Run by make check, and so by the CI. Checks that need a font are
# skipped if fontconfig finds none.
cd "$(dirname "$0")/.." || exit 1
MWT=${MWT:-./mwt}
OOM=${OOM:-./mwt-oom}
[ -x "$MWT" ] || { echo "args: $MWT not built"; exit 2; }
DIR=$(mktemp -d /tmp/mwt-args.XXXXXX) || exit 2
trap 'rm -rf "$DIR"' EXIT
# No compositor: the runtime directory has no socket.
export XDG_RUNTIME_DIR=$DIR WAYLAND_DISPLAY=nichtda
unset DISPLAY
fails=0 n=0

# run <exit code> <stderr pattern or -> <args...>
run() {
	want=$1 pat=$2
	shift 2
	n=$((n + 1))
	"$MWT" "$@" >"$DIR/out" 2>"$DIR/err" </dev/null
	rc=$?
	if [ "$rc" != "$want" ]; then
		echo "args: FAIL mwt $*: exit $rc, expected $want; $(head -1 "$DIR/err")"
		fails=$((fails + 1))
	elif [ "$pat" != - ] && ! grep -q -- "$pat" "$DIR/err"; then
		echo "args: FAIL mwt $*: stderr '$(head -1 "$DIR/err")', expected '$pat'"
		fails=$((fails + 1))
	fi
}

# The version from version.h, and then the commit of the build if git knows it.
version=$(sed -n 's/^#define MWT_VERSION "\([^"]*\)".*/\1/p' version.h)
[ -n "$version" ] || { echo "args: FAIL no MWT_VERSION in version.h"; exit 1; }
if commit=$(TZ=UTC0 git log -1 --format=%cd.%h --date=format-local:%Y%m%d.%H%M 2>/dev/null); then
	git diff --quiet HEAD || commit=$commit.dirty
	version=$version+$commit
fi
n=$((n + 1))
out=$("$MWT" -v 2>&1)
rc=$?
if [ "$rc" != 0 ] || [ "$out" != "mwt $version" ]; then
	echo "args: FAIL mwt -v: '$out', exit $rc, expected 'mwt $version', exit 0"
	fails=$((fails + 1))
fi
n=$((n + 1))
out=$("$MWT" -h 2>"$DIR/err")
rc=$?
case $out in
'usage: mwt'*) usage_out=1 ;;
*) usage_out= ;;
esac
if [ "$rc" != 0 ] || [ -z "$usage_out" ] || [ -s "$DIR/err" ]; then
	echo "args: FAIL mwt -h: exit $rc, '$(printf '%s\n' "$out" | head -1)' on stdout, expected usage and 0"
	fails=$((fails + 1))
fi
run 125 '^usage: mwt' -x
# -e must be a word of its own. -evim is no option of mwt, and does not run vim.
run 125 '^mwt: -e is a word of its own' -evim x
grep -q '^usage: mwt' "$DIR/err" || { echo "args: FAIL mwt -evim x: no usage"; fails=$((fails + 1)); }
run 125 '^usage: mwt' -g
# UTIL17
run 125 'app-id without blanks' -a 'my app'
run 125 'app-id without blanks' -a 'a:b'
# UTIL1. A geometry that mwt cannot read gives the usage. One out of range says so
# first. Both exit with 125, as without a display, so only the words tell them apart.
for g in 10x x 10 99999999999999999999x1 1x99999999999999999999 '80x24 ' 80X24; do
	run 125 '^usage: mwt' -g "$g"
done
for g in 0x0 -1x-1 80x0 4097x1 1x2049; do
	run 125 '^usage: mwt' -g "$g"
	grep -q '^mwt: -g takes 1x1 up to 4096x2048$' "$DIR/err" ||
		{ echo "args: FAIL mwt -g $g: no range on stderr"; fails=$((fails + 1)); }
done
# UTIL10. stdin is closed, and there is no /dev/null for it. The socket of the display
# would get fd 0.
if cc -std=c11 -shared -fPIC -o "$DIR/failnull.so" tests/failnull.c 2>/dev/null; then
	n=$((n + 1))
	LD_PRELOAD=$DIR/failnull.so ASAN_OPTIONS=verify_asan_link_order=0 \
		"$MWT" -g 80x24 >"$DIR/out" 2>"$DIR/err" <&-
	rc=$?
	if [ "$rc" != 125 ] || ! grep -q '^mwt: cannot open /dev/null: ' "$DIR/err"; then
		echo "args: FAIL mwt without /dev/null: exit $rc, '$(head -1 "$DIR/err")'"
		fails=$((fails + 1))
	fi
else
	echo "args: no cc, the check without /dev/null is skipped"
fi
if fc-match -f '%{file}' monospace 2>/dev/null | grep -q .; then
	run 125 'needs a buffer over 2 GiB' -g 4096x2048
	run 125 'out of range' -f 'monospace:size=100000'
	run 125 'cannot connect to Wayland display' -g 80x24
	run 125 'cannot connect to Wayland display' -g 1x1 -e true
	# -m takes no argument, alone or with others in its word.
	run 125 'cannot connect to Wayland display' -m
	run 125 'cannot connect to Wayland display' -mg 80x24
	# -e as a word of its own ends the options, also before a command that begins
	# with a dash.
	run 125 'cannot connect to Wayland display' -e -evim
	# A family that fontconfig does not know gives a warning if the font it gives
	# instead is proportional.
	case $(fc-match -f '%{spacing}' NoSuchFamilyMwt 2>/dev/null) in
	90 | 100 | 110) ;;
	*) run 125 'not monospaced' -f NoSuchFamilyMwt ;;
	esac
	# Without an xkb context, as without memory, mwt ends with a message and does
	# not crash.
	if cc -std=c11 -shared -fPIC -o "$DIR/failxkb.so" tests/failxkb.c 2>/dev/null; then
		n=$((n + 1))
		LD_PRELOAD=$DIR/failxkb.so ASAN_OPTIONS=verify_asan_link_order=0 \
			"$MWT" -g 80x24 >"$DIR/out" 2>"$DIR/err" </dev/null
		rc=$?
		if [ "$rc" != 125 ] || ! grep -q '^mwt: cannot create an xkb context' "$DIR/err"; then
			echo "args: FAIL mwt without an xkb context: exit $rc, '$(head -1 "$DIR/err")'"
			fails=$((fails + 1))
		fi
	else
		echo "args: no cc, the check without an xkb context is skipped"
	fi
	n=$((n + 1))
	"$MWT" -f monospace -g 80x24 >"$DIR/out" 2>"$DIR/err" </dev/null
	# mwt got to the display, and so past the font, where the warning would have
	# come.
	if grep -q 'not monospaced' "$DIR/err" || ! grep -q 'cannot connect to Wayland display' "$DIR/err"; then
		echo "args: FAIL mwt -f monospace warns or ends early: $(head -1 "$DIR/err")"
		fails=$((fails + 1))
	fi
	# Each allocation of the start fails in turn. mwt must end there and say why. If
	# it went on, it would get to the display.
	if [ -x "$OOM" ]; then
		i=0
		while i=$((i + 1)) && [ "$i" -lt 1000 ]; do
			MWT_FAIL_ALLOC=$i "$OOM" -g 4x2 >"$DIR/out" 2>"$DIR/err" </dev/null
			rc=$?
			grep -q '^failalloc: none failed' "$DIR/err" && break
			n=$((n + 1))
			if [ "$rc" != 125 ] || ! grep -Eq '^mwt: (out of memory|cannot load font)$' "$DIR/err"; then
				echo "args: FAIL allocation $i of the start failed: exit $rc, '$(head -1 "$DIR/err")'"
				fails=$((fails + 1))
			fi
		done
		if [ "$i" -lt 20 ]; then
			echo "args: FAIL only $((i - 1)) allocations of the start could fail"
			fails=$((fails + 1))
		fi
	else
		echo "args: $OOM not built, the start short of memory is skipped"
	fi
else
	echo "args: no font, the checks that need one are skipped"
fi
[ "$fails" = 0 ] && echo "args: all $n passed"
[ "$fails" = 0 ]
