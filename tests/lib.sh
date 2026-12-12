# tests/lib.sh - what run.sh, evil.sh, width.sh and headless.sh share: their
# directory and environment, a headless sway of their own with one config,
# vinput from mwc as the mouse, wtype as the keyboard, the window from sway's
# tree, the screen read through the primary selection. Sourced from the source
# tree; harness_dir sets DIR, sway_start SWAY, VIN_PID, WAYLAND_DISPLAY and
# SWAYSOCK, harness_cleanup ends them.

# Where sway puts the window, and config.h's padding: the cell under a point.
MWT_X=20 MWT_Y=20
PAD=$(sed -n 's/^static const int padding = \([0-9]*\);.*/\1/p' config.h)
# config.h's scrollback, in lines, and the pages that reach its far end and more.
HIST=$(sed -n 's/^static const int histsize = \([0-9]*\);.*/\1/p' config.h)
HIST_PAGES=$((HIST / 20 + 10))

# harness_dir <name>: a directory of its own, as XDG_RUNTIME_DIR and HOME, with
# mwt.info compiled into it; nothing of the session the tests run in.
harness_dir() {
	DIR=$(mktemp -d "/tmp/mwt-$1.XXXXXX") || exit 1
	mkdir -p "$DIR/home" "$DIR/config"
	export DIR XDG_RUNTIME_DIR=$DIR HOME=$DIR/home XDG_CONFIG_HOME=$DIR/config
	export SHELL=${HARNESS_SHELL:-/bin/bash}
	# pixman, which holds the buffer it shows; MWT_RENDERER=gles2 for the GPU, which
	# lets go of it at once (make gles)
	export WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 WLR_RENDERER=${MWT_RENDERER:-pixman}
	[ "$WLR_RENDERER" = gles2 ] && export WLR_RENDER_DRM_DEVICE=${WLR_RENDER_DRM_DEVICE:-/dev/dri/renderD128}
	export LANG=C.UTF-8 LC_ALL=C.UTF-8
	unset WAYLAND_DISPLAY DISPLAY TERMINFO TERMINFO_DIRS MWC_ACTIVE MWC_INACTIVE TMUX
	tic -x -o "$HOME/.terminfo" mwt.info || { echo "FAIL: mwt.info does not compile"; exit 1; }
	PROMPTS=$DIR/prompts
	COUNT_PROMPT="__prompts=\$((__prompts + 1)); echo \$__prompts >$PROMPTS"
}

# For a shell's .bashrc. COUNT_PROMPT, in PROMPT_COMMAND, counts its prompts in
# PROMPTS, whatever HOME it has: prompts() and prompted() read it. synced asks
# mwt for DSR and waits for the answer, which comes once mwt has read all
# output before it: what readline sent on Return, the end of bracketed paste,
# is then in effect. The echo is off first: the answer may come before read
# turns it off.
SYNCED='synced() { local t; t=$(stty -g); stty -echo; printf "\033[5n"; read -rs -t 5 -d n; stty "$t"; }'
prompts() { cat "$PROMPTS" 2>/dev/null || echo 0; }
prompted() { [ "$(prompts)" -gt "$1" ]; }

# poll <command...>: until it succeeds, at most TIMEOUT seconds (10)
poll() {
	local end=$((SECONDS + ${TIMEOUT:-10}))
	while [ "$SECONDS" -le "$end" ]; do
		"$@" && return 0
		sleep 0.02
	done
	return 1
}

# shell_tty sets TTY, the pty of the newest mwt's shell, and SHELL_PID: of an
# mwt built from this tree (MWT), as make mutants-ui runs tests of other trees
# beside it. has_modes <flag...>: it has these modes, as stty -a names them.
# readline reads with -icanon -echo; cat with icanon echo, read -n 1 with
# -icanon echo, a program in raw mode with -opost: each tells who reads.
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
# the pty's size is not "rows columns"
size_other() { [ "$(stty -F "$TTY" size 2>/dev/null)" != "$1" ]; }
size_is() { ! size_other "$1"; }

