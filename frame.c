/* frame.c - see frame.h */
#include "frame.h"

/* FRAME1 */
int frame_buffer(int last, const bool busy[2], const bool sized[2], bool acked)
{
	if (last >= 0 && !busy[last])
		return last;
	for (int i = 0; i < 2; i++)
		if (!busy[i])
			return i;
	/* the other one made anew: the compositor keeps what it holds */
	if (acked && last >= 0 && !sized[1 - last])
		return 1 - last;
	return -1;
}

enum sync_timer sync_timer(bool set, unsigned n, unsigned *armed) /* FRAME2 */
{
	if (!set)
		return SYNC_OFF;
	if (n == *armed)
		return SYNC_KEEP;
	*armed = n;
	return SYNC_ARM;
}
