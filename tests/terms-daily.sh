#!/bin/bash
# Container side of make terms: daily use. For each terminal it prints:
#
# - with the paced loads of make profile at 60 Hz (tests/profpaced.py: cell, scroll,
#   full), the CPU of its process, of sway and of Xwayland, in % of a core. An X11
#   terminal leaves part of its drawing to Xwayland
# - whether it has the GPU's render node open
# - how many of the 480 updates the program wrote in time, and how many frames the
#   terminal committed. That takes a second run with WAYLAND_DEBUG, as logging costs
#   CPU, and works only for Wayland clients
# - its PSS after the scroll load
# - with emacs -nw on EMACS_FILE, the CPU in ms for each key, of the terminal, and of
#   it, sway and Xwayland together: 390 characters typed, 400 C-n with
#   scroll-conservatively 101 once the cursor is at the bottom, and 60 C-v
# - how long Ctrl+C takes to stop yes, in ms, as the median of 5
#
# The keys come from mwc's vinput and not from wtype. Each call of wtype is a keyboard
# with its own keymap. A Wayland terminal compiles that again, and X11 terminals got
# wrong keys.
set -u
# What emacs opens. It is the same file in each run, and long enough for 60 pages of 63
# rows (3780 lines). The vt.c of the tree grew, and C-v then moved more.
EMACS_REV=5c38df6
. /src/mwt/tests/terms-lib.sh
cp -r /src/mwc "$W/mwc"
rm -rf "$W/mwc/build" "$W/mwc/mwc" "$W/mwc/.git" # they are the host's
make -C "$W/mwc" -j"$(nproc)" build/vinput >/dev/null 2>&1 || { echo "terms: vinput did not build"; exit 1; }
EMACS_FILE=$W/emacs.c
{ git -C "$W/mwt-tree" show "$EMACS_REV:vt.c" && git -C "$W/mwt-tree" show "$EMACS_REV:mwt.c"; } >"$EMACS_FILE" 2>/dev/null ||
	{ echo "terms: no vt.c and mwt.c of $EMACS_REV for emacs"; exit 1; }
