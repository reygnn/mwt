#!/bin/bash
# Container side of `make terms`, daily use: the CPU of each terminal's process,
# all its threads, while it shows the paced loads of make profile at 60 Hz
# (tests/profpaced.py, % of a core) and emacs -nw on vt.c with keys from wtype
# (ms a key): 400 characters typed, 400 C-n with scroll-conservatively 101, 60 C-v.
set -u
. /src/mwt/tests/terms-lib.sh
wtype -s 60000000 &
HOLD=$!
trap 'kill $SWAY $HOLD 2>/dev/null' EXIT
sleep 0.3
cpu() { cat /proc/"$1"/task/*/schedstat 2>/dev/null | awk '{ t += $1 } END { print t + 0 }'; }
type_keys() { local s="int x = foo(bar, baz); /* a comment */ "; for i in $(seq 10); do wtype -d 25 "$s"; done; }
ctrl_n() { for i in $(seq 400); do wtype -M ctrl -k n -m ctrl; sleep 0.015; done; }
ctrl_v() { for i in $(seq 60); do wtype -M ctrl -k v -m ctrl; sleep 0.08; done; }
echo "CPU of the terminal, all its threads"
printf '%-10s %8s %8s %8s %12s %12s %12s\n' terminal cell scroll full "emacs type" "emacs line" "emacs page"
for t in $TERMS; do
	line=""
	for mode in cell scroll full; do
		rm -f "$DIR/go" "$DIR/done"
		(launch "$t" sh -c "sleep 2; touch $DIR/go; python3 $W/mwt-tree/tests/profpaced.py $mode $DIR/rep; touch $DIR/done; sleep 2") >/dev/null 2>&1 &
		pid=$!
		for i in $(seq 500); do [ -e "$DIR/go" ] && break; sleep 0.01; done
		c0=$(cpu $pid); t0=$(date +%s%N)
		for i in $(seq 2000); do [ -e "$DIR/done" ] && break; sleep 0.01; done
		c1=$(cpu $pid); t1=$(date +%s%N)
		line="$line $(awk -v a="$c0" -v b="$c1" -v s="$t0" -v e="$t1" 'BEGIN { printf "%7.1f%%", 100 * (b - a) / (e - s) }')"
		kill "$pid" 2>/dev/null; wait "$pid" 2>/dev/null; sleep 0.5
	done
	for scen in type:400:type_keys line:400:ctrl_n page:60:ctrl_v; do
		name=${scen%%:*}; rest=${scen#*:}; keys=${rest%%:*}; fn=${rest#*:}
		ev="(setq inhibit-startup-screen t)"
		[ "$name" = line ] && ev="(setq scroll-conservatively 101)"
		(launch "$t" emacs -nw -Q --eval "$ev" "$W/mwt-tree/vt.c") >/dev/null 2>&1 &
		pid=$!
		sleep 3
		c0=$(cpu $pid)
		$fn
		sleep 1
		c1=$(cpu $pid)
		line="$line $(awk -v a="$c0" -v b="$c1" -v k="$keys" 'BEGIN { printf "%9.2f ms", (b - a) / 1e6 / k }')"
		pkill -x emacs; kill "$pid" 2>/dev/null; wait "$pid" 2>/dev/null; sleep 0.5
	done
	printf '%-10s%s\n' "$t" "$line"
done
