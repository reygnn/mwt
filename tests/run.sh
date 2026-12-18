#!/bin/bash
# Black-box test of mwt under a headless sway: keys from wtype, the mouse from
# mwc's tests/vinput, and what mwt shows read back the way a user gets at it:
# a drag over the window, then the primary selection through wl-paste. That only
# sees the screen, not the scrollback.
#
# Needs sway, wtype, wl-clipboard (wl-copy, wl-paste), grim, tic and vinput. Its
# own runtime directory and socket, so a running session is not touched. Goes on after a failed check and fails at the end.
set -u
cd "$(dirname "$0")/.." || exit 1
MWT=${MWT:-$PWD/mwt}
VINPUT=${VINPUT:-${MWC_DIR:-../mwc}/build/vinput}
TIMEOUT=10
FAILS=0

for t in sway wtype grim wl-copy wl-paste tic python3; do
	command -v "$t" >/dev/null || { echo "FAIL: $t not installed"; exit 1; }
done
[ -x "$MWT" ] || { echo "FAIL: $MWT not built"; exit 1; }
[ -x "$VINPUT" ] || { echo "FAIL: $VINPUT not built (make build/vinput in mwc)"; exit 1; }

. tests/lib.sh
harness_dir test
LOG=$DIR/log
# Programs that take the terminal raw and put it back: bash keeps what they leave.
# Each prompt counts in PROMPTS (lib.sh): a line typed waits for the next one.
# The count comes after mwt answered DSR, which it does once it has read all
# output before it: then keys that mean something else to it, Shift+Home on
# the alternate screen, Ctrl+Shift+A, a click in a mouse mode, find it there.
cat >"$HOME/.bashrc" <<RC
PS1="\\w\\$ "
PROMPT_COMMAND='synced; $COUNT_PROMPT'
$SYNCED
RC
cat >>"$HOME/.bashrc" <<'RC'
RAW='import termios,tty,sys; a=termios.tcgetattr(0); tty.setraw(0); c=sys.stdin.read(%d); termios.tcsetattr(0,termios.TCSANOW,a); %s'
RAW3=$(printf "$RAW" 3 'sys.stdout.write(repr(c)+chr(10))')
RAW1=$(printf "$RAW" 1 'sys.stdout.write(c)')
RC
sway_conf
SWAY=
VIN_PID=
KEY_PAUSE=0 # each step waits for what it needs
cleanup() {
	pkill -f "^$MWT" 2>/dev/null
	harness_cleanup
}
trap cleanup EXIT

die() {
	echo "FAIL: $1"
	sed 's/^/log: /' "$LOG" 2>/dev/null
	exit 1
}
fail() {
	FAILS=$((FAILS + 1))
	echo "FAIL: $1"
	tail -4 "$DIR/shown" 2>/dev/null | cut -c1-100 | sed 's/^/  shown: /'
	# tests/mutants.py for a mutant: one failed check is enough
	[ -z "${MWT_FAIL_FAST:-}" ] || exit 1
}

sway_start || die "sway did not start"

# expect <description> <grep -x pattern>: a line like that shows up, within
# TIMEOUT seconds
expect() {
	local end=$((SECONDS + TIMEOUT))
	while [ "$SECONDS" -le "$end" ]; do
		shown | grep -qx -- "$2" && { echo "ok: $1"; return 0; }
		sleep 0.05
	done
	fail "$1: no line \"$2\""
}

# expect_n <description> <grep -x pattern> <n>: n lines like that
expect_n() {
	local end=$((SECONDS + TIMEOUT))
	while [ "$SECONDS" -le "$end" ]; do
		[ "$(shown | grep -cx -- "$2")" = "$3" ] &&
			{ echo "ok: $1"; return 0; }
		sleep 0.05
	done
	fail "$1: not $3 lines \"$2\""
}

# until_shown <grep -x pattern>: wait for a line like that, without a verdict
until_shown() {
	local end=$((SECONDS + TIMEOUT))
	while [ "$SECONDS" -le "$end" ]; do
		shown | grep -qx -- "$1" && return 0
		sleep 0.05
	done
	return 1
}

