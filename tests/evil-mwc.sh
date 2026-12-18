#!/bin/bash
# Cases that depend on the compositor, under a headless mwc. Results are read
# from files the shell writes, since mwc has no data-control for wl-paste.
# Fails on a GAP or a CRASH. Run with `make evil`; it needs a container.
set -u
[ -e /run/.containerenv ] || [ -e /.dockerenv ] || {
	echo "evil: only in a container, with the mwc and vinput it builds: make evil"
	exit 1
}
cd "$(dirname "$0")/.." || exit 1
MWT=${MWT:-$PWD/mwt}
NAME=$(basename "$MWT")
MWC=${MWC:-${MWC_DIR:-../../mwc}/mwc}
VINPUT=${VINPUT:-${MWC_DIR:-../../mwc}/build/vinput}
GAPS=0
CRASHES=0
for b in "$MWT" "$MWC" "$VINPUT"; do
	[ -x "$b" ] || { echo "evil: $b not built"; exit 1; }
done
# lib.sh for the directory, the keys and the waits; mwc in place of sway
. tests/lib.sh
harness_dir evil-mwc
export ASAN_OPTIONS=detect_leaks=0 MWC_TEST_STATE=$DIR/state MWC_TERMINAL=$MWT
# the prompts counted, as in evil.sh; synced for mwt to have read the output
printf 'PS1="\\w\\$ "\nPROMPT_COMMAND=%q\n%s\n' "$COUNT_PROMPT" "$SYNCED" >"$HOME/.bashrc"
KEY_PAUSE=0 # each step waits for what it needs
CASE=none; LOG=$DIR/log.none; PID=; SIDS=
trap 'kill "${PID:-}" 2>/dev/null; kill -9 $(mine) 2>/dev/null; rm -rf "$DIR"' EXIT
start_mwc() {
	rm -f "$DIR"/wayland-*
	"$MWC" -s 'exec sleep 3000' >"$DIR/mwc.log" 2>&1 &
	PID=$!
	for ((i = 0; i < 50; i++)); do [ -S "$DIR/wayland-0" ] && break; sleep 0.1; done
	export WAYLAND_DISPLAY=wayland-0
	# mwc answers SIGUSR1 once its loop runs; vinput answers each line
	refresh
	coproc VIN { "$VINPUT" 1280 720; }
}
v() { echo "$*" >&"${VIN[1]}"; read -r -t 3 _ <&"${VIN[0]}"; }
# Selects by dragging from inside the view to its corner, which mwt takes as cell
# 0,0: x and y may be the frame's, and a drag that starts there moves the window.
sel_view() { local x y; x=$(get x); y=$(get y); v move $((x + 400)) $((y + 200)); v down left; v move "$x" "$y"; v up left; }
# The mwt processes of this MWT, and the sessions of their shells: make mutants-ui
# runs this beside the tests of other trees, whose mwt, yes and seq it leaves alone.
mine() {
	local p e
	e=$(readlink -f "$MWT")
	for p in $(pgrep -x "$NAME"); do [ "$(readlink "/proc/$p/exe")" = "$e" ] && echo "$p"; done
}
shells() { local m; for m in $(mine); do pgrep -P "$m"; done; }
alive() { [ -n "$(mine)" ]; }
dead() { ! alive; }
count() { mine | wc -l; }
count_is() { [ "$(count)" = "$1" ]; }
refresh() { rm -f "$DIR/state"; kill -USR1 "$PID"; for ((i = 0; i < 100; i++)); do [ -e "$DIR/state" ] && return; sleep 0.02; done; }
get() { refresh; awk -v k="$1=" '$1 == "view" && $2 == "app=mwt" { for (i = 3; i <= NF; i++) if (index($i, k) == 1) { print substr($i, length(k) + 1); exit } }' "$DIR/state"; }
# mwt's windows in mwc's state: their ids; one not in IDS has the keyboard
ids() { refresh; awk '$1 == "view" && $2 == "app=mwt" { for (i = 3; i <= NF; i++) if ($i ~ /^id=/) print substr($i, 4) }' "$DIR/state"; }
new_focused() {
	refresh
	awk -v old=" $(echo $IDS) " '$1 == "view" && $2 == "app=mwt" {
		id = f = ""
		for (i = 3; i <= NF; i++) {
			if ($i ~ /^id=/) id = substr($i, 4)
			if ($i ~ /^kbfocus=/) f = substr($i, 9)
		}
		if (index(old, " " id " ") == 0 && f == 1) found = 1
	} END { exit !found }' "$DIR/state"
}
minimized() { refresh; grep -q '^view app=mwt .* min=1 ' "$DIR/state"; }
view_size() { [ "$(get w)x$(get h)" = "$1" ]; }
# view_is APP FIELD=VALUE: mwc's state says so of the window with that app_id
view_is() { refresh; grep -q "^view app=$1 .* $2 " "$DIR/state"; }
# The window moved up with the keys (Alt+F7, 10 pixels an arrow) to near the top,
# wherever mwc's cascade put it: a drag down and right from its corner stays on the
# output.
to_top() {
	local y n i
	y=$(get y); n=$(((y - 40) / 10))
	[ "$n" -gt 0 ] || return 0
	v key alt+F7
	for ((i = 0; i < n; i++)); do v key Up; done
	v key Return
	poll view_is mwt "y=$((y - 10 * n))" || gap "Alt+F7 and $n times Up left the window at y=$(get y), not $((y - 10 * n))"
}
# the newest mwt window has the keyboard and is not minimized
focused() { refresh; grep '^view app=mwt ' "$DIR/state" | tail -1 | grep -q ' kbfocus=1 .*min=0 '; }
# A new window, with mwt's options given, until it has the keyboard and its shell
# its first prompt. The others' shells wait at theirs and count no more.
# MWT_ENV, words of NAME=VALUE, goes to mwt alone.
start_mwt() {
	LOG=$DIR/log.$CASE
	IDS=$(ids)
	rm -f "$PROMPTS"
	local cmd=("$MWT")
	# shellcheck disable=SC2206 # the words
	[ -n "${MWT_ENV:-}" ] && cmd=(env $MWT_ENV "$MWT")
	(cd "$HOME" && sh -c 'm=$0 l=$1; shift; "$m" "$@" >>"$l" 2>&1 &' "${cmd[0]}" "$LOG" "${cmd[@]:1}" "$@")
	poll new_focused || gap "no new mwt window with the keyboard"
	poll prompted 0
	shell_tty && SIDS+=" $SHELL_PID"
}
TP() {
	local n
	n=$(prompts)
	T "$@" -k Return
	poll prompted "$n"
}
# The case's shells' sessions, each led by its shell (login_tty() in shell.c), kept
# as the windows start: a shell whose mwt is gone already is still swept. gone and
# running look only there, not at another tree's cat, yes or sleep.
in_sessions() { local s; for s in $SIDS; do pgrep -s "$s" ${1:+-f "$1"} >/dev/null && return 0; done; return 1; }
gone() { ! in_sessions "$1"; }
running() { in_sessions "$1"; }
cleared() { dead && ! in_sessions; }
stop_mwt() {
	SIDS+=" $(shells)"
	kill $(mine) 2>/dev/null
	TIMEOUT=1 poll dead
	kill -9 $(mine) 2>/dev/null
	local s; for s in $SIDS; do pkill -9 -s "$s" 2>/dev/null; done
	poll cleared
}
file_grep() { grep -q -- "$2" "$1" 2>/dev/null; }
start_mwc
ok() { echo "OK    [$CASE] $*"; }
gap() {
	GAPS=$((GAPS + 1)); echo "GAP   [$CASE] $*"
	# tests/mutants.py for a mutant: one gap is enough
	[ -z "${MWT_FAIL_FAST:-}" ] || exit 1
}
info() { echo "INFO  [$CASE] $*"; }
waitfile() { local i; for ((i = 0; i < $2 * 5; i++)); do [ -s "$1" ] && return 0; sleep 0.2; done; return 1; }
run() {
	CASE=$1
	if [ -n "${ONLY:-}" ] && ! [[ " $ONLY " == *" $1 "* ]]; then return; fi
	LOG=$DIR/log.$CASE; SIDS=
	local t0=$SECONDS m0
	# a window mwc starts writes to mwc's log
	m0=$(stat -c %s "$DIR/mwc.log" 2>/dev/null || echo 0)
	"$1"
	if tail -c +$((m0 + 1)) "$DIR/mwc.log" 2>/dev/null | grep -q 'AddressSanitizer\|runtime error\|protocol error'; then
		CRASHES=$((CRASHES + 1)); echo "CRASH [$CASE] in mwc's log:"
		tail -c +$((m0 + 1)) "$DIR/mwc.log" | grep -m1 -A14 'AddressSanitizer\|runtime error\|protocol error'
	fi
	if grep -q 'AddressSanitizer\|runtime error' "$LOG" 2>/dev/null; then CRASHES=$((CRASHES + 1)); echo "CRASH [$CASE]"; grep -m1 -A14 'AddressSanitizer\|runtime error' "$LOG"; fi
	if grep -qi 'protocol error' "$LOG" 2>/dev/null; then gap "Wayland protocol error: $(grep -i -m1 'protocol error' "$LOG" | cut -c1-160)"; fi
	if grep -qi 'critical\|lost the connection' "$LOG" 2>/dev/null; then echo "LOG   [$CASE] $(grep -i -m3 'critical\|lost the connection' "$LOG" | cut -c1-160 | tr '\n' '|')"; fi
	stop_mwt
	rm -f "$HOME"/res*
	echo "      ($1: $((SECONDS - t0))s)"
}
basic() {
	start_mwt
	T 'echo ja >~/res' -k Return
	if waitfile "$HOME/res" 4; then ok "mwt runs under mwc, wtype reaches it"; else gap "no input reaches mwt under mwc"; fi
}
states() {
	start_mwt
	# each change of state waited for at the pty's size
	local i out
	TP 'stty size >~/res0'
	for i in 1 2 3 4; do
		v key "alt+$(echo F10 F5 F11 F11 | cut -d' ' -f$i)"
		poll size_other "$(cat "$HOME/res$((i - 1))")" || gap "alt+$(echo F10 F5 F11 F11 | cut -d' ' -f$i) did not change the pty's size"
		TP "stty size >~/res$i"
		# fullscreen, mwt takes the size it is given, not one of whole cells
		# (xdg-shell)
		if [ "$i" = 3 ]; then
			out=$(awk '$1 ~ /^output_/ { for (i = 2; i <= NF; i++) if ($i ~ /^[wh]=/) s = s substr($i, 3) "x"; print substr(s, 1, length(s) - 1); exit }' "$DIR/state")
			if poll view_size "$out"; then ok "fullscreen, the window is the output's $out"; else gap "fullscreen, the window is $(get w)x$(get h), the output $out"; fi
		fi
	done
	info "stty size normal/max/restored/full/back: $(cat "$HOME"/res0 "$HOME"/res1 "$HOME"/res2 "$HOME"/res3 "$HOME"/res4 | tr '\n' '/')"
	if [ "$(cat "$HOME/res0")" = "$(cat "$HOME/res2")" ] && [ "$(cat "$HOME/res0")" != "$(cat "$HOME/res1")" ] &&
		[ "$(cat "$HOME/res0")" != "$(cat "$HOME/res3")" ] && [ "$(cat "$HOME/res0")" = "$(cat "$HOME/res4")" ]; then ok "maximize, restore, fullscreen, back all reach the pty"; else gap "window state and pty size disagree"; fi
}
minimized_flood() {
	start_mwt
	T 'until [ -e ~/go ]; do sleep 0.05; done; seq 1 400000; echo fertig >~/res' -k Return
	v key alt+F9
	poll minimized || gap "Alt+F9 does not minimize mwt"
	touch "$HOME/go"
	if waitfile "$HOME/res" 25; then ok "minimized (no frame callbacks): output still drains"; else gap "minimized mwt stops reading output"; fi
	alive || gap "mwt died while minimized"
}
flood_states() {
	start_mwt
	T 'yes "äöü 漢字 $(printf x%.0s {1..150})"' -k Return
	local i
	# a change of state every 0.15 s, through the flood
	for i in 1 2 3 4 5 6 7 8; do v key alt+F10; sleep 0.15; v key alt+F5; sleep 0.15; v key alt+F11; sleep 0.15; v key alt+F11; sleep 0.15; v key alt+F9; sleep 0.15; v key alt+Tab; sleep 0.15; done
	alive || { gap "mwt died during window state changes in a flood"; return; }
	# Alt+F9 minimized it last, Alt+Tab has no other window to go to: a double
	# click on its icon brings it back, and the keys go to mwt once mwc says it
	# has them
	poll minimized || gap "the last Alt+F9 left mwt shown"
	v move $(($(get icon_x) + 10)) $(($(get icon_y) + 10))
	v click left
	v click left
	poll focused || gap "after the changes mwt has not the keyboard: $(grep '^view app=mwt ' "$DIR/state" | cut -c1-120)"
	C c
	poll gone '^yes ' || gap "Ctrl+C did not end the flood"
	T 'echo ja >~/res' -k Return
	if waitfile "$HOME/res" 5; then ok "window state changes through a flood"; else gap "mwt has the keyboard, but the line did not arrive"; fi
}
close_keys() {
	start_mwt
	T 'sleep 777' -k Return
	poll running '^sleep 777$'
	v key alt+F4
	if ! TIMEOUT=3 poll dead; then gap "Alt+F4 does not close mwt"; else ok "Alt+F4 ends mwt"; fi
	if ! TIMEOUT=1 poll gone 'sleep 777'; then gap "the program in the window survives Alt+F4"; else ok "the program in the window gets its hangup"; fi
}
copy_between() {
	start_mwt
	TP 'echo kopier-mich'
	sel_view; K c
	start_mwt
	T 'synced; cat >~/res' -k Return
	poll running '^cat$'
	K v
	poll file_grep "$HOME/res" kopier-mich
	C d
	poll gone '^cat$'
	if grep -q 'kopier-mich' "$HOME/res" 2>/dev/null; then ok "Ctrl+Shift+C in one mwt, Ctrl+Shift+V in another"; else gap "clipboard between two mwt windows: got '$(head -c 80 "$HOME/res" 2>/dev/null)'"; fi
}
primary_between() {
	start_mwt
	TP 'echo prim-text'
	sel_view
	start_mwt
	T 'synced; cat >~/res' -k Return
	poll running '^cat$'
	local x y
	x=$(get x); y=$(get y)
	v move $((x + 200)) $((y + 100)); v click middle
	poll file_grep "$HOME/res" prim-text
	C d
	poll gone '^cat$'
	if grep -q 'prim-text' "$HOME/res" 2>/dev/null; then ok "primary selection between two mwt windows"; else gap "primary between two mwt windows: got '$(head -c 80 "$HOME/res" 2>/dev/null)'"; fi
}
mwc_spawns() {
	start_mwt
	IDS=$(ids)
	rm -f "$PROMPTS"
	v key ctrl+alt+Return
	if poll new_focused && count_is 2; then ok "Ctrl+Alt+Return starts mwt from mwc"; else gap "mwc's terminal key: $(count) mwt"; fi
	poll prompted 0
	T 'exit' -k Return
	poll count_is 1 && ok "that window closes on exit" || gap "window did not close on exit: $(count)"
}
# mwc has to hand on the notches: six of them, six reports.
wheel_notches() {
	start_mwt
	T "printf '\\033[?1000;1006h'; synced; cat -v >~/res" -k Return
	poll running '^cat -v$'
	local x y i n
	x=$(get x); y=$(get y)
	v move $((x + 200)) $((y + 100))
	# a notch every 0.1 s, as a hand turns the wheel; the reports go before Return
	for i in 1 2 3 4 5 6; do v wheel 1; sleep 0.1; done
	T -k Return
	poll test -s "$HOME/res"
	C d
	poll gone '^cat -v$'
	n=$(grep -o '\[<65;' "$HOME/res" 2>/dev/null | wc -l)
	if [ "$n" = 6 ]; then ok "six wheel notches under mwc are six reports"; else gap "six wheel notches under mwc gave $n reports"; fi
}
# mwt's copy of mwc's protocol is the one this mwc was built with.
grid_protocol() {
	local f=protocols/mwc-size-grid-v1.xml
	local m; m=$(dirname "$MWC")/$f
	if [ ! -e "$m" ]; then gap "mwc has no $m"
	elif cmp -s "$f" "$m"; then ok "$f is mwc's"
	else gap "$f differs from mwc's, copy it from $m"; fi
}
# mwt tells mwc its cells (mwc_size_grid_v1), and mwc picks the sizes of a resize: the
# frame's bottom right corner dragged by 3 cells and 5 pixels, 2 rows and 7.
resize_cells() {
	start_mwt
	to_top
	local x y w h bw th cw ch cx cy
	x=$(get x); y=$(get y); w=$(get w); h=$(get h); bw=$(get bw); th=$(get th)
	cw=$(((w - 2 * PAD) / 80)); ch=$(((h - 2 * PAD) / 24))
	cx=$((x + w + 2 * bw - 2)); cy=$((y + h + 2 * bw + th - 2))
	v move "$cx" "$cy"
	v down left
	v move $((cx + 3 * cw + 5)) $((cy + 2 * ch + 7))
	v up left
	if poll view_size "$((w + 3 * cw))x$((h + 2 * ch))"; then ok "a resize with the pointer ends on whole cells: $(get w)x$(get h) from ${w}x$h, cells of ${cw}x$ch"
	else gap "a resize by 3 cells and 5 pixels, 2 rows and 7 ended at $(get w)x$(get h) from ${w}x$h, cells of ${cw}x$ch"; fi
	if poll size_is "26 83"; then ok "and the pty has them: 26 83"; else gap "the pty has $(stty -F "$TTY" size) after it, 26 83 expected"; fi
}
# The same with the keyboard: Alt+F8 puts the pointer on the frame's corner, an arrow
# moves it a cell on the grid, with Shift too, Return ends the resize.
resize_keys() {
	start_mwt
	to_top
	local w h cw ch
	w=$(get w); h=$(get h)
	cw=$(((w - 2 * PAD) / 80)); ch=$(((h - 2 * PAD) / 24))
	v key alt+F8
	v key Right; v key Right; v key Right; v key shift+Right
	v key Down; v key shift+Down
	v key Return
	if poll view_size "$((w + 4 * cw))x$((h + 2 * ch))"; then ok "a resize with the keys goes a cell an arrow: $(get w)x$(get h) from ${w}x$h, cells of ${cw}x$ch"
	else gap "a resize by 4 and 2 arrows ended at $(get w)x$(get h) from ${w}x$h, cells of ${cw}x$ch"; fi
	if poll size_is "26 84"; then ok "and the pty has them: 26 84"; else gap "the pty has $(stty -F "$TTY" size) after it, 26 84 expected"; fi
}
# A zoom (Ctrl+Shift+PgUp) leaves the window's size to mwc and tells it the new
# cells: the window stays as it is, off their grid, and the next size mwc picks
# is one of whole new cells. The cells from the pty's pixels, the grid's.
winsize() { python3 -c 'import fcntl, struct, sys, termios
print(*struct.unpack("HHHH", fcntl.ioctl(open(sys.argv[1]), termios.TIOCGWINSZ, bytes(8))))' "$TTY"; }
zoom_cells() {
	start_mwt
	to_top
	local w h r c x y cw ch w2 h2
	w=$(get w); h=$(get h)
	v key ctrl+shift+Prior
	if poll size_other "24 80"; then ok "a zoom gives the pty another grid: $(stty -F "$TTY" size)"
	else gap "Ctrl+Shift+PgUp left the pty at 24 80"; return; fi
	read -r r c x y < <(winsize)
	cw=$((x / c)); ch=$((y / r))
	if view_size "${w}x$h"; then ok "and the window keeps its size: ${w}x$h, cells of ${cw}x$ch now"
	else gap "the window went from ${w}x$h to $(get w)x$(get h) with the zoom"; fi
	v key alt+F8
	# a configure mwc sent for set_grid has come by now
	if ! view_size "${w}x$h"; then gap "the window went from ${w}x$h to $(get w)x$(get h) after the zoom"; return; fi
	v key Right; v key Down
	v key Return
	poll size_other "$r $c" || { gap "a resize with the keys after the zoom changed nothing"; return; }
	w2=$(get w); h2=$(get h)
	if [ $(((w2 - 2 * PAD) % cw)) = 0 ] && [ $(((h2 - 2 * PAD) % ch)) = 0 ] && [ "$w2" -gt "$w" ] && [ "$h2" -gt "$h" ]; then
		ok "the next size mwc picks is of whole new cells: ${w2}x$h2"
	else gap "after the zoom a resize with the keys ended at ${w2}x$h2 from ${w}x$h, cells of ${cw}x$ch"; fi
	if poll size_is "$(((h2 - 2 * PAD) / ch)) $(((w2 - 2 * PAD) / cw))"; then ok "and the pty has them: $(stty -F "$TTY" size)"
	else gap "the pty has $(stty -F "$TTY" size) in ${w2}x$h2 with cells of ${cw}x$ch"; fi
}
# mwt -m comes up maximized, so mwc has no size saved to go back to: its restore
# (Alt+F5) gives mwt a configure of 0, and mwt takes the cells its maximized size
# holds, as mwc_size_grid_v1 asks of a size the client picks. The cell is measured
# on a window of -g's 80x24 first.
maximized_restore() {
	start_mwt
	local w h cw ch w2 h2
	w=$(get w); h=$(get h)
	cw=$(((w - 2 * PAD) / 80)); ch=$(((h - 2 * PAD) / 24))
	stop_mwt
	start_mwt -m
	if poll view_is mwt max=1; then ok "mwt -m comes up maximized: $(get w)x$(get h)"
	else gap "mwt -m came up not maximized"; return; fi
	v key alt+F5
	poll view_is mwt max=0 || { gap "Alt+F5 did not restore mwt"; return; }
	on_grid() { w2=$(get w); h2=$(get h); [ $(((w2 - 2 * PAD) % cw)) = 0 ] && [ $(((h2 - 2 * PAD) % ch)) = 0 ]; }
	if poll on_grid; then ok "restored with no size saved, mwt takes whole cells: ${w2}x$h2, cells of ${cw}x$ch"
	else gap "restored with no size saved, mwt is ${w2}x$h2, not whole cells of ${cw}x$ch"; fi
	local want="$(((h2 - 2 * PAD) / ch)) $(((w2 - 2 * PAD) / cw))"
	if poll size_is "$want"; then ok "and the pty has them: $want"; else gap "the pty has $(stty -F "$TTY" size) after it, $want expected"; fi
}
# libwayland without memory for mwc's size grid (tests/failproxy.c): mwt says so
# once and runs. Without the grid it is told no cells, and the size it takes for
# a configure of 0 is its own, not one of whole cells: mwc picks none for it. As
# in maximized_restore, the restore of mwt -m gives it one.
grid_no_memory() {
	local so=$DIR/failproxy.so said='mwt: no size grid: out of memory' iface n wm hm cw ch r c x y
	if ! cc -std=c11 -shared -fPIC -o "$so" tests/failproxy.c; then gap "tests/failproxy.c does not build"; return; fi
	for iface in mwc_size_grid_manager_v1 mwc_size_grid_v1; do
		# the case's log holds the window before too
		n=$(cat "$DIR/log.$CASE" 2>/dev/null | grep -c "$said")
		MWT_ENV="LD_PRELOAD=$so FAIL_PROXY=$iface ASAN_OPTIONS=$ASAN_OPTIONS:verify_asan_link_order=0" start_mwt -m
		n=$(($(grep -c "$said" "$LOG") - n))
		if [ "$n" = 1 ]; then ok "no memory for $iface: mwt runs and says so once"
		else gap "no memory for $iface: mwt said so $n times: $(tail -c 300 "$LOG" | tr '\n' '|')"; fi
		poll view_is mwt max=1 || { gap "mwt -m came up not maximized"; stop_mwt; continue; }
		wm=$(get w); hm=$(get h)
		read -r r c x y < <(winsize)
		cw=$((x / c)); ch=$((y / r))
		if [ $(((wm - 2 * PAD) % cw)) = 0 ] && [ $(((hm - 2 * PAD) % ch)) = 0 ]; then
			info "the maximized ${wm}x$hm is whole cells of ${cw}x$ch: the restore tells nothing"
		else
			v key alt+F5
			poll view_is mwt max=0 || { gap "Alt+F5 did not restore mwt"; stop_mwt; continue; }
			# a size of mwt's own comes at once (maximized_restore): none in 2 s is none
			on_cells() { [ $((($(get w) - 2 * PAD) % cw)) = 0 ] && [ $((($(get h) - 2 * PAD) % ch)) = 0 ]; }
			if TIMEOUT=2 poll on_cells; then gap "restored without a grid, mwt took whole cells: $(get w)x$(get h), cells of ${cw}x$ch"
			else ok "restored without a grid, mwt keeps its own size: $(get w)x$(get h) from ${wm}x$hm"; fi
		fi
		stop_mwt
	done
}
tiling() {
	start_mwt; start_mwt; start_mwt
	local size
	size=$(stty -F "$TTY" size)
	v key super+t 2>/dev/null
	if poll size_other "$size"; then ok "the tiling key reaches the pty: $size to $(stty -F "$TTY" size)"; else gap "the tiling key left the pty at $size"; fi
	[ "$(count)" = 3 ] && ok "3 windows survive" || gap "only $(count) of 3 left"
}
compositor_dies() {
	start_mwt
	T 'sleep 778' -k Return
	poll running '^sleep 778$'
	kill -9 "$PID"
	if ! TIMEOUT=2 poll dead; then gap "mwt survives mwc"; else ok "mwt ends with mwc"; fi
	if ! TIMEOUT=1 poll gone 'sleep 778'; then gap "program stays after mwc died"; else ok "program ended with it"; fi
	start_mwc
}
for c in basic states minimized_flood flood_states close_keys copy_between primary_between mwc_spawns wheel_notches grid_protocol resize_cells resize_keys zoom_cells maximized_restore grid_no_memory tiling compositor_dies; do run "$c"; done
echo "=== $GAPS gaps, $CRASHES crashes ==="
[ "$GAPS" = 0 ] && [ "$CRASHES" = 0 ]
