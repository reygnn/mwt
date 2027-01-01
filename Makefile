PREFIX ?= /usr/local
# Where make install puts the terminfo entry. Not under PREFIX: ncurses does
# not search /usr/local/share/terminfo. Not named TERMINFO: that is ncurses'
# own variable, and make would take it from the environment.
TERMINFODIR ?= /usr/share/terminfo
CC ?= cc
PKGS = wayland-client wayland-cursor xkbcommon fontconfig freetype2
WP != pkg-config --variable=pkgdatadir wayland-protocols
SCANNER != pkg-config --variable=wayland_scanner wayland-scanner

# override: make CFLAGS=... sets the optimization and the like, and keeps these
CFLAGS ?= -O2 -g
override CFLAGS += -std=c11 -Wall -Wextra -Wshadow $(shell pkg-config --cflags $(PKGS)) -I.
override LDLIBS += $(shell pkg-config --libs $(PKGS)) -lutil -lm

# The tests, under sanitizers that stop at the first report.
SAN = -fsanitize=address,undefined -fno-sanitize-recover=all
TEST_CFLAGS = -std=c11 -Wall -Wextra -Wshadow -g $(SAN)
FONT_CFLAGS = $(TEST_CFLAGS) -O1 -I. $(shell pkg-config --cflags fontconfig freetype2)
FONT_LIBS = $(shell pkg-config --libs fontconfig freetype2) -lm

PROTOS = xdg-shell xdg-decoration-unstable-v1 primary-selection-unstable-v1 xdg-activation-v1 \
	mwc-size-grid-v1
xdg-shell_XML = $(WP)/stable/xdg-shell/xdg-shell.xml
xdg-activation-v1_XML = $(WP)/staging/xdg-activation/xdg-activation-v1.xml
xdg-decoration-unstable-v1_XML = $(WP)/unstable/xdg-decoration/xdg-decoration-unstable-v1.xml
primary-selection-unstable-v1_XML = $(WP)/unstable/primary-selection/primary-selection-unstable-v1.xml
# mwc's own, a copy of the one in mwc's protocols/
mwc-size-grid-v1_XML = protocols/mwc-size-grid-v1.xml

PROTO_H = $(PROTOS:=-client-protocol.h)
PROTO_C = $(PROTOS:=-protocol.c)
OBJ = mwt.o fail.o options.o buffers.o cells.o window.o seat.o vt.o draw.o frame.o font.o box.o look.o input.o keyboard.o pointer.o paste.o clip.o board.o sel.o term.o shell.o show.o util.o $(PROTO_C:.c=.o)

# version.h and the commit it appends to the version
VERSION_H = version.h build/gitversion.h

all: mwt

# The commit a build is from, after the version: +DATE.TIME.HASH, its commit time
# in UTC, and .dirty for changes not committed. Rewritten only when it changes, so
# what includes version.h is built again only then; empty without git.
build/gitversion.h: FORCE
	@mkdir -p build
	@v=$$(TZ=UTC0 git log -1 --format=%cd.%h --date=format-local:%Y%m%d.%H%M 2>/dev/null); \
	if [ -n "$$v" ] && ! git diff --quiet HEAD 2>/dev/null; then v=$$v.dirty; fi; \
	line="#define MWT_GIT \"$${v:++$$v}\""; \
	[ "$$(cat $@ 2>/dev/null)" = "$$line" ] || echo "$$line" >$@

FORCE:
.PHONY: FORCE

mwt: $(OBJ)
	$(CC) $(LDFLAGS) -o $@ $(OBJ) $(LDLIBS)

# what mwt.c includes
MWT_H = config.h vt.h board.h box.h buffers.h cells.h clip.h draw.h fail.h font.h frame.h look.h input.h keyboard.h options.h paste.h pointer.h seat.h sel.h shell.h show.h term.h util.h window.h $(PROTO_H)

# mwt whose own allocations can fail, one a run, for tests/args.sh
mwt-oom: $(OBJ) tests/failalloc.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc \
		-o $@ tests/failalloc.c $(OBJ) $(LDLIBS)

# mwt that answers DECRQCRA, which esctest reads the screen with; see allow_checksum.
mwt-esctest: mwt.c $(MWT_H) $(filter-out mwt.o,$(OBJ))
	$(CC) $(CPPFLAGS) $(CFLAGS) -DMWT_ALLOW_CHECKSUM $(LDFLAGS) -o $@ mwt.c $(filter-out mwt.o,$(OBJ)) $(LDLIBS)