# Each step waits for the shell's prompt (TP) or a state (poll, lib.sh).
wait_prompt() { poll prompted "$1" || fail "no prompt came back"; }
TP() {
	local n
	n=$(prompts)
	T "$@" -k Return
	wait_prompt "$n"
}
tty_is() { poll has_modes "$@" || fail "the pty never got $*"; }
# make mutants-ui runs this beside tests of other trees, which have programs of
# the same names: only those in this mwt's shell's session count, and mwt by
# its path
running() { pgrep -s "$SHELL_PID" -f "$1" >/dev/null; }
gone() { ! running "$1"; }
mwt_gone() { ! pgrep -f "^$MWT" >/dev/null; }
# the bytes mwt has written with write(): to the pty, to a clipboard reader,
# to stderr; Wayland goes by sendmsg. The shell's rchar would count what its
# children read, once reaped.
mwt_wchar() { awk '/^wchar/ { print $2 }' "/proc/$(own_mwt)/io" 2>/dev/null || echo 0; }

# Started the way an autostart script does it: `mwt &` from sh, which makes
# mwt ignore SIGINT and SIGQUIT. The shell in it must not.
start_mwt() {
	rm -f "$PROMPTS"
	(cd "$HOME" && sh -c '"$0" >>"$1" 2>&1 &' "$MWT" "$LOG")
	wait_window mwt || die "mwt did not start"
	poll prompted 0 || die "no prompt in mwt"
	shell_tty || die "no pty for the shell"
}
start_mwt

# The grid in pixels, from the window; px (lib.sh) gives the middle of a cell.
read -r W H < <(window_rect mwt)
cells 80 24 || die "no mwt window in the compositor's tree"
at() { px "$1" "$2"; v move "$X" "$Y"; }

TP 'echo $TERM'
expect "the terminfo entry is used" 'mwt'

TP 'echo hallo-$((6*7)) äöü'
expect "a command runs, UTF-8 in and out" 'hallo-42 äöü'

TP 'printf "abc\bX\n12345\r9\n"'
expect "backspace overwrites" 'abX'
expect "carriage return overwrites" '92345'

TP 'printf "\033[1;31mrot\033[0m \033]0;t\007ok\n"'
expect "escape sequences are dropped" 'rot ok'

TP 'printf "a\033[Kb\rxyz\033[2Gq\033[K\n"'
expect "erase in line and cursor column" 'xq'

TP 'stty size'
expect "the pty knows the size" '24 80'

TP 'printf "%0200d\n" 0 | tr 0 x'
expect "a wrapped line copies as one" "$(printf '%0200d' 0 | tr 0 x)"

# the second line waits in readline for the Return
printf 'echo eins\necho zwei' | wl-copy
K v
until_shown '.*echo zwei'
shown >/dev/null
grep -qx eins "$DIR/shown" && fail "a paste of two lines runs one before the Return" ||
	echo "ok: a paste of two lines waits for the Return"
TP
expect "paste, first line sent" 'eins'
expect "paste, second line sent on Return" 'zwei'

# what the tty would echo of the password ends up behind its prompt
T 'read -s -p "pw: " x; echo; echo "got:$x"' -k Return
tty_is icanon -echo
T 'geheim'
TP
expect "the password reaches the program" 'got:geheim'
shown >/dev/null
if ! grep -qx 'got:geheim' "$DIR/shown" || grep -q 'pw: *geheim' "$DIR/shown"; then
	fail "the password shows while typed: $(grep 'pw:' "$DIR/shown")"
else echo "ok: a password does not show"; fi

# the pty has IUTF8: Backspace in a canonical read takes all of ä, not a byte
T 'read l; echo "[$l]"' -k Return
tty_is icanon echo
TP 'aä' -k BackSpace
expect "Backspace after ä in a canonical read takes the whole character" '\[a\]'
TP 'stty -a | grep -o -- "-\?iutf8"'
expect "the pty has IUTF8" 'iutf8'

n=$(prompts)
T 'python3 -c "$RAW3"' -k Return
tty_is -opost
T 'xyz'
expect "raw mode sends keys at once" "'xyz'"
wait_prompt "$n"
TP 'echo wieder-normal'
expect "the shell gets its line discipline back" 'wieder-normal'

