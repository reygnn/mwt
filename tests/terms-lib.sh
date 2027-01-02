# tests/terms-lib.sh - what terms-run.sh and terms-daily.sh share, sourced in the
# container of make terms. Builds the mwt of the working tree (mwt) and that of
# TERMS_REF (mwt-ref), starts a headless sway at 1920x1080 with Xwayland, and has
# launch(). sway draws with gles2 on the GPU if GPU is set, and otherwise with pixman.
TERMS=${TERMS:-mwt mwt-ref foot alacritty kitty xterm urxvt st}
REF=${TERMS_REF:-main}
W=$HOME/w
mkdir -p "$W"
for v in tree ref; do
	cp -r /src/mwt "$W/mwt-$v"
	(cd "$W/mwt-$v" && { [ $v = tree ] || git checkout -q -f "$REF"; } &&
	 make clean >/dev/null && make -j"$(nproc)" mwt 2>&1 | grep -E 'error')
	[ -x "$W/mwt-$v/mwt" ] || { echo "terms: mwt of the $v did not build"; exit 1; }
done
DIR=$(mktemp -d /tmp/terms.XXXXXX)
mkdir -p "$DIR/home"
export XDG_RUNTIME_DIR=$DIR HOME=$DIR/home SHELL=/bin/sh XDG_CONFIG_HOME=$DIR/config
export WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 LANG=C.UTF-8 LC_ALL=C.UTF-8
if [ -n "${GPU:-}" ]; then
	export WLR_RENDERER=gles2 WLR_RENDER_DRM_DEVICE=/dev/dri/renderD128
else
	export WLR_RENDERER=pixman LIBGL_ALWAYS_SOFTWARE=1
fi
unset DISPLAY WAYLAND_DISPLAY
tic -x -o "$HOME/.terminfo" "$W/mwt-tree/mwt.info"
printf 'output HEADLESS-1 resolution 1920x1080 position 0 0\ndefault_border none\nxwayland enable\n' \
	>"$DIR/sway.conf"
sway -c "$DIR/sway.conf" >"$DIR/sway.log" 2>&1 &
SWAY=$!
trap 'kill $SWAY 2>/dev/null' EXIT
for i in $(seq 100); do ls "$DIR"/wayland-* >/dev/null 2>&1 && break; sleep 0.05; done
export WAYLAND_DISPLAY=$(basename "$(ls "$DIR"/wayland-? | head -1)")
sleep 1
DISPLAY=$(grep -o 'DISPLAY=:[0-9]*' "$DIR/sway.log" | head -1 | cut -d= -f2)
export DISPLAY=${DISPLAY:-:0}
FONT="DejaVu Sans Mono"
echo "${GPU:+GPU, }1920x1080, $FONT 10,$(grep -m1 'model name' /proc/cpuinfo | cut -d: -f2), mwt-ref is $REF"

# launch TERM COMMAND...: replaces the shell that calls it with the terminal, so that $!
# is the terminal's process
launch() {
	local t=$1
	shift
	case $t in
	mwt) exec "$W/mwt-tree/mwt" -f "$FONT:size=10" -e "$@" ;;
	mwt-ref) exec "$W/mwt-ref/mwt" -f "$FONT:size=10" -e "$@" ;;
	foot) exec foot -f "$FONT:size=10" "$@" ;;
	alacritty) exec alacritty -o "font.normal.family=\"$FONT\"" -o font.size=10 -e "$@" ;;
	kitty) exec kitty -o "font_family=$FONT" -o font_size=10 "$@" ;;
	xterm) exec xterm -fa "$FONT" -fs 10 -e "$@" ;;
	urxvt) exec urxvt -fn "xft:$FONT:size=10" -e "$@" ;;
	st) exec st -f "$FONT:size=10" -e "$@" ;;
	esac
}