mwt.o: mwt.c $(MWT_H)
fail.o: fail.c fail.h
window.o: window.c window.h fail.h util.h vt.h $(PROTO_H)
seat.o: seat.c seat.h board.h clip.h fail.h input.h keyboard.h pointer.h sel.h util.h vt.h
buffers.o: buffers.c buffers.h fail.h util.h
options.o: options.c options.h fail.h util.h vt.h $(VERSION_H)
vt.o: vt.c vt.h vt_priv.h compose.h $(VERSION_H)
draw.o: draw.c draw.h draw_priv.h font.h look.h sel.h util.h vt.h box.h
font.o: font.c font.h box.h
cells.o: cells.c cells.h font.h util.h
box.o: box.c box.h
look.o: look.c look.h vt.h box.h
input.o: input.c input.h vt.h
keyboard.o: keyboard.c keyboard.h keyboard_priv.h input.h vt.h
pointer.o: pointer.c pointer.h pointer_priv.h input.h sel.h vt.h
paste.o: paste.c paste.h
clip.o: clip.c clip.h clip_priv.h paste.h
board.o: board.c board.h clip.h fail.h paste.h primary-selection-unstable-v1-client-protocol.h
sel.o: sel.c sel.h sel_priv.h vt.h paste.h
shell.o: shell.c shell.h shell_priv.h paste.h
frame.o: frame.c frame.h frame_priv.h draw.h font.h look.h sel.h vt.h box.h
term.o: term.c term.h draw.h font.h frame.h look.h sel.h vt.h box.h
show.o: show.c show.h buffers.h draw.h fail.h font.h frame.h look.h sel.h util.h vt.h window.h box.h
util.o: util.c util.h

# each from its XML, made again when that changes
.SECONDEXPANSION:
%-client-protocol.h: $$($$*_XML)
	$(SCANNER) client-header $< $@

%-protocol.c: $$($$*_XML)
	$(SCANNER) private-code $< $@

# The unit tests are linked from objects in build/t (build/t1 for -O1), each
# file built once. A test's rule names its sources too.
TEST_XKB = $(shell pkg-config --cflags xkbcommon)
build/t/%.o: %.c | build/gitversion.h
	@mkdir -p $(@D)
	$(CC) $(TEST_CFLAGS) $(TEST_XKB) $(TEST_DEFS) -I. -MMD -MP -c -o $@ $<
build/t1/%.o: %.c | build/gitversion.h
	@mkdir -p $(@D)
	$(CC) $(TEST_CFLAGS) -O1 $(TEST_XKB) $(TEST_DEFS) $(FUZZ_DEFS) -I. -MMD -MP -c -o $@ $<