T 'sleep 3017' -k Return
poll running '^sleep 3017$' || fail "sleep 3017 did not start"
C c
if ! poll gone '^sleep 3017$'; then
	fail "Ctrl+C does not interrupt"
	pkill -s "$SHELL_PID" -f '^sleep 3017$'
	poll gone '^sleep 3017$'
else
	TP 'echo status $?'
	expect "Ctrl+C interrupts" 'status 130'
fi

n=$(prompts)
T 'read -n 1 -p "key: " k; echo " k=$k"' -k Return
tty_is -icanon echo
T 'q'
wait_prompt "$n"
expect "read -n 1 keeps its raw mode" 'key: q k=q'

n=$(prompts)
T 'cat' -k Return
tty_is icanon echo
T 'zeile' -k Return
C d
wait_prompt "$n"
TP 'echo cat-ende'
expect "Ctrl+D ends input" 'cat-ende'

C l
TP 'echo eins-zwei'
TP 'echo drei'
TP -k Up -k Up
expect_n "history" 'eins-zwei' 2

# ---- regressions carried over from mt --------------------------------------

TP 'printf "a\033[2147483647Cx\033[99999999999999999999Dy\n"'
expect "huge CSI parameters are clamped" 'y \{78\}x'

TP 'grep SigIgn /proc/self/status'
expect "children do not inherit ignored signals" 'SigIgn: *0\{16\}'

# the read comes after a job: canonical with echo while it runs, then not
n=$(prompts)
T 'sleep 1; read -n 1 -p "key: " k; echo " k=$k"' -k Return
tty_is -icanon echo
T 'q'
wait_prompt "$n"
expect "read -n 1 after a job keeps its raw mode" 'key: q k=q'

n=$(prompts)
T 'k=$(python3 -c "$RAW1"); echo "k=[$k]"' -k Return
tty_is -opost
T 'q'
wait_prompt "$n"
expect "a raw program in \$(...) keeps its raw mode" 'k=\[q\]'

TP 's=$(date +%s%N); python3 -c "import sys; sys.stdout.write(\"e\"+\"\\u0301\"*300000+\"\n\")"; echo dauer=$(( ($(date +%s%N) - s) / 1000000 ))'
expect "combining marks are cheap" 'dauer=[0-9]*'
ms=$(grep -o 'dauer=[0-9]*' "$DIR/shown" | tail -1 | cut -d= -f2)
[ "${ms:-99999}" -lt 3000 ] || fail "300000 combining marks took ${ms} ms"
TP 'printf e; python3 -c "import sys; sys.stdout.write(\"\\u20d0\"*3005)"'
T 'echo sichtbar'
expect "the line shows after a row of marks" '.*~\$ echo sichtbar'
TP

# Back at 80 columns the row of zeros is cut (RESIZE.md R4) and the cursor
# behind them goes to the last column (C1): ESC[1K clears the whole row, and the
# bar goes into its last cell. mwt sets the pty's size after the resize: the
# shell waits for it.
size="$W $H"
window_size 1000 460
poll size_other "24 80" || fail "the pty stayed at 24 80 in a window of 1000x460"
C l
n=$(prompts)
T 'printf "%0100d" 0; until [ "$(stty size)" = "24 80" ]; do sleep 0.05; done; printf "\033[1K|\n"' -k Return
# the zeros out, the cursor in the last column: then back to 80 columns
zeros() { shown | grep -q '^0\{100\}'; }
poll zeros || fail "the 100 zeros did not show"
window_size $size
window_place 20 20
expect "ESC[1K after the window shrank" ' \{79\}|'
wait_prompt "$n"
C l
TP 'stty size'
expect "back to 80 columns" '24 80'

# The drag's press is on another cell than shown's last: no double click.
C l
TP 'echo äöü-string'
expect "copied" 'äöü-string'
at 0 1
v down left
at 30 1
v up left
K c
if poll clip_is 'äöü-string'; then echo "ok: Ctrl+Shift+C copies"; else fail "Ctrl+Shift+C does not copy"; fi
if timeout 2 wl-paste -l | grep -qx 'STRING'; then
	fail "STRING, X11's Latin-1, is offered"
else
	echo "ok: only UTF-8 types are offered"
fi
printf 'echo caf\xe9' | wl-copy -t text/plain
K v
until_shown '~\$ echo café'
TP
expect "a byte that is not UTF-8 is pasted as Latin-1" 'café'

