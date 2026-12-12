#!/bin/bash
# Where the cursor runs away: characters whose width mwt and a program count
# differently. Measures the widths (mwt by CPR, vim, tmux) and then looks for
# the damage in bash, vim and tmux under a headless sway, the screen read back
# through a mouse drag and the primary selection as in run.sh.
# Prints OK, GAP or INFO per check and fails on a GAP. The samples are in
# tests/widths.py. Needs sway, wtype, wl-clipboard, vinput, python3, vim, tmux.
set -u
cd "$(dirname "$0")/.." || exit 1
MWT=${MWT:-$PWD/mwt}
VINPUT=${VINPUT:-${MWC_DIR:-../../mwc}/build/vinput}
W="python3 $PWD/tests/widths.py"
GAPS=0
for t in sway wtype wl-paste tic python3 vim tmux; do
	command -v "$t" >/dev/null || { echo "width: $t not installed"; exit 1; }
done
[ -x "$MWT" ] || { echo "width: $MWT not built"; exit 1; }
[ -x "$VINPUT" ] || { echo "width: $VINPUT not built"; exit 1; }

. tests/lib.sh
harness_dir width
export TMUX_TMPDIR=$DIR
sway_conf
KEY_PAUSE=0 # each step waits for what it needs

SWAY=
MPID=
cleanup() {
	[ -n "$MPID" ] && kill "$MPID" 2>/dev/null
	tmux -L width kill-server 2>/dev/null
	harness_cleanup
}
trap cleanup EXIT
sway_start || { echo "width: sway did not start"; exit 1; }

# The whole screen through the primary selection into DIR/name, one line per row.
screen() { shown "$1" >/dev/null; }
start_mwt() {
	"$MWT" "$@" >>"$DIR/log" 2>&1 &
	MPID=$!
	wait_window mwt "$MPID"
}
stop_mwt() {
	kill "$MPID" 2>/dev/null
	wait "$MPID" 2>/dev/null
	MPID=
}
report() {
	local line
	while IFS= read -r line; do
		echo "$line"
		[[ $line == GAP* ]] && GAPS=$((GAPS + 1))
	done
}

echo "=== widths: mwt (CPR), bash (readline, as mwt), vim, tmux"
start_mwt -e $W probe "$DIR/mwt.json"
poll test -s "$DIR/mwt.json"
stop_mwt
[ -s "$DIR/mwt.json" ] || { echo "GAP   the probe in mwt gave nothing"; GAPS=$((GAPS + 1)); echo '{}' >"$DIR/mwt.json"; }
$W vim "$DIR/vim.json"
$W tmux "$DIR/tmux.json"
report < <($W table "$DIR/mwt.json" "$DIR/vim.json" "$DIR/tmux.json")

echo "=== bash: a prompt with all samples, then an edit in the middle of the line"
printf 'PS1="%s \\$ "\nPROMPT_COMMAND=%q\n' "$($W prompt)" "$COUNT_PROMPT" >"$HOME/.bashrc"
start_mwt
poll prompted 0
T 'echo hallo' -k Left -k Left -k Left
T 'X'
# readline has drawn the X, in its place or not, once the line's row has one
x_drawn() { screen bash; grep -F 'echo' "$DIR/bash" | grep -q X; }
poll x_drawn
want="$($W prompt-visible) \$ echo haXllo"
if grep -qxF -- "$want" "$DIR/bash"; then
	echo "OK    bash: the line reads '$want'"
else
	echo "GAP   bash: no row '$want', the prompt row is: $(grep -F 'echo' "$DIR/bash" | head -1)"
	GAPS=$((GAPS + 1))
fi
stop_mwt

echo "=== vim: replace the last character of each sample row"
$W list "$DIR/samples.txt"
start_mwt -e vim -u NONE -N -i NONE -c 'set nowrap' "$DIR/samples.txt"
# vim has drawn the file once its message is there, last; after the change
# it redraws first and then says it is done
vim_drawn() { screen vim-before; grep -qF samples.txt "$DIR/vim-before"; }
vim_done() { screen vim-after; grep -qF vim-fertig "$DIR/vim-after"; }
poll vim_drawn
T ':%normal $rX' -k Return ':redraw | echo "vim-fertig"' -k Return
poll vim_done
report < <($W vim-check "$DIR/vim-before" "$DIR/vim-after")
stop_mwt

echo "=== tmux: each sample filled with dots to the edge of the left pane"
# The left pane waits for its text, which needs the pane width first. The mouse
# stays mwt's, for the screen read back: tmux 3.8 has it on by itself, so it is
# off before the client attaches and asks mwt for it.
start_mwt -e tmux -L width -f /dev/null start-server \; set -g mouse off \; new-session \
	"while [ ! -s '$DIR/padded.txt' ]; do sleep 0.1; done; cat '$DIR/padded.txt'; exec sleep 600" \; \
	split-window -h "exec sleep 600" \; select-pane -L
pane_width() { pw=$(tmux -L width display -p -t '{left}' '#{pane_width}' 2>/dev/null); [ -n "$pw" ]; }
# tmux has written the rows once each has the mark. A character mwt draws wider
# than tmux counts pushes the dots over the border, which tmux draws again at a
# time of its own: a redraw asked for, panes then borders, is the state read,
# there once each row has a border after the mark. One mwt pushed out of the
# row waits out the time.
rows_with() { screen tmux; [ "$(grep -c -- "$1" "$DIR/tmux")" -ge "$($W names | wc -l)" ]; }
poll pane_width
if [ -n "$pw" ]; then
	$W tmux-list "$DIR/padded.txt" "$pw" "$DIR/tmux.json"
	poll rows_with '|end'
	tmux -L width refresh-client -t "$(tmux -L width list-clients -F '#{client_name}' | head -1)"
	poll rows_with '|end.*│'
	report < <($W tmux-check "$DIR/tmux" "$pw" "$DIR/tmux.json")
else
	echo "GAP   tmux did not start in mwt"
	GAPS=$((GAPS + 1))
fi
stop_mwt
tmux -L width kill-server 2>/dev/null

if grep -qE 'AddressSanitizer|runtime error' "$DIR/log" 2>/dev/null; then
	echo "CRASH sanitizer report from mwt: $(grep -m1 -E 'AddressSanitizer|runtime error' "$DIR/log")"
	GAPS=$((GAPS + 1))
fi
echo "=== $GAPS gaps"
[ "$GAPS" = 0 ]