# a stop every few bytes (RULES.md VT50): at mwt's number none came
FUZZ_DEFS = -DVT_WORK_STOP=64
build/t1/tests/fuzz_vt.o: TEST_DEFS = -DFUZZ_STANDALONE
# draw.c with draw_check() and the ways told, which the tests of it ask for
build/t/draw.o build/t/term.o build/t/test_draw.o build/t/test_term.o: TEST_DEFS = -DMWT_CHECK_REDRAW
build/t1/tests/fuzz_sel.o: TEST_DEFS = -DFUZZ_STANDALONE
build/t1/draw.o build/t1/term.o: TEST_DEFS = -DMWT_CHECK_REDRAW
build/t1/tests/fuzz_draw.o: TEST_DEFS = -DFUZZ_STANDALONE -DMWT_CHECK_REDRAW
-include $(wildcard build/t/*.d build/t1/*.d build/t1/tests/*.d)
TEST_LINK = $(CC) $(TEST_CFLAGS) -o $@ $(filter %.o,$^)

test_vt: build/t/test_vt.o build/t/vt.o test_vt.c vt.c vt.h vt_priv.h compose.h $(VERSION_H)
	$(TEST_LINK) -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc

# What a cell looks like, with box.c's blocks and the cursor of the VT core
test_look: build/t/test_look.o build/t/look.o build/t/box.o build/t/vt.o test_look.c look.c look.h box.c box.h vt.c vt.h vt_priv.h compose.h $(VERSION_H)
	$(TEST_LINK) -lm

# Keys and the mouse with keymaps compiled here: xkbcommon and its layouts, no
# compositor.
test_input: build/t/test_input.o build/t/input.o build/t/vt.o test_input.c input.c input.h vt.c vt.h vt_priv.h compose.h $(VERSION_H)
	$(TEST_LINK) $(shell pkg-config --libs xkbcommon) -lm

# The keyboard at the window, with keymaps compiled here, no compositor.
test_keyboard: build/t/test_keyboard.o build/t/keyboard.o build/t/input.o build/t/vt.o test_keyboard.c keyboard.c keyboard.h keyboard_priv.h input.c input.h vt.c vt.h vt_priv.h compose.h $(VERSION_H)
	$(TEST_LINK) -Wl,--wrap=calloc,--wrap=xkb_state_new $(shell pkg-config --libs xkbcommon) -lm

# What the pointer does, over the VT core and the selection, no compositor.
test_pointer: build/t/test_pointer.o build/t/pointer.o build/t/input.o build/t/sel.o build/t/paste.o build/t/vt.o test_pointer.c pointer.c pointer.h pointer_priv.h input.c input.h sel.c sel.h sel_priv.h paste.c paste.h vt.c vt.h vt_priv.h compose.h $(VERSION_H)
	$(TEST_LINK) -Wl,--wrap=calloc $(shell pkg-config --libs xkbcommon) -lm

# What a paste becomes, and the clipboard's Latin-1; each allocation fails once
# through --wrap.
test_paste: build/t/test_paste.o build/t/paste.o test_paste.c paste.c paste.h
	$(TEST_LINK) -Wl,--wrap=malloc,--wrap=realloc

# Copies and pastes on their way through real pipes; allocations, pipe2 and fcntl
# fail through --wrap.
test_clip: build/t/test_clip.o build/t/clip.o build/t/paste.o test_clip.c clip.c clip.h clip_priv.h paste.c paste.h
	$(TEST_LINK) -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=strdup,--wrap=pipe2,--wrap=fcntl

# The selection over lines the VT core holds; each allocation fails once through
# --wrap.
test_sel: build/t/test_sel.o build/t/sel.o build/t/paste.o build/t/vt.o test_sel.c tests/selsame.h sel.c sel.h sel_priv.h paste.c paste.h vt.c vt.h vt_priv.h compose.h $(VERSION_H)
	$(TEST_LINK) -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc

# The shell and its pty with real ptys, pipes and processes, close_range refused
# by seccomp; kill, malloc, calloc, realloc, opendir, fork, login_tty, close and fcntl
# through --wrap, as small working fakes.
test_shell: build/t/test_shell.o build/t/shell.o build/t/paste.o test_shell.c shell.c shell.h shell_priv.h paste.c paste.h
	$(TEST_LINK) -Wl,--wrap=kill,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=opendir,--wrap=fork,--wrap=login_tty,--wrap=close,--wrap=fcntl \
		-lutil

# The font is the test's own.
test_cells: build/t/test_cells.o build/t/cells.o build/t/util.o test_cells.c cells.c cells.h util.c util.h font.h
	$(TEST_LINK)

test_util: build/t/test_util.o build/t/util.o test_util.c util.c util.h
	$(TEST_LINK) -Wl,--wrap=setlocale

# When a frame goes out and in which buffer, without a compositor: over the
# drawing, the VT core and the font of tests/simfont.h.
test_frame: build/t/test_frame.o build/t/frame.o build/t/draw.o build/t/vt.o build/t/sel.o build/t/paste.o build/t/look.o build/t/box.o build/t/util.o test_frame.c tests/simfont.h frame.c frame.h frame_priv.h draw.c draw.h draw_priv.h vt.c vt.h vt_priv.h compose.h sel.c sel.h sel_priv.h paste.c paste.h look.c look.h box.c box.h util.c util.h font.h $(VERSION_H)
	$(TEST_LINK) -Wl,--wrap=calloc -lm

# What output does to the terminal, the selection and the frames, without a compositor.
test_term: build/t/test_term.o build/t/term.o build/t/frame.o build/t/draw.o build/t/vt.o build/t/sel.o build/t/paste.o build/t/look.o build/t/box.o build/t/util.o test_term.c tests/simfont.h term.c term.h frame.c frame.h frame_priv.h draw.c draw.h draw_priv.h vt.c vt.h vt_priv.h compose.h sel.c sel.h sel_priv.h paste.c paste.h look.c look.h box.c box.h util.c util.h font.h $(VERSION_H)
	$(TEST_LINK) -lm

# Box drawing and block elements at many cell sizes: where lines meet the edges,
# how thick they are, how blocks tile; no font.
test_box: build/t/test_box.o build/t/box.o test_box.c box.c box.h
	$(TEST_LINK) -lm

# The pictures of the window without a compositor (tests/drawsim.h): each frame
# and what a compositor would show of it against a full redraw, a row's pixels,
# every way a frame comes to its picture; each allocation of draw.c fails
# through --wrap.
test_draw: build/t/test_draw.o build/t/draw.o build/t/vt.o build/t/sel.o build/t/paste.o build/t/look.o build/t/box.o build/t/frame.o build/t/term.o build/t/util.o test_draw.c tests/drawsim.h tests/simfont.h draw.c draw.h draw_priv.h vt.c vt.h vt_priv.h compose.h sel.c sel.h sel_priv.h paste.c paste.h look.c look.h box.c box.h frame.c frame.h frame_priv.h term.c term.h util.c util.h font.h $(VERSION_H)
	$(TEST_LINK) -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc -lm

test_resize: build/t1/test_resize.o build/t1/vt.o test_resize.c vt.c vt.h vt_priv.h compose.h $(VERSION_H)
	$(TEST_LINK) -O1

# The unit tests (test_vt, test_look, test_input, test_keyboard, test_pointer, test_paste, test_clip, test_sel,
# test_shell, test_util, test_cells, test_box, test_frame, test_term, test_draw, test_resize), mwt's
# command line without a compositor (tests/args.sh), how it ends with its display
# and its window and what it keeps of its buffers, against one of the test's own
# (tests/display.py), what it does with a keyboard, a pointer and the clipboard
# (tests/seat.py), what it asks for its window (tests/window.py),
# that no rule is named that is not there (tests/rule_names.py), that no module
# looks into another (tests/private.sh), that compose.h is
# what Unicode gives (tests/compose.py), that make evil runs with mwc's sources of the commit
# asked for and the variables set (tests/container_env.sh),
# the user's CPPFLAGS, CFLAGS and LDFLAGS in each line building mwt (tests/buildflags.sh),
# then every input kept in tests/fuzz-regress through the checks of tests/fuzz_vt.c,
# in tests/fuzz-sel-regress through those of tests/fuzz_sel.c, and the scenes
# in tests/fuzz-draw-regress through those of tests/fuzz_draw.c, which says
# the ways to a picture they take; no clang needed.
check: test_vt test_look test_input test_keyboard test_pointer test_paste test_clip test_sel test_shell test_util test_cells test_box test_frame test_term test_draw test_resize fuzz_regress fuzz_sel_regress fuzz_draw_regress mwt mwt-oom
	./test_vt
	./test_look
	./test_input
	./test_keyboard
	./test_pointer
	./test_paste
	./test_clip
	./test_sel
	./test_shell
	./test_util
	./test_cells
	./test_box
	./test_frame
	./test_term
	./test_draw
	./test_resize
	tests/args.sh
	tests/display.py
	tests/seat.py
	tests/window.py
	tests/rule_names.py
	tests/private.sh
	tests/compose.py
	tests/container_env.sh
	tests/buildflags.sh
	@./fuzz_regress tests/fuzz-regress/* 2>fuzz_regress.log || { cat fuzz_regress.log; exit 1; }
	@./fuzz_sel_regress tests/fuzz-sel-regress/* 2>fuzz_regress.log || { cat fuzz_regress.log; exit 1; }
	@./fuzz_draw_regress tests/fuzz-draw-regress/* 2>fuzz_regress.log || { cat fuzz_regress.log; exit 1; }
	@rm -f fuzz_regress.log

# font.c with each strdup and FcPatternDuplicate failing once in turn, under
# sanitizers; needs fallback fonts to mean anything, so make fonts runs it
# (tests/fonts-run.sh).
font_oom: tests/font_oom.c font.c font.h box.c box.h
	$(CC) $(FONT_CFLAGS) -Wl,--wrap=strdup -Wl,--wrap=FcPatternDuplicate -o $@ tests/font_oom.c font.c \
		box.c $(FONT_LIBS)

# Each allocation for a glyph failing once in turn, FreeType's through an
# FT_Memory and font.c's: the glyph drawn the next time; under sanitizers, with
# the fallback fonts of make fonts (tests/fonts-run.sh).
font_ftmem: tests/font_ftmem.c font.c font.h box.c box.h
	$(CC) $(FONT_CFLAGS) -Wl,--wrap=FT_Init_FreeType -Wl,--wrap=FT_New_Face \
		-Wl,--wrap=FcFontRenderPrepare -Wl,--wrap=malloc -o $@ tests/font_ftmem.c \
		box.c $(FONT_LIBS)

# The glyph cache emptied at small limits, font.c built into the test; under
# sanitizers, with a font that has Latin glyphs. make fonts runs it.
font_cache: tests/font_cache.c font.c font.h box.c box.h
	$(CC) $(FONT_CFLAGS) -o $@ tests/font_cache.c box.c $(FONT_LIBS)

# Glyphs no open face has: one FcFontSort for all, counted through --wrap; under
# sanitizers, with the fonts of make fonts.
font_lookup: tests/font_lookup.c font.c font.h box.c box.h
	$(CC) $(FONT_CFLAGS) -Wl,--wrap=FcFontMatch -Wl,--wrap=FcFontSort -Wl,--wrap=malloc -o $@ tests/font_lookup.c \
		box.c $(FONT_LIBS)

# Each style draws what regular has, where its own face lacks it; under
# sanitizers, with DejaVu Sans Mono. make fonts runs it.
font_style: tests/font_style.c font.c font.h box.c box.h
	$(CC) $(FONT_CFLAGS) -o $@ tests/font_style.c box.c $(FONT_LIBS)

# Two faces of one .ttc, by index; one fails to load through --wrap. Under
# sanitizers, with mwt-test.ttc of make fonts.
font_ttc: tests/font_ttc.c font.c font.h box.c box.h
	$(CC) $(FONT_CFLAGS) -Wl,--wrap=FT_New_Face -o $@ tests/font_ttc.c \
		box.c $(FONT_LIBS)

# Fallback glyphs fitted to their cells, monospaced faces first; FT_New_Face
# counted and a strdup failed through --wrap; under sanitizers, with the fonts of make fonts.
font_fallback: tests/font_fallback.c font.c font.h box.c box.h
	$(CC) $(FONT_CFLAGS) -Wl,--wrap=FT_New_Face -Wl,--wrap=strdup -o $@ tests/font_fallback.c \
		box.c $(FONT_LIBS)

fuzz_regress: build/t1/tests/fuzz_vt.o build/t1/vt.o tests/fuzz_vt.c vt.c vt.h vt_priv.h compose.h $(VERSION_H)
	$(TEST_LINK) -O1

fuzz_sel_regress: build/t1/tests/fuzz_sel.o build/t1/sel.o build/t1/vt.o build/t1/paste.o \
		tests/fuzz_sel.c tests/selsame.h sel.c sel.h sel_priv.h vt.c vt.h vt_priv.h compose.h paste.c paste.h $(VERSION_H)
	$(TEST_LINK) -O1

fuzz_draw_regress: build/t1/tests/fuzz_draw.o build/t1/draw.o build/t1/vt.o build/t1/sel.o \
		build/t1/paste.o build/t1/look.o build/t1/box.o build/t1/frame.o build/t1/term.o build/t1/util.o tests/fuzz_draw.c \
		tests/drawsim.h tests/simfont.h draw.c draw.h draw_priv.h vt.c vt.h vt_priv.h compose.h sel.c sel.h sel_priv.h paste.c paste.h look.c look.h \
		box.c box.h frame.c frame.h frame_priv.h term.c term.h util.c util.h font.h $(VERSION_H)
	$(TEST_LINK) -O1 -lm

test_replay: tests/replay.c vt.c vt.h vt_priv.h compose.h $(VERSION_H)
	$(CC) $(TEST_CFLAGS) -O1 -I. -o $@ tests/replay.c vt.c

# About 290 recorded VT100 animations and ANSI files through the VT core, whole,
# byte by byte, in random chunks and while resizing; fetched on the first run.
# REPORT=1 lists what each file uses that mwt does not support. The end state of
# each at 80x24 is compared with tests/replay.sums; UPDATE=1 writes it anew.
replay: test_replay
	tests/replay.sh $(if $(REPORT),-r) $(if $(UPDATE),-u)

# Coverage-guided fuzzing of the VT core with libFuzzer, see tests/fuzz_vt.c,
# with FUZZ=sel of the selection over it, see tests/fuzz_sel.c, or with
# FUZZ=draw of the drawing, see tests/fuzz_draw.c. Ten minutes
# by default (FUZZ_TIME=seconds), on all cores. Uses clang on the host if it
# has libFuzzer, otherwise the container of make evil (tests/fuzz.sh). The
# corpus grows in tests/fuzz/corpus (tests/fuzz/sel, tests/fuzz/draw), a
# finding is tests/fuzz/crash-* (tests/fuzz/sel/crash-*, tests/fuzz/draw/crash-*).
FUZZ_TIME ?= 600
FUZZ ?= vt
fuzz_vt: tests/fuzz_vt.c vt.c vt.h vt_priv.h compose.h $(VERSION_H)
	clang -std=c11 -Wall -Wextra -Wshadow -g -O1 -I. $(FUZZ_DEFS) \
		-fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all -o $@ tests/fuzz_vt.c vt.c

fuzz_sel: tests/fuzz_sel.c tests/selsame.h sel.c sel.h sel_priv.h vt.c vt.h vt_priv.h compose.h paste.c paste.h $(VERSION_H)
	clang -std=c11 -Wall -Wextra -Wshadow -g -O1 -I. -fsanitize=fuzzer,address,undefined \
		-fno-sanitize-recover=all -o $@ tests/fuzz_sel.c sel.c vt.c paste.c -lm

fuzz_draw: tests/fuzz_draw.c tests/drawsim.h tests/simfont.h draw.c draw.h draw_priv.h vt.c vt.h vt_priv.h compose.h sel.c sel.h sel_priv.h paste.c paste.h look.c look.h box.c box.h frame.c frame.h frame_priv.h term.c term.h util.c util.h font.h $(VERSION_H)
	clang -std=c11 -Wall -Wextra -Wshadow -g -O1 -I. -DMWT_CHECK_REDRAW $(FUZZ_DEFS) \
		-fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all -o $@ \
		tests/fuzz_draw.c draw.c vt.c sel.c paste.c look.c box.c frame.c term.c util.c -lm

fuzz:
	FUZZ=$(FUZZ) FUZZ_TIME=$(FUZZ_TIME) tests/fuzz.sh

# GCC's static analyzer over each module, with the Makefile's flags; a finding
# fails. At -O0: at -O2 an allocation used unchecked and freed again is gone
# before the analyzer sees it. A quarter of a minute. The CI runs it with GCC 13.
analyze: $(PROTO_H) $(VERSION_H)
	@for f in $(patsubst %.o,%.c,$(filter-out %-protocol.o,$(OBJ))); do \
		echo "analyze $$f"; \
		$(CC) $(CPPFLAGS) $(CFLAGS) -O0 -fanalyzer -Werror -c $$f -o /dev/null || exit 1; \
	done

# Each capability of mwt.info against the VT core. Needs python3 and ncurses.
vtdump: tests/vtdump.c vt.c vt.h vt_priv.h compose.h $(VERSION_H)
	$(CC) $(TEST_CFLAGS) -I. -o $@ tests/vtdump.c vt.c

terminfo: vtdump
	tests/terminfo.py

# What bash, fish, zsh and less -X draw after a resize, on a pty behind the VT core:
# no window and no compositor. Needs python3, ncurses (tic) and the programs; one
# that is missing is left out. Six minutes.
vtpty: tests/vtpty.c vt.c vt.h vt_priv.h compose.h $(VERSION_H)
	$(CC) $(TEST_CFLAGS) -I. -o $@ tests/vtpty.c vt.c

programs: vtpty
	tests/programs.py

# The VT core against xterm: random output into both, and each difference cut
# down to the sequences that make it (tests/xterm.py). Needs python3, xterm and
# Xvfb, no compositor. XTERM_CASES (3000) cases, under a minute; XTERM_SEED for
# the same ones again (random, printed).
xterm: vtdump
	tests/xterm.py

# What mwt sends for keys and the mouse, and what it draws, under a headless sway.
keys: mwt
	tests/headless.sh tests/keys.py

bell: mwt
	tests/headless.sh tests/bell.py

wayland: mwt
	SWAY_WAYLAND_DEBUG=1 tests/headless.sh tests/wayland.py

pixel: mwt
	tests/headless.sh tests/pixel.py

mouse: mwt
	tests/headless.sh tests/mouse.py

keyboard: mwt
	tests/headless.sh tests/keyboard.py

# What Emacs reads for keys, modifyOtherKeys among them; needs emacs.
emacs: mwt
	tests/headless.sh tests/emacs.py

# What Vim and Neovim read for keys at modifyOtherKeys level 2; needs vim and nvim.
vim: mwt
	tests/headless.sh tests/vim.py

# Runs mwt under a headless sway with wtype, wl-clipboard, grim and mwc's vinput.
test: mwt
	tests/run.sh

# The tests and the adversarial cases in a Podman container, with sanitizers too;
# needs no compositor or tools on the host.
evil:
	tests/container.sh

# Glyphs from fallback faces (CJK, emoji, many scripts) in an image with more
# fonts than the one of `make evil`; see tests/Containerfile.fonts.
fonts:
	tests/fonts.sh

# The cases that flood the compositor with requests, against libwayland 1.22,
# which ends the connection where newer ones grow their buffer; Ubuntu 24.04 in
# Podman (tests/Containerfile.2404).
oldwayland:
	tests/oldwayland.sh

# Where mwt and bash, vim or tmux count a character's width differently.
# Needs what `make test` needs plus vim and tmux.
width: mwt
	tests/width.sh

# esctest under a headless sway, a report (see tests/esctest.sh); fetched on the
# first run. Needs sway and python3.
esctest: mwt-esctest
	tests/esctest.sh

# The VT core of the working tree against BASE (main), from memory, at four code
# offsets (RESIZE.md M1). About half a minute; ROUNDS (9) a load. Fails for a
# load slower by LIMIT (3) % or more.
bench:
	python3 tests/bench.py

# The instructions the VT core runs for make bench's loads, BASE (main) against
# the working tree, under valgrind in the container of `make evil`: whether a
# loss is more work. Measures only, about a minute.
irefs:
	tests/irefs.sh

# Where mwt spends its time, under a headless sway in the container of `make evil`.
# Measures only, about 3 minutes. PROFILE_WORK picks loads (see tests/profile-run.sh).
profile:
	tests/profile.sh

# pixel.py with each frame checked against a full redraw, under a sway that draws
# with gles2 on the GPU: it lets go of a buffer at once, so mwt draws in one, a
# path pixman never takes. Needs /dev/dri/renderD128; mwc's sources as make evil.
gles:
	tests/gles.sh

# Random scenes of output, resizes, zooms, selections and
# the view scrolled back, with a build that checks each frame against a full
# redraw (tests/redraw.py), in Podman as make evil; REDRAW_SECONDS (120),
# REDRAW_SEED (random, printed).
redraw:
	tests/redraw.sh

# mwt against other terminals: throughput and CPU in daily use, in Podman under a
# headless sway, with the GPU where there is one. Measures only, about 40 minutes;
# TERMS, LOADS, ROUNDS, TERMS_REF (main) and mwc's sources as in tests/terms.sh.
terms:
	tests/terms.sh

# The entry first: where its directory cannot be written, as /usr/share/terminfo
# without root, nothing is installed, not mwt alone. Where mwt's cannot be, the
# entry stays: it may be an older version's, which works.
install: mwt
	install -d $(DESTDIR)$(TERMINFODIR)
	tic -x -o $(DESTDIR)$(TERMINFODIR) mwt.info
	install -Dm755 mwt $(DESTDIR)$(PREFIX)/bin/mwt

# Also removes the entry older versions put under PREFIX. tic picks m/ or 6d/.
uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/mwt
	rm -f $(DESTDIR)$(TERMINFODIR)/m/mwt $(DESTDIR)$(TERMINFODIR)/6d/mwt
	rm -f $(DESTDIR)$(PREFIX)/share/terminfo/m/mwt $(DESTDIR)$(PREFIX)/share/terminfo/6d/mwt

clean:
	rm -f mwt mwt-esctest mwt-oom test_vt test_look test_input test_keyboard test_pointer test_paste test_clip test_sel test_shell test_util test_cells test_box test_frame test_term test_draw test_resize vtdump vtpty test_replay fuzz_vt fuzz_regress fuzz_sel fuzz_sel_regress fuzz_draw fuzz_draw_regress fuzz_regress.log font_oom font_ftmem font_cache font_style font_lookup font_ttc font_fallback *.o $(PROTO_H) $(PROTO_C)
	rm -f build/gitversion.h
	rm -rf build/t build/t1
	rmdir build 2>/dev/null || true

.PHONY: all check analyze replay fuzz redraw terminfo programs xterm keys bell wayland pixel mouse keyboard emacs vim test evil fonts oldwayland width esctest bench irefs profile terms gles install uninstall clean