TP 'printf "%080d\bX\n" 0'
expect "backspace on a full row" '0\{78\}X0'

title_clean() { [[ $(window_title mwt) == bad*dir ]]; }
TP "printf '\\033]0;bad\\xffdir\\007'"
if poll title_clean; then
	echo "ok: the title is valid UTF-8"
else
	fail "the title is not cleaned up"
fi

# ---- unterminated strings: a real terminal waits for the terminator, and the
# escape sequence bash sends with its next prompt is what ends them.

TP 'printf "\033Pverloren\n"'
TP 'echo nach-dcs'
expect "an unterminated DCS ends with the next escape" 'nach-dcs'
printf 'text\033]0;ohne ende\nzeile2\n' >"$HOME/stray"
TP 'cat ~/stray'
TP 'echo nach-osc'
expect "a stray OSC in a file does not swallow the rest" 'nach-osc'

# With INLCR the kernel turns \n into \r, which ends no canonical line: a
# Return that sent \n would leave head waiting. readline takes either.
n=$(prompts)
T 'stty inlcr; head -n1 | sed "s/^/got-/"; stty -inlcr' -k Return
tty_is icanon inlcr
T 'nach-inlcr' -k Return
if poll prompted "$n"; then
	expect "Return ends a canonical line after stty inlcr" 'got-nach-inlcr'
else
	fail "Return ends no canonical line after stty inlcr"
	C c
	wait_prompt "$n"
	TP 'stty -inlcr'
fi

# ---- Tab belongs to the shell and the program -----------------------------

mkdir -p "$HOME/tabs/unterdir"
TP 'cd tabs'
TP 'ls -d unt' -k Tab
expect "Tab reaches the shell's completion" 'unterdir/'
C l
n=$(prompts)
T 'cat' -k Return
tty_is icanon echo
T 'ab' -k Tab 'c' -k Return
expect_n "in a program, Tab moves to the next stop" 'ab \{6\}c' 2
C d
wait_prompt "$n"
TP 'cd'

# ---- mouse ----------------------------------------------------------------

# Each click on a cell of its own: no press counts on another's.
C l
TP 'echo alpha beta gamma'
at 7 1
v click left
v click left
poll primary_is beta && echo "ok: double click selects a word" ||
	fail "double click selects a word: '$(timeout 2 wl-paste -p -n)'"
at 13 1
shift_click
poll primary_is 'beta gamma' && echo "ok: Shift+click extends" ||
	fail "Shift+click extends: '$(timeout 2 wl-paste -p -n)'"
C l
TP 'echo alpha beta gamma'
at 7 0
v click left
v click left
v click left
poll primary_is '~$ echo alpha beta gamma' && echo "ok: triple click selects a line" ||
	fail "triple click selects a line: '$(timeout 2 wl-paste -p -n)'"
# A paste of the primary selection goes to a program that writes it to a file:
# reading the screen would take the primary selection over.
n=$(prompts)
T "stty -icanon; cat >'$DIR/pasted'; stty icanon" -k Return
tty_is -icanon echo
at 40 10
v click middle
poll file_has "$DIR/pasted" '~$ echo alpha beta gamma' && echo "ok: middle click pastes the primary selection" ||
	fail "middle click pastes the primary selection: '$(cat "$DIR/pasted")'"
C c
wait_prompt "$n"
: >"$DIR/pasted"
n=$(prompts)
T "stty -icanon; cat >'$DIR/pasted'; stty icanon" -k Return
tty_is -icanon echo
T -M shift -k Insert -m shift
poll file_has "$DIR/pasted" '~$ echo alpha beta gamma' && echo "ok: Shift+Insert pastes the primary selection" ||
	fail "Shift+Insert pastes the primary selection: '$(cat "$DIR/pasted")'"
C c
wait_prompt "$n"