# the bytes waiting in the pty for the program to read
queued() { python3 -c 'import fcntl,os,struct,sys,termios
fd = os.open(sys.argv[1], os.O_RDONLY | os.O_NONBLOCK | os.O_NOCTTY)
print(struct.unpack("i", fcntl.ioctl(fd, termios.FIONREAD, b"\0\0\0\0"))[0])' "$TTY"; }
queued_over() { [ "$(queued)" -gt "$1" ]; }

# the clipboard or the primary selection is that, or has such a line
clip_is() { [ "$(timeout 2 wl-paste -n 2>/dev/null)" = "$1" ]; }
clip_has() { timeout 2 wl-paste -n 2>/dev/null | grep -qx -- "$1"; }
primary_is() { [ "$(timeout 2 wl-paste -p -n 2>/dev/null)" = "$1" ]; }
primary_has() { timeout 2 wl-paste -p -n 2>/dev/null | grep -qx -- "$1"; }
# copy <file> [type]: the file into the clipboard, waited for until it serves it
clip_same() { timeout 10 wl-paste -n ${2:+-t "$2"} 2>/dev/null | cmp -s - "$1"; }
copy() {
	wl-copy ${2:+-t "$2"} <"$1"
	poll clip_same "$@"
}
file_has() { grep -qx -- "$2" "$1" 2>/dev/null; }
# the file is that many bytes
file_size() { [ "$(stat -c %s "$1" 2>/dev/null)" = "$2" ]; }
gone() { ! pgrep -f "$1" >/dev/null; }
running() { pgrep -f "$1" >/dev/null; }

# sway_conf [line...]: a 1000x700 output, no borders, mwt floating at MWT_X,
# MWT_Y and a window with the app_id other below it; more lines after.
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

# vinput, sway and the directory; a script with more to end does that first.
# Every job of the script too, before the wait: one left would hold it for good.
harness_cleanup() {
	[ -n "${VIN_PID:-}" ] && kill "$VIN_PID" 2>/dev/null
	[ -n "${SWAY:-}" ] && kill "$SWAY" 2>/dev/null
	local j
	for j in $(jobs -p); do kill "$j" 2>/dev/null; done
	wait 2>/dev/null
	rm -rf "$DIR"
}

# Both sockets, the Wayland one and sway's IPC, polled for, up to 5 s: swaymsg
# right after the first could find no IPC socket yet. Exports WAYLAND_DISPLAY and
# SWAYSOCK; false if they did not come. headless.sh, esctest.sh and
# profile-run.sh start sway themselves and wait with this.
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
	# A sway started again (evil.sh compositor_dies) gets a vinput of its own.
	# The old one reaped first: bash, reaping a coproc, unsets VIN and VIN_PID,
	# and would take the new one's.
	if [ -n "${VIN_PID:-}" ]; then
		kill "$VIN_PID" 2>/dev/null
		wait "$VIN_PID" 2>/dev/null
	fi
	vin_start
}
# vinput as a coproc: v sends it a command and waits for the answer.
vin_start() {
	coproc VIN { "$VINPUT" 1000 700; }
	VIN_PID=${VIN_PID:-}
	[ -n "$VIN_PID" ] || { echo "vinput ended at once" >&2; return 1; }
	# Bash closes a coproc's descriptors in subshells, and `shown | grep` is one.
	exec 7>&"${VIN[1]}" 8<&"${VIN[0]}"
}
v() { echo "$*" >&7; read -r -t 3 _ <&8; }

# A new virtual keyboard per wtype call: sway hands its first key over in
# wl_keyboard.enter, which a client must not take as a press. So each call
# starts with a key mwt ignores. Each waits KEY_PAUSE seconds after (0.3);
# run.sh, evil.sh, evil-mwc.sh and width.sh wait for what the keys do instead
# and set it to 0.
key_pause() { [ "${KEY_PAUSE:-0.3}" = 0 ] || sleep "${KEY_PAUSE:-0.3}"; }
T() {
	wtype -k Shift_L "$@"
	key_pause
}
K() { T -M ctrl -M shift -k "$1" -m shift -m ctrl; }
C() { T -M ctrl -k "$1" -m ctrl; }
# Shift held on vinput's keyboard while it clicks: the events go in order.
shift_click() { v hold shift; v click "${1:-left}"; v release shift; }

# window_rect [app_id]: "width height" of the window in sway's tree, or nothing;
# window_title [app_id] its title; window_size <w> <h> and window_place <x> <y>
# set them; pixel <x> <y> the colour there, in hex
window_rect() { swaymsg -t get_tree 2>/dev/null | python3 tests/swaytree.py size "${1:-mwt}"; }
window_title() { swaymsg -t get_tree 2>/dev/null | python3 tests/swaytree.py title "${1:-mwt}"; }
window_size() { swaymsg -q "[app_id=\"mwt\"] resize set $1 $2"; }
window_place() { swaymsg -q "[app_id=\"mwt\"] move position $1 $2"; }
pixel() { grim -g "$1,$2 1x1" -t ppm - 2>/dev/null | od -An -tx1 | tr -d ' \n'; }

# cells <cols> <rows>: CW and CH, the cell in logical pixels, from the mwt
# window's size; px <col> <row> then X and Y, the middle of that cell.
cells() {
	local w h
	read -r w h < <(window_rect mwt)
	[ -n "${h:-}" ] || return 1
	CW=$(((w - 2 * PAD) / $1))
	CH=$(((h - 2 * PAD) / $2))
}
px() { X=$((MWT_X + PAD + $1 * CW + CW / 2)); Y=$((MWT_Y + PAD + $2 * CH + CH / 2)); }

# The whole screen into the primary selection, from its first cell past its
# last. A click in the window's middle first: a press on another cell counts
# one (SEL11), so the drag is no double click however soon it comes. A mark
# in the primary selection before: it is there once mwt's copy replaced it,
# at most 3 s. shown [file] prints it, one line per row, and keeps it in
# DIR/file (shown).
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

# wait_window [app_id] [pid] [give_up]: until the window is in sway's tree, at
# most 10 s; with a pid, also until that process is gone, and with give_up until
# that command succeeds, for a window that never comes.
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
