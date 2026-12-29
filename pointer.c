/* pointer.c - see pointer.h */
#include <linux/input-event-codes.h>
#include <stdlib.h>

#include "pointer_priv.h"

#define LEN(a) (sizeof(a) / sizeof((a)[0]))

struct pointer *pointer_new(const struct pointer_callbacks *cb, const struct pointer_config *cfg)
{
	struct pointer *p = calloc(1, sizeof *p);
	if (!p)
		return NULL;
	p->cb = *cb;
	p->cfg = *cfg;
	return p;
}

void pointer_free(struct pointer *p)
{
	free(p);
}

static void changed(struct pointer *p)
{
	p->cb.changed(p->cb.ud);
}

static void report(struct pointer *p, const char *s, size_t n)
{
	if (n)
		p->cb.report(p->cb.ud, s, n);
}

/* a report of a move or the wheel at the pointer's cell */
static void mouse_report(struct pointer *p, const struct pointer_in *in, int code, bool press)
{
	char buf[40];
	report(p, buf, input_mouse(vt_mode(in->vt), code, in->mods, press, p->col, p->row,
				   buf, sizeof buf));
}

static bool mouse_mode(const struct pointer_in *in)
{
	return input_mouse_mode(vt_mode(in->vt), in->mods);
}

static void to_cell(const struct pointer *p, const struct pointer_in *in, int *col, int *row)
{
	input_cell(p->x, p->y, in->pad, in->cw, in->ch, vt_cols(in->vt), vt_rows(in->vt), col, row);
}

/* ---- a drag past the text ------------------------------------------------ */

static void timer(struct pointer *p, bool on)
{
	if (on == p->scrolls)
		return; /* set: its ticks go on as they were */
	p->scrolls = on;
	p->cb.timer(p->cb.ud, on);
}

/* Which way a drag scrolls now (INPUT33): none once it ended. A leave ends it
 * too (POINTER1). */
static int drag_dir(const struct pointer *p, const struct pointer_in *in)
{
	if (!sel_dragging(in->sel))
		return 0;
	return input_drag_scroll(p->y, in->pad, in->ch, vt_rows(in->vt), in->height);
}

void pointer_tick(struct pointer *p, const struct pointer_in *in) /* POINTER5 */
{
	int dir = drag_dir(p, in), view = vt_view(in->vt);
	if (dir)
		vt_scroll_view(in->vt, dir);
	if (vt_view(in->vt) == view) {
		timer(p, false);
		return;
	}
	sel_drag(in->vt, in->sel, vt_view_abs(in->vt, p->row), p->col);
	changed(p);
}

/* ---- where it is --------------------------------------------------------- */

void pointer_enter(struct pointer *p, const struct pointer_in *in, double x, double y)
{
	p->over = true;
	p->x = x;
	p->y = y;
	to_cell(p, in, &p->col, &p->row);
}

void pointer_leave(struct pointer *p, const struct pointer_in *in) /* POINTER1 */
{
	static const uint32_t evdev[] = {
		BTN_LEFT, BTN_MIDDLE, BTN_RIGHT, BTN_SIDE, BTN_EXTRA, BTN_FORWARD, BTN_BACK,
	};
	for (size_t b = 0; b < LEN(evdev); b++)
		if (p->buttons.held & 1u << b)
			pointer_button(p, in, 0, evdev[b], false);
	p->over = false;
}

void pointer_resized(struct pointer *p, const struct pointer_in *in) /* POINTER2 */
{
	if (p->over)
		to_cell(p, in, &p->col, &p->row);
}

void pointer_motion(struct pointer *p, const struct pointer_in *in, double x, double y) /* POINTER3 */
{
	int col, row;
	p->x = x;
	p->y = y;
	to_cell(p, in, &col, &row);
	bool moved = input_moved(vt_mode(in->vt), col, row, p->col, p->row);
	p->col = col;
	p->row = row;

	if (input_move(&p->buttons, mouse_mode(in))) {
		int code = input_motion(vt_mode(in->vt), p->buttons.held & p->buttons.program, moved);
		if (code >= 0)
			mouse_report(p, in, code, true);
		return;
	}
	if (!sel_dragging(in->sel))
		return;
	if (drag_dir(p, in)) /* the timer scrolls, at its rate, however the pointer moves */
		timer(p, true);
	if (sel_drag(in->vt, in->sel, vt_view_abs(in->vt, row), col))
		changed(p);
}

/* ---- its buttons ---------------------------------------------------------- */

void pointer_button(struct pointer *p, const struct pointer_in *in, uint32_t time,
		    uint32_t evdev, bool press) /* POINTER4 */
{
	int code, b = input_button_bit(evdev, &code);
	if (b < 0)
		return;
	if (input_button(&p->buttons, b, press, mouse_mode(in))) {
		char buf[40];
		report(p, buf, input_button_report(vt_mode(in->vt), code, in->mods, press,
						   p->col, p->row, buf, sizeof buf));
		return;
	}
	int64_t abs = vt_view_abs(in->vt, p->row);
	if (b == 0 && press) {
		bool extends = sel_active(in->sel) && (in->mods & VT_MOD_SHIFT);
		sel_mark(in->vt, in->sel);
		if (extends)
			sel_extend(in->vt, in->sel, abs, p->col);
		else
			sel_press(in->vt, in->sel, time, abs, p->col, p->cfg.double_ms);
		sel_mark(in->vt, in->sel);
		changed(p);
	} else if (b == 0) {
		if (sel_let_go(in->sel))
			p->cb.copy(p->cb.ud);
	} else if (b == 1 && press) {
		p->cb.paste(p->cb.ud);
	}
}

/* ---- the wheel and the touchpad ------------------------------------------- */

void pointer_axis(struct pointer *p, unsigned axis, double v)
{
	input_axis_value(&p->axis, axis, v);
}

void pointer_axis_discrete(struct pointer *p, unsigned axis, int n)
{
	input_axis_discrete(&p->axis, axis, n);
}

void pointer_axis_stop(struct pointer *p, unsigned axis)
{
	input_axis_stop(&p->axis, axis);
}

/* one step, positive down or right: POINTER6, POINTER7 */
static void wheel_step(struct pointer *p, const struct pointer_in *in, bool sideways, bool positive)
{
	switch (input_wheel(vt_mode(in->vt), in->mods, sideways)) {
	case WHEEL_REPORT:
		mouse_report(p, in, input_wheel_code(sideways, positive), true);
		if (sideways)
			mouse_report(p, in, input_wheel_code(sideways, positive), false);
		break;
	case WHEEL_KEYS:
		for (int i = 0; i < p->cfg.wheel_lines; i++) {
			char seq[16];
			size_t n = vt_key(in->vt, positive ? VT_KEY_DOWN : VT_KEY_UP, 0, seq, sizeof seq);
			p->cb.key(p->cb.ud, seq, n);
		}
		break;
	case WHEEL_SCROLL: {
		int n = in->mods & VT_MOD_SHIFT ? vt_rows(in->vt) - 1 : p->cfg.wheel_lines;
		vt_scroll_view(in->vt, positive ? -n : n);
		changed(p);
		break;
	}
	case WHEEL_NONE:
		break;
	}
}

void pointer_frame(struct pointer *p, const struct pointer_in *in)
{
	int steps[2];
	input_axis_frame(&p->axis, p->cfg.touchpad_step, steps);
	for (int a = 0; a < 2; a++)
		for (int i = abs(steps[a]); i > 0; i--)
			wheel_step(p, in, a == 1, steps[a] > 0);
}