# Shift+Home and Shift+End jump through the scrollback, Shift+wheel goes by pages.
SH() { T -M shift -k "$1" -m shift; }
TP 'clear'
TP 'seq -f "zeile-%g" 1 300'
SH Home
expect "Shift+Home goes to the top of the scrollback" 'zeile-1'
SH End
expect "Shift+End goes back to the end" 'zeile-300'
at 5 5
v hold shift
v wheel -1
v release shift
# until_shown's read is the one: a read's drag past the bottom scrolls the
# view a row each 25 ms until its release (INPUT33), and the anchor stays on top
until_shown 'zeile-2[0-9][0-9]'
grep -qx 'zeile-255' "$DIR/shown" && echo "ok: Shift+wheel goes up a page" ||
	fail "Shift+wheel goes up a page: the top is '$(head -1 "$DIR/shown")'"
grep -qx 'zeile-254' "$DIR/shown" && fail "Shift+wheel goes further than a page" ||
	echo "ok: and not further"
SH End
# Programs that take the screen or the mouse keep the keys. cat writes them
# to a file: with the mouse the program's a drag reads nothing back.
for m in 1049 1000; do
	n=$(prompts)
	: >"$DIR/sh"
	T "printf '\\033[?${m}h\\033[5n'; read -rs -t 5 -d n; cat -v >'$DIR/sh'" -k Return
	poll running '^cat -v$' || fail "cat -v did not start"
	SH Home
	T -k Return
	poll file_has "$DIR/sh" '.\+' && file_has "$DIR/sh" '\^\[\[1;2H' &&
		echo "ok: with mode $m Shift+Home goes to the program" ||
		fail "with mode $m Shift+Home goes to the program: it got '$(cat -A "$DIR/sh")'"
	C c
	wait_prompt "$n"
	TP "printf '\\033[?${m}l'"
done

# Ctrl+Shift+A selects the scrollback and the screen, without the empty rows below.
TP 'clear'
TP 'seq -f "zeile-%g" 1 300'
K a
K c
poll clip_has 'zeile-300'
timeout 3 wl-paste -n >"$DIR/all"
n=$(grep -c '^zeile-' "$DIR/all")
if [ "$n" = 300 ] && grep -qx 'zeile-1' "$DIR/all" && [ "$(tail -n 1 "$DIR/all")" = '~$' ]; then
	echo "ok: Ctrl+Shift+A selects everything"
else
	fail "Ctrl+Shift+A: $n of 300 lines, the last is '$(tail -n 1 "$DIR/all")'"
fi
timeout 3 wl-paste -p -n | cmp -s - "$DIR/all" && echo "ok: and sets the primary selection" || fail "Ctrl+Shift+A: the primary selection differs"
TP "printf '\\033[?1049hnur-alt\\n'"
K a
K c
poll clip_has 'nur-alt'
timeout 3 wl-paste -n >"$DIR/all"
if grep -qx 'nur-alt' "$DIR/all" && ! grep -q '^zeile-' "$DIR/all"; then echo "ok: on the alternate screen only the screen"; else fail "Ctrl+Shift+A on the alternate screen: $(wc -l <"$DIR/all") lines"; fi
TP "printf '\\033[?1049l'"
FULL=$((HIST + 1000))
TP "seq -f '%078g' 1 $FULL; echo seq-fertig"
expect "$FULL lines written" 'seq-fertig'
K a
K c
poll clip_has 'seq-fertig'
timeout 5 wl-paste -n >"$DIR/all"
n=$(wc -l <"$DIR/all")
if [ "$n" -ge "$HIST" ] && grep -q "0$FULL\$" "$DIR/all"; then echo "ok: Ctrl+Shift+A with a full scrollback: $n lines"; else fail "Ctrl+Shift+A with a full scrollback: $n lines"; fi

# With the mouse taken a drag reads nothing back, so cat writes to a file.
n=$(prompts)
T "printf '\\033[?1000;1006h\\033[5n'; read -rs -t 5 -d n; cat -v >'$DIR/mm'" -k Return
poll running '^cat -v$' || fail "cat -v did not start"
at 40 5
v click right
T -k Return
poll test -s "$DIR/mm"
grep -q '\^\[\[<2;' "$DIR/mm" && echo "ok: with the mouse taken, a right click goes to the program" ||
	fail "with the mouse taken, the program got: '$(cat "$DIR/mm")'"
C c
wait_prompt "$n"
TP "printf '\\033[?1000;1006l'"

