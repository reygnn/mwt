#!/bin/bash
# Cases that depend on the compositor, under a headless mwc. Results are read
# from files the shell writes, since mwc has no data-control for wl-paste.
# Fails on a GAP or a CRASH. Run with `make evil`; it needs a container.
set -u
[ -e /run/.containerenv ] || {
	echo "evil: only in a container, it takes mwc's keys and pointer: make evil"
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
CASE=none; LOG=$DIR/log.none; PID=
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
# the newest mwt window has the keyboard and is not minimized
focused() { refresh; grep '^view app=mwt ' "$DIR/state" | tail -1 | grep -q ' kbfocus=1 .*min=0 '; }
# A new window, until it has the keyboard and its shell its first prompt. The
# others' shells wait at theirs and count no more.
start_mwt() {
	LOG=$DIR/log.$CASE
	IDS=$(ids)
	rm -f "$PROMPTS"
	(cd "$HOME" && sh -c '"$0" >>"$1" 2>&1 &' "$MWT" "$LOG")
	poll new_focused || gap "no new mwt window with the keyboard"
	poll prompted 0
	shell_tty
}
TP() {
	local n
	n=$(prompts)
	T "$@" -k Return
	poll prompted "$n"
}
# the shells' sessions, each led by its shell, which mwt started with setsid()
in_sessions() { local s; for s in $SIDS; do pgrep -s "$s" >/dev/null && return 0; done; return 1; }
cleared() { dead && ! in_sessions; }
stop_mwt() {
	SIDS=$(shells)
	kill $(mine) 2>/dev/null
	TIMEOUT=1 poll dead
	kill -9 $(mine) 2>/dev/null
	local s; for s in $SIDS; do pkill -9 -s "$s" 2>/dev/null; done
	poll cleared
}
file_grep() { grep -q -- "$2" "$1" 2>/dev/null; }
start_mwc
ok() { echo "OK    [$CASE] $*"; }
gap() { GAPS=$((GAPS + 1)); echo "GAP   [$CASE] $*"; }
info() { echo "INFO  [$CASE] $*"; }
waitfile() { local i; for ((i = 0; i < $2 * 5; i++)); do [ -s "$1" ] && return 0; sleep 0.2; done; return 1; }
run() {
	CASE=$1
	if [ -n "${ONLY:-}" ] && ! [[ " $ONLY " == *" $1 "* ]]; then return; fi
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
	if cmp -s "$f" "$(dirname "$MWC")/$f"; then ok "$f is mwc's"
	else gap "$f differs from mwc's, copy it from $(dirname "$MWC")/$f"; fi
}
# mwt tells mwc its cells (mwc_size_grid_v1), and mwc picks the sizes of a resize: the
# frame's bottom right corner dragged by 3 cells and 5 pixels, 2 rows and 7.
resize_cells() {
	start_mwt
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
# moves it 10 pixels, Return ends the resize; mwc takes the cells that fit, the step
# below. 40 pixels right, 30 down.
resize_keys() {
	start_mwt
	local w h cw ch dc dr
	w=$(get w); h=$(get h)
	cw=$(((w - 2 * PAD) / 80)); ch=$(((h - 2 * PAD) / 24))
	dc=$((40 / cw)); dr=$((30 / ch))
	v key alt+F8
	v key Right; v key Right; v key Right; v key Right
	v key Down; v key Down; v key Down
	v key Return
	if poll view_size "$((w + dc * cw))x$((h + dr * ch))"; then ok "a resize with the keys ends on whole cells: $(get w)x$(get h) from ${w}x$h, cells of ${cw}x$ch"
	else gap "a resize by 40 and 30 pixels with the keys ended at $(get w)x$(get h) from ${w}x$h, cells of ${cw}x$ch"; fi
	if poll size_is "$((24 + dr)) $((80 + dc))"; then ok "and the pty has them: $((24 + dr)) $((80 + dc))"; else gap "the pty has $(stty -F "$TTY" size) after it, $((24 + dr)) $((80 + dc)) expected"; fi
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
for c in basic states minimized_flood flood_states close_keys copy_between primary_between mwc_spawns wheel_notches grid_protocol resize_cells resize_keys tiling compositor_dies; do run "$c"; done
echo "=== $GAPS gaps, $CRASHES crashes ==="
[ "$GAPS" = 0 ] && [ "$CRASHES" = 0 ]
