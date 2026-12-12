#!/bin/sh
# The user's CPPFLAGS, CFLAGS and LDFLAGS reach each line that builds mwt or
# mwt-esctest: CPPFLAGS and CFLAGS where it compiles a C file, LDFLAGS where it
# links. From make's dry run with marks in them and in CC; nothing is built.
# For make check.
cd "$(dirname "$0")/.." || exit 1
lines=$(make -n -B mwt mwt-esctest CC=CC_MARK CPPFLAGS=-DCPP_MARK CFLAGS=-DC_MARK \
	LDFLAGS=-Wl,LD_MARK 2>&1 | grep '^CC_MARK ') || { echo "buildflags: FAIL no line runs CC"; exit 1; }
fails=0
n=0
# has <line> <mark> <what>: the line has the mark, or it fails
has() {
	case " $1 " in
	*" $2 "*) ;;
	*) echo "buildflags: FAIL no $3: $1"; fails=$((fails + 1)) ;;
	esac
}
while IFS= read -r l; do
	n=$((n + 1))
	case "$l" in
	*" -c "* | *" mwt.c "*)
		has "$l" -DCPP_MARK CPPFLAGS
		has "$l" -DC_MARK CFLAGS ;;
	esac
	case "$l" in
	*" -o mwt "* | *" -o mwt-esctest "*) has "$l" -Wl,LD_MARK LDFLAGS ;;
	esac
done <<EOF
$lines
EOF
[ "$fails" -eq 0 ] || exit 1
echo "buildflags: the user's CPPFLAGS, CFLAGS and LDFLAGS in each of $n lines building mwt and mwt-esctest"