# Dragging below the window selects what shows, and a row more for each 25 ms
# it is held there (INPUT33, tests/mouse.py), none when let go at once: the
# shell's line, 1 to 200 and its prompt, the view a page (23 rows) up from 178
# at the top, so 155 to 178 show.
C l
TP 'seq 1 200'
T -M shift -k Prior -m shift
wl-copy -p -- "$SEL_MARK"
at 0 0
v down left
v move 999 699
v up left
poll eval '! primary_is "$SEL_MARK"'
first=$(timeout 2 wl-paste -p -n | head -1)
last=$(timeout 2 wl-paste -p -n | grep -xE '[0-9]+' | tail -1)
n=$(timeout 2 wl-paste -p -n | grep -c '')
if [ "$first" = 155 ] && [ "${last:-0}" -ge 178 ] && [ "${n:-0}" = $((last - 154)) ]; then
	echo "ok: dragging below the window selects what shows"
else
	fail "dragging below the window: $n lines, '$first' to '$last'"
fi
TP 'echo strg-l-weg'
expect "text to clear" 'strg-l-weg'
C l
TP 'echo nach-l'
expect "after Ctrl+L" 'nach-l'
grep -q 'strg-l-weg' "$DIR/shown" && fail "Ctrl+L leaves the screen" || echo "ok: Ctrl+L clears the screen"
TP 'clear'
# Whatever TERM mwt picks, programs must find its entry. It once set TERM=mwt for
# an entry in /usr/local, which ncurses does not search.
mkdir -p "$DIR/noinfo"
HOME=$DIR/noinfo "$MWT" -e sh -c "tput clear >/dev/null && echo \"\$TERM\" >'$DIR/term'" 2>>"$LOG"
if [ -s "$DIR/term" ]; then echo "ok: without ~/.terminfo tput knows TERM=$(cat "$DIR/term")"; else fail "without ~/.terminfo tput does not know the TERM mwt set"; fi
if [ -x mwt ] && make -s -o mwt install DESTDIR="$DIR/dest" >>"$LOG" 2>&1 &&
	infocmp -D | grep -qx /usr/share/terminfo &&
	ls "$DIR"/dest/usr/share/terminfo/*/mwt >/dev/null 2>&1 &&
	HOME=$DIR/noinfo TERMINFO_DIRS=$DIR/dest/usr/share/terminfo infocmp -x mwt >/dev/null 2>&1; then
	echo "ok: make install puts the terminfo where ncurses searches"
else
	fail "make install: the terminfo is not in /usr/share/terminfo"
fi
make -s uninstall DESTDIR="$DIR/dest" >>"$LOG" 2>&1
if [ -z "$(find "$DIR/dest" -type f 2>/dev/null)" ]; then echo "ok: make uninstall leaves no files"; else fail "make uninstall leaves: $(find "$DIR/dest" -type f | head -3 | tr '\n' ' ')"; fi
# TERMINFODIR: the entry goes where it says and nowhere else, as for an install
# without root (PREFIX=~/.local TERMINFODIR=~/.terminfo), and ncurses finds it there;
# looked for there too, as ncurses also searches its own directories, where a host
# may have one
if make -s -o mwt install DESTDIR="$DIR/dest" PREFIX=/p TERMINFODIR=/t >>"$LOG" 2>&1 &&
	[ -x "$DIR/dest/p/bin/mwt" ] && [ -z "$(find "$DIR/dest/usr" -type f 2>/dev/null)" ] &&
	ls "$DIR"/dest/t/*/mwt >/dev/null 2>&1 &&
	HOME=$DIR/noinfo TERMINFO_DIRS=$DIR/dest/t infocmp -x mwt >/dev/null 2>&1; then
	echo "ok: make install puts the terminfo in TERMINFODIR"
else
	fail "make install TERMINFODIR=/t: $(find "$DIR/dest" -type f | head -3 | tr '\n' ' ')"
fi
make -s uninstall DESTDIR="$DIR/dest" PREFIX=/p TERMINFODIR=/t >>"$LOG" 2>&1
if [ -z "$(find "$DIR/dest" -type f 2>/dev/null)" ]; then echo "ok: and make uninstall takes it from there"; else fail "make uninstall TERMINFODIR=/t leaves: $(find "$DIR/dest" -type f | head -3 | tr '\n' ' ')"; fi
# the entry first: where its directory cannot be made, here under a file, mwt
# is not installed alone
mkdir -p "$DIR/dest" && : >"$DIR/dest/nodir"
if make -s -o mwt install DESTDIR="$DIR/dest" PREFIX=/p TERMINFODIR=/nodir/t >>"$LOG" 2>&1 ||
	[ -n "$(find "$DIR/dest" -type f ! -name nodir 2>/dev/null)" ]; then
	fail "make install with a TERMINFODIR it cannot write: $(find "$DIR/dest" -type f ! -name nodir | head -3 | tr '\n' ' ')"
