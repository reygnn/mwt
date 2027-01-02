#!/bin/bash
# Container side of make fonts. Runs tests/fallback.py with a plain build for the
# timings, and with sanitizers for what the fallback faces allocate and free. Then
# font.c without memory, its cache, lookup, styles and a .ttc (font_*.c), and a font's
# size in a locale with a decimal comma (tests/comma.py, UTIL16 in util.h). That one is
# here because this image has fontconfig 2.17, which reads such a size wrong. 2.18 does
# not.
set -u
fail=0
mkdir -p ~/w
cp -r /src/mwt ~/w/mwt
. /src/mwt/tests/vinput.sh
cd ~/w/mwt || exit 1
build() {
	make clean >/dev/null
	CFLAGS="$1" LDFLAGS="$2" make -j"$(nproc)" 2>&1 | grep -E 'warning|error'
	[ -x mwt ] || { echo "mwt did not build"; exit 1; }
}
echo "=== fonts ==="
mono=$(fc-match -f '%{family}' monospace)
echo "monospace is $mono; $(fc-list | wc -l) faces"
case $mono in
"DejaVu Sans Mono"*) ;;
*) echo "FAIL: monospace should stay DejaVu Sans Mono"; fail=1 ;;
esac
fc-match -f 'emoji goes to %{family} (%{file})\n' 'monospace:charset=1f642'
# fontconfig keeps for good what it read on its first use, as in leaks.py.
printf 'leak:libfontconfig\nleak:libexpat\n' >"$HOME/lsan.supp"
echo "=== font.c out of memory ==="
make -s font_oom 2>&1 | grep -E 'warning|error'
ASAN_OPTIONS=detect_leaks=1 LSAN_OPTIONS=suppressions=$HOME/lsan.supp:print_suppressions=0 \
	./font_oom || fail=1
echo "=== a glyph out of memory, drawn the next time ==="
make -s font_ftmem 2>&1 | grep -E 'warning|error'
ASAN_OPTIONS=detect_leaks=1 LSAN_OPTIONS=suppressions=$HOME/lsan.supp:print_suppressions=0 \
	./font_ftmem || fail=1
echo "=== glyph cache limits ==="
make -s font_cache 2>&1 | grep -E 'warning|error'
ASAN_OPTIONS=detect_leaks=1 LSAN_OPTIONS=suppressions=$HOME/lsan.supp:print_suppressions=0 \
	./font_cache || fail=1
echo "=== missing glyphs: one FcFontSort ==="
make -s font_lookup 2>&1 | grep -E 'warning|error'
ASAN_OPTIONS=detect_leaks=1 LSAN_OPTIONS=suppressions=$HOME/lsan.supp:print_suppressions=0 \
	./font_lookup || fail=1
echo "=== styles drawn from regular ==="
make -s font_style 2>&1 | grep -E 'warning|error'
ASAN_OPTIONS=detect_leaks=1 LSAN_OPTIONS=suppressions=$HOME/lsan.supp:print_suppressions=0 \
	./font_style || fail=1
echo "=== two faces of one .ttc ==="
make -s font_ttc 2>&1 | grep -E 'warning|error'
ASAN_OPTIONS=detect_leaks=1 LSAN_OPTIONS=suppressions=$HOME/lsan.supp:print_suppressions=0 \
	./font_ttc || fail=1
echo "=== fallback glyphs: fitted, monospaced first ==="
make -s font_fallback 2>&1 | grep -E 'warning|error'
# D2Coding Bold, cut to the hanja of Droid Sans Fallback: a monospaced font that adds
# nothing to the proportional one before it.
python3 -I -c '
import logging, sys
logging.disable(logging.WARNING)  # FFTM, which it drops
from fontTools.ttLib import TTFont
from fontTools import subset
d = TTFont("/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf").getBestCmap()
f = TTFont("/usr/share/fonts/truetype/nanum/D2CodingBold-Ver1.3.2-20180524-ligature.ttf")
s = subset.Subsetter()
s.populate(unicodes=[c for c in f.getBestCmap() if 0x4e00 <= c <= 0x9fff and c in d])
s.subset(f)
f.save(sys.argv[1])' "$HOME/hanja-mono.ttf" || fail=1
ASAN_OPTIONS=detect_leaks=1 LSAN_OPTIONS=suppressions=$HOME/lsan.supp:print_suppressions=0 \
	./font_fallback "$HOME/hanja-mono.ttf" || fail=1
build "-O2 -g" ""
echo "=== monospaced fonts without FC_SPACING: no warning ==="
for f in "Noto Sans Mono" "DejaVu Sans Mono" "Noto Mono"; do
	if WAYLAND_DISPLAY=nichtda XDG_RUNTIME_DIR=/tmp ./mwt -f "$f" -e true 2>&1 | grep -q 'not monospaced'; then
		echo "FAIL: '$f' warns that it is not monospaced"
		fail=1
	fi
done
echo "=== a font's size in a locale with a decimal comma ==="
tests/headless.sh tests/comma.py 2>&1 | grep -E '^(FAIL|PASS|info|ok|=== )'
[ "${PIPESTATUS[0]}" = 0 ] || fail=1
echo "=== fallback ==="
tests/headless.sh tests/fallback.py 2>&1 | grep -E '^(FAIL|PASS|info|ok|=== )'
[ "${PIPESTATUS[0]}" = 0 ] || fail=1
build "-O1 -g -fsanitize=address,undefined" "-fsanitize=address,undefined"
echo "=== fallback, sanitizers ==="
ASAN_OPTIONS=detect_leaks=0 FALLBACK_NO_TIMING=1 tests/headless.sh tests/fallback.py 2>&1 |
	grep -E '^(FAIL|PASS|=== )'
[ "${PIPESTATUS[0]}" = 0 ] || fail=1
# leaks.py prints CJK, which here comes from a fallback face.
echo "=== leaks with fallback faces ==="
tests/headless.sh tests/leaks.py 2>&1 | grep -E '^(FAIL|PASS|info|=== )'
[ "${PIPESTATUS[0]}" = 0 ] || fail=1
[ "$fail" = 0 ] && echo "ALL PASS" || echo "SOMETHING FAILED"
exit "$fail"
