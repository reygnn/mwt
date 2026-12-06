#!/bin/bash
# Adversarial black-box cases for mwt under a headless sway: hostile output,
# pastes and terminal settings, broken arguments, abuse of mouse and window.
# What mwt shows is read through a mouse drag and the primary selection.
# Prints OK, GAP, INFO or CRASH per case and fails on a GAP or a CRASH.
# Run with `make evil`; it needs a container. ONLY="case case" picks cases,
# EVIL_SHARD=I/N every Nth from the Ith (0 to N-1), VIN_LAYOUTS=1 says that $VINPUT takes XKB layouts as a third argument.
set -u
[ -e /run/.containerenv ] || {
	echo "evil: only in a container, it kills every mwt, sleep and yes it finds: make evil"
	exit 1
}
cd "$(dirname "$0")/.." || exit 1
MWT=${MWT:-$PWD/mwt}
RCWRAP=$PWD/tests/rcwrap.py
NAME=$(basename "$MWT")
VINPUT=${VINPUT:-${MWC_DIR:-../../mwc}/build/vinput}
ONLY=${ONLY:-}
EVIL_SHARD=${EVIL_SHARD:-}
CASE_NO=0
GAPS=0
CRASHES=0
[ -x "$MWT" ] || { echo "evil: $MWT not built"; exit 1; }
[ -x "$VINPUT" ] || { echo "evil: $VINPUT not built"; exit 1; }

. tests/lib.sh
harness_dir evil
export ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1
# The prompts are counted without a byte to the terminal: a DSR there would end
# the strings some cases leave open. synced is for a case that needs mwt to
# have read what came before, as a paste after the end of bracketed paste.
printf 'PS1="\\w\\$ "\nPROMPT_COMMAND=%q\n%s\n' "$COUNT_PROMPT" "$SYNCED" >"$HOME/.bashrc"
KEY_PAUSE=0 # each step waits for what it needs
# The helpers below build where the tests run (tests/Containerfile): one that
# does not is a broken harness, and the cases that need it would prove nothing.
built() { [ "$1" = 0 ] || { echo "evil: a helper did not build:"; cat "$DIR/stall.build"; exit 1; }; }
# A clipboard reader that asks and never reads, for stalled_pipes.
STALL=$DIR/stallreader
SCAN=$(pkg-config --variable=wayland_scanner wayland-scanner)
XML=tests/wlr-data-control-unstable-v1.xml
{ "$SCAN" client-header "$XML" "$DIR/wlr-data-control-unstable-v1-client-protocol.h" &&
	"$SCAN" private-code "$XML" "$DIR/data-control.c" &&
	cc -std=c11 -O1 -I"$DIR" -o "$STALL" tests/stallreader.c "$DIR/data-control.c" \
		$(pkg-config --cflags --libs wayland-client); } >"$DIR/stall.build" 2>&1
built $?
# And a clipboard source that does not behave, for silent_source and flood_source.
SRC=$DIR/stallsource
cc -std=c11 -O1 -I"$DIR" -o "$SRC" tests/stallsource.c "$DIR/data-control.c" \
	$(pkg-config --cflags --libs wayland-client) >>"$DIR/stall.build" 2>&1
built $?
# memfd_create that fails on demand, for buffer_fail.
FAILMEMFD=$DIR/failmemfd.so
cc -std=c11 -O1 -shared -fPIC -o "$FAILMEMFD" tests/failmemfd.c -ldl >>"$DIR/stall.build" 2>&1
built $?
# And pidfd_open that fails, for no_pidfd.
FAILPIDFD=$DIR/failpidfd.so
cc -std=c11 -O1 -shared -fPIC -o "$FAILPIDFD" tests/failpidfd.c -ldl >>"$DIR/stall.build" 2>&1
built $?
# no limit, as in compositors that have none: zoom_limit needs a window over 2 GiB,
# tiny one as small as mwt's minimum size, one cell
sway_conf "floating_maximum_size -1 x -1" "floating_minimum_size -1 x -1"

cleanup() {
	pkill -x "$NAME" 2>/dev/null
	harness_cleanup
}
trap cleanup EXIT
SWAY=
LOG=$DIR/log.none
CASE=none
start_sway() { sway_start || { echo "evil: sway did not start"; exit 1; }; }
start_sway

# sel_screen and shown (lib.sh) select the screen; sel_history everything from
# the top of the scrollback.
# wtype's keys reach mwt before vinput's next event: pages waits for nothing.
pages() { local a=() i; for ((i = 0; i < $2; i++)); do a+=(-k "$1"); done; wtype -k Shift_L -M shift "${a[@]}" -m shift; }
# A click in the middle first, as sel_screen does: the press on the first cell
# then counts one, however soon after the last one.
sel_history() {
	pages Prior "$HIST_PAGES"
	click_middle
	v move $((MWT_X + 1)) $((MWT_Y + 1)); v down left; v move 60 $((MWT_Y + 1)); v up left
	pages Next "$HIST_PAGES"
	v move 500 "$R_LAST"
	shift_click
}
# copy_selection: Ctrl+Shift+C, waited for until the clipboard holds no longer
# the mark put there before
clip_new() { ! clip_is "$SEL_MARK"; }
primary_new() { ! primary_is "$SEL_MARK"; }
copy_selection() {
	wl-copy -- "$SEL_MARK"
	poll clip_is "$SEL_MARK"
	K c
	poll clip_new
}
try() { local n=$1 p=$2 i; for ((i = 0; i < n; i++)); do shown | grep -qx -- "$p" && return 0; sleep 0.2; done; return 1; }
alive() { pgrep -x "$NAME" >/dev/null; }
mwtpid() { pgrep -xn "$NAME"; }
# TP <wtype args>: a line typed, then the shell's next prompt or the end of
# mwt; TS <command>: the same once mwt has read all of its output too
dead() { ! alive; }
back() { prompted "$1" || dead; }
TP() {
	local n
	n=$(prompts)
	T "$@" -k Return
	poll back "$n" || { [ -n "${TRY:-}" ] || gap "no prompt after '$*'"; return 1; }
}
TS() { TP "$1; synced"; }
# the shell is at its first prompt, or mwt ended
started() { prompted 0 || dead; }
# seen <pattern>, seen_f <text>: a line of the screen has it
seen() { shown >/dev/null; grep -q -- "$1" "$DIR/shown"; }
seen_f() { shown >/dev/null; grep -qF -- "$1" "$DIR/shown"; }
# The bytes the shell has read. readline reads all that comes at once, so a
# paste into it is there once the count went up by its length, brackets
# included: keys typed before would go out first (SHELL1 orders only what
# waits).
rchar() { awk '/^rchar/ { print $2 }' "/proc/$SHELL_PID/io" 2>/dev/null || echo 0; }
read_since() { [ $(($(rchar) - $1)) -ge "$2" ] || dead; }
kv() {
	local r
	r=$(rchar)
	K v
	poll read_since "$r" "$1" || { [ -n "${TRY:-}" ] || gap "the paste did not reach the shell: $(($(rchar) - r)) of $1 bytes"; return 1; }
}
# paste_file <file>: it into the clipboard, then pasted into readline
paste_file() {
	copy "$1"
	kv $(($(stat -c %s "$1") + 12))
}
# copy_text <text>: it into the clipboard, waited for
copy_text() {
	printf '%s' "$1" >"$DIR/clip"
	copy "$DIR/clip"
}
# cat is running, with the end of bracketed paste in effect: T 'synced; cat ...'
cat_runs() { running '^cat$'; }

