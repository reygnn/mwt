#!/bin/sh
# What mwt's command line does before it needs a compositor: -v, -h, bad options
# and geometries, a font size out of range, a font that is not monospaced, and
# no display to connect to, and how it starts short of memory. For make check, so
# CI sees it. The checks that need a font are skipped where fontconfig finds none.
cd "$(dirname "$0")/.." || exit 1
MWT=${MWT:-./mwt}
OOM=${OOM:-./mwt-oom}
[ -x "$MWT" ] || { echo "args: $MWT not built"; exit 2; }
DIR=$(mktemp -d /tmp/mwt-args.XXXXXX) || exit 2
trap 'rm -rf "$DIR"' EXIT
# no compositor: a runtime directory without a socket in it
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

# The version from version.h, then the commit the build is from where git knows it.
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
# -e with more in its word: no option of mwt's, nor the command vim
run 125 '^mwt: -e is a word of its own' -evim x
grep -q '^usage: mwt' "$DIR/err" || { echo "args: FAIL mwt -evim x: no usage"; fails=$((fails + 1)); }
run 125 '^usage: mwt' -g
# UTIL17: no blank or colon in an app-id, as a Wayland app-id is a reverse-DNS name
run 125 'app-id without blanks' -a 'my app'
run 125 'app-id without blanks' -a 'a:b'
# UTIL1: a geometry mwt cannot read ends with the usage, one out of range says so
# first; both exit 125, as no display would, so the words tell them apart
for g in 10x x 10 99999999999999999999x1 1x99999999999999999999 '80x24 ' 80X24; do
	run 125 '^usage: mwt' -g "$g"
done
for g in 0x0 -1x-1 80x0 4097x1 1x2049; do
	run 125 '^usage: mwt' -g "$g"
	grep -q '^mwt: -g takes 1x1 up to 4096x2048$' "$DIR/err" ||
		{ echo "args: FAIL mwt -g $g: no range on stderr"; fails=$((fails + 1)); }
done
# stdin closed and no /dev/null for it (UTIL10): the display's socket would be 0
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
	# -m takes no argument, alone or with others in its word
	run 125 'cannot connect to Wayland display' -m
	run 125 'cannot connect to Wayland display' -mg 80x24
	# -e ends the options as a word of its own, also before a command with a dash
	run 125 'cannot connect to Wayland display' -e -evim
	# a family fontconfig does not know: a warning where it gives a proportional one
	case $(fc-match -f '%{spacing}' NoSuchFamilyMwt 2>/dev/null) in
	90 | 100 | 110) ;;
	*) run 125 'not monospaced' -f NoSuchFamilyMwt ;;
	esac
	# no xkb context, as short of memory: an end of its own, not a crash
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
	# it got to the display, so past the font: the warning would have come
	if grep -q 'not monospaced' "$DIR/err" || ! grep -q 'cannot connect to Wayland display' "$DIR/err"; then
		echo "args: FAIL mwt -f monospace warns or ends early: $(head -1 "$DIR/err")"
		fails=$((fails + 1))
	fi
	# Each allocation of the start failing in turn: mwt ends there and says why. One
	# that went on would come to the display.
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
