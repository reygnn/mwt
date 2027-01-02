#!/bin/sh
# The user's CPPFLAGS, CFLAGS and LDFLAGS must reach each line that builds mwt or
# mwt-esctest: CPPFLAGS and CFLAGS if it compiles a C file, and LDFLAGS if it links.
# Each is set to a mark here, and the marks must be in the lines of a dry run of make.
# Nothing is built. Run by make check.
cd "$(dirname "$0")/.." || exit 1
lines=$(make -n -B mwt mwt-esctest CC=CC_MARK CPPFLAGS=-DCPP_MARK CFLAGS=-DC_MARK \
	LDFLAGS=-Wl,LD_MARK 2>&1 | grep '^CC_MARK ') || { echo "buildflags: FAIL no line runs CC"; exit 1; }
fails=0
n=0
# has <line> <mark> <what>: fails if the line does not have the mark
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
