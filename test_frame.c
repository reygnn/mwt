/* test_frame.c - frame.c, when a frame goes out and in which buffer: make check */
#include <stdio.h>

#include "frame.h"

static int failures, checks;

#define CHECK(c) do { checks++; if (!(c)) { failures++; \
	fprintf(stderr, "%s:%d: FAIL: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* FRAME1 */
static void test_frame_buffer(void)
{
	static const struct {
		int last; bool busy0, busy1, sized0, sized1, acked; int want;
	} cases[] = {
		/* the one shown last, let go of */
		{ 0, false, false, true, true, false, 0 },
		{ 1, false, false, true, true, false, 1 },
		{ 1, false, false, false, false, true, 1 },
		/* held: the free one */
		{ 0, true, false, true, true, false, 1 },
		{ 1, false, true, true, true, true, 0 },
		/* none shown yet: the first free one */
		{ -1, false, false, false, false, false, 0 },
		{ -1, true, false, false, false, false, 1 },
		{ -1, true, true, false, false, true, -1 },
		/* both held, a configure answered: the one not shown, of another size */
		{ 0, true, true, true, false, true, 1 },
		{ 1, true, true, false, true, true, 0 },
		/* not where it has the new size already, nor without a configure */
		{ 0, true, true, false, true, true, -1 },
		{ 0, true, true, true, false, false, -1 },
		{ 1, true, true, false, false, false, -1 },
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		bool busy[2] = { cases[i].busy0, cases[i].busy1 };
		bool sized[2] = { cases[i].sized0, cases[i].sized1 };
		CHECK(frame_buffer(cases[i].last, busy, sized, cases[i].acked) == cases[i].want);
	}
}

/* FRAME2: a set, output while it holds, a set again, a reset, a set anew */
static void test_sync_timer(void)
{
	unsigned armed = 0;
	CHECK(sync_timer(false, 0, &armed) == SYNC_OFF);
	CHECK(sync_timer(true, 1, &armed) == SYNC_ARM && armed == 1);
	CHECK(sync_timer(true, 1, &armed) == SYNC_KEEP && armed == 1);
	CHECK(sync_timer(false, 1, &armed) == SYNC_OFF);
	/* reset and set again within one read: its time starts anew */
	CHECK(sync_timer(true, 2, &armed) == SYNC_ARM && armed == 2);
	/* reset by the timer or a resize, then output without a set */
	CHECK(sync_timer(false, 2, &armed) == SYNC_OFF && armed == 2);
	CHECK(sync_timer(true, 3, &armed) == SYNC_ARM && armed == 3);
}

int main(void)
{
	test_frame_buffer();
	test_sync_timer();
	printf("test_frame: %d/%d checks passed\n", checks - failures, checks);
	return failures != 0;
}
