#!/bin/sh
# RULES.md CHECK8: what a module keeps, X_priv.h, only X.c includes and the tests
# that look inside. Every other module has its functions. Run by make check.
cd "$(dirname "$0")/.." || exit 1
bad=0
n=0
for h in *_priv.h; do
	[ -e "$h" ] || break
	n=$((n + 1))
	own=${h%_priv.h}.c
	[ -e "$own" ] || { echo "private: FAIL $h has no $own"; bad=1; }
	# not test_*.c nor tests/: they may look inside
	for f in *.[ch]; do
		case $f in "$own" | test_*.c) continue ;; esac
		if grep -Eq "^[[:space:]]*#[[:space:]]*include[[:space:]]*[\"<]([^\">]*/)?$h[\">]" "$f"; then
			echo "private: FAIL $f includes $h, which is $own's own"
			bad=1
		fi
	done
done
[ $n -gt 0 ] || { echo "private: FAIL no _priv.h found"; bad=1; }
[ $bad = 0 ] && echo "private: what a module keeps is its own and the tests'"
exit $bad
