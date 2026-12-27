/*
 * Copyright 2026 The c4 authors
 *
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 *
 * NetSurf is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

/* The core's own windows on app windows (gui.c says what the front end
 * is): Global History, Bookmarks (the hotlist), Cookies, and a browser
 * window's Local History. The core draws and handles them (treeviews, and
 * local history's tree of pages); here each is a window of the desktop's
 * with a 32-bit surface drawn by the same plotters as the pages, scroll
 * bars, the mouse and keys as the core's, and Esc to close it. Global
 * History, Bookmarks and Cookies are one each: asked for again, the one
 * there comes to the front. A double click on an entry, or Enter, opens it
 * (the core's treeview does, in a new window); a click on a page of Local
 * History goes there. */

#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <nsutils/time.h>

#include <libnsfb.h>
#include <libnsfb_plot.h>

#include "utils/errors.h"
#include "utils/nsurl.h"
#include "netsurf/core_window.h"
#include "netsurf/plotters.h"
#include "netsurf/mouse.h"
#include "netsurf/keypress.h"
#include "netsurf/browser_window.h"
#include "desktop/global_history.h"
#include "desktop/hotlist.h"
#include "desktop/cookie_manager.h"
#include "desktop/local_history.h"

struct fbtk_bitmap;
#include "framebuffer/framebuffer.h"

#include "c4ix/c4ix.h"

struct cwin {
	struct surf s;
	enum cw_kind kind;
	struct gui_window *gw;          /* Local History's browser window */
	struct local_history_session *lh;
	int sx, sy;                     /* the scroll */
	int cw, ch;                     /* the content's size */
	int sbar[2][3];
	int drag, button, dx, dy;
	uint64_t last_click;
	int clicks;
	struct cwin *next;
};
static struct cwin *cwins;
static const char *titles[] = { "Global History", "Bookmarks", "Cookies", "Local History" };

static struct cwin *cwin_of(int win)
{
	struct cwin *c;
	for (c = cwins; c != NULL; c = c->next)
		if (c->s.win == win)
			return c;
	return NULL;
}

static void sync_bars(struct cwin *c)
{
	int v[2][3], k;
	v[0][0] = c->ch > c->s.h ? c->ch : c->s.h;
	v[0][1] = c->s.h;
	v[0][2] = c->sy;
	v[1][0] = c->cw > c->s.w ? c->cw : 0;
	v[1][1] = c->s.w;
	v[1][2] = c->sx;
	for (k = 0; k < 2; k++) {
		if (memcmp(v[k], c->sbar[k], sizeof(v[k])) == 0)
			continue;
		memcpy(c->sbar[k], v[k], sizeof(v[k]));
		wkapp_scroll(c->s.win, k, v[k][0], v[k][1], v[k][2]);
	}
}

/* the scroll, kept within the content; all of it drawn again */
static void scroll_to(struct cwin *c, int x, int y)
{
	if (x > c->cw - c->s.w) x = c->cw - c->s.w;
	if (y > c->ch - c->s.h) y = c->ch - c->s.h;
	if (x < 0) x = 0;
	if (y < 0) y = 0;
	if (x == c->sx && y == c->sy)
		return;
	c->sx = x;
	c->sy = y;
	surf_queue(&c->s, 0, 0, c->s.w, c->s.h);
	sync_bars(c);
}

/* ---- the core's callbacks ---- */

static nserror cw_invalidate(struct core_window *cw, const struct rect *r)
{
	struct cwin *c = (struct cwin *)cw;
	if (r == NULL)
		surf_queue(&c->s, 0, 0, c->s.w, c->s.h);
	else
		surf_queue(&c->s, r->x0 - c->sx, r->y0 - c->sy, r->x1 - c->sx, r->y1 - c->sy);
	return NSERROR_OK;
}

static nserror cw_update_size(struct core_window *cw, int width, int height)
{
	struct cwin *c = (struct cwin *)cw;
	c->cw = width < 0 ? 0 : width;
	c->ch = height < 0 ? 0 : height;
	scroll_to(c, c->sx, c->sy);
	sync_bars(c);
	return NSERROR_OK;
}

static nserror cw_set_scroll(struct core_window *cw, int x, int y)
{
	scroll_to((struct cwin *)cw, x, y);
	return NSERROR_OK;
}

static nserror cw_get_scroll(const struct core_window *cw, int *x, int *y)
{
	const struct cwin *c = (const struct cwin *)cw;
	*x = c->sx;
	*y = c->sy;
	return NSERROR_OK;
}

static nserror cw_get_window_dimensions(const struct core_window *cw, int *width, int *height)
{
	const struct cwin *c = (const struct cwin *)cw;
	*width = c->s.w;
	*height = c->s.h;
	return NSERROR_OK;
}

static nserror cw_drag_status(struct core_window *cw, core_window_drag_status ds)
{
	return NSERROR_OK;
}

