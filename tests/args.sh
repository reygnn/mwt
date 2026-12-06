#!/bin/sh
# What mwt's command line does before it needs a compositor: -v, -h, bad options
# and geometries, a font size out of range, a font that is not monospaced, and
# no display to connect to. For make check, so CI sees it. The checks that need
# a font are skipped where fontconfig finds none.
cd "$(dirname "$0")/.." || exit 1
MWT=${MWT:-./mwt}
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
run 125 '^usage: mwt' -g
# UTIL17: no blank in an app-id, which no mwtrc line could name (RC2)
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
if fc-match -f '%{file}' monospace 2>/dev/null | grep -q .; then
	run 125 'needs a buffer over 2 GiB' -g 4096x2048
	run 125 'out of range' -f 'monospace:size=100000'
	run 125 'cannot connect to Wayland display' -g 80x24
	run 125 'cannot connect to Wayland display' -g 1x1 -e true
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
else
	echo "args: no font, the checks that need one are skipped"
fi
# RC12: mwt -t checks the mwtrc and opens no window, and takes no other option
# out <text>: what the last run() printed on stdout
out() {
	if [ "$(cat "$DIR/out")" != "$1" ]; then
		echo "args: FAIL mwt -t: stdout '$(head -1 "$DIR/out")', expected '$1'"
		fails=$((fails + 1))
	fi
}
export XDG_CONFIG_HOME="$DIR/cfg"
rcfile=$XDG_CONFIG_HOME/mwt/mwtrc
run 0 - -t
out "no mwtrc at $rcfile"
mkdir -p "$XDG_CONFIG_HOME/mwt"
printf 'Mwt*foreground: #e5e5e5\nMwt*other*background: #000\n' >"$rcfile"
run 0 - -t
out "$rcfile: ok"
printf 'Mwt*other*background: nocolor\nnocolon\n' >"$rcfile"
run 1 ':1: background: not a color' -t
out "$rcfile: 2 bad lines"
rm "$rcfile" && mkdir "$rcfile"
run 125 "^mwt: $rcfile: not a regular file" -t
out ""
rmdir "$rcfile"
n=$((n + 1))
"$MWT" -t >/dev/full 2>"$DIR/err"
rc=$?
if [ "$rc" != 125 ] || ! grep -q '^mwt: stdout: ' "$DIR/err"; then
	echo "args: FAIL mwt -t >/dev/full: exit $rc, '$(head -1 "$DIR/err")', expected 125"
	fails=$((fails + 1))
fi
# with anything beside it: the usage and 125, before -v or -h acts (UTIL19)
for a in "-t -a x" "-a x -t" "-t true" "-v -t" "-h -t" "-vt"; do
	# shellcheck disable=SC2086 # the words of each case
	run 125 'takes no other option or command' $a
	grep -q '^usage: mwt' "$DIR/err" || {
		echo "args: FAIL mwt $a: no usage on stderr"
		fails=$((fails + 1))
	}
	out ""
done
[ "$fails" = 0 ] && echo "args: all $n passed"
[ "$fails" = 0 ]