# The middle of rows 1 and 2 and of the last row, in pixels, for the 80x24 window.
# Without a window to measure the cases would click wrong rows: none are set.
measure() {
	cells 80 24 || { echo "evil: no mwt window to measure the rows in"; exit 1; }
	px 0 1; R1=$Y
	px 0 2; R2=$Y
	px 0 23; R_LAST=$Y
}
CH=
# Until the window shows, or mwt is gone: some cases start one that ends at once,
# or that never gets a window. At most 10 s.
# gone after a moment, or it said why it ended
mwt_gave_up() { { [ "$((SECONDS - WAIT_START))" -ge 1 ] && ! alive; } || [ -s "$DIR/rc" ]; }
wait_mwt() {
	WAIT_START=$SECONDS
	wait_window mwt "" mwt_gave_up || return 1
	[ -n "${CH:-}" ] || measure
}
# With a window, until the shell's first prompt and its pty: keys typed before
# would be echoed by the kernel and then again by readline.
start_mwt() {
	LOG=$DIR/log.$CASE
	rm -f "$PROMPTS"
	(cd "$HOME" && env "$@" sh -c '"$0" >"$1" 2>&1 &' "$MWT" "$LOG")
	wait_mwt || return 1
	poll started
	shell_tty
	return 0
}
# SIGTERM, waited for: a mwt that hangs on it is a gap, not killed unseen. It
# waits 2 s for a shell that ignores SIGHUP, so 3 s. rcwrap.py writes how mwt
# ended after it is gone: the next start_rc would find that in $DIR/rc.
cleared() { ! { pgrep -x "$NAME" || pgrep -x sleep || pgrep -x yes || pgrep -f "$RCWRAP"; } >/dev/null; }
stop_mwt() {
	local i
	pkill -x "$NAME" 2>/dev/null
	for ((i = 0; i < 30; i++)); do alive || break; sleep 0.1; done
	alive && gap "mwt did not end on SIGTERM within 3 s"
	pkill -9 -x "$NAME" 2>/dev/null
	pkill -x sleep 2>/dev/null
	pkill -x yes 2>/dev/null
	poll cleared || pkill -9 -x 'sleep|yes' 2>/dev/null
}
ok() { echo "OK    [$CASE] $*"; }
gap() { GAPS=$((GAPS + 1)); echo "GAP   [$CASE] $*"; }
info() { echo "INFO  [$CASE] $*"; }
check_log() {
	if grep -q 'AddressSanitizer\|runtime error\|LeakSanitizer' "$LOG" 2>/dev/null; then
		CRASHES=$((CRASHES + 1))
		echo "CRASH [$CASE] sanitizer:"
		grep -m1 -A14 'AddressSanitizer\|runtime error' "$LOG"
	fi
	# a protocol error is mwt's fault, whatever the case provoked
	if grep -qi 'protocol error' "$LOG" 2>/dev/null; then
		gap "Wayland protocol error: $(grep -i -m1 'protocol error' "$LOG" | cut -c1-160)"
	fi
	if grep -qi 'critical\|warning' "$LOG" 2>/dev/null; then
		echo "LOG   [$CASE] $(grep -i -m3 'critical\|warning' "$LOG" | cut -c1-200 | tr '\n' '|')"
	fi
}
# run <name> <function>
run() {
	CASE=$1
	if [ -n "$ONLY" ] && ! [[ " $ONLY " == *" $1 "* ]]; then return; fi
	CASE_NO=$((CASE_NO + 1))
	if [ -n "$EVIL_SHARD" ] && [ $(((CASE_NO - 1) % ${EVIL_SHARD#*/})) != "${EVIL_SHARD%/*}" ]; then
		return
	fi
	local t0=$SECONDS
	rm -f "$DIR/rc" # wait_mwt takes one as the end of mwt
	"$1"
	check_log
	stop_mwt
	echo "      ($1: $((SECONDS - t0))s)"
}

# ---- generators
cat >"$HOME/fuzz.py" <<'EOF'
import os, random, sys
r = random.Random(int(sys.argv[1]))
total = int(sys.argv[2])
frags = [b"\x1b", b"\x1b[", b"\x1b]", b"\x1bP", b"\x07", b"\x1b\\", b"\x18", b"\x1a", b"\r", b"\n", b"\b", b"\t", b"\x0b", b"\x0c", b"\x7f", b"\0",
  b"\x1b[K", b"\x1b[1K", b"\x1b[2K", b"\x1b[99999C", b"\x1b[99999D", b"\x1b[0G", b"\x1b[40G", b"\x1b[;;;K", b"\x1b[?25h", b"\x1b[-5C",
  b"\xc3", b"\xe2\x82", b"\xf0\x9f\x98", b"\xff", b"\xc0\x80", b"\xed\xa0\x80", b"\xf4\x90\x80\x80", b"\xef\xbf\xbe", b"\xef\xbf\xbf", b"\xf4\x8f\xbf\xbf",
  "ä".encode(), "€".encode(), "漢字".encode(), "🙂".encode(), "👩‍👩‍👧‍👦".encode(), "é̂̃̄̅̆".encode(), "⃐".encode(), "‍".encode(), "️".encode(), "̀".encode(), "‮".encode(), " ".encode(), " ".encode(), "﻿".encode(), "\U000e0041".encode(), "נסיון".encode(), "مرحبا".encode(), "नि".encode(), "\xad".encode(), "<b>&amp;".encode(),
  b"x" * 79, b"y" * 80, b"z" * 81, "漢".encode() * 41]
out = bytearray()
while len(out) < total:
    if r.random() < 0.05:
        out += bytes(r.randrange(256) for _ in range(r.randrange(40)))
    else:
        out += r.choice(frags)
fd = 1
out += b"\x18\r\n"
view = memoryview(out)
while view:
    n = os.write(fd, view[:r.randrange(1, 9000)])
    view = view[n:]
EOF
cat >"$HOME/flip.sh" <<'EOF'
#!/bin/bash
# the current row flips between one and two byte characters
a=$(printf 'a%.0s' {1..70}); b=$(printf 'ä%.0s' {1..70})
while :; do printf '%s\r' "$a"; sleep 0.013; printf '%s\r' "$b"; sleep 0.017; done
EOF
# For paste_bracket_on_signal: a program in cbreak mode with ISIG, as readline
# leaves the terminal, and NOFLSH, so the kernel keeps on a Ctrl+C what came
# before it, and what mwt sent can be seen. "seen" reads the start of a
# bracketed paste and then stops reading; "unsent" reads nothing and turns
# bracketed paste on only once ~/go exists. After SIGINT it reads what comes
# within a second and writes how many opening and closing brackets it got.
cat >"$HOME/brackets.py" <<'EOF'
import os, select, signal, sys, termios, time
mode, out = sys.argv[1], sys.argv[2]
old = termios.tcgetattr(0)
a = termios.tcgetattr(0)
a[3] = (a[3] & ~(termios.ICANON | termios.ECHO)) | termios.ISIG | termios.NOFLSH
a[6][termios.VMIN], a[6][termios.VTIME] = 1, 0
termios.tcsetattr(0, termios.TCSANOW, a)
intr = []
signal.signal(signal.SIGINT, lambda *_: intr.append(1))
got = b""
def read(wait):
    global got
    r, _, _ = select.select([0], [], [], wait)
    if r:
        d = os.read(0, 65536)
        got += d
        return len(d)
    return 0
if mode == "seen":
    os.write(1, b"\033[?2004hready\r\n")
    end = time.time() + 10
    while time.time() < end and (b"\033[200~" not in got or
                                 len(got) < got.index(b"\033[200~") + 100):
        read(0.1)
else:
    os.write(1, b"ready-unsent\r\n")
    while not os.path.exists(os.path.expanduser("~/go")):
        time.sleep(0.05)
    os.write(1, b"\033[?2004hset\r\n")
end = time.time() + 10
while not intr and time.time() < end:
    time.sleep(0.05)
while intr and read(1.0):
    pass
os.write(1, b"\033[?2004l")
termios.tcsetattr(0, termios.TCSANOW, old)
with open(out, "w") as f:
    f.write("%d %d\n" % (got.count(b"\033[200~"), got.count(b"\033[201~")) if intr else "noint\n")
EOF
python3 - "$DIR" <<'EOF'
import random, sys
d = sys.argv[1]
r = random.Random(7)
alpha = "abcdefgh äöüßéèñ€漢字🙂нет"
with open(d + "/integrity.txt", "w", encoding="utf-8") as f:
    size = 0
    while size < 1000000:
        n = r.choice([0, 1, 5, 80, 81, 200, 1000, 3000])
        s = "".join(r.choice(alpha) for _ in range(n))
        s = s.encode()[:3990].decode(errors="ignore")
        f.write(s + "\n")
        size += len(s.encode()) + 1
with open(d + "/big.txt", "w") as f:
    for i in range(17 * 1024 * 1024 // 64 + 1000):
        f.write(("%063d" % i) + "\n")
with open(d + "/colon.txt", "w") as f:
    for i in range(20000):
        f.write(": %060d\n" % i)
with open(d + "/slow.txt", "w") as f:
    for i in range(3000):
        f.write("sleep 0.01; echo t >>~/ticks\n")
EOF

# Comments, a long line and a pipeline over lines with backslashes.
cat >"$DIR/snippet.sh" <<'SNIPPET'
# 1) cat: Inhalt einer Datei ausgeben, hier die Infos zu deiner Linux-Distribution
cat /etc/os-release

# 2) grep: alle Benutzer mit Bash als Login-Shell finden, -n zeigt die Zeilennummern
grep -n "/bin/bash" /etc/passwd  # Kommentar am Zeilenende

# 3) Pipeline über mehrere Zeilen (mit \): die 5 größten Dateien in /etc nach Größe sortiert anzeigen. Dieser Kommentar ist absichtlich sehr lang, damit du sehen kannst, ob dein Terminal lange Zeilen sauber umbricht oder abschneidet
ls -la /etc \
  | sort -k5 -n -r \
  | head -n 5 \
  | awk '{print $5, $9}'
SNIPPET
bash "$DIR/snippet.sh" >"$DIR/snippet.out" 2>&1

# ---- output parser
dcs_swallow() {
	start_mwt
	TP 'printf "\033P"'
	T 'echo sichtbar-1' -k Return
	if try 8 'sichtbar-1'; then ok "output comes back after an unterminated DCS"; return; fi
	gap "ESC P with no terminator: every later line of output disappears, prompt included"
}
osc_swallow_cat() {
	start_mwt
	printf 'text before\033]0;never ends\nline2\nline3\n' >"$HOME/bin.dat"
	T 'cat ~/bin.dat' -k Return
	T 'echo sichtbar-3' -k Return
	if try 8 'sichtbar-3'; then ok "cat of a file with a stray ESC ]"; else gap "cat of a file containing one stray ESC ] blanks the terminal for good"; fi
}
fuzz() {
	start_mwt
	local s
	# resizes and copies spread over the output, then the next round once
	# the shell is back
	local n i
	for s in 1 2 3 4; do
		n=$(prompts)
		T "python3 ~/fuzz.py $s 1500000; echo fuzz-$s-ende" -k Return
		for i in 1 2 3 4 5 6; do
			swaymsg -q "[app_id=\"mwt\"] resize set $((200 + RANDOM % 700)) $((100 + RANDOM % 500)), move position 20 20" 2>/dev/null
			sel_screen; K c
			sleep 0.4
			alive || break 2
		done
		TIMEOUT=60 poll prompted "$n" || { alive && gap "fuzz round $s did not end in 60 s"; }
		alive || break
	done
	if alive; then
		# the terminal's answers to queries in the noise wait in the input line
		C u
		T 'echo fuzz-alive' -k Return
		if try 12 'fuzz-alive'; then ok "4 x 1.5 MB fuzz with resizes"; else gap "alive after fuzz, but output does not come back: $(tail -3 "$DIR/shown" | cut -c1-70 | tr '\n' '|')"; fi
	else
		gap "mwt died in the fuzz"
		tail -30 "$LOG"
	fi
}
noncharacters() {
	start_mwt
	TS 'python3 -c "import sys;sys.stdout.buffer.write(b\"[\\xef\\xbf\\xbf|\\xef\\xbf\\xbe|\\xf4\\x8f\\xbf\\xbf|\\xf3\\xa0\\x80\\x81]\\n\")"'
	shown >/dev/null
	# VT10: noncharacters, which wcwidth() cannot print, take a cell each and
	# are copied; the tag U+E0001 has width 0 and is dropped
	if grep -qxF "$(printf '[\xef\xbf\xbf|\xef\xbf\xbe|\xf4\x8f\xbf\xbf|]')" "$DIR/shown"; then ok "noncharacters survive drawing and copying"
	else gap "noncharacters: the copy has '$(grep -a '^\[' "$DIR/shown" | od -An -c | tr -s ' \n' ' ' | cut -c1-120)'"; fi
}

# ---- selection
mid_char_selection() {
	start_mwt
	C l
	T 'bash ~/flip.sh' -k Return
	poll running 'flip.sh'
	# the random pauses meet the row at random points of its flips; each
	# selection is read once it replaced the mark
	local bad=0 n
	for ((n = 1; n <= 80; n++)); do
		wl-copy -p -- "$SEL_MARK"
		v move $((90 + n % 12 * 9)) $R1
		v down left
		sleep 0.0$((RANDOM % 9 + 1))
		v move $((200 + n % 12 * 8)) $R1
		sleep 0.0$((RANDOM % 9 + 1))
		v up left
		poll primary_new || { gap "selection $n never reached the primary selection"; break; }
		timeout 2 wl-paste -p -n >"$DIR/prim" 2>/dev/null
		python3 -c "open('$DIR/prim','rb').read().decode()" 2>/dev/null || { bad=$((bad + 1)); cp "$DIR/prim" "$DIR/prim.bad"; }
		alive || break
	done
	C c
	if ! alive; then gap "mwt died while a selection crossed a changing row"; return; fi
	if [ "$bad" -gt 0 ]; then gap "$bad/80 selections hand out invalid UTF-8 (cut inside a character): $(od -An -c "$DIR/prim.bad" | head -2 | tr -s ' ' | cut -c1-80)"; else ok "80 selections over a changing row, none cut inside a character"; fi
}
drag_during_flood() {
	start_mwt
	T 'seq 1 2000000' -k Return
	v move 100 100; v down left
	local i
	# the drag goes on through the flood, then rests past the bottom edge
	for i in 1 2 3 4 5 6 7 8; do v move $((100 + i * 20)) $((100 + i * 60)); sleep 0.2; done
	v move 100 690; sleep 1.5
	C l 2>/dev/null
	v up left
	C c
	poll gone '^seq 1 2000000$'
	T 'echo drag-ende' -k Return
	if alive && try 12 'drag-ende'; then ok "drag past the edge through a flood and trims, Ctrl+L mid drag"; else gap "drag during a flood broke mwt"; fi
}
select_history() {
	start_mwt
	TIMEOUT=30 TS 'seq 1 30000'
	pages Prior "$HIST_PAGES"
	shown >/dev/null
	local top
	top=$(grep -xE '[0-9]+' "$DIR/shown" | head -1)
	# 24 rows: 23 numbers, 29978 to 30000, and the prompt; config.h's lines above them
	local first=$((29978 - HIST))
	if [ "$top" = "$first" ]; then ok "scrollback keeps its $HIST lines, the top shows $top"; else gap "top of the scrollback after 30000 lines: '$top', expected $first"; fi
	pages Next "$HIST_PAGES"
	sel_history
	copy_selection
	local n last
	n=$(timeout 8 wl-paste -n | wc -l)
	last=$(timeout 8 wl-paste -n | grep -xE '[0-9]+' | tail -1)
	# from the first one kept to 30000 and the prompt, which ends without a newline
	if [ "$last" = 30000 ] && [ "$n" = $((HIST + 23)) ]; then ok "a selection over the whole scrollback, $n lines"; else gap "selection over the scrollback: $n lines, expected $((HIST + 23)), last '$last'"; fi
}
click_clusters() {
	start_mwt
	C l
	TS 'python3 -c "print(\"漢字 👩‍👩‍👧‍👦 éé נסיון abc مرحبا ﻿   x\"*3)"'
	local x
	for x in 40 90 140 200 260 320 380 440 500 560 620; do
		# a triple click, its third a moment later; the drag's press is on
		# another cell, and so is the next click: each counts one (SEL11)
		v move "$x" $R1; v click left; v click left; sleep 0.05
		v click left
		v move "$x" $R2; v down left; v move $((x + 77)) $R1; v up left
		alive || break
	done
	if alive; then ok "clicks and drags over clusters, RTL text, separators"; else gap "mwt died on clicks over clusters"; fi
}

# ---- paste
paste_integrity() {
	start_mwt
	T 'synced; cat >~/out.txt' -k Return
	poll cat_runs
	copy "$DIR/integrity.txt"
	local t0=$SECONDS
	K v
	TIMEOUT=180 poll file_size "$HOME/out.txt" "$(stat -c %s "$DIR/integrity.txt")"
	C d
	poll gone '^cat$'
	if cmp -s "$DIR/integrity.txt" "$HOME/out.txt"; then ok "1 MB paste with long UTF-8 lines arrives byte for byte in $((SECONDS - t0))s"; else gap "paste differs: $(cmp "$DIR/integrity.txt" "$HOME/out.txt" 2>&1 | cut -c1-120), sizes $(stat -c %s "$DIR/integrity.txt") / $(stat -c %s "$HOME/out.txt")"; fi
}
over_done() { file_size "$HOME/over.txt" "$(stat -c %s "$DIR/big.txt")" || grep -q 'paste dropped' "$LOG"; }
paste_over_16mb() {
	start_mwt
	T 'synced; stty -echo; cat >~/over.txt; stty echo' -k Return
	poll cat_runs
	copy "$DIR/big.txt"
	local t0=$SECONDS
	K v
	# under PASTE_MAX_MIB: all of it; a drop ends the wait at once
	TIMEOUT=200 poll over_done
	C d
	poll gone '^cat$'
	local all got
	all=$(wc -l <"$DIR/big.txt")
	got=$(wc -l <"$HOME/over.txt")
	if [ "$got" = "$all" ] && cmp -s "$DIR/big.txt" "$HOME/over.txt"; then ok "17 MB paste complete in $((SECONDS - t0))s"
	else gap "17 MB paste: ${got:-no} of $all lines arrived ($((SECONDS - t0))s), log: $(grep 'paste' "$LOG" | head -1)"; fi
	alive || gap "mwt died"
}
# What a large paste needed is given back once the program has read it: the
# raw paste was kept until the next one, and the buffer to the pty never shrank,
# some 34 MB after a 17 MB paste. SMALL_QUARANTINE, so that ASan lets go too.
paste_memory() {
	start_mwt "$SMALL_QUARANTINE"
	local pid r0 r1
	pid=$(mwtpid)
	T 'synced; stty -echo; cat >~/mem.txt; stty echo' -k Return
	poll cat_runs
	r0=$(awk '/VmRSS/{print $2}' /proc/$pid/status)
	copy "$DIR/big.txt"
	K v
	TIMEOUT=200 poll file_size "$HOME/mem.txt" "$(stat -c %s "$DIR/big.txt")" ||
		gap "the 17 MB paste did not arrive: $(stat -c %s "$HOME/mem.txt" 2>/dev/null) bytes"
	C d
	poll gone '^cat$'
	r1=$(awk '/VmRSS/{print $2}' /proc/$pid/status)
	info "RSS around a 17 MB paste: $r0 kB before, $r1 kB once it was read"
	if [ "$r1" -gt $((r0 + 8192)) ]; then gap "a 17 MB paste, read, leaves mwt $((r1 - r0)) kB larger"; else ok "a large paste, once read, leaves mwt no larger"; fi
}
# A reply behind a large paste the program has not read yet: the limit on
# replies waiting counted the paste too, and past 1 MiB of it mwt dropped
# every reply, so a program asking for the cursor waited in vain.
reply_behind_paste() {
	cat >"$DIR/rbp.py" <<'PY'
import fcntl, os, re, select, struct, termios, time, tty
old = termios.tcgetattr(0)
tty.setraw(0)
open(os.path.expanduser("~/rbp.ready"), "w").close()
# the paste comes in meanwhile and waits, unread: the kernel's queue full
end = time.time() + 60
while time.time() < end and struct.unpack("i", fcntl.ioctl(0, termios.FIONREAD, b"\0" * 4))[0] < 4000:
    time.sleep(0.05)
os.write(1, b"\033[6n")
data, end = b"", time.time() + 30
while time.time() < end:
    r, _, _ = select.select([0], [], [], 1)
    if r:
        data += os.read(0, 65536)
    elif re.search(rb"\033\[\d+;\d+R", data):
        break
termios.tcsetattr(0, termios.TCSAFLUSH, old)
print("rbp-got" if re.search(rb"\033\[\d+;\d+R", data) else "rbp-none", len(data))
PY
	rm -f "$HOME/rbp.ready"
	start_mwt
	T "python3 $DIR/rbp.py" -k Return
	poll test -e "$HOME/rbp.ready"
	copy "$DIR/big.txt"
	K v
	TIMEOUT=60 poll seen '^rbp-'
	if shown | grep -q '^rbp-got'; then ok "a reply behind a 17 MB paste gets through"
	else gap "a reply behind a 17 MB paste was dropped: $(shown | grep '^rbp-' | head -1)"; fi
}
paste_bidi() {
	start_mwt
	T 'synced; cat >~/bidi.txt' -k Return
	poll cat_runs
	copy_text "$(printf 'echo \xe2\x80\xaegnp.exe')"
	K v
	poll file_size "$HOME/bidi.txt" "$(stat -c %s "$DIR/clip")"
	C d
	poll gone '^cat$'
	# PASTE9: what is not a control stays, U+202E too
	if cmp -s "$DIR/clip" "$HOME/bidi.txt"; then ok "U+202E from a paste reaches the program"
	else gap "U+202E from a paste: the program got '$(od -An -c "$HOME/bidi.txt" | tr -s ' \n' ' ')'"; fi
}
PASTED_ESCAPE='echo a[201~b]52cd'
paste_escape() {
	start_mwt
	# what reaches the shell, the controls gone, in brackets
	printf 'echo a\033[201~b\033]52\007c\x9bd' >"$DIR/clip"
	copy "$DIR/clip"
	kv $((${#PASTED_ESCAPE} + 12))
	T -k Return
	if try 6 'a\[201~b\]52cd'; then ok "control bytes stripped from a paste"; else gap "paste result: $(tail -3 "$DIR/shown" | cut -c1-100)"; fi
	# C1 in UTF-8 (U+009B is CSI, U+0085 NEL) goes too. The screen drops C1
	# anyway, so what the program got is looked at in a file.
	T 'synced; stty -echo; cat >~/c1.txt; stty echo' -k Return
	poll cat_runs
	printf 'a\xc2\x9bb\xc2\x85c\xc3\xa4d\n' >"$DIR/clip"
	copy "$DIR/clip"
	K v
	poll test -s "$HOME/c1.txt"
	C d
	poll gone '^cat$'
	if [ "$(cat "$HOME/c1.txt" 2>/dev/null)" = "$(printf 'abc\xc3\xa4d')" ]; then
		ok "C1 controls in UTF-8 dropped from a paste, other UTF-8 kept"
	else
		gap "C1 in UTF-8 pasted, cat wrote: '$(od -c "$HOME/c1.txt" 2>/dev/null | head -2 | tr -s ' \n' ' ')'"
		pkill -x cat
	fi
}
# A program that does not read, pasted into again and again: what waits for it
# is limited as one paste is. sleep 1.5 between pastes: a new one replaces one
# still being read, and mwt shows nothing of where reading is.
paste_queue_limit() {
	start_mwt
	T 'sleep 300' -k Return
	poll running '^sleep 300$'
	copy "$DIR/big.txt"
	local i
	for i in 1 2 3 4; do K v; sleep 1.5; done
	if poll grep -q 'paste dropped: 64 MiB would wait' "$LOG"; then ok "a fourth 17 MB paste into a program that does not read is dropped, with a message"
	else gap "four 17 MB pastes wait for a program that does not read, mwt at $(ps -o rss= -p "$(mwtpid)") kB"; fi
	C c
	poll gone '^sleep 300$'
	alive || { gap "mwt died"; return; }
	T 'echo nach dem paste' -k Return
	if try 25 'nach dem paste'; then ok "and mwt goes on after it"; else gap "after the dropped paste mwt does not go on"; fi
}
# A byte that is not UTF-8 is taken as Latin-1 and doubles: 40 MB of them is
# 80 MB to send, over the limit.
paste_latin1_limit() {
	start_mwt
	T 'synced; stty -echo; cat >~/l1.txt; stty echo' -k Return
	poll cat_runs
	head -c 40000000 /dev/zero | tr '\0' '\351' >"$DIR/latin1"
	copy "$DIR/latin1" text/plain
	K v
	poll grep -q 'paste dropped: larger than 64 MiB' "$LOG"
	C d
	poll gone '^cat$'
	rm -f "$DIR/latin1"
	local got
	got=$(stat -c %s "$HOME/l1.txt" 2>/dev/null || echo 0)
	if grep -q 'paste dropped: larger than 64 MiB' "$LOG" && [ "$got" = 0 ]; then ok "40 MB of Latin-1, 80 MB as UTF-8, is dropped whole, with a message"
	else gap "40 MB of Latin-1: $got bytes reached the program, log: $(grep 'paste' "$LOG" | head -1)"; fi
	alive || gap "mwt died"
}
# ^C, ^Z, ^D, ^U and DEL in pasted text act in the kernel's line discipline,
# bracketed paste or not; only tab, CR and LF may stay of the controls.
PASTED_CONTROLS='echo abcde'
paste_controls() {
	start_mwt
	printf 'echo a\003b\025c\177d\032e' >"$DIR/clip"
	copy "$DIR/clip"
	kv $((${#PASTED_CONTROLS} + 12))
	T -k Return
	if try 6 'abcde'; then ok "controls dropped from a bracketed paste"; else gap "bracketed paste with controls: $(tail -3 "$DIR/shown" | tr '\n' '|' | cut -c1-100)"; fi
	T 'synced; cat >~/c0.txt' -k Return
	poll cat_runs
	printf 'eins\003zwei\032drei\004vier\025fuenf\177sechs\tsieben\n' >"$DIR/clip"
	copy "$DIR/clip"
	K v
	poll test -s "$HOME/c0.txt"
	C d
	poll gone '^cat$'
	if [ "$(cat "$HOME/c0.txt" 2>/dev/null)" = "$(printf 'einszweidreivierfuenfsechs\tsieben')" ]; then
		ok "controls dropped from a plain paste, the tab kept"
	else
		gap "plain paste with controls, cat wrote: '$(od -c "$HOME/c0.txt" 2>/dev/null | head -2 | tr -s ' \n' ' ')'"
		pkill -x cat
	fi
}
ctrl_c_behind_paste() {
	start_mwt
	T 'sleep 300' -k Return
	poll running '^sleep 300$'
	copy "$DIR/colon.txt"
	K v
	# the paste fills what the kernel holds for sleep, the rest waits in mwt
	poll queued_over 4000 || gap "the paste did not fill the pty: $(queued) bytes"
	C c
	if ! TIMEOUT=3 poll gone '^sleep 300$'; then
		gap "Ctrl+C does not reach the program: the byte queues behind a paste the program never reads. 'sleep 300' still runs 3 s later"
		C c
		TIMEOUT=1 poll gone '^sleep 300$' || info "a second Ctrl+C does not help either"
	else ok "Ctrl+C works during a blocked paste"; fi
	return 0
}
paste_holds_until_return() {
	start_mwt
	# all of the paste is in readline once the shell read it; a line run
	# before would have written a tick by then
	paste_file "$DIR/slow.txt"
	local a
	a=0
	[ -e "$HOME/ticks" ] && a=$(wc -l <"$HOME/ticks")
	if [ "$a" = 0 ]; then ok "a bracketed paste runs nothing before Return"; else gap "a bracketed paste ran $a lines before Return"; fi
	local n
	n=$(prompts)
	C c
	poll back "$n"
	T 'echo nach-paste' -k Return
	try 6 'nach-paste' && ok "Ctrl+C drops a held paste" || gap "no prompt after Ctrl+C on a held paste"
	rm -f "$HOME/ticks"
}
line_limits() {
	start_mwt
	# each paste waited for: keys after it would go out first
	python3 -c "print('€'*1334, end='')" >"$DIR/clip"
	paste_file "$DIR/clip"
	T -k Left -k Left -k Delete -k BackSpace
	T 'é'
	C w
	C a
	T -k Delete
	python3 -c "print('a'*3990, end='')" >"$DIR/clip"
	paste_file "$DIR/clip"
	kv $(($(stat -c %s "$DIR/clip") + 12))
	C u
	python3 -c "print('A'*3995, end='')" >"$DIR/clip"
	T 'echo '
	paste_file "$DIR/clip"
	T 'ééé'
	T -k Up -k Down -k Down
	C u
	python3 -c "print('printf %s '+'B'*3970+' | wc -c')" >"$DIR/clip"
	paste_file "$DIR/clip"
	T -k Return
	if alive && try 8 '3970'; then ok "edits at INPUT_MAX, multibyte at the boundary; a long line runs"; else gap "line limits: $(tail -2 "$DIR/shown" | cut -c1-120)"; fi
}

# What a paste must do, whatever it looks like: the kernel echoes the lines as
# they arrive while bash already answers, so prompts and echo mix. Each line of
# output appears, which takes the 3 backslashes, and the shell has no complaint.
snippet_results() {
	local missing=0 l
	while IFS= read -r l; do
		grep -qF -- "$l" "$DIR/shown" || { missing=$((missing + 1)); gap "$1: no output '$(echo "$l" | cut -c1-60)'"; }
	done <"$DIR/snippet.out"
	[ "$missing" = 0 ] && ok "$1: all output is there, in order of the commands"
	if grep -q 'command not found\|syntax error' "$DIR/shown"; then gap "$1: shell errors: $(grep -m1 'command not found\|syntax error' "$DIR/shown" | cut -c1-70)"; fi
	local a b c
	a=$(grep -n -m1 -F 'LOGO=' "$DIR/shown" | cut -d: -f1)
	b=$(grep -n -m1 ':\(/usr\)\?/bin/bash' "$DIR/shown" | cut -d: -f1) # Arch has it in /usr
	c=$(grep -n -m1 -F "$(tail -5 "$DIR/snippet.out" | head -1)" "$DIR/shown" | cut -d: -f1)
	[ "${a:-0}" -lt "${b:-0}" ] && [ "${b:-0}" -lt "${c:-0}" ] || gap "$1: the output is out of order: $a $b $c"
}
# The rows of the tall window hold the whole session, the screen is what shows.
tall() {
	swaymsg -q '[app_id="mwt"] resize set 970 670, move position 20 20'
	poll size_other "24 80"
	C l
}
shows_file() { shown >/dev/null; cmp -s "$1" "$DIR/shown"; }
# Typed, it reads as a session should. A line that ends a command waits for the
# prompt: typed while the command runs, the kernel would echo it, then readline.
snippet_typed() {
	start_mwt
	tall
	local l
	while IFS= read -r l; do
		if [ -z "$l" ]; then TP
		elif [[ $l == *\\ ]]; then T "$l" -k Return
		else TP "$l"; fi
	done <"$DIR/snippet.sh"
	{
		sed -n 1,2p "$DIR/snippet.sh" | sed 's/^/~$ /'
		cat /etc/os-release
		echo '~$'
		sed -n 4,5p "$DIR/snippet.sh" | sed 's/^/~$ /'
		grep -n "/bin/bash" /etc/passwd
		echo '~$'
		sed -n 7,8p "$DIR/snippet.sh" | sed 's/^/~$ /'
		sed -n 9,11p "$DIR/snippet.sh" | sed 's/^/> /'
		tail -5 "$DIR/snippet.out"
		printf '~$'
	} >"$DIR/snippet.want"
	# the last prompt is drawn after it is counted
	if poll shows_file "$DIR/snippet.want"; then ok "typed: the whole session in order"; else gap "typed: not the session it should be: $(diff "$DIR/snippet.want" "$DIR/shown" | head -3 | cut -c1-90 | tr '\n' '|')"; fi
}
snippet_paste() {
	start_mwt
	tall
	paste_file "$DIR/snippet.sh"
	T -k Return
	poll seen_f "$(tail -1 "$DIR/snippet.out")"
	snippet_results "pasted, then Return"
}
last_row_awk() { shown | tail -1 | grep -qF "| awk '{print \$5, \$9}'"; }
snippet_paste_no_newline() {
	start_mwt
	tall
	head -c -1 "$DIR/snippet.sh" >"$DIR/clip"
	paste_file "$DIR/clip"
	poll last_row_awk
	if tail -1 "$DIR/shown" | grep -qF "| awk '{print \$5, \$9}'" && ! grep -qxF "$(tail -1 "$DIR/snippet.out")" "$DIR/shown"; then ok "pasted without a final newline: the last line waits in the input"; else gap "pasted without a final newline: $(tail -1 "$DIR/shown" | cut -c1-70)"; fi
	T -k Return
	poll seen_f "$(tail -1 "$DIR/snippet.out")"
	snippet_results "pasted, then Return"
}

# ---- terminal modes
stty_raw_read_in_shell() {
	start_mwt
	T 'stty raw -echo; IFS= read -r -n1 k; stty sane; echo "k=[$k]"' -k Return
	poll has_modes -opost -echo
	T 'q'
	if try 6 'k=\[q\]'; then ok "stty raw + read in the shell itself"; else
		gap "'stty raw; read -n1' typed in the shell: mwt 'repairs' the terminal under the running read, so the key does not arrive and the line hangs until Return"
		T -k Return
		try 5 'k=\[.*\]' && info "after Return: $(grep -x 'k=\[.*\]' "$DIR/shown" | tail -1)"
	fi
}
# Output stopped in the kernel (TCOOFF) goes on with the START character where
# the pty has IXON: Ctrl+Q sends it (INPUT10). Return under INLCR: run.sh.
tcoff() {
	start_mwt
	T 'python3 -c "import termios;termios.tcflow(0,termios.TCOOFF)"; /bin/echo tcoff-weiter' -k Return
	# the echo waits in its write while the output is stopped
	poll running '^/bin/echo tcoff-weiter$' && ! try 1 'tcoff-weiter' ||
		{ gap "TCOOFF did not stop the output"; return; }
	# A stop by tcflow() is the kernel's, which Ctrl+Q does not end: TCOON
	# from outside, and mwt reads on
	python3 -c "import os,termios;termios.tcflow(os.open('$TTY',os.O_RDWR|os.O_NOCTTY),termios.TCOON)"
	if try 10 'tcoff-weiter'; then ok "output stopped with TCOOFF goes on after TCOON"; else gap "output stopped with TCOOFF stays stopped after TCOON"; fi
}
# vkey <layouts> <combo...>: keys from a vinput with those layouts, Escape first
# for the key sway hands over on its new keyboard. vinput takes each line with
# a roundtrip: sway has sent its keys on when it ends.
vkey() { local l=$1; shift; { echo "key Escape"; printf 'key %s\n' "$@"; } | "$VINPUT" 1000 700 "$l" >/dev/null 2>&1; }
# a program put the pty into cbreak: bash had it canonical again before it ran
cbreak_runs() { running "$1" && has_modes -icanon -echo; }
layouts() { [ "${VIN_LAYOUTS:-}" = 1 ] || { info "skipped: vinput has no layouts"; return 1; }; }
cyrillic_ctrl_c() {
	layouts || return
	local l
	for l in ru ru,us gr; do
		start_mwt
		T 'sleep 300' -k Return
		poll running '^sleep 300$'
		vkey "$l" ctrl+c
		if ! TIMEOUT=2 poll gone '^sleep 300$'; then gap "Ctrl+C on layout '$l' does nothing: keys are compared by keysym only"; else ok "Ctrl+C on layout '$l'"; fi
		stop_mwt
	done
}
cyrillic_raw() {
	layouts || return
	start_mwt
	T 'python3 -c "import tty,time;tty.setcbreak(0);time.sleep(300)"' -k Return
	poll cbreak_runs time.sleep
	vkey ru ctrl+c
	if ! TIMEOUT=2 poll gone time.sleep; then gap "Ctrl+C on a ru layout does not reach a program in cbreak mode"; pkill -f time.sleep; else ok "Ctrl+C on ru layout in cbreak mode"; fi
}
copy_on_ru() {
	layouts || return
	start_mwt
	TS 'echo kopie-ru'
	copy_text vorher
	sel_screen
	vkey ru ctrl+shift+c
	if poll clip_has 'kopie-ru'; then ok "Ctrl+Shift+C on a ru layout"; else gap "Ctrl+Shift+C on a ru layout does nothing"; fi
}
raw_paste_ctrl_c() {
	start_mwt
	T 'python3 -c "import tty,time;tty.setcbreak(0);time.sleep(300)"' -k Return
	poll cbreak_runs time.sleep
	copy "$DIR/colon.txt"
	K v
	poll queued_over 4000 || gap "the paste did not fill the pty: $(queued) bytes"
	C c
	if ! TIMEOUT=2 poll gone time.sleep; then gap "cbreak program: Ctrl+C stuck behind a paste"; pkill -f time.sleep; else ok "cbreak program: Ctrl+C gets through a blocked paste"; fi
}
# Ctrl+C drops the rest of a paste. A program that got the opening bracket must
# get the closing one, or it pastes what is typed next; one that never got the
# opening one must not get a closing one. brackets.py says what arrived.
brackets_result() {
	TIMEOUT=15 poll test -s "$HOME/brackets.out"
	cat "$HOME/brackets.out" 2>/dev/null
}
paste_bracket_on_signal() {
	start_mwt
	rm -f "$HOME/brackets.out" "$HOME/go"
	# "ready" on the screen: mwt has read the start of bracketed paste before
	local n r
	n=$(prompts)
	T 'python3 ~/brackets.py seen ~/brackets.out' -k Return
	poll seen '^ready$'
	copy "$DIR/colon.txt"
	K v
	# it stopped reading, the rest waits
	poll queued_over 4000 || gap "seen: the paste did not fill the pty: $(queued) bytes"
	C c
	r=$(brackets_result)
	case $r in
	"1 1") ok "Ctrl+C in a paste the program began to read sends the closing bracket" ;;
	noint) gap "seen: Ctrl+C sent no SIGINT to the program" ;;
	*) gap "Ctrl+C in a paste the program began to read: opening and closing brackets it got: '$r'" ;;
	esac
	poll back "$n"
	# The first paste goes while bracketed paste is off, and what the kernel does not
	# take waits in mwt; the second, bracketed, waits behind it whole. Ctrl+C
	# comes after it: in the buffer or still being read, none of it went out.
	rm -f "$HOME/brackets.out"
	T 'python3 ~/brackets.py unsent ~/brackets.out' -k Return
	poll seen '^ready-unsent$'
	K v
	poll queued_over 4000 || gap "unsent: the paste did not fill the pty: $(queued) bytes"
	touch "$HOME/go"
	poll seen '^set$'
	copy_text zwei
	K v
	C c
	r=$(brackets_result)
	case $r in
	"0 0") ok "Ctrl+C before a bracketed paste went out sends no closing bracket" ;;
	noint) gap "unsent: Ctrl+C sent no SIGINT to the program" ;;
	*) gap "Ctrl+C before a bracketed paste went out: opening and closing brackets it got: '$r'" ;;
	esac
	rm -f "$HOME/go"
}
# the REPL reads its line itself, as readline does
repl_runs() { running '^python3$' && has_modes -icanon -echo; }
python_repl() {
	start_mwt
	T 'python3' -k Return
	poll repl_runs
	T 'print(6*7)' -k Return
	if try 6 '.*42'; then ok "python REPL"; else gap "python REPL: $(tail -3 "$DIR/shown" | tr '\n' '|' | cut -c1-120)"; fi
	local n
	n=$(prompts)
	C d
	poll back "$n"
	T 'echo repl-ende' -k Return
	try 6 'repl-ende' || gap "shell did not come back after the REPL"
}
flood_ctrl_c() {
	start_mwt
	local n t0
	n=$(prompts)
	T 'yes' -k Return
	poll running '^yes$'
	sleep 2 # the flood
	t0=$(date +%s%N)
	C c
	local i
	for ((i = 0; i < 100; i++)); do pgrep -x yes >/dev/null || break; sleep 0.05; done
	info "yes stopped $((($(date +%s%N) - t0) / 1000000)) ms after Ctrl+C"
	poll back "$n"
	T 'echo flood-ende' -k Return
	try 10 'flood-ende' || gap "no prompt after the flood"
}
# REP of a screenful in insert mode, of a narrow and of a wide character, half a
# megabyte of it on a large grid. Cell by cell it moved each row once per cell:
# 0.7 s for each 4 KB at 480x135, a minute and a half in all. Without insert
# mode it saves less; the oracle in test_vt checks both ways are right.
rep_flood() {
	if ldd "$MWT" | grep -q asan; then
		info "skipped: a measure of time, run without sanitizers"
		return 0
	fi
	LOG=$DIR/log.$CASE
	(cd "$HOME" && sh -c '"$0" -g 480x135 -f monospace:size=4 >"$1" 2>&1 &' "$MWT" "$LOG")
	wait_mwt || { gap "no window"; return 0; }
	T "stty size > $DIR/rep.size" -k Return
	local size i
	poll test -s "$DIR/rep.size"
	size=$(cat "$DIR/rep.size" 2>/dev/null)
	[ "$size" = "135 480" ] || { gap "the grid is '$size', not 135 480: the measure says nothing"; return 0; }
	python3 -c 'import sys
u = "\033[4h\033[Hx\033[65535b\033[4h\033[H\u754c\033[65535b".encode()
sys.stdout.buffer.write(u * (524288 // len(u)) + b"\033[4l\033[2J\033[H")' >"$DIR/rep"
	rm -f "$DIR/rep.done"
	local t0
	t0=$(date +%s%N)
	T "cat $DIR/rep; touch $DIR/rep.done" -k Return
	for ((i = 0; i < 400; i++)); do [ -e "$DIR/rep.done" ] && break; sleep 0.1; done
	local ms=$((($(date +%s%N) - t0) / 1000000))
	if [ -e "$DIR/rep.done" ]; then ok "half a megabyte of REP in insert mode read in $ms ms"
	else gap "half a megabyte of REP in insert mode not read in 40 s"; fi
	C c
}
# Queries answered faster than the program reads: the answers wait in mwt. These
# two measure memory, which ASan's quarantine of freed blocks would otherwise fill.
SMALL_QUARANTINE=ASAN_OPTIONS=detect_leaks=0:quarantine_size_mb=1
reply_flood() {
	start_mwt "$SMALL_QUARANTINE"
	local pid r0 r1
	pid=$(mwtpid)
	local n
	n=$(prompts)
	T 'stty -echo; yes $'"'"'\033[c'"'"'' -k Return
	sleep 8 # the flood, measured at 8 and 28 s
	r0=$(awk '/VmRSS/{print $2}' /proc/$pid/status)
	sleep 20
	r1=$(awk '/VmRSS/{print $2}' /proc/$pid/status)
	info "RSS while answers pile up: $r0 kB at 8 s, $r1 kB at 28 s"
	[ "$((r1 - r0))" -gt 51200 ] && gap "answers to a program that does not read pile up without limit: $r0 kB to $r1 kB in 20 s"
	C c
	local i
	for ((i = 0; i < 60; i++)); do pgrep -x yes >/dev/null || break; sleep 0.05; done
	if pgrep -x yes >/dev/null; then gap "Ctrl+C does not stop a query flood"; else ok "Ctrl+C stops a query flood"; fi
	poll back "$n"
	T 'stty echo; echo flood-weg' -k Return
	try 10 'flood-weg' && ok "a prompt after the query flood" || gap "no prompt after the query flood: $(tail -2 "$DIR/shown" | cut -c1-70 | tr '\n' '|')"
}
# The same without signals: Ctrl+C is a plain byte that waits with the rest.
reply_flood_raw() {
	start_mwt "$SMALL_QUARANTINE"
	local pid r0 r1
	pid=$(mwtpid)
	T 'python3 -c "import os,tty;tty.setraw(0);b=b\"\\033[c\"*4096;exec(\"while 1: os.write(1,b)\")"' -k Return
	sleep 8 # the flood, measured at 8 and 28 s
	r0=$(awk '/VmRSS/{print $2}' /proc/$pid/status)
	sleep 20
	r1=$(awk '/VmRSS/{print $2}' /proc/$pid/status)
	info "RSS with a raw program: $r0 kB at 8 s, $r1 kB at 28 s"
	[ "$((r1 - r0))" -gt 51200 ] && gap "answers to a raw program that does not read pile up without limit: $r0 kB to $r1 kB in 20 s"
	swaymsg -q '[app_id="mwt"] kill'
	if ! TIMEOUT=3 poll dead; then gap "the window cannot be closed during a query flood"; else ok "the window closes during a query flood"; fi
	pkill -f 'os.write' 2>/dev/null
	return 0
}
# A program that sets the title over and over: each was a request right away,
# 100,000 in a few reads, and libwayland before 1.23 ends the connection when
# its buffer is full. Now the last one goes once a turn, once the compositor has
# read the rest, and must be the one shown.
title_is() { [ "$(window_title)" = "$1" ]; }
title_flood() {
	start_mwt
	T 'for i in $(seq 100000); do printf "\033]2;Titel %d\007" $i; done; echo titel-ende' -k Return
	local i
	for ((i = 0; i < 40; i++)); do alive || break; try 1 titel-ende && break; sleep 0.5; done
	if ! alive; then gap "100,000 titles in a row killed mwt"; tail -3 "$LOG" | cut -c1-110; return; fi
	if try 6 titel-ende; then ok "100,000 titles in a row, and the program ran to the end"; else gap "100,000 titles: the program did not get to the end"; fi
	local title
	poll title_is "Titel 100000"
	title=$(window_title)
	if [ "$title" = "Titel 100000" ]; then ok "the last title is the one shown"; else gap "after 100,000 titles the window shows '$title'"; fi
}
# The same with the compositor stopped for 3 s in the middle: it reads nothing,
# and a title each turn would fill libwayland's buffer. mwt waits until it has
# read the rest; make oldwayland runs this against libwayland 1.22.
title_flows() { [[ $(window_title) == "Titel "* ]]; }
title_flood_stalled() {
	start_mwt
	T 'for i in $(seq 1000000); do printf "\033]2;Titel %d\007" $i; done; echo titel-ende' -k Return
	# stopped once the titles come, for 3 s
	poll title_flows
	kill -STOP "$SWAY"
	sleep 3
	kill -CONT "$SWAY"
	local i
	for ((i = 0; i < 60; i++)); do alive || break; try 1 titel-ende && break; sleep 0.5; done
	if ! alive; then gap "a million titles with the compositor stopped killed mwt"; tail -3 "$LOG" | cut -c1-110; return; fi
	if try 6 titel-ende; then ok "a million titles with the compositor stopped, and the program ran to the end"; else gap "a million titles, compositor stopped: the program did not get to the end"; fi
	poll title_is "Titel 1000000"
	local title
	title=$(window_title)
	if [ "$title" = "Titel 1000000" ]; then ok "after the stop the last title is the one shown"; else gap "after the stop the window shows '$title'"; fi
}
# All that a day does, over and over, without sanitizers: what mwt holds must not
# grow once history and caches are full. SOAK_SECONDS sets the length.
soak() {
	if ldd "$MWT" | grep -q asan; then
		info "skipped: ASan's own memory would hide it"
		return 0
	fi
	start_mwt
	local pid r0 r1 f0 f1 end i=0 first=1
	pid=$(mwtpid)
	T 'clear' -k Return
	end=$((SECONDS + ${SOAK_SECONDS:-150}))
	while [ "$SECONDS" -lt "$end" ]; do
		i=$((i + 1))
		# the round's paste goes to the shell, once it is back
		TP 'seq -f "%078g" 1 7000; printf "\033[?1049h\033[31m漢字 äöü\033[?1049l\033]0;t'"$i"'\007\033[0m\n"'
		# at 20,20 again: sway shrinks a window about its middle, and a press
		# outside it, as sel_screen's, takes the keyboard from it
		swaymsg -q "[app_id=\"mwt\"] resize set $((300 + i % 7 * 90)) $((200 + i % 5 * 80)), move position 20 20"
		K plus; K minus
		v move 200 150; v click right; T -k Escape
		sel_screen; K c
		timeout 3 wl-paste -n >/dev/null
		copy_text "runde $i"
		kv $((${#i} + 6 + 12))
		C u
		alive || break
		# The first rounds fill history, glyph cache and allocator.
		if [ "$first" = 1 ] && [ "$SECONDS" -gt $((end - ${SOAK_SECONDS:-150} / 2)) ]; then
			first=0
			r0=$(awk '/VmRSS/{print $2}' /proc/$pid/status)
			f0=$(ls /proc/"$pid"/fd | wc -l)
		fi
	done
	if ! alive; then gap "mwt died in the soak, round $i"; return; fi
	r1=$(awk '/VmRSS/{print $2}' /proc/$pid/status)
	f1=$(ls /proc/"$pid"/fd | wc -l)
	info "soak, $i rounds: RSS $r0 kB in the middle, $r1 kB at the end; $f0 -> $f1 file descriptors"
	if [ "$r1" -gt $((r0 + 5120)) ]; then gap "memory grows in the soak: $r0 kB to $r1 kB"; else ok "memory stays level over $i rounds"; fi
	if [ "$f1" -gt $((f0 + 1)) ]; then gap "file descriptors grow in the soak: $f0 -> $f1"; else ok "file descriptors stay level"; fi
}
flood_rss() {
	start_mwt "$SMALL_QUARANTINE"
	local pid r0 r1
	pid=$(mwtpid)
	T 'yes "äöü 漢字 $(printf x%.0s {1..60})"' -k Return
	sleep 10 # the flood, measured at 10 and 35 s
	r0=$(awk '/VmRSS/{print $2}' /proc/$pid/status)
	sleep 25
	r1=$(awk '/VmRSS/{print $2}' /proc/$pid/status)
	C c
	info "RSS during a flood: $r0 kB at 10 s, $r1 kB at 35 s; CPU $(ps -o %cpu= -p "$pid")%"
	[ "$r1" -gt $((r0 + 5120)) ] && gap "memory grows during a flood: $r0 kB at 10 s, $r1 kB at 35 s"
}

# ---- start up
args() {
	LOG=$DIR/log.args
	local rc f
	: >"$LOG"
	timeout 3 "$MWT" -g 4096x2048 -e sleep 30 >>"$LOG" 2>&1
	rc=$?
	if [ "$rc" = 125 ]; then ok "-g with a buffer over 2 GiB is refused"; else gap "-g 4096x2048 ends with code $rc instead of 125"; fi
	: >"$LOG"
	for f in 'monospace:size=100000' 'monospace:size=0.01' 'monospace:size=-3' 'Nichtda:size=11' 'a:b' 'monospace:bold:italic:size=1e9' "$(printf 'x%.0s' {1..5000})"; do
		timeout 3 "$MWT" -f "$f" -e sleep 30 >>"$LOG" 2>&1
		rc=$?
		info "-f '$(echo "$f" | cut -c1-30)': $([ "$rc" = 124 ] && echo runs || echo "ends with code $rc")"
		[ "$rc" -gt 128 ] && gap "-f '$(echo "$f" | cut -c1-30)' killed mwt: code $rc"
		check_log
		: >"$LOG"
	done
	for f in 1x1 500x1 1x500 2000x2000 99999x99999 100000000x100000000 2147483647x2147483647 0x0 -1x-1 x; do
		timeout 3 "$MWT" -g "$f" -e sleep 30 >>"$LOG" 2>&1
		rc=$?
		info "-g $f: $([ "$rc" = 124 ] && echo runs || echo "ends with code $rc")"
		[ "$rc" -gt 128 ] && gap "-g $f killed mwt: code $rc"
		check_log
		: >"$LOG"
	done
}
shells() {
	LOG=$DIR/log.shells
	local s rc pw
	# SHELL12: the passwd entry's next, and SHELL says which runs; /bin/sh
	# would run the line too
	pw=$(getent passwd "$(id -un)" | cut -d: -f7)
	start_mwt SHELL=
	T 'echo "sh=$SHELL"' -k Return
	if try 5 "sh=$pw"; then ok "an empty SHELL falls back to the passwd entry"; else gap "SHELL='': not the passwd entry's $pw: $(grep '^sh=' "$DIR/shown")"; fi
	stop_mwt
	# one that cannot be run gives way to the passwd entry's, and says why
	local i
	for s in /nichtda bash; do
		start_mwt SHELL="$s"
		T 'echo "sh=$SHELL"' -k Return
		if try 5 "sh=$pw"; then ok "SHELL='$s' falls back to the passwd entry"; else gap "SHELL='$s': not the passwd entry's $pw: $(grep '^sh=' "$DIR/shown")"; fi
		if grep -q "^mwt: $s: " "$LOG"; then ok "SHELL='$s': said on stderr"; else gap "SHELL='$s': nothing on stderr"; fi
		stop_mwt
	done
	# -e: the command's code, 127 for one not there, 128 and the signal
	"$MWT" -e /nichtda/prog >"$LOG" 2>&1
	rc=$?
	if [ "$rc" = 127 ]; then ok "mwt -e of a missing program exits 127"; else gap "mwt -e of a missing program: code $rc, not 127"; fi
	if grep -q '^mwt: /nichtda/prog: No such file or directory$' "$LOG"; then ok "mwt -e of a missing program: said on stderr"; else gap "mwt -e of a missing program: nothing on stderr"; fi
	"$MWT" -e sh -c 'kill -TERM $$' >"$LOG" 2>&1
	rc=$?
	if [ "$rc" = 143 ]; then ok "mwt -e of one killed by SIGTERM exits 143"; else gap "mwt -e killed by SIGTERM: code $rc, not 143"; fi
	# The pty's end may come before the pidfd's: each time the code, not the
	# 0 of a shell mwt hung up on.
	local bad=0
	for ((i = 0; i < 20; i++)); do
		"$MWT" -e sh -c 'exit 7' >"$LOG" 2>&1
		rc=$?
		[ "$rc" = 7 ] || bad=$((bad + 1))
	done
	if [ "$bad" = 0 ]; then ok "mwt -e of 'exit 7' exits 7, 20 of 20"; else gap "mwt -e of 'exit 7': $bad of 20 not 7 (last $rc)"; fi
	# the window closed: 0, though the shell ends with a code of its own
	"$MWT" -e sh -c 'trap "exit 3" HUP; while :; do sleep 0.1; done' >"$LOG" 2>&1 &
	local pid=$!
	if wait_mwt; then
		swaymsg -q '[app_id="mwt"] kill'
		# at most 5 s, the 2 s mwt gives the shell and more: then a gap, not a hang
		for ((i = 0; i < 25; i++)); do kill -0 "$pid" 2>/dev/null || break; sleep 0.2; done
		if kill -0 "$pid" 2>/dev/null; then
			gap "mwt with its window closed did not end within 5 s"
			kill -9 "$pid" 2>/dev/null
			wait "$pid"
		else
			wait "$pid"
			rc=$?
			if [ "$rc" = 0 ]; then ok "mwt with its window closed exits 0"; else gap "mwt with its window closed: code $rc, not 0"; fi
		fi
	else
		gap "mwt -e with a trap: no window"
		kill "$pid" 2>/dev/null
	fi
	check_log
	: >"$LOG"
}
# With no terminfo mwt warns on stderr. Closed at the start, fd 2 may by then be
# the Wayland socket, and the message must not end up in it.
# Started by a program that blocks signals, mwt must not hand the mask on: the
# shell and what it runs would never see SIGINT or SIGTERM.
blocked_signals() {
	LOG=$DIR/log.$CASE
	(cd "$HOME" && python3 -c 'import os, signal, sys
signal.pthread_sigmask(signal.SIG_BLOCK, {signal.SIGINT, signal.SIGTERM})
os.execv(sys.argv[1], sys.argv[1:])' "$MWT" >"$LOG" 2>&1 &)
	wait_mwt
	T 'grep SigBlk /proc/self/status | tr -d "\t "' -k Return
	if try 10 'SigBlk:0000000000000000'; then ok "a program in mwt starts with no signals blocked"
	else gap "a program in mwt inherits a signal mask: $(shown | grep '^SigBlk' | head -1)"; fi
	# mwt itself too: SIGTERM, blocked when it started, ends it
	pkill -TERM -x "$NAME"
	local i
	for ((i = 0; i < 30; i++)); do alive || break; sleep 0.1; done
	if alive; then gap "mwt started with SIGTERM blocked does not end on it"
	else ok "mwt started with SIGTERM blocked ends on it"; fi
}
closed_stdio() {
	LOG=$DIR/log.closed
	: >"$LOG"
	mkdir -p "$DIR/noterm"
	cp "$HOME/.bashrc" "$DIR/noterm/"
	(cd "$HOME" && HOME=$DIR/noterm sh -c 'exec "$0" 2>&- >&- <&- &' "$MWT")
	wait_mwt
	T 'echo stdio-ok' -k Return
	if alive && try 5 'stdio-ok'; then ok "closed stdio with a message for stderr"; else gap "started with stderr closed, its own stderr message goes into the Wayland socket (fd 2): alive=$(alive && echo y || echo n)"; fi
}
# TERMINFO_DIRS with the entry in its twelfth directory: mwt looked through
# eight and fell back to xterm-256color.
terminfo_dirs() {
	mkdir -p "$DIR/noterm"
	cp "$HOME/.bashrc" "$DIR/noterm/"
	local d i
	d=$(for i in $(seq 1 11); do printf '/nichtda/%d:' "$i"; done)$HOME/.terminfo
	start_mwt HOME="$DIR/noterm" TERMINFO_DIRS="$d"
	T 'echo "term=$TERM"' -k Return
	if try 10 'term=mwt'; then ok "the entry in the twelfth of TERMINFO_DIRS is found"
	else gap "TERMINFO_DIRS with twelve entries: $(shown | grep '^term=' | head -1)"; fi
}
cwd_tricks() {
	mkdir -p "$HOME/weg"
	(cd "$HOME/weg" && rmdir "$HOME/weg" && sh -c '"$0" >"$1" 2>&1 &' "$MWT" "$DIR/log.$CASE")
	LOG=$DIR/log.$CASE
	wait_mwt
	T 'echo im-nichts' -k Return
	try 5 'im-nichts' && ok "started in a deleted directory" || gap "deleted cwd"
}
exit_with_jobs() {
	start_mwt
	T '(while :; do echo x; sleep 0.01; done) & sleep 1000 & exit' -k Return
	local i
	for ((i = 0; i < 25; i++)); do alive || break; sleep 0.2; done
	if alive; then gap "mwt stays after the shell exits with jobs on the pty"; else ok "mwt ends with the shell, jobs on the pty or not"; fi
	pgrep -x sleep >/dev/null && info "a background 'sleep 1000' outlives the window (HUP not delivered to it)"
	pkill -f 'while :' 2>/dev/null
}
has_pidfd() { ls -l "/proc/$(mwtpid)/fd" 2>/dev/null | grep -q 'anon_inode:\[pidfd\]'; }
# Without a pidfd, as before Linux 5.3 or under seccomp: the shell's end is seen
# all the same, also with jobs that keep the pty open. mwt stayed for good.
no_pidfd() {
	start_mwt LD_PRELOAD="$FAILPIDFD" ASAN_OPTIONS=detect_leaks=0:verify_asan_link_order=0
	has_pidfd && { gap "the preload took no effect: mwt holds a pidfd"; return 0; }
	# while the shell runs, with a job, mwt runs: asked four times a second, the
	# child is there
	TP 'sleep 1000 &'
	sleep 2 # the time is the check: eight questions, each must find the child
	if alive; then ok "without a pidfd mwt stays while the shell runs"
	else gap "without a pidfd mwt ended while the shell ran"; return 0; fi
	T '(while :; do echo x; sleep 0.01; done) & exit' -k Return
	local i
	for ((i = 0; i < 25; i++)); do alive || break; sleep 0.2; done
	if alive; then gap "without a pidfd mwt stays after the shell exits with jobs on the pty"
	else ok "without a pidfd mwt ends with the shell, jobs on the pty or not"; fi
	pkill -f 'while :' 2>/dev/null
	return 0
}
# The same, started with SIGCHLD ignored: the kernel reaped the shell, waitpid
# got ECHILD, and jobs on the pty kept mwt for good. Python execs straight into
# mwt, as in blocked_signals: a shell between could reset the signal.
no_pidfd_sigchld() {
	LOG=$DIR/log.$CASE
	(cd "$HOME" && LD_PRELOAD="$FAILPIDFD" ASAN_OPTIONS=detect_leaks=0:verify_asan_link_order=0 \
		python3 -c 'import os, signal, sys
signal.signal(signal.SIGCHLD, signal.SIG_IGN)
os.execv(sys.argv[1], sys.argv[1:])' "$MWT" >"$LOG" 2>&1 &)
	wait_mwt || { gap "started with SIGCHLD ignored, mwt shows no window"; return 0; }
	local ign i
	ign=$(awk '/^SigIgn/ { print $2 }' "/proc/$(mwtpid)/status" 2>/dev/null)
	(( 0x${ign:-0} & 0x10000 )) && gap "mwt keeps SIGCHLD ignored"
	has_pidfd && { gap "the preload took no effect: mwt holds a pidfd"; return 0; }
	T 'echo noch-da' -k Return
	try 10 noch-da || { gap "started with SIGCHLD ignored, mwt does not run the shell"; return 0; }
	T '(while :; do echo x; sleep 0.01; done) & sleep 1000 & exit' -k Return
	for ((i = 0; i < 25; i++)); do alive || break; sleep 0.2; done
	if alive; then gap "SIGCHLD ignored, no pidfd: mwt stays after the shell exits with jobs on the pty"
	else ok "SIGCHLD ignored, no pidfd: mwt ends with the shell"; fi
	pkill -f 'while :' 2>/dev/null
	return 0
}
no_window() { [ -z "$(window_rect)" ]; }
gone_pid() { ! kill -0 "$1" 2>/dev/null; }
close_ignores_hup() {
	start_mwt
	T "exec sh -c \"trap '' HUP; while :; do sleep 1; done\"" -k Return
	poll running "trap '' HUP"
	local pid
	pid=$(mwtpid)
	swaymsg -q '[app_id="mwt"] kill'
	TIMEOUT=1 poll no_window || gap "the window stays up while mwt waits for the shell"
	# mwt gives the shell 2 s
	if ! TIMEOUT=4 poll gone_pid "$pid"; then gap "mwt runs on without a window: its shell ignores SIGHUP"; else ok "a shell that ignores SIGHUP does not keep mwt after the window is closed"; fi
	if pgrep -f "trap '' HUP" >/dev/null; then ok "the shell that ignores SIGHUP is not killed"; else gap "mwt killed a shell that ignores SIGHUP"; fi
	pkill -9 -f "trap '' HUP" 2>/dev/null
	return 0
}

# ---- window
tiny() {
	start_mwt
	swaymsg -q '[app_id="mwt"] resize set 1 1, move position 20 20'
	poll size_other "24 80"
	local small x y w h
	small=$(stty -F "$TTY" size)
	# mwt's minimum size: a grid of one cell, where a wide character never fits
	[ "$small" = "1 1" ] || gap "the smallest window is $small, not 1 1"
	read -r w h < <(window_rect)
	TP 'python3 -c "print(\"漢字🙂é\"*200)"'
	python3 -c "print('漢'*1300, end='')" >"$DIR/clip"
	paste_file "$DIR/clip"
	# no keys for readline that move back here: bash 5.3 dies of them on one
	# row of one or two columns (BUGS.md)
	sel_screen; K c
	# in the window: a press beside it would take the keyboard away
	v move $((20 + w / 2)) $((20 + h / 2)); v click left; v click left; v click left
	# sway keeps the middle of a window it resizes, here far past the left edge
	swaymsg -q '[app_id="mwt"] resize set 800 500, move position 20 20'
	poll size_other "$small"
	C u
	T 'stty size' -k Return
	if alive && try 6 '[0-9]\+ [0-9]\+'; then ok "smallest window with wide characters and a 4000 byte line"; else gap "tiny window: alive=$(alive && echo y || echo n), tail: $(tail -3 "$DIR/shown" | cut -c1-70 | tr '\n' '|')"; fi
}
resize_storm() {
	start_mwt
	T 'yes "漢字 äöü é $(printf x%.0s {1..120})"' -k Return
	local i
	for ((i = 0; i < 80; i++)); do
		swaymsg -q "[app_id=\"mwt\"] resize set $((1 + RANDOM % 980)) $((1 + RANDOM % 680))" 2>/dev/null
		alive || break
	done
	C c
	poll gone '^yes ' || gap "Ctrl+C did not end the flood after the storm"
	if alive; then ok "80 resizes through a flood"; else gap "mwt died in a resize storm"; fi
}
fds_settled() { [ "$(ls /proc/"$FD_PID"/fd | wc -l)" -le "$FD_MAX" ]; }
fd_leak() {
	start_mwt
	local pid a b i
	pid=$(mwtpid)
	a=$(ls /proc/"$pid"/fd | wc -l)
	for ((i = 0; i < 25; i++)); do
		copy_text "leak $i"
		kv $((${#i} + 5 + 12)) || break
		sel_screen
		copy_selection || { gap "round $i: Ctrl+Shift+C copied nothing"; break; }
		timeout 2 wl-paste -n >/dev/null
		timeout 2 wl-paste -t text/plain >/dev/null
		v move 100 100; v click middle
		C u
	done
	# the last pastes may still be read: what counts is where it settles
	FD_PID=$pid FD_MAX=$((a + 3)) poll fds_settled
	b=$(ls /proc/"$pid"/fd | wc -l)
	if [ "$b" -gt $((a + 3)) ]; then gap "file descriptors: $a -> $b after 25 paste/copy rounds"; else ok "file descriptors stay at $a -> $b"; fi
}
# An fd left open by whoever starts mwt is not for the shell: mwt's own are
# CLOEXEC, this one is not.
fd_to_child() {
	exec 5>"$DIR/inherited"
	start_mwt
	exec 5>&-
	rm -f "$HOME/fds.txt"
	T 'ls -l /proc/$$/fd >~/fds.txt' -k Return
	local i
	for ((i = 0; i < 25; i++)); do [ -s "$HOME/fds.txt" ] && break; sleep 0.2; done
	if [ ! -s "$HOME/fds.txt" ]; then gap "the shell did not list its fds"
	elif grep -q inherited "$HOME/fds.txt"; then gap "the shell has an fd mwt was started with: $(grep inherited "$HOME/fds.txt" | cut -c1-90)"
	else ok "an fd mwt was started with does not reach the shell"; fi
}
# Readers that ask and never read: wl-paste reads everything into a file of its
# own first and never stalls, stallreader does.
stalled_pipes() {
	start_mwt
	TIMEOUT=30 TS "seq -f '%078g' 1 6000"
	sel_history
	copy_selection
	local want got sp
	want=$(timeout 5 wl-paste -n | wc -c)
	[ "$want" -gt 65536 ] || gap "a selection of $want bytes fits a pipe's buffer: no reader stalls"
	"$STALL" 3 60 >"$DIR/stall.out" 2>&1 &
	sp=$!
	poll grep -q stalled "$DIR/stall.out" || { gap "stallreader did not stall: $(head -1 "$DIR/stall.out")"; kill "$sp"; return 0; }
	T 'echo responsive' -k Return
	if try 3 'responsive'; then ok "3 readers that ask for $want bytes and never read"; else gap "a clipboard reader that does not read blocks mwt"; fi
	got=$(timeout 5 wl-paste -n | wc -c)
	if [ "$got" = "$want" ]; then ok "the clipboard is served whole next to them ($got bytes)"; else gap "clipboard next to stalled readers: $got of $want bytes"; fi
	# still within the readers' 60 s, so nothing above got through by their exit
	kill -0 "$sp" 2>/dev/null || gap "stallreader ended early, the checks above prove nothing"
	kill "$sp" 2>/dev/null
	wait "$sp" 2>/dev/null
}
# A source that takes a paste and sends nothing: mwt must not wait for it.
silent_source() {
	start_mwt
	local sp pid a b i
	pid=$(mwtpid)
	"$SRC" silent 60 >"$DIR/src.out" 2>&1 &
	sp=$!
	poll grep -q '^source ready' "$DIR/src.out"
	K v
	poll grep -q '^send' "$DIR/src.out" || gap "the source was never asked: $(head -c 200 "$DIR/src.out")"
	T 'echo trotz-paste' -k Return
	if try 5 'trotz-paste'; then ok "typing goes on while a paste source sends nothing"; else gap "a paste source that sends nothing blocks mwt"; fi
	a=$(ls /proc/"$pid"/fd | wc -l)
	for ((i = 0; i < 20; i++)); do K v; done
	b=$(ls /proc/"$pid"/fd | wc -l)
	if [ "$b" -gt $((a + 1)) ]; then gap "20 pastes from a silent source: file descriptors $a -> $b"; else ok "20 pastes from a silent source keep the file descriptors, $a -> $b"; fi
	kill "$sp" 2>/dev/null
	wait "$sp" 2>/dev/null
	C u
	T 'echo nach-quelle' -k Return
	try 5 'nach-quelle' && ok "and it ends with the source" || gap "no prompt after the silent source ended"
}
# A source that writes in a plain loop and takes a failed write for the end. mwt
# once gave it the non-blocking end of the pipe, which cut a paste off at 64 KiB.
plain_source() {
	start_mwt
	local sp got
	T 'synced; stty -echo; cat >~/plain.txt; stty echo' -k Return
	poll cat_runs
	"$SRC" plain 30 >"$DIR/src.out" 2>&1 &
	sp=$!
	poll grep -q '^source ready' "$DIR/src.out"
	K v
	poll file_size "$HOME/plain.txt" $((16 * 65520))
	C d
	poll gone '^cat$'
	got=$(stat -c %s "$HOME/plain.txt" 2>/dev/null)
	if [ "$got" = $((16 * 65520)) ]; then ok "a source writing in a plain loop: all of its $got bytes arrive"; else gap "a source writing in a plain loop: $got of $((16 * 65520)) bytes arrive"; fi
	kill "$sp" 2>/dev/null
	wait "$sp" 2>/dev/null
}
# A source that never stops writing: mwt must stay usable and must not fill memory.
flood_source() {
	start_mwt "$SMALL_QUARANTINE"
	local sp pid r0 r1
	pid=$(mwtpid)
	"$SRC" flood 40 >"$DIR/src.out" 2>&1 &
	sp=$!
	poll grep -q '^source ready' "$DIR/src.out"
	r0=$(awk '/VmRSS/{print $2}' /proc/$pid/status)
	K v
	TIMEOUT=20 poll grep -q 'paste dropped' "$LOG"
	grep -q '^send' "$DIR/src.out" || gap "the source was never asked: $(head -c 200 "$DIR/src.out")"
	r1=$(awk '/VmRSS/{print $2}' /proc/$pid/status)
	info "RSS during a paste that does not end: $r0 kB before, $r1 kB once dropped; $(grep -c 'paste dropped' "$LOG") dropped"
	[ "${r1:-0}" -gt $((r0 + 204800)) ] && gap "a paste that does not end fills memory: $r0 kB to $r1 kB"
	grep -q 'paste dropped' "$LOG" || gap "a paste that does not end is not dropped"
	C c
	T 'echo trotz-flut' -k Return
	if try 5 'trotz-flut'; then ok "typing goes on once a paste that does not end is dropped"; else gap "a paste that does not end blocks mwt"; fi
	kill "$sp" 2>/dev/null
	wait "$sp" 2>/dev/null
	TP ':'
	alive || gap "mwt died with a paste that does not end"
}
# Runs mwt with how it ended in $DIR/rc: its exit code, or "sig N" for a signal
# that killed it. A code of 128 and more is no crash: mwt passes on the one its
# shell died of, and the shell gets the limits a case sets for mwt.
start_rc() {
	LOG=$DIR/log.$CASE
	rm -f "$DIR/rc" "$PROMPTS"
	(cd "$HOME" && python3 "$RCWRAP" "$LOG" "$DIR/rc" "$@" &)
	wait_mwt || return 1
	poll started
	shell_tty
	return 0
}
# A crash is a gap, ending with a message is fine.
rc_ok() {
	local rc
	alive && return 0
	for ((rc = 0; rc < 25; rc++)); do [ -s "$DIR/rc" ] && break; sleep 0.2; done
	rc=$(cat "$DIR/rc" 2>/dev/null)
	case ${rc:-none} in
	sig* | none) gap "$1: mwt ended with ${rc:-no code}"; tail -3 "$LOG" | cut -c1-110 ;;
	esac
	return 0
}
fd_limit() {
	local n
	for n in 4 5 6 7 8 9 10 12 16; do
		start_rc prlimit --nofile=$n:$n "$MWT"
		TP 'echo wenig-fds'
		rc_ok "started with $n file descriptors"
		info "$n file descriptors: $(alive && echo runs || echo "ends with code $(cat "$DIR/rc" 2>/dev/null)")"
		check_log
		stop_mwt
	done
	# Taken away while it runs: a new pipe or an fd in a message can fail.
	start_rc "$MWT"
	local pid used
	pid=$(mwtpid)
	TS 'seq 1 200'
	used=$(ls /proc/"$pid"/fd | wc -l)
	prlimit --pid "$pid" --nofile=$used:$used
	copy_text klemmt
	K v
	sel_screen
	K c
	timeout 2 wl-paste -n >/dev/null
	TP 'echo noch-da'
	rc_ok "file descriptors taken away while it runs"
	if alive; then
		prlimit --pid "$pid" --nofile=1024:1024
		C u
		T 'echo wieder-da' -k Return
		try 5 'wieder-da' && ok "no file descriptors left, and it works again once there are" || gap "mwt does not recover when file descriptors are back"
	else
		ok "no file descriptors left: mwt ends cleanly"
	fi
}
# ASan reserves terabytes, so only without sanitizers.
resized_or_dead() { size_other "24 80" || dead; }
low_memory() {
	if ldd "$MWT" | grep -q asan; then
		info "skipped: built with ASan, which cannot run under a limit"
		return 0
	fi
	# root's fontconfig writes the system's cache, whatever XDG_CACHE_HOME says
	if [ "$(id -u)" = 0 ]; then
		info "skipped as root: fontconfig short of memory could empty the system's font cache (BUGS.md)"
		return 0
	fi
	local mb pid vm room now
	# fontconfig short of memory can cache a font directory as empty, and
	# every start after it finds no font (BUGS.md): a cache for each limit,
	# and one for the start that runs into a limit later
	for mb in 8 16 24 32 48 64 96 128; do
		start_rc env XDG_CACHE_HOME="$DIR/cache.$mb" prlimit --as=$((mb * 1048576)) "$MWT"
		# short of memory mwt may drop what it cannot hold: rc_ok judges, the
		# steps wait without a gap (TRY)
		TRY=1 TP 'seq 1 300'
		rc_ok "started with $mb MB"
		info "$mb MB: $(alive && echo runs || echo "ends with code $(cat "$DIR/rc" 2>/dev/null)")"
		stop_mwt
	done
	# Used up while it runs: history, a large window, zoom, a large selection.
	# A line of the scrollback takes about 1 kB: half as many kB as config.h
	# has lines are room to start in, and not enough for all of them.
	start_rc env XDG_CACHE_HOME="$DIR/cache.run" "$MWT"
	pid=$(mwtpid)
	if [ -z "$pid" ]; then
		gap "mwt does not start without a limit: $(grep -v Fontconfig "$LOG" | tail -1)"
		return 0
	fi
	vm=$(awk '/VmSize/{print $2}' /proc/$pid/status)
	room=$((HIST / 2))
	prlimit --pid "$pid" --as=$(((vm + room) * 1024))
	TRY=1 TIMEOUT=30 TS "seq -f \"%078g\" 1 $((HIST + 1000))"
	rc_ok "out of memory in the scrollback"
	# Still there, it has to have come near the limit: else nothing was tested.
	# Without a size it is gone, which it is soon after the limit.
	now=$(awk '/VmSize/{print $2}' "/proc/$pid/status" 2>/dev/null)
	[ -z "$now" ] || [ $((now - vm)) -ge $((room / 2)) ] || gap "the scrollback did not get to the limit: $((now - vm)) of $room kB taken"
	swaymsg -q '[app_id="mwt"] resize set 970 670' 2>/dev/null
	poll resized_or_dead
	# the zoom's keys before a line through the shell
	K plus; K plus; K plus; K plus
	TRY=1 TP ':'
	rc_ok "out of memory on a resize and a zoom"
	K a
	copy_selection
	timeout 3 wl-paste -n >/dev/null
	TRY=1 TIMEOUT=30 paste_file "$DIR/integrity.txt"
	rc_ok "out of memory on a large copy and paste"
	info "$(alive && echo "mwt lives on a tight memory limit" || echo "mwt ended when memory ran out")"
}
menu_abuse() {
	start_mwt
	# the menu is there: Down chooses Paste, the only item that can be (UTIL2)
	copy_text 'echo menu-da'
	v move 300 200
	v click right
	local r
	r=$(rchar)
	T -k Down -k Return
	poll read_since "$r" $((12 + 12)) || gap "the menu did not take Down and Return"
	C u
	T 'yes menu' -k Return
	local i
	for ((i = 0; i < 24; i++)); do
		# the menu is open by mwt's state at once, whatever sway shows
		v move 300 200
		v click right
		case $((i % 4)) in
		0) wtype -k Escape ;;
		1) v click left ;;
		2) swaymsg -q '[app_id="mwt"] resize set 500 300' ;;
		3) K plus ;;
		esac
		alive || break
	done
	# The last round can leave the menu open, and it would take the Ctrl+C.
	T -k Escape
	C c
	TIMEOUT=2 poll gone '^yes menu$'
	if alive; then ok "the menu through a flood, a resize and a zoom"; else gap "the context menu killed mwt"; fi
	pgrep -x yes >/dev/null && gap "Ctrl+C does not reach the flood after the menu closed"
	# the shell ends a second after the menu opened
	T 'sleep 1; exit' -k Return
	poll running '^sleep 1$'
	v move 300 200
	v click right
	if ! TIMEOUT=4 poll dead; then gap "mwt stays when the shell ends behind an open menu"; else ok "the shell ends behind an open menu"; fi
}
# the screen is no longer the one in before.ppm; the window not that size
shot_differs() { grim -t ppm "$DIR/after.ppm" 2>/dev/null; ! cmp -s "$DIR/before.ppm" "$DIR/after.ppm"; }
rect_other() { [ "$(window_rect)" != "$1" ]; }
# A buffer that cannot be made leaves the old one as it was. It used to be freed
# first and keep its size: a window back at that size drew into freed memory.
# Both buffers are in use at 80x24; with memfd_create failing, a zoom cannot get
# a new one, and the zoom back to 80x24 finds the old size again.
buffer_fail() {
	local fail=$DIR/fail-memfd
	rm -f "$fail"
	start_mwt LD_PRELOAD="$FAILMEMFD" MWT_FAIL_MEMFD="$fail" \
		ASAN_OPTIONS=detect_leaks=0:verify_asan_link_order=0
	TS 'seq 1 200'
	touch "$fail"
	# the zoom's keys before a line through the shell
	K plus
	K 0
	TP ':'
	if ! alive; then
		gap "a failed buffer, then the window back at the old size, killed mwt"
		rm -f "$fail"
		return
	fi
	grep -q 'no [0-9]*x[0-9]* buffer: memfd_create' "$LOG" || gap "the zoom never met the failure: $(tail -1 "$LOG")"
	[ "$(stty -F "$TTY" size)" = "24 80" ] || gap "after a failed buffer the grid is $(stty -F "$TTY" size)"
	# by the picture, which a frame into a freed buffer would not change; then
	# the text, by the selection, whose drag changes the picture
	grim -t ppm "$DIR/before.ppm" 2>/dev/null
	T 'echo zurueck' -k Return
	if poll shot_differs && try 10 'zurueck'; then ok "a failed buffer leaves the old one, mwt goes on at the old size"; else gap "after a failed buffer mwt does not go on"; fi
	rm -f "$fail"
	local w0 h0
	read -r w0 h0 < <(window_rect)
	K plus
	if poll rect_other "$w0 $h0"; then ok "with memfd_create back, zooming works again"; else gap "with memfd_create back, a zoom does not grow the window"; fi
	K 0
	TP ':'
	alive || gap "with memfd_create back, a zoom killed mwt"
}
# memfd_create failing from the start: no buffer, so the window never shows.
# mwt went on invisible, with the shell running; it has to say so and end.
first_buffer_fail() {
	local fail=$DIR/fail-memfd i
	touch "$fail"
	start_mwt LD_PRELOAD="$FAILMEMFD" MWT_FAIL_MEMFD="$fail" \
		ASAN_OPTIONS=detect_leaks=0:verify_asan_link_order=0
	for ((i = 0; i < 25; i++)); do alive || break; sleep 0.2; done
	rm -f "$fail"
	if alive; then gap "without a first buffer mwt runs on, unseen"; stop_mwt
	elif grep -q 'no buffer for the first frame' "$LOG"; then ok "without a first buffer mwt ends: $(grep -m1 'no .*buffer' "$LOG" | cut -c1-80)"
	else gap "without a first buffer mwt ended without saying why: $(tail -1 "$LOG" | cut -c1-80)"; fi
}
# A floating window keeps its grid when zoomed, so the buffer grows with the
# font. 2048x1500 at 11 pt is just under 2 GiB, at 12 pt over: the zoom is
# refused, as -g is, instead of a window that stops drawing. The first frame
# of 2 GiB takes a while, under ASan longer: the key waits.
zoom_limit() {
	LOG=$DIR/log.$CASE
	# "drawn" comes after the zoom: mwt must still draw then
	(cd "$HOME" && "$MWT" -g 2048x1500 -e sh -c 'read x; echo drawn; exec sleep 300' >"$LOG" 2>&1 &)
	local i
	for ((i = 0; i < 50; i++)); do swaymsg -t get_tree | grep -q '"app_id": "mwt"' && break; sleep 0.2; done
	K plus
	for ((i = 0; i < 300; i++)); do grep -q 'buffer over 2 GiB' "$LOG" && break; sleep 0.2; done
	if grep -q 'would need a buffer over 2 GiB, staying' "$LOG" && ! grep -q 'not drawing' "$LOG"; then
		ok "a zoom past a 2 GiB buffer is refused, mwt stays at its size"
	else gap "a zoom past a 2 GiB buffer: $(grep -m1 '2 GiB' "$LOG" | cut -c1-90)"; fi
	alive || gap "mwt died"
	# by the picture, not the selection, which reads the VT core's text
	grim -t ppm "$DIR/zoom-before.ppm" 2>/dev/null
	T -k Return
	local same=1
	for ((i = 0; i < 50; i++)); do
		sleep 0.2
		grim -t ppm "$DIR/zoom-after.ppm" 2>/dev/null
		cmp -s "$DIR/zoom-before.ppm" "$DIR/zoom-after.ppm" || { same=0; break; }
	done
	if [ "$same" = 0 ]; then ok "and it still draws"; else gap "after the refused zoom nothing new is drawn"; fi
	stop_mwt
}
# The same window moved to a scale of 2 would need four times the buffer: the
# scale is refused, mwt stays at 1 and goes on drawing, the compositor scales it.
# The check before was for a zoom only.
scale_limit() {
	LOG=$DIR/log.$CASE
	(cd "$HOME" && "$MWT" -g 2048x1500 -e sh -c 'read x; echo drawn; exec sleep 300' >"$LOG" 2>&1 &)
	local i
	for ((i = 0; i < 50; i++)); do swaymsg -t get_tree | grep -q '"app_id": "mwt"' && break; sleep 0.2; done
	swaymsg -q output HEADLESS-1 scale 2
	for ((i = 0; i < 300; i++)); do grep -q 'buffer over 2 GiB' "$LOG" && break; sleep 0.2; done
	if grep -q 'scale 2 would need a buffer over 2 GiB, staying at 1' "$LOG" && ! grep -q 'not drawing' "$LOG"; then
		ok "a scale past a 2 GiB buffer is refused, mwt stays at 1"
	else gap "a scale past a 2 GiB buffer: $(grep -m1 '2 GiB' "$LOG" | cut -c1-90)"; fi
	alive || gap "mwt died"
	grim -t ppm "$DIR/scale-before.ppm" 2>/dev/null
	T -k Return
	local same=1
	for ((i = 0; i < 50; i++)); do
		sleep 0.2
		grim -t ppm "$DIR/scale-after.ppm" 2>/dev/null
		cmp -s "$DIR/scale-before.ppm" "$DIR/scale-after.ppm" || { same=0; break; }
	done
	if [ "$same" = 0 ]; then ok "and it still draws"; else gap "after the refused scale nothing new is drawn"; fi
	swaymsg -q output HEADLESS-1 scale 1
	stop_mwt
}
compositor_dies() {
	start_rc "$MWT"
	T 'sleep 777' -k Return
	poll running '^sleep 777$' || gap "sleep 777 did not start: the orphan check below sees nothing"
	kill -9 "$SWAY"
	local i
	for ((i = 0; i < 25; i++)); do [ -s "$DIR/rc" ] && break; sleep 0.2; done
	if alive; then gap "mwt survives its compositor"; else ok "mwt ends with the compositor: $(tail -1 "$LOG" | cut -c1-90)"; fi
	# mwt's failure, not a window closed
	local rc
	rc=$(cat "$DIR/rc" 2>/dev/null)
	if [ "$rc" = 125 ]; then ok "mwt exits 125 without its compositor"; else gap "mwt without its compositor: code ${rc:-none}, not 125"; fi
	if grep -q '^mwt: the Wayland display is gone' "$LOG"; then ok "and says so"; else gap "nothing on stderr when the compositor dies"; fi
	pgrep -f 'sleep 777' >/dev/null && gap "the foreground program is orphaned when the compositor dies"
	pkill -x sleep
	start_sway
}

for c in dcs_swallow osc_swallow_cat fuzz noncharacters \
	mid_char_selection drag_during_flood select_history click_clusters \
	paste_integrity paste_bidi paste_escape paste_controls paste_queue_limit paste_latin1_limit ctrl_c_behind_paste paste_holds_until_return line_limits paste_over_16mb paste_memory reply_behind_paste \
	snippet_typed snippet_paste snippet_paste_no_newline \
	stty_raw_read_in_shell tcoff cyrillic_ctrl_c cyrillic_raw copy_on_ru raw_paste_ctrl_c paste_bracket_on_signal python_repl flood_ctrl_c flood_rss rep_flood soak reply_flood reply_flood_raw title_flood title_flood_stalled \
	args shells closed_stdio blocked_signals terminfo_dirs cwd_tricks exit_with_jobs no_pidfd no_pidfd_sigchld close_ignores_hup \
	tiny resize_storm fd_leak fd_to_child stalled_pipes silent_source plain_source flood_source fd_limit low_memory menu_abuse buffer_fail first_buffer_fail zoom_limit scale_limit compositor_dies; do
	run "$c"
done
echo "=== $GAPS gaps, $CRASHES crashes ==="
[ "$GAPS" = 0 ] && [ "$CRASHES" = 0 ]