static struct core_window_callback_table cw_table = {
	.invalidate = cw_invalidate,
	.update_size = cw_update_size,
	.set_scroll = cw_set_scroll,
	.get_scroll = cw_get_scroll,
	.get_window_dimensions = cw_get_window_dimensions,
	.drag_status = cw_drag_status,
};

/* ---- opening and closing ---- */

static void cwin_free(struct cwin *c)
{
	struct cwin **p;
	switch (c->kind) {
	case CW_GLOBAL: global_history_fini(); break;
	case CW_HOTLIST: hotlist_manager_fini(); break;
	case CW_COOKIES: cookie_manager_fini(); break;
	case CW_LOCAL: if (c->lh != NULL) local_history_fini(c->lh); break;
	}
	for (p = &cwins; *p != NULL; p = &(*p)->next)
		if (*p == c) {
			*p = c->next;
			break;
		}
	if (c->s.win > 0)
		wkapp_close(c->s.win);
	surf_free(&c->s);
	free(c);
}

void corewin_open(enum cw_kind kind, struct gui_window *gw)
{
	struct cwin *c;
	nserror ret = NSERROR_OK;
	int win, w = 420, h = 360;

	for (c = cwins; c != NULL; c = c->next)
		if (c->kind == kind && (kind != CW_LOCAL || c->gw == gw)) {
			wkapp_raise(c->s.win);
			return;
		}
	if (!c4ix_desktop)
		return;
	if (kind == CW_LOCAL)
		h = 240;
	c = calloc(1, sizeof(*c));
	if (c == NULL)
		return;
	win = wkapp_window(w, h, WF_RESIZABLE, (char *)titles[kind]);
	if (win == 0 || !surf_init(&c->s, win, w, h)) {
		if (win)
			wkapp_close(win);
		free(c);
		return;
	}
	c->kind = kind;
	c->gw = gw;
	c->sbar[0][0] = c->sbar[1][0] = -1;
	c->next = cwins;
	cwins = c;
	switch (kind) {
	case CW_GLOBAL: ret = global_history_init(&cw_table, (struct core_window *)c); break;
	case CW_HOTLIST: ret = hotlist_manager_init(&cw_table, (struct core_window *)c); break;
	case CW_COOKIES: ret = cookie_manager_init(&cw_table, (struct core_window *)c); break;
	case CW_LOCAL: ret = local_history_init(&cw_table, (struct core_window *)c, c4ix_bw(gw), &c->lh); break;
	}
	if (ret != NSERROR_OK) {
		c->kind = CW_LOCAL;   /* nothing of the core's to end */
		c->lh = NULL;
		cwin_free(c);
		return;
	}
	if (kind == CW_LOCAL)
		local_history_get_size(c->lh, &c->cw, &c->ch);
	surf_queue(&c->s, 0, 0, w, h);
	sync_bars(c);
}

void corewin_forget(struct gui_window *gw)
{
	struct cwin *c, *n;
	for (c = cwins; c != NULL; c = n) {
		n = c->next;
		if (c->kind == CW_LOCAL && c->gw == gw)
			cwin_free(c);
	}
}

void corewin_close_all(void)
{
	while (cwins != NULL)
		cwin_free(cwins);
}

/* ---- drawing ---- */

static void paint(struct cwin *c)
{
	struct redraw_context ctx = {
		.interactive = true,
		.background_images = true,
		.plot = &fb_plotters
	};
	struct rect clip;
	nsfb_bbox_t box;

	if (!surf_ready(&c->s))
		return;
	if (c->s.nw != 0 && surf_take_size(&c->s)) {
		scroll_to(c, c->sx, c->sy);
		sync_bars(c);
	}
	if (!c->s.redraw)
		return;
	framebuffer_set_surface(c->s.nsfb);
	box.x0 = c->s.x0; box.y0 = c->s.y0; box.x1 = c->s.x1; box.y1 = c->s.y1;
	nsfb_claim(c->s.nsfb, &box);
	nsfb_plot_set_clip(c->s.nsfb, &box);
	nsfb_plot_rectangle_fill(c->s.nsfb, &box, 0xffffffff);
	clip.x0 = box.x0 + c->sx; clip.y0 = box.y0 + c->sy;
	clip.x1 = box.x1 + c->sx; clip.y1 = box.y1 + c->sy;
	switch (c->kind) {
	case CW_GLOBAL: global_history_redraw(-c->sx, -c->sy, &clip, &ctx); break;
	case CW_HOTLIST: hotlist_redraw(-c->sx, -c->sy, &clip, &ctx); break;
	case CW_COOKIES: cookie_manager_redraw(-c->sx, -c->sy, &clip, &ctx); break;
	case CW_LOCAL: local_history_redraw(c->lh, -c->sx, -c->sy, &clip, &ctx); break;
	}
	nsfb_update(c->s.nsfb, &box);
	surf_present(&c->s, false);
	c->s.redraw = false;
}