coproc VIN { "$W/mwc/build/vinput" 1920 1080; }
HOLD=$VIN_PID
trap 'kill $SWAY $HOLD 2>/dev/null' EXIT
sleep 0.3
# A key that was not sent must not count.
v() {
	local r=gone
	# If vinput is gone, the write would end the script without a message.
	kill -0 "$HOLD" 2>/dev/null && echo "$*" >&"${VIN[1]}" && read -r -t 3 r <&"${VIN[0]}"
	[ "$r" = ok ] || { echo "terms: vinput $*: $r"; exit 1; }
}
R=$DIR/results
: >"$R"
put() { echo "$*" >>"$R"; }
cpu() { cat /proc/"$1"/task/*/schedstat 2>/dev/null | awk '{ t += $1 } END { print t + 0 }'; }
xw() { pgrep -x Xwayland | head -1; } # asked once the terminal runs
now() { date +%s%N; }
pct() { awk -v a="$1" -v b="$2" -v s="$3" -v e="$4" 'BEGIN { printf "%.1f", 100 * (b - a) / (e - s) }'; }
# "int x = foo(bar, baz); /* a comment */ " as 39 keys for vinput.
TYPED="i n t space x space equal space f o o shift+9 b a r comma space b a z shift+0
	semicolon space slash shift+8 space a space c o m m e n t space shift+8 slash space"
type_keys() { local k i; for i in $(seq 10); do for k in $TYPED; do v key $k; sleep 0.025; done; done; }
ctrl_n() { for i in $(seq "$1"); do v key ctrl+n; sleep 0.015; done; }
ctrl_v() { for i in $(seq 60); do v key ctrl+v; sleep 0.08; done; }
paced() { # term mode [debug log]
	rm -f "$DIR/go" "$DIR/done" "$DIR/rep"
	local cmd="sleep 2; touch $DIR/go; python3 $W/mwt-tree/tests/profpaced.py $2 $DIR/rep; touch $DIR/done; sleep 2"
	if [ -n "${3:-}" ]; then
		(WAYLAND_DEBUG=client launch "$1" sh -c "$cmd") >/dev/null 2>"$3" &
	else
		(launch "$1" sh -c "$cmd") >/dev/null 2>&1 &
	fi
	P=$!
	for i in $(seq 500); do [ -e "$DIR/go" ] && break; sleep 0.01; done
}
for t in $TERMS; do
	for mode in cell scroll full; do
		paced "$t" "$mode"
		X=$(xw)
		c0=$(cpu $P); s0=$(cpu $SWAY); x0=$(cpu "$X"); t0=$(now)
		gpu=no; ls -l /proc/$P/fd 2>/dev/null | grep -q renderD && gpu=yes
		for i in $(seq 2000); do [ -e "$DIR/done" ] && break; sleep 0.01; done
		c1=$(cpu $P); s1=$(cpu $SWAY); x1=$(cpu "$X"); t1=$(now)
		put "$t cpu_$mode $(pct $c0 $c1 $t0 $t1)"
		put "$t sway_$mode $(pct $s0 $s1 $t0 $t1)"
		put "$t xwayland_$mode $(pct $x0 $x1 $t0 $t1)"
		put "$t updates_$mode $(cat "$DIR/rep" 2>/dev/null || echo -)"
		[ "$mode" = full ] && put "$t gpu $gpu"
		[ "$mode" = scroll ] &&
			put "$t pss $(awk '/^Pss:/ { printf "%.1f", $2 / 1024 }' /proc/$P/smaps_rollup 2>/dev/null)"
		kill $P 2>/dev/null; wait $P 2>/dev/null; sleep 0.5
	done
	for mode in cell scroll full; do
		case $t in xterm | urxvt | st) put "$t frames_$mode -"; continue ;; esac
		paced "$t" "$mode" "$DIR/wl.log"
		for i in $(seq 2000); do [ -e "$DIR/done" ] && break; sleep 0.01; done
		kill $P 2>/dev/null; wait $P 2>/dev/null
		put "$t frames_$mode $(grep -cE 'wl_surface[@#][0-9]+\.commit\(\)' "$DIR/wl.log")"
		sleep 0.5
	done
	for scen in type:390 line:400 page:60; do
		name=${scen%%:*}; keys=${scen#*:}
		ev="(setq inhibit-startup-screen t)"
		[ "$name" = line ] && ev="(setq scroll-conservatively 101)"
		(launch "$t" emacs -nw -Q --eval "$ev" "$EMACS_FILE") >/dev/null 2>&1 &
		P=$!
		sleep 3
		[ "$name" = line ] && ctrl_n 70 && sleep 0.5 # first the cursor goes to the bottom
		X=$(xw)
		c0=$(cpu $P); a0=$((c0 + $(cpu $SWAY) + $(cpu "$X")))
		case $name in type) type_keys ;; line) ctrl_n 400 ;; page) ctrl_v ;; esac
		sleep 1
		c1=$(cpu $P); a1=$((c1 + $(cpu $SWAY) + $(cpu "$X")))
		put "$t emacs_$name $(awk -v a="$c0" -v b="$c1" -v k="$keys" 'BEGIN { printf "%.2f", (b - a) / 1e6 / k }')"
		put "$t emacs_all_$name $(awk -v a="$a0" -v b="$a1" -v k="$keys" 'BEGIN { printf "%.2f", (b - a) / 1e6 / k }')"
		pkill -x emacs; kill $P 2>/dev/null; wait $P 2>/dev/null; sleep 0.5
	done
	ms=""
	for i in 1 2 3 4 5; do
		rm -f "$DIR/done"
		(launch "$t" sh -c "trap : INT; yes; touch $DIR/done; sleep 1") >/dev/null 2>&1 &
		P=$!
		sleep 2
		a=$(now)
		v key ctrl+c
		for j in $(seq 3000); do [ -e "$DIR/done" ] && break; sleep 0.002; done
		b=$(now)
		[ -e "$DIR/done" ] && ms="$ms $(((b - a) / 1000000))" || ms="$ms 9999"
		kill $P 2>/dev/null; wait $P 2>/dev/null; sleep 0.3
	done
	put "$t ctrl_c $(echo $ms | tr ' ' '\n' | sort -n | sed -n 3p)"
done
python3 - "$R" "$TERMS" <<'PY'
import sys
res, terms = {}, sys.argv[2].split()
for line in open(sys.argv[1]):
    t, k, *v = line.split()
    res[(t, k)] = v[0] if v else "-"
def table(title, cols):
    print("\n" + title)
    print("%-10s" % "terminal" + "".join("%15s" % h for h, _ in cols))
    for t in terms:
        print("%-10s" % t + "".join("%15s" % res.get((t, k), "-") for _, k in cols))
table("CPU of the terminal, % of a core, 60 Hz", [("cell", "cpu_cell"), ("scroll", "cpu_scroll"), ("full", "cpu_full"), ("GPU node", "gpu")])
table("CPU of sway and Xwayland meanwhile, % of a core", [("sway cell", "sway_cell"), ("sway scroll", "sway_scroll"), ("sway full", "sway_full"), ("Xw cell", "xwayland_cell"), ("Xw scroll", "xwayland_scroll"), ("Xw full", "xwayland_full")])
table("updates written in time of 480; frames committed", [("cell", "updates_cell"), ("scroll", "updates_scroll"), ("full", "updates_full"), ("frames cell", "frames_cell"), ("frames scroll", "frames_scroll"), ("frames full", "frames_full")])
table("emacs, CPU ms a key: the terminal; it, sway and Xwayland", [("type", "emacs_type"), ("line", "emacs_line"), ("page", "emacs_page"), ("all type", "emacs_all_type"), ("all line", "emacs_all_line"), ("all page", "emacs_all_page")])
table("Ctrl+C during yes, ms (median of 5); PSS after scroll, MB", [("Ctrl+C", "ctrl_c"), ("PSS", "pss")])
PY
