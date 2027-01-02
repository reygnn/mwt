# tests/lib.sh - what run.sh, evil.sh, evil-mwc.sh, width.sh, headless.sh, esctest.sh
# and profile-run.sh share: a directory and environment of their own, a headless sway,
# mwc's vinput as the mouse, wtype as the keyboard, the window from sway's tree, and the
# screen, read through the primary selection. Sourced from the source tree. harness_dir
# sets DIR, and sway_start sets SWAY, VIN_PID, WAYLAND_DISPLAY and SWAYSOCK.
# harness_cleanup ends them.

# Where sway puts the window, and the padding of config.h. Both are needed to find the
# cell under a point.
MWT_X=20 MWT_Y=20
PAD=$(sed -n 's/^static const int padding = \([0-9]*\);.*/\1/p' config.h)
# The lines of the history, and enough pages to get past its far end.
HIST=$(sed -n 's/^static const int histsize = \([0-9]*\);.*/\1/p' config.h)
HIST_PAGES=$((HIST / 20 + 10))

# harness_dir <name>: makes a directory that is used as XDG_RUNTIME_DIR and HOME, and
# compiles mwt.info into it. Nothing of the running session is used.
harness_dir() {
	DIR=$(mktemp -d "/tmp/mwt-$1.XXXXXX") || exit 1
	mkdir -p "$DIR/home" "$DIR/config"
	export DIR XDG_RUNTIME_DIR=$DIR HOME=$DIR/home XDG_CONFIG_HOME=$DIR/config
	export SHELL=${HARNESS_SHELL:-/bin/bash}
	# pixman holds the buffer that it shows. MWT_RENDERER=gles2 uses the GPU, which
	# lets go of it at once (make gles).
	export WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 WLR_RENDERER=${MWT_RENDERER:-pixman}
	[ "$WLR_RENDERER" = gles2 ] && export WLR_RENDER_DRM_DEVICE=${WLR_RENDER_DRM_DEVICE:-/dev/dri/renderD128}
	export LANG=C.UTF-8 LC_ALL=C.UTF-8
	unset WAYLAND_DISPLAY DISPLAY TERMINFO TERMINFO_DIRS MWC_ACTIVE MWC_INACTIVE TMUX
	tic -x -o "$HOME/.terminfo" mwt.info || { echo "FAIL: mwt.info does not compile"; exit 1; }
	PROMPTS=$DIR/prompts
	COUNT_PROMPT="echo >>$PROMPTS"
}

# For .bashrc. COUNT_PROMPT, in PROMPT_COMMAND, writes a line to PROMPTS for each
# prompt. A number written over the last one left the file empty for a moment.
#
# synced sends mwt a DSR and waits for the answer, which comes once mwt has read all
# output before it. The echo is turned off first, as the answer may come before read
# does that.
SYNCED='synced() { local t; t=$(stty -g); stty -echo; printf "\033[5n"; read -rs -t 5 -d n; stty "$t"; }'
prompts() { wc -l 2>/dev/null <"$PROMPTS" || echo 0; }
prompted() { [ "$(prompts)" -gt "$1" ]; }

# poll <command...>: repeats the command until it succeeds, for TIMEOUT seconds at most
# (10)
poll() {
	local end=$((SECONDS + ${TIMEOUT:-10}))
	while [ "$SECONDS" -le "$end" ]; do
		"$@" && return 0
		sleep 0.02
	done
	return 1
}

# shell_tty sets SHELL_PID to the shell in the newest mwt, and TTY to its pty. Only mwts
# built from this tree (MWT) count, as others may run too.
#
# has_modes <flag...>: whether the pty has these modes, named as in stty -a. They tell
# who reads: readline has -icanon -echo, cat has icanon echo, read -n 1 has -icanon
# echo, and a program in raw mode has -opost.
own_mwt() {
	local p e
	e=$(readlink -f "${MWT:-mwt}")
	for p in $(pgrep -x "${NAME:-mwt}"); do
		[ "$(readlink "/proc/$p/exe")" = "$e" ] && echo "$p"
	done | tail -1
}
shell_tty() {
	local m b
	m=$(own_mwt) && [ -n "$m" ] && b=$(pgrep -P "$m" | head -1) && TTY=$(readlink "/proc/$b/fd/0") &&
		SHELL_PID=$b
}
has_modes() {
	local modes f
	modes=" $(stty -F "$TTY" -a 2>/dev/null | tr -s ' ;\n' ' ') "
	for f; do [[ $modes == *" $f "* ]] || return 1; done
}
size_other() { [ "$(stty -F "$TTY" size 2>/dev/null)" != "$1" ]; }
size_is() { ! size_other "$1"; }