bool corewin_paint(void)
{
	struct cwin *c;
	bool more = false;
	for (c = cwins; c != NULL; c = c->next) {
		paint(c);
		if ((c->s.redraw || c->s.nw != 0) && surf_ready(&c->s))
			more = true;
	}
	return more;
}

/* ---- input ---- */

static void mouse_action(struct cwin *c, browser_mouse_state m, int x, int y)
{
	switch (c->kind) {
	case CW_GLOBAL: global_history_mouse_action(m, x, y); break;
	case CW_HOTLIST: hotlist_mouse_action(m, x, y); break;
	case CW_COOKIES: cookie_manager_mouse_action(m, x, y); break;
	case CW_LOCAL: local_history_mouse_action(c->lh, m, x, y); break;
	}
}

static bool keypress(struct cwin *c, uint32_t k)
{
	switch (c->kind) {
	case CW_GLOBAL: return global_history_keypress(k);
	case CW_HOTLIST: return hotlist_keypress(k);
	case CW_COOKIES: return cookie_manager_keypress(k);
	case CW_LOCAL: return local_history_keypress(c->lh, k);
	}
	return false;
}

static void mouse(struct cwin *c, int kind, int x, int y, int b, int mods)
{
	int px = x + c->sx, py = y + c->sy;
	browser_mouse_state m = 0;
	uint64_t now;

	if (mods & M_SHIFT) m |= BROWSER_MOUSE_MOD_1;
	if (mods & M_CTRL) m |= BROWSER_MOUSE_MOD_2;
	if (mods & M_ALT) m |= BROWSER_MOUSE_MOD_3;
	if (kind == WK_MDOWN) {
		mouse_action(c, m | (b == 0 ? BROWSER_MOUSE_PRESS_1 : BROWSER_MOUSE_PRESS_2), px, py);
		c->drag = 1;
		c->button = b == 0 ? 1 : 2;
		c->dx = px;
		c->dy = py;
	} else if (kind == WK_MUP) {
		if (c->drag == 0)
			return;
		if (c->drag == 2) {
			c->drag = 0;
			mouse_action(c, 0, px, py);
			return;
		}
		c->drag = 0;
		m |= c->button == 1 ? BROWSER_MOUSE_CLICK_1 : BROWSER_MOUSE_CLICK_2;
		nsu_getmonotonic_ms(&now);
		if (now < c->last_click + 500 && c->clicks < 3)
			c->clicks++;
		else
			c->clicks = 1;
		c->last_click = now;
		if (c->clicks == 2)
			m |= BROWSER_MOUSE_DOUBLE_CLICK;
		mouse_action(c, m, px, py);
	} else if (kind == WK_MMOVE) {
		if (c->drag == 1 && (abs(px - c->dx) > 5 || abs(py - c->dy) > 5)) {
			mouse_action(c, c->button == 1 ? BROWSER_MOUSE_DRAG_1 : BROWSER_MOUSE_DRAG_2, c->dx, c->dy);
			c->drag = 2;
		}
		if (c->drag == 2)
			m |= BROWSER_MOUSE_DRAG_ON | (c->button == 1 ? BROWSER_MOUSE_HOLDING_1 : BROWSER_MOUSE_HOLDING_2);
		mouse_action(c, m, px, py);
	}
}

bool corewin_event(int kind, int *ev, const char *text)
{
	struct cwin *c = cwin_of(ev[0]);
	int k;
	if (c == NULL)
		return false;
	switch (kind) {
	case WE_SIZE:
		surf_size_event(&c->s, ev[1], ev[2]);
		break;
	case WE_READ:
		c->s.waiting = false;
		break;
	case WE_MOUSE:
		mouse(c, ev[1], ev[2], ev[3], ev[4], ev[6]);
		break;
	case WE_WHEEL:
		scroll_to(c, c->sx, c->sy + ev[3] * 40);
		break;
	case WE_SCROLL:
		if (ev[1] == 0)
			scroll_to(c, c->sx, ev[2]);
		else
			scroll_to(c, ev[2], c->sy);
		break;
	case WE_KEY:
		if (!ev[1])
			break;
		if (ev[2] == K_ESC) {
			cwin_free(c);
			break;
		}
		k = c4ix_nskey(ev[2], ev[3], ev[4]);
		if (k >= 0 && !keypress(c, (uint32_t)k)) {
			if (k == NS_KEY_DOWN) scroll_to(c, c->sx, c->sy + 40);
			else if (k == NS_KEY_UP) scroll_to(c, c->sx, c->sy - 40);
			else if (k == NS_KEY_PAGE_DOWN) scroll_to(c, c->sx, c->sy + c->s.h - 40);
			else if (k == NS_KEY_PAGE_UP) scroll_to(c, c->sx, c->sy - c->s.h + 40);
		}
		break;
	case WE_CLOSE:
		cwin_free(c);
		break;
	case WE_GONE:
		c->s.win = -c->s.win;
		cwin_free(c);
		break;
	default:
		break;
	}
	return true;
}