else
	echo "ok: make install with a TERMINFODIR it cannot write installs nothing"
fi
rm -f "$DIR/dest/nodir"
# and where it is there but not writable: /usr/share/terminfo itself, for a user
# but root (install -d would make a directory of the user's own writable again).
# DESTDIR and TERMINFODIR named here, not taken from the caller's environment
# or make's command line, and HOME the test's: nothing goes outside $DIR.
if [ -d /usr/share/terminfo ] && [ ! -w /usr/share/terminfo ]; then
	if HOME=$DIR/noinfo make -s -o mwt install DESTDIR= TERMINFODIR=/usr/share/terminfo PREFIX="$DIR/dest/p" >>"$LOG" 2>&1 ||
		[ -n "$(find "$DIR/dest" -type f 2>/dev/null)" ]; then
		fail "make install with /usr/share/terminfo not writable: $(find "$DIR/dest" -type f | head -3 | tr '\n' ' ')"
	else
		echo "ok: make install with /usr/share/terminfo not writable installs nothing"
	fi
else
	echo "info: /usr/share/terminfo is not there or is writable: make install where it is not writable is not tried"
fi

# SHELL20: the child's code; SHELL15: 127 for a program that is not there, and why
"$MWT" -e sh -c 'exit 7' 2>>"$LOG"
rc=$?
[ "$rc" = 7 ] && echo "ok: mwt ends with the child's code" || fail "mwt -e of 'exit 7' ends with $rc"
"$MWT" -e /nichtda/prog 2>"$DIR/err"
rc=$?
cat "$DIR/err" >>"$LOG"
[ "$rc" = 127 ] && grep -q '/nichtda/prog' "$DIR/err" && echo "ok: a missing program ends mwt with 127 and says so" ||
	fail "mwt -e of a missing program ends with $rc, stderr '$(head -1 "$DIR/err")'"

# ---- last: this one may leave a stuck program behind ----------------------

# The paste fills the pty's queue, which sleep never reads; Ctrl+C after it.
python3 -c "print(': %060d\n' * 5000 % tuple(range(5000)), end='')" >"$DIR/lines"
T 'sleep 3017' -k Return
poll running '^sleep 3017$' || fail "sleep 3017 did not start"
wl-copy <"$DIR/lines"
K v
poll queued_over 4000 || fail "the paste did not fill the pty: $(queued) bytes queued"
C c
if ! poll gone '^sleep 3017$'; then
	fail "Ctrl+C does not get through a paste the program does not read"
	pkill -s "$SHELL_PID" -f '^sleep 3017$'
	pkill -f "^$MWT"
	poll mwt_gone
	start_mwt
else
	echo "ok: Ctrl+C gets through a paste the program does not read"
	# The rest would go to the shell, before the line typed: a read of the
	# shell's (synced) could take it unseen, mwt's writes count it. No read of
	# the screen in between, which writes to wl-paste.
	r0=$(mwt_wchar)
	TP 'echo paste-weg'
	r=$(($(mwt_wchar) - r0))
	expect "after Ctrl+C the shell reads again" 'paste-weg'
	[ "$r" -lt 2000 ] && echo "ok: and the rest of the paste is gone" ||
		fail "the rest of the paste reached the shell: mwt wrote $r bytes"
fi

T 'exit' -k Return
if poll mwt_gone; then echo "ok: mwt ends with the shell"; else fail "mwt stays after the shell exits"; fi
grep -q "ERROR: AddressSanitizer\|runtime error" "$LOG" && { fail "sanitizer"; grep -m1 -A14 "AddressSanitizer\|runtime error" "$LOG"; }
if [ "$FAILS" = 0 ]; then echo "PASS"; else echo "=== $FAILS checks failed ==="; exit 1; fi
