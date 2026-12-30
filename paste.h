/* paste.h - what a paste becomes on its way to the program, and the clipboard's
 * types, without Wayland: clip.c has the pipes, board.c asks for the types.
 * test_paste checks it headless.
 *
 * The rules of paste.c are here, PASTE1 to PASTE12 (RULES.md 1.2). */
#ifndef PASTE_H
#define PASTE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Length of the valid UTF-8 sequence at s, n bytes there, or 0.
 *
 * PASTE1. Valid UTF-8 has no overlong form, no surrogate, nothing past U+10FFFF,
 * and no sequence that its buffer cuts. */
int utf8_seq(const unsigned char *s, size_t n);

/* cp after the len bytes of buf, cap allocated; false when out of memory.
 *
 * PASTE2. A code point is appended as UTF-8 and the buffer grows as needed. Out
 * of memory leaves it as it was. */
bool put_utf8(char **buf, size_t *len, size_t *cap, uint32_t cp);

/* What paste_read() and paste_decode() answer.
 *
 * PASTE5. Out of memory is PASTE_NOMEM, and nothing is lost track of. */
enum { PASTE_OK, PASTE_NOMEM, PASTE_TOO_LARGE, PASTE_MORE };

/* Reads what a source sends from fd into buf, len used, cap allocated.
 *
 * PASTE3. A paste is read a turn at a time: PASTE_MORE when the source has no
 * more now or the turn is used, PASTE_OK at its end (EOF or an error). A turn is
 * used once turn bytes have come; the read that passes it is taken whole.
 *
 * PASTE4. A paste of max bytes fits; one byte more is PASTE_TOO_LARGE, and no
 * more than that is read or kept. */
int paste_read(int fd, char **buf, size_t *len, size_t *cap, size_t max, size_t turn);

/* What a source sent, decoded. On PASTE_OK *out is NULL for no text, and the
 * caller frees it.
 *
 * PASTE6. What a source sent becomes UTF-8. A byte that is not part of valid
 * UTF-8 is the Latin-1 character of its value, so nothing pasted is lost.
 *
 * PASTE7. The C1 controls, U+0080 to U+009F, go. U+00A0 stays.
 *
 * PASTE8. max bytes of the decoded text fit; more is PASTE_TOO_LARGE.
 *
 * A byte that was not UTF-8 takes two there, so what paste_read() let pass may
 * still be too large. */
int paste_decode(const char *in, size_t n, size_t max, char **out, size_t *len);

/* Text as it goes to the program, written to out, which takes n + 12 bytes. The
 * count written.
 *
 * PASTE9. On its way to the program, of the controls only tab and CR stay: a
 * line feed becomes CR, CR LF one CR, the others and DEL go. Every other byte
 * stays.
 *
 * PASTE10. With bracketed paste the text goes between ESC [ 200 ~ and
 * ESC [ 201 ~. */
size_t paste_filter(const char *s, size_t n, bool bracketed, char *out);

/* PASTE11. Of what has gone to the pty it is known whether an opening bracket
 * went out and its closing one not, however the writes cut it.
 *
 * seen is 0 to 4 for that much of "\033[20", 5 for "\033[200" and 6 for
 * "\033[201". Pasted text holds no ESC, so nothing else looks alike. */
struct brackets {
	int seen;
	bool open; /* an opening bracket went out, its closing not */
};
void track_brackets(struct brackets *b, const char *s, size_t n);

/* The text types mwt offers and takes, all of them UTF-8, and a type's place
 * among them, MIME_COUNT for none.
 *
 * PASTE12. The text types offered and taken are, best first,
 * text/plain;charset=utf-8, UTF8_STRING, text/plain and TEXT, by their whole
 * names. Any other is none of them.
 *
 * So is STRING, X11's Latin-1: who has it has UTF-8 as well. */
#define MIME_COUNT 4
extern const char *const mimes[MIME_COUNT];
int mime_rank(const char *mime);

#endif