# how many bytes wait in the pty for the program
queued() { python3 -c 'import fcntl,os,struct,sys,termios
fd = os.open(sys.argv[1], os.O_RDONLY | os.O_NONBLOCK | os.O_NOCTTY)
print(struct.unpack("i", fcntl.ioctl(fd, termios.FIONREAD, b"\0\0\0\0"))[0])' "$TTY"; }
queued_over() { [ "$(queued)" -gt "$1" ]; }

# whether the clipboard or the primary selection is this text, or has this line
clip_is() { [ "$(timeout 2 wl-paste -n 2>/dev/null)" = "$1" ]; }
clip_has() { timeout 2 wl-paste -n 2>/dev/null | grep -qx -- "$1"; }
primary_is() { [ "$(timeout 2 wl-paste -p -n 2>/dev/null)" = "$1" ]; }
# copy <file> [type]: puts the file into the clipboard and waits until it is there
clip_same() { timeout 10 wl-paste -n ${2:+-t "$2"} 2>/dev/null | cmp -s - "$1"; }
copy() {
	wl-copy ${2:+-t "$2"} <"$1"
	poll clip_same "$@"
}
file_has() { grep -qx -- "$2" "$1" 2>/dev/null; }
file_size() { [ "$(stat -c %s "$1" 2>/dev/null)" = "$2" ]; }
gone() { ! pgrep -f "$1" >/dev/null; }
running() { pgrep -f "$1" >/dev/null; }

# sway_conf [line...]: a 1000x700 output without borders, mwt floating at MWT_X, MWT_Y,
# and below it a window with the app_id other. Then the lines that are given.
sway_conf() {
	{
		echo "output HEADLESS-1 resolution 1000x700 position 0 0"
		echo "default_border none"
		echo "default_floating_border none"
		echo "for_window [app_id=\"mwt\"] floating enable, move position $MWT_X $MWT_Y"
		echo "for_window [app_id=\"other\"] floating enable, move position 20 560"
		printf '%s\n' "$@"
	} >"$DIR/sway.conf"
}

# Ends vinput, sway and every other job of the script, and deletes the directory. If a
# job were left, the wait would never return. A script that has more to end does that
# before.
harness_cleanup() {
	[ -n "${VIN_PID:-}" ] && kill "$VIN_PID" 2>/dev/null
	[ -n "${SWAY:-}" ] && kill "$SWAY" 2>/dev/null
	local j
	for j in $(jobs -p); do kill "$j" 2>/dev/null; done
	wait 2>/dev/null
	rm -rf "$DIR"
}

# Waits up to 5 s for both sockets, the Wayland one and sway's IPC, which may come
# later. Exports WAYLAND_DISPLAY and SWAYSOCK, and fails if they did not come.
# headless.sh, esctest.sh and profile-run.sh start sway themselves and wait with this.
sway_wait() {
	local i
	SWAYSOCK=
	for ((i = 0; i < 100; i++)); do
		SWAYSOCK=$(ls "$DIR"/sway-ipc.*.sock 2>/dev/null | head -1)
		[ -S "$DIR/wayland-1" ] && [ -n "$SWAYSOCK" ] && [ -S "$SWAYSOCK" ] && break
		sleep 0.05
	done
	[ -S "$DIR/wayland-1" ] && [ -n "$SWAYSOCK" ] || return 1
	export WAYLAND_DISPLAY=wayland-1 SWAYSOCK
}

sway_start() {
	rm -f "$DIR/wayland-1" "$DIR"/sway-ipc.*
	sway -c "$DIR/sway.conf" >"$DIR/sway.log" 2>&1 &
	SWAY=$!
	sway_wait || return 1
	# A sway that is started again (compositor_dies in evil.sh) gets a new vinput.
	# The old one must be waited for first. When bash reaps a coproc, it unsets VIN
	# and VIN_PID, and would do that to those of the new one.
	if [ -n "${VIN_PID:-}" ]; then
		kill "$VIN_PID" 2>/dev/null
		wait "$VIN_PID" 2>/dev/null
	fi
	vin_start
}
# Starts vinput as a coproc. v sends it a command and waits for the answer.
vin_start() {
	coproc VIN { "$VINPUT" 1000 700; }
	VIN_PID=${VIN_PID:-}
	[ -n "$VIN_PID" ] || { echo "vinput ended at once" >&2; return 1; }
	# Bash closes the descriptors of a coproc in subshells, and shown | grep is one.
	exec 7>&"${VIN[1]}" 8<&"${VIN[0]}"
}
v() { echo "$*" >&7; read -r -t 3 _ <&8; }

# Each call of wtype is a new virtual keyboard. sway hands over its first key in
# wl_keyboard.enter, which is no press, so each call begins with a key that mwt ignores.
# Scripts that wait for what the keys do set KEY_PAUSE to 0.
key_pause() { [ "${KEY_PAUSE:-0.3}" = 0 ] || sleep "${KEY_PAUSE:-0.3}"; }
T() {
	wtype -k Shift_L "$@"
	key_pause
}
K() { T -M ctrl -M shift -k "$1" -m shift -m ctrl; }
C() { T -M ctrl -k "$1" -m ctrl; }
shift_click() { v hold shift; v click "${1:-left}"; v release shift; }

# window_rect [app_id]: prints "width height" of the window in sway's tree, or nothing
# window_title [app_id]: prints its title
# window_size <w> <h>, window_place <x> <y>: set its size and place
# pixel <x> <y>: prints the color there in hex
window_rect() { swaymsg -t get_tree 2>/dev/null | python3 tests/swaytree.py size "${1:-mwt}"; }
window_title() { swaymsg -t get_tree 2>/dev/null | python3 tests/swaytree.py title "${1:-mwt}"; }
window_size() { swaymsg -q "[app_id=\"mwt\"] resize set $1 $2"; }
window_place() { swaymsg -q "[app_id=\"mwt\"] move position $1 $2"; }
pixel() { grim -g "$1,$2 1x1" -t ppm - 2>/dev/null | od -An -tx1 | tr -d ' \n'; }

# cells <cols> <rows>: sets CW and CH, the size of a cell in logical pixels, from the
# window's. Then px <col> <row> sets X and Y to the middle of that cell.
cells() {
	local w h
	read -r w h < <(window_rect mwt)
	[ -n "${h:-}" ] || return 1
	CW=$(((w - 2 * PAD) / $1))
	CH=$(((h - 2 * PAD) / $2))
}
px() { X=$((MWT_X + PAD + $1 * CW + CW / 2)); Y=$((MWT_Y + PAD + $2 * CH + CH / 2)); }

# Copies the whole screen to the primary selection with a drag. The click before makes
# the press of the drag count one (SEL11). The mark is gone once mwt's copy is there.
#
# shown [file] prints the screen, one line per row, and keeps it in DIR/file (shown).
SEL_MARK="mwt-test-no-copy-yet-$$"
click_middle() {
	local w h
	read -r w h < <(window_rect mwt)
	v move $((MWT_X + ${w:-2} / 2)) $((MWT_Y + ${h:-2} / 2))
	v click left
}
sel_screen() {
	local i
	wl-copy -p -- "$SEL_MARK"
	click_middle
	v move $((MWT_X + 1)) $((MWT_Y + 1))
	v down left
	v move 999 699
	v up left
	for ((i = 0; i < 150; i++)); do
		[ "$(timeout 1 wl-paste -p -n 2>/dev/null)" != "$SEL_MARK" ] && return 0
		sleep 0.02
	done
	return 0
}
shown() {
	sel_screen
	printf '%s' "$(timeout 3 wl-paste -p -n 2>/dev/null)" >"$DIR/${1:-shown}"
	cat "$DIR/${1:-shown}"
}

# wait_window [app_id] [pid] [give_up]: waits up to 10 s until the window is in sway's
# tree. It stops earlier if the process pid is gone, or the command give_up succeeds,
# for a window that never comes.
wait_window() {
	local i
	for ((i = 0; i < 100; i++)); do
		[ -n "$(window_rect "${1:-mwt}")" ] && return 0
		[ -n "${2:-}" ] && ! kill -0 "$2" 2>/dev/null && return 1
		[ -n "${3:-}" ] && "$3" && return 1
		sleep 0.1
	done
	return 1
}
