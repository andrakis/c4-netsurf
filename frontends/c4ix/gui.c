/*
 * Copyright 2026 The c4 authors
 * Parts from the framebuffer front end, copyright 2008, 2014 Vincent Sanders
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

/* NetSurf on the C4IX desktop (c4/README.md; c4's plan-native-windows,
 * docs/c4ix-desktop.md "Application windows").
 *
 * Each browser window is an app window of its own (src/c4ix/include/
 * wkapp.h in c4): the desktop draws its menu bar, its toolbar (Back,
 * Forward, Reload or Stop, Home, the address field and the throbber), its
 * status line and its scroll bars, and the page is a 32-bit surface of
 * NetSurf's memory, which the desktop borrows once and draws from where it
 * lies. The page is drawn there by the framebuffer front end's plotters
 * (framebuffer.c, on a libnsfb RAM surface whose buffer is that memory),
 * with its bitmaps, its internal font, its scheduler, fetch table and
 * resource paths; not fbtk.
 *
 * What NetSurf asks to have redrawn is gathered, drawn at the next turn
 * of the loop, and presented as that rectangle alone; then nothing is
 * drawn into the surface until the desktop says it has read it (WE_READ).
 * Scrolling moves the rows that stay and draws the strip that is new. The
 * loop sleeps in poll() on the desktop's pipe alone until the desktop says
 * something or the scheduler has a job due (the core polls its fetches,
 * curl's too, every 10 ms while there are any): an idle NetSurf does not
 * wake. (Not wkapp_wait(): it wakes for any pipe the program reads, and a
 * background job's stdin may be one at its end.)
 *
 * -s FILE draws the page with no desktop, into a surface of -w x -h, and
 * writes it once the page has loaded as a binary PPM, then quits: what
 * c4's test-netsurf compares with the gcc build of this same file (which
 * has only that mode: NS_C4IX_DESKTOP is C4IX's build alone).
 */

#include <stdint.h>
#include <limits.h>
#include <getopt.h>
#include <string.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <sys/select.h>
#include <poll.h>
#include <nsutils/time.h>

#include <libnsfb.h>
#include <libnsfb_plot.h>
#include <libnsfb_event.h>

#include "utils/utils.h"
#include "utils/nsoption.h"
#include "utils/filepath.h"
#include "utils/log.h"
#include "utils/messages.h"
#include "utils/nsurl.h"
#include "netsurf/browser_window.h"
#include "netsurf/keypress.h"
#include "netsurf/mouse.h"
#include "netsurf/plotters.h"
#include "netsurf/window.h"
#include "netsurf/misc.h"
#include "netsurf/clipboard.h"
#include "netsurf/netsurf.h"
#include "netsurf/cookie_db.h"
#include "netsurf/url_db.h"
#include "desktop/browser_history.h"
#include "desktop/searchweb.h"

struct fbtk_bitmap;
#include "framebuffer/framebuffer.h"
#include "framebuffer/schedule.h"
#include "framebuffer/findfile.h"
#include "framebuffer/font.h"
#include "framebuffer/fetch.h"
#include "framebuffer/bitmap.h"

/* the desktop's records; for the gcc build, their names alone */
#ifndef NS_C4IX_DESKTOP
#define C4IX_SHARED 1
#endif
#include "wkapp.h"

#ifndef NS_C4IX_DESKTOP
int wkapp_open() { return 0; }
int wkapp_window(int w, int h, int flags, char *title) { return 0; }
void wkapp_close(int win) { }
void wkapp_title(int win, char *title) { }
void wkapp_events(int mask) { }
void wkapp_surface(int win, int sid, char *pixels, int w, int h, int pitch, int fmt, int *pal) { }
void wkapp_present(int win, int sid, int how, int n, int *rects) { }
void wkapp_menu(int win, int menu, char *title) { }
void wkapp_item(int win, int menu, int flags, char *label) { }
void wkapp_itemset(int win, int menu, int item, int flags) { }
void wkapp_popup(int win, int x, int y, char *items) { }
void wkapp_pointer(int win, int shape) { }
void wkapp_copy(char *text, int n) { }
void wkapp_paste(int win) { }
void wkapp_widget(int win, int id, int kind, int row, int flags, int value, int weight, char *text) { }
void wkapp_scroll(int win, int which, int total, int visible, int pos) { }
void wkapp_dialog(int win, int id, int kind, int flags, char *text) { }
void wkapp_flush() { }
int wkapp_poll(int *ev, char *text, int max) { return -1; }
int wkapp_fd() { return -1; }
void wkapp_screen(int *w, int *h) { *w = *h = 0; }
#endif

/* the desktop's key codes (the browser's keyCodes) and modifiers, and its
 * pointer shapes (winkit.h, gui.h in c4) */
enum { K_BACK = 8, K_TAB = 9, K_ENTER = 13, K_ESC = 27, K_PGUP = 33, K_PGDN = 34,
       K_END = 35, K_HOME = 36, K_LEFT = 37, K_UP = 38, K_RIGHT = 39, K_DOWN = 40,
       K_DEL = 46, K_0 = 48, K_F5 = 116, K_PLUS = 107, K_MINUS = 109,
       K_EQUALS = 187, K_DASH = 189,
       M_SHIFT = 1, M_CTRL = 2, M_ALT = 4 };
enum { P_ARROW = 0, P_TEXT = 1, P_HAND = 3, P_MOVE = 4, P_WAIT = 5, P_CROSS = 6 };

/* the toolbar's and status line's widgets */
enum { W_BACK = 1, W_FORWARD = 2, W_RELOAD = 3, W_HOME = 4, W_URL = 10, W_THROB = 11,
       W_STATUS = 13 };
/* dialogs */
enum { D_OPEN = 1, D_YES = 1 };   /* D_YES: an answer's OK (winkit's WK_YES) */
/* the surface each window has */
enum { SID = 1 };

/* what the menus, the pop-up menu and the keys do */
enum cmd {
	C_NONE, C_NEWWIN, C_OPENFILE, C_OPENLOC, C_CLOSE, C_QUIT,
	C_CUT, C_COPY, C_PASTE, C_SELALL,
	C_RELOAD, C_STOP, C_ZIN, C_ZOUT, C_ZNORM,
	C_BACK, C_FORWARD, C_HOME,
	C_ABOUT, C_LICENCE, C_WELCOME,
	C_LINKWIN, C_LINKCOPY
};

/* the menu bar: its menus, and each one's items (separators counted) */
static const char *menu_titles[] = { "File", "Edit", "View", "Navigate", "Help" };
#define N_MENUS 5
static const struct mitem { int menu; const char *label; enum cmd cmd; } menu_items[] = {
	{ 0, "New Window\tCtrl+N", C_NEWWIN },
	{ 0, "Open File...\tCtrl+O", C_OPENFILE },
	{ 0, "Open Location\tCtrl+L", C_OPENLOC },
	{ 0, "-", C_NONE },
	{ 0, "Close Window\tCtrl+W", C_CLOSE },
	{ 0, "Quit\tCtrl+Q", C_QUIT },
	{ 1, "Cut\tCtrl+X", C_CUT },
	{ 1, "Copy\tCtrl+C", C_COPY },
	{ 1, "Paste\tCtrl+V", C_PASTE },
	{ 1, "-", C_NONE },
	{ 1, "Select All\tCtrl+A", C_SELALL },
	{ 2, "Reload\tF5", C_RELOAD },
	{ 2, "Stop\tEsc", C_STOP },
	{ 2, "-", C_NONE },
	{ 2, "Zoom In\tCtrl++", C_ZIN },
	{ 2, "Zoom Out\tCtrl+-", C_ZOUT },
	{ 2, "Normal Size\tCtrl+0", C_ZNORM },
	{ 3, "Back\tAlt+Left", C_BACK },
	{ 3, "Forward\tAlt+Right", C_FORWARD },
	{ 3, "Home\tAlt+Home", C_HOME },
	{ 4, "About NetSurf", C_ABOUT },
	{ 4, "Licence", C_LICENCE },
	{ 4, "Welcome", C_WELCOME },
};
#define N_ITEMS ((int)(sizeof(menu_items) / sizeof(menu_items[0])))
/* the items whose greying follows the page: Navigate's Back and Forward,
 * View's Reload and Stop */
enum { MI_NAV = 3, MI_BACK = 0, MI_FORWARD = 1, MI_VIEW = 2, MI_RELOAD = 0, MI_STOP = 1 };
#define POP_MAX 8

struct gui_window {
	struct browser_window *bw;
	struct gui_window *next, *prev;
	int win;                /* the desktop's window (0: -s, none) */
	nsfb_t *nsfb;           /* the page's surface */
	int w, h;               /* its size: the pane's */
	int nw, nh;             /* a size the desktop gave, not taken yet */
	bool sized;             /* the desktop has said its size */
	int sx, sy;             /* the scroll, as drawn */
	int panx, pany;         /* the scroll yet to come */
	bool redraw;            /* box needs drawing */
	int x0, y0, x1, y1;     /* in the surface */
	bool waiting;           /* presented, not read yet */
	bool caret;
	int cx, cy, ch;         /* the caret, in the page */
	int pointer;
	bool throbbing;
	int back, forward;      /* as the toolbar shows them (-1 not yet) */
	int sbar[2][3];         /* the scroll bars as sent: total, visible, position */
	char *status;
	nsurl *link;            /* the pop-up menu's link */
	enum cmd pop[POP_MAX];
	int drag, button, dx, dy;   /* a press, perhaps becoming a drag */
	uint64_t last_click;
	int clicks;
};

static struct gui_window *window_list;
static bool quitting;
static bool desktop;            /* windows are the desktop's */
static const char *shot_file;   /* -s */
static bool shot_ready;
static int fewidth, feheight, febpp;
static bool fesized;            /* -w, -h or the Choices gave the size */
static const char *feurl;
static char evtext[WKAPP_REC_MAX];

/* the clipboard: what was last copied, or pasted from the desktop's */
static char *clip;
static size_t clip_len;

static void die(const char *error)
{
	fprintf(stderr, "%s\n", error);
	exit(1);
}

static const char *home_url(void)
{
	const char *u = nsoption_charp(homepage_url);
	return (u != NULL && u[0] != '\0') ? u : NETSURF_HOMEPAGE;
}

static void sleep_ms(int ms)
{
	struct timeval tv;
	tv.tv_sec = ms / 1000;
	tv.tv_usec = (ms % 1000) * 1000;
	select(0, NULL, NULL, NULL, &tv);
}

static struct gui_window *window_of(int win)
{
	struct gui_window *gw;
	for (gw = window_list; gw != NULL; gw = gw->next)
		if (gw->win == win)
			return gw;
	return NULL;
}

/* ---- drawing ---- */

/* a box of the surface to draw again */
static void queue_redraw(struct gui_window *gw, int x0, int y0, int x1, int y1)
{
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > gw->w) x1 = gw->w;
	if (y1 > gw->h) y1 = gw->h;
	if (x0 >= x1 || y0 >= y1)
		return;
	if (!gw->redraw) {
		gw->x0 = x0; gw->y0 = y0; gw->x1 = x1; gw->y1 = y1;
		gw->redraw = true;
		return;
	}
	if (x0 < gw->x0) gw->x0 = x0;
	if (y0 < gw->y0) gw->y0 = y0;
	if (x1 > gw->x1) gw->x1 = x1;
	if (y1 > gw->y1) gw->y1 = y1;
}

static void extents(struct gui_window *gw, int *cw, int *ch)
{
	if (browser_window_get_extents(gw->bw, true, cw, ch) != NSERROR_OK) {
		*cw = 0;
		*ch = 0;
	}
}

/* the scroll to come: to (x, y) in the page, kept within it */
static void scroll_to(struct gui_window *gw, int x, int y)
{
	int cw, ch;
	extents(gw, &cw, &ch);
	if (x > cw - gw->w) x = cw - gw->w;
	if (y > ch - gw->h) y = ch - gw->h;
	if (x < 0) x = 0;
	if (y < 0) y = 0;
	gw->panx = x - gw->sx;
	gw->pany = y - gw->sy;
}

static void scroll_by(struct gui_window *gw, int dx, int dy)
{
	scroll_to(gw, gw->sx + gw->panx + dx, gw->sy + gw->pany + dy);
}

/* the scroll bars, as the page and its scroll are: down the side always,
 * across only when the page is wider than the window */
static void sync_bars(struct gui_window *gw)
{
	int cw, ch, v[2][3], k;
	if (gw->win == 0)
		return;
	extents(gw, &cw, &ch);
	v[0][0] = ch > gw->h ? ch : gw->h;
	v[0][1] = gw->h;
	v[0][2] = gw->sy + gw->pany;
	v[1][0] = cw > gw->w ? cw : 0;
	v[1][1] = gw->w;
	v[1][2] = gw->sx + gw->panx;
	for (k = 0; k < 2; k++) {
		if (memcmp(v[k], gw->sbar[k], sizeof(v[k])) == 0)
			continue;
		memcpy(gw->sbar[k], v[k], sizeof(v[k]));
		wkapp_scroll(gw->win, k, v[k][0], v[k][1], v[k][2]);
	}
}

/* move what stays of the page, and draw the strip that is new
 * (fb_pan's way) */
static void pan(struct gui_window *gw)
{
	int w = gw->w, h = gw->h;
	int px = gw->panx, py = gw->pany;
	nsfb_bbox_t src, dst;

	gw->panx = 0;
	gw->pany = 0;
	if (py >= h || py <= -h || px >= w || px <= -w) {
		gw->sx += px;
		gw->sy += py;
		queue_redraw(gw, 0, 0, w, h);
		return;
	}
	/* what was to be drawn has moved with the rows */
	if (gw->redraw) {
		gw->x0 -= px; gw->x1 -= px; gw->y0 -= py; gw->y1 -= py;
		gw->redraw = false;
		queue_redraw(gw, gw->x0, gw->y0, gw->x1, gw->y1);
	}
	if (py < 0) {
		src.x0 = 0; src.y0 = 0; src.x1 = w; src.y1 = h + py;
		dst.x0 = 0; dst.y0 = -py; dst.x1 = w; dst.y1 = h;
		nsfb_plot_copy(gw->nsfb, &src, gw->nsfb, &dst);
		queue_redraw(gw, 0, 0, w, -py);
	} else if (py > 0) {
		src.x0 = 0; src.y0 = py; src.x1 = w; src.y1 = h;
		dst.x0 = 0; dst.y0 = 0; dst.x1 = w; dst.y1 = h - py;
		nsfb_plot_copy(gw->nsfb, &src, gw->nsfb, &dst);
		queue_redraw(gw, 0, h - py, w, h);
	}
	gw->sy += py;
	if (px < 0) {
		src.x0 = 0; src.y0 = 0; src.x1 = w + px; src.y1 = h;
		dst.x0 = -px; dst.y0 = 0; dst.x1 = w; dst.y1 = h;
		nsfb_plot_copy(gw->nsfb, &src, gw->nsfb, &dst);
		queue_redraw(gw, 0, 0, -px, h);
	} else if (px > 0) {
		src.x0 = px; src.y0 = 0; src.x1 = w; src.y1 = h;
		dst.x0 = 0; dst.y0 = 0; dst.x1 = w - px; dst.y1 = h;
		nsfb_plot_copy(gw->nsfb, &src, gw->nsfb, &dst);
		queue_redraw(gw, w - px, 0, w, h);
	}
	gw->sx += px;
}

/* the surface lent to the desktop again: its memory has moved */
static void lend(struct gui_window *gw)
{
	uint8_t *ptr;
	int linelen;
	if (gw->win == 0)
		return;
	nsfb_get_buffer(gw->nsfb, &ptr, &linelen);
	wkapp_surface(gw->win, SID, (char *)ptr, gw->w, gw->h, linelen, 32, NULL);
}

/* the size the desktop gave, taken */
static void take_size(struct gui_window *gw)
{
	int nw = gw->nw, nh = gw->nh;
	gw->nw = 0;
	if (nw < 1 || nh < 1 || (nw == gw->w && nh == gw->h))
		return;
	if (framebuffer_resize(gw->nsfb, nw, nh, 32) == false)
		return;
	gw->w = nw;
	gw->h = nh;
	lend(gw);
	gw->redraw = false;
	queue_redraw(gw, 0, 0, nw, nh);
	scroll_by(gw, 0, 0);
	browser_window_schedule_reformat(gw->bw);
}

/* draw what is to be drawn, and present it */
static void paint(struct gui_window *gw)
{
	struct redraw_context ctx = {
		.interactive = true,
		.background_images = true,
		.plot = &fb_plotters
	};
	struct rect clip;
	nsfb_bbox_t box;
	int r[4];
	bool all = false;

	if (gw->win != 0 && (!gw->sized || gw->waiting))
		return;
	if (gw->nw != 0)
		take_size(gw);
	framebuffer_set_surface(gw->nsfb);
	if (gw->panx != 0 || gw->pany != 0) {
		pan(gw);
		all = true;
		sync_bars(gw);
	}
	if (!gw->redraw)
		return;
	box.x0 = gw->x0; box.y0 = gw->y0; box.x1 = gw->x1; box.y1 = gw->y1;
	nsfb_claim(gw->nsfb, &box);
	clip.x0 = box.x0; clip.y0 = box.y0; clip.x1 = box.x1; clip.y1 = box.y1;
	browser_window_redraw(gw->bw, -gw->sx, -gw->sy, &clip, &ctx);
	if (gw->caret) {
		nsfb_bbox_t line;
		nsfb_plot_pen_t pen;
		nsfb_plot_set_clip(gw->nsfb, &box);
		line.x0 = line.x1 = gw->cx - gw->sx;
		line.y0 = gw->cy - gw->sy;
		line.y1 = line.y0 + gw->ch;
		pen.stroke_type = NFSB_PLOT_OPTYPE_SOLID;
		pen.stroke_width = 1;
		pen.stroke_colour = 0xFF0000FF;
		nsfb_plot_line(gw->nsfb, &line, &pen);
	}
	nsfb_update(gw->nsfb, &box);
	gw->redraw = false;
	if (gw->win == 0)
		return;
	if (all) {
		r[0] = 0; r[1] = 0; r[2] = gw->w; r[3] = gw->h;
	} else {
		r[0] = box.x0; r[1] = box.y0; r[2] = box.x1 - box.x0; r[3] = box.y1 - box.y0;
	}
	wkapp_present(gw->win, SID, WP_ASIS, 1, r);
	gw->waiting = true;
}

static bool pending(struct gui_window *gw)
{
	return gw->redraw || gw->panx != 0 || gw->pany != 0 || gw->nw != 0;
}

/* the page as a binary PPM (-s) */
static void write_shot(struct gui_window *gw, const char *path)
{
	uint8_t *ptr;
	int linelen, x, y;
	uint32_t v;
	FILE *f;

	nsfb_get_buffer(gw->nsfb, &ptr, &linelen);
	f = fopen(path, "wb");
	if (f == NULL) {
		fprintf(stderr, "can't write %s\n", path);
		return;
	}
	fprintf(f, "P6\n%d %d\n255\n", gw->w, gw->h);
	for (y = 0; y < gw->h; y++) {
		for (x = 0; x < gw->w; x++) {
			uint8_t rgb[3];
			v = ((uint32_t *)(ptr + y * linelen))[x];
			rgb[0] = (v >> 16) & 0xff; rgb[1] = (v >> 8) & 0xff; rgb[2] = v & 0xff;
			fwrite(rgb, 1, 3, f);
		}
	}
	fclose(f);
	fprintf(stderr, "netsurf: %dx%d shot written to %s\n", gw->w, gw->h, path);
}

/* ---- the toolbar, menus and status ---- */

static void set_status_text(struct gui_window *gw, const char *text)
{
	if (gw->win == 0 || text == NULL)
		return;
	if (gw->status != NULL && strcmp(gw->status, text) == 0)
		return;
	free(gw->status);
	gw->status = strdup(text);
	wkapp_widget(gw->win, W_STATUS, WW_STATUS, 2, 0, 0, 1, (char *)text);
}

/* Back, Forward and Reload or Stop, greyed or not as the page is */
static void sync_buttons(struct gui_window *gw)
{
	int b, f;
	if (gw->win == 0)
		return;
	b = browser_window_back_available(gw->bw);
	f = browser_window_forward_available(gw->bw);
	if (b != gw->back) {
		gw->back = b;
		wkapp_widget(gw->win, W_BACK, WW_BUTTON, 0, b ? 0 : WWF_GREY, WIC_BACK, 0, "Back");
		wkapp_itemset(gw->win, MI_NAV, MI_BACK, b ? 0 : WI_GREY);
	}
	if (f != gw->forward) {
		gw->forward = f;
		wkapp_widget(gw->win, W_FORWARD, WW_BUTTON, 0, f ? 0 : WWF_GREY, WIC_FORWARD, 0, "Forward");
		wkapp_itemset(gw->win, MI_NAV, MI_FORWARD, f ? 0 : WI_GREY);
	}
}

static void sync_throbber(struct gui_window *gw)
{
	if (gw->win == 0)
		return;
	wkapp_widget(gw->win, W_RELOAD, WW_BUTTON, 0, 0,
		     gw->throbbing ? WIC_STOP : WIC_RELOAD, 0, gw->throbbing ? "Stop" : "Reload");
	wkapp_widget(gw->win, W_THROB, WW_THROBBER, 0, 0, gw->throbbing ? 1 : 0, 0, "");
	wkapp_itemset(gw->win, MI_VIEW, MI_STOP, gw->throbbing ? 0 : WI_GREY);
}

static void open_chrome(struct gui_window *gw)
{
	int m, k, item[N_MENUS];
	for (m = 0; m < N_MENUS; m++) {
		wkapp_menu(gw->win, m, (char *)menu_titles[m]);
		item[m] = 0;
	}
	for (k = 0; k < N_ITEMS; k++) {
		m = menu_items[k].menu;
		wkapp_item(gw->win, m, 0, (char *)menu_items[k].label);
		item[m]++;
	}
	gw->back = gw->forward = -1;
	sync_buttons(gw);
	wkapp_widget(gw->win, W_HOME, WW_BUTTON, 0, 0, WIC_HOME, 0, "Home");
	wkapp_widget(gw->win, W_URL, WW_FIELD, 0, 0, 0, 1, "");
	sync_throbber(gw);
	set_status_text(gw, "");
	gw->sbar[0][0] = gw->sbar[1][0] = -1;
	sync_bars(gw);
}

/* ---- commands ---- */

static nserror new_window(const char *u)
{
	struct browser_window *bw;
	nsurl *url;
	nserror ret = nsurl_create(u, &url);
	if (ret != NSERROR_OK)
		return ret;
	ret = browser_window_create(BW_CREATE_HISTORY, url, NULL, NULL, &bw);
	nsurl_unref(url);
	return ret;
}

static void go(struct gui_window *gw, const char *text)
{
	nsurl *url;
	nserror ret = search_web_omni(text, SEARCH_WEB_OMNI_NONE, &url);
	if (ret != NSERROR_OK)
		ret = nsurl_create(text, &url);
	if (ret != NSERROR_OK) {
		set_status_text(gw, messages_get_errorcode(ret));
		return;
	}
	browser_window_navigate(gw->bw, url, NULL, BW_NAVIGATE_HISTORY, NULL, NULL, NULL);
	nsurl_unref(url);
}

static void command(struct gui_window *gw, enum cmd c)
{
	char *t;
	switch (c) {
	case C_NEWWIN: new_window(home_url()); break;
	case C_OPENFILE:
		t = getenv("HOME");
		if (t == NULL || t[0] == '\0') t = "/";
		{
			char buf[600];
			snprintf(buf, sizeof(buf), "Pages (*.html)|*.html|All (*)|*\n%s/", t);
			wkapp_dialog(gw->win, D_OPEN, WD_FILE, 0, buf);
			wkapp_flush();
		}
		break;
	case C_OPENLOC:
		/* the field empty, given the keys, for a location typed; Esc
		 * puts the page's back (widget()) */
		wkapp_widget(gw->win, W_URL, WW_FIELD, 0, WWF_KEYS, 0, 1, "");
		break;
	case C_CLOSE: browser_window_destroy(gw->bw); break;
	case C_QUIT: quitting = true; break;
	case C_CUT: browser_window_key_press(gw->bw, NS_KEY_CUT_SELECTION); break;
	case C_COPY: browser_window_key_press(gw->bw, NS_KEY_COPY_SELECTION); break;
	case C_PASTE: wkapp_paste(gw->win); break;
	case C_SELALL: browser_window_key_press(gw->bw, NS_KEY_SELECT_ALL); break;
	case C_RELOAD: browser_window_reload(gw->bw, true); break;
	case C_STOP: browser_window_stop(gw->bw); break;
	case C_ZIN: browser_window_set_scale(gw->bw, 0.1, false); break;
	case C_ZOUT: browser_window_set_scale(gw->bw, -0.1, false); break;
	case C_ZNORM: browser_window_set_scale(gw->bw, 1.0, true); break;
	case C_BACK:
		if (browser_window_back_available(gw->bw))
			browser_window_history_back(gw->bw, false);
		break;
	case C_FORWARD:
		if (browser_window_forward_available(gw->bw))
			browser_window_history_forward(gw->bw, false);
		break;
	case C_HOME: go(gw, home_url()); break;
	case C_ABOUT: go(gw, "about:credits"); break;
	case C_LICENCE: go(gw, "about:licence"); break;
	case C_WELCOME: go(gw, "about:welcome"); break;
	case C_LINKWIN:
		if (gw->link != NULL)
			new_window(nsurl_access(gw->link));
		break;
	case C_LINKCOPY:
		if (gw->link != NULL)
			wkapp_copy((char *)nsurl_access(gw->link), (int)nsurl_length(gw->link));
		break;
	default: break;
	}
}

static void menu_picked(struct gui_window *gw, int menu, int item)
{
	int k, n = 0;
	if (menu == 200) {   /* the pop-up menu (winkit's WK_POPUP) */
		if (item >= 0 && item < POP_MAX)
			command(gw, gw->pop[item]);
		return;
	}
	for (k = 0; k < N_ITEMS; k++) {
		if (menu_items[k].menu != menu)
			continue;
		if (n++ == item) {
			command(gw, menu_items[k].cmd);
			return;
		}
	}
}

/* the right button's menu: the link's, and the page's */
static void popup(struct gui_window *gw, int x, int y)
{
	struct browser_window_features f;
	char items[256];
	int n = 0;

	memset(&f, 0, sizeof(f));
	browser_window_get_features(gw->bw, x + gw->sx, y + gw->sy, &f);
	if (gw->link != NULL) {
		nsurl_unref(gw->link);
		gw->link = NULL;
	}
	items[0] = '\0';
#define POP(label, c) do { strcat(items, label "\n"); gw->pop[n++] = (c); } while (0)
	if (f.link != NULL) {
		gw->link = nsurl_ref(f.link);
		POP("Open Link in New Window", C_LINKWIN);
		POP("Copy Link", C_LINKCOPY);
		POP("-", C_NONE);
	}
	POP("Back", C_BACK);
	POP("Forward", C_FORWARD);
	POP("Reload", C_RELOAD);
	POP("-", C_NONE);
	POP("Copy", C_COPY);
#undef POP
	items[strlen(items) - 1] = '\0';
	wkapp_popup(gw->win, x, y, items);
}

/* ---- input ---- */

static browser_mouse_state mods_of(int mods)
{
	browser_mouse_state m = 0;
	if (mods & M_SHIFT) m |= BROWSER_MOUSE_MOD_1;
	if (mods & M_CTRL) m |= BROWSER_MOUSE_MOD_2;
	if (mods & M_ALT) m |= BROWSER_MOUSE_MOD_3;
	return m;
}

static void mouse(struct gui_window *gw, int kind, int x, int y, int b, int mods)
{
	int px = x + gw->sx, py = y + gw->sy;
	browser_mouse_state m = mods_of(mods);
	uint64_t now;

	if (kind == WK_MDOWN) {
		if (b == 2) {
			popup(gw, x, y);
			return;
		}
		if (b == 1) {
			struct browser_window_features f;
			memset(&f, 0, sizeof(f));
			browser_window_get_features(gw->bw, px, py, &f);
			if (f.link != NULL) {
				new_window(nsurl_access(f.link));
				return;
			}
		}
		browser_window_mouse_click(gw->bw, m | (b == 0 ? BROWSER_MOUSE_PRESS_1 : BROWSER_MOUSE_PRESS_2), px, py);
		gw->drag = 1;
		gw->button = b == 0 ? 1 : 2;
		gw->dx = px;
		gw->dy = py;
	} else if (kind == WK_MUP) {
		if (gw->drag == 0)
			return;
		if (gw->drag == 2) {
			gw->drag = 0;
			browser_window_mouse_track(gw->bw, 0, px, py);
			return;
		}
		gw->drag = 0;
		m |= gw->button == 1 ? BROWSER_MOUSE_CLICK_1 : BROWSER_MOUSE_CLICK_2;
		/* a second or third click within half a second */
		nsu_getmonotonic_ms(&now);
		if (now < gw->last_click + 500 && gw->clicks < 3)
			gw->clicks++;
		else
			gw->clicks = 1;
		gw->last_click = now;
		if (gw->clicks == 2)
			m |= BROWSER_MOUSE_DOUBLE_CLICK;
		else if (gw->clicks == 3)
			m |= BROWSER_MOUSE_TRIPLE_CLICK;
		browser_window_mouse_click(gw->bw, m, px, py);
	} else if (kind == WK_MMOVE) {
		if (gw->drag == 1 && (abs(px - gw->dx) > 5 || abs(py - gw->dy) > 5)) {
			browser_window_mouse_click(gw->bw, gw->button == 1 ? BROWSER_MOUSE_DRAG_1 : BROWSER_MOUSE_DRAG_2,
						   gw->dx, gw->dy);
			gw->drag = 2;
		}
		if (gw->drag == 2)
			m |= BROWSER_MOUSE_DRAG_ON | (gw->button == 1 ? BROWSER_MOUSE_HOLDING_1 : BROWSER_MOUSE_HOLDING_2);
		browser_window_mouse_track(gw->bw, m, px, py);
	}
}

/* a key: the window's shortcuts first, then the page's keys; the
 * page's moving keys scroll the window when the page has no use for
 * them */
static void key(struct gui_window *gw, int code, int ch, int mods)
{
	bool ctrl = (mods & M_CTRL) != 0, shift = (mods & M_SHIFT) != 0, alt = (mods & M_ALT) != 0;
	int k = -1, step = 40;

	if (ctrl && !alt) {
		switch (code) {
		case 'N': command(gw, C_NEWWIN); return;
		case 'O': command(gw, C_OPENFILE); return;
		case 'L': command(gw, C_OPENLOC); return;
		case 'W': command(gw, C_CLOSE); return;
		case 'Q': command(gw, C_QUIT); return;
		case 'X': command(gw, C_CUT); return;
		case 'C': command(gw, C_COPY); return;
		case 'V': command(gw, C_PASTE); return;
		case 'A': command(gw, C_SELALL); return;
		case 'R': command(gw, C_RELOAD); return;
		case 'Z': browser_window_key_press(gw->bw, shift ? NS_KEY_REDO : NS_KEY_UNDO); return;
		case 'Y': browser_window_key_press(gw->bw, NS_KEY_REDO); return;
		case K_EQUALS: case K_PLUS: command(gw, C_ZIN); return;
		case K_DASH: case K_MINUS: command(gw, C_ZOUT); return;
		case K_0: command(gw, C_ZNORM); return;
		default: break;
		}
	}
	if (alt && !ctrl) {
		switch (code) {
		case K_LEFT: command(gw, C_BACK); return;
		case K_RIGHT: command(gw, C_FORWARD); return;
		case K_HOME: command(gw, C_HOME); return;
		default: return;   /* the desktop's */
		}
	}
	switch (code) {
	case K_F5: command(gw, C_RELOAD); return;
	case K_BACK: k = ctrl ? NS_KEY_DELETE_WORD_LEFT : NS_KEY_DELETE_LEFT; break;
	case K_DEL: k = ctrl ? NS_KEY_DELETE_WORD_RIGHT : NS_KEY_DELETE_RIGHT; break;
	case K_TAB: k = shift ? NS_KEY_SHIFT_TAB : NS_KEY_TAB; break;
	case K_ENTER: k = NS_KEY_CR; break;
	case K_ESC:
		if (!browser_window_key_press(gw->bw, NS_KEY_ESCAPE) && gw->throbbing)
			command(gw, C_STOP);
		return;
	case K_LEFT:
		if (!browser_window_key_press(gw->bw, ctrl ? NS_KEY_WORD_LEFT : NS_KEY_LEFT))
			scroll_by(gw, -step, 0);
		return;
	case K_RIGHT:
		if (!browser_window_key_press(gw->bw, ctrl ? NS_KEY_WORD_RIGHT : NS_KEY_RIGHT))
			scroll_by(gw, step, 0);
		return;
	case K_UP:
		if (!browser_window_key_press(gw->bw, NS_KEY_UP))
			scroll_by(gw, 0, -step);
		return;
	case K_DOWN:
		if (!browser_window_key_press(gw->bw, NS_KEY_DOWN))
			scroll_by(gw, 0, step);
		return;
	case K_PGUP:
		if (!browser_window_key_press(gw->bw, NS_KEY_PAGE_UP))
			scroll_by(gw, 0, -(gw->h - step));
		return;
	case K_PGDN:
		if (!browser_window_key_press(gw->bw, NS_KEY_PAGE_DOWN))
			scroll_by(gw, 0, gw->h - step);
		return;
	case K_HOME:
		if (!browser_window_key_press(gw->bw, ctrl ? NS_KEY_TEXT_START : NS_KEY_LINE_START))
			scroll_to(gw, 0, 0);
		return;
	case K_END:
		if (!browser_window_key_press(gw->bw, ctrl ? NS_KEY_TEXT_END : NS_KEY_LINE_END))
			scroll_to(gw, 0, INT_MAX / 2);
		return;
	default:
		break;
	}
	if (k < 0 && !ctrl && ch >= 32 && ch != 127)
		k = ch;
	if (k < 0)
		return;
	if (!browser_window_key_press(gw->bw, k) && k == ' ')
		scroll_by(gw, 0, shift ? -(gw->h - step) : gw->h - step);
}

static void widget(struct gui_window *gw, int id, int what, const char *text)
{
	nsurl *u;
	if (what == WV_PRESS) {
		switch (id) {
		case W_BACK: command(gw, C_BACK); break;
		case W_FORWARD: command(gw, C_FORWARD); break;
		case W_RELOAD: command(gw, gw->throbbing ? C_STOP : C_RELOAD); break;
		case W_HOME: command(gw, C_HOME); break;
		default: break;
		}
	} else if (id == W_URL && what == WV_ENTER) {
		if (text[0] != '\0')
			go(gw, text);
	} else if (id == W_URL && what == WV_ESCAPE) {
		/* the field as the page is */
		if (browser_window_get_url(gw->bw, true, &u) == NSERROR_OK) {
			wkapp_widget(gw->win, W_URL, WW_FIELD, 0, 0, 0, 1, (char *)nsurl_access(u));
			nsurl_unref(u);
		}
	}
}

/* what the desktop said, all of it; false once it has gone */
static bool events(void)
{
	int ev[8], k;
	struct gui_window *gw;

	while ((k = wkapp_poll(ev, evtext, sizeof(evtext))) != 0) {
		if (k < 0)
			return false;
		gw = window_of(ev[0]);
		if (gw == NULL)
			continue;
		switch (k) {
		case WE_SIZE:
			gw->sized = true;
			gw->nw = ev[1];
			gw->nh = ev[2];
			if (gw->nw == gw->w && gw->nh == gw->h)
				gw->nw = 0;
			break;
		case WE_READ:
			gw->waiting = false;
			break;
		case WE_MOUSE:
			mouse(gw, ev[1], ev[2], ev[3], ev[4], ev[6]);
			break;
		case WE_WHEEL:
			if (!browser_window_scroll_at_point(gw->bw, ev[1] + gw->sx, ev[2] + gw->sy, 0, ev[3] * 40))
				scroll_by(gw, 0, ev[3] * 40);
			break;
		case WE_KEY:
			if (ev[1])
				key(gw, ev[2], ev[3], ev[4]);
			break;
		case WE_MENU:
			menu_picked(gw, ev[1], ev[2]);
			break;
		case WE_PASTE:
			free(clip);
			clip_len = strlen(evtext);
			clip = strdup(evtext);
			browser_window_key_press(gw->bw, NS_KEY_PASTE);
			break;
		case WE_WIDGET:
			widget(gw, ev[1], ev[2], evtext);
			break;
		case WE_SCROLL:
			if (ev[1] == 0)
				scroll_to(gw, gw->sx + gw->panx, ev[2]);
			else
				scroll_to(gw, ev[2], gw->sy + gw->pany);
			break;
		case WE_DIALOG:
			if (ev[1] == D_OPEN && ev[2] == D_YES && evtext[0] != '\0') {
				char buf[WKAPP_REC_MAX + 8];
				snprintf(buf, sizeof(buf), "file://%s", evtext);
				go(gw, buf);
			}
			break;
		case WE_CLOSE:
			browser_window_destroy(gw->bw);
			break;
		case WE_GONE:
			gw->win = -gw->win;   /* nothing more goes to it */
			browser_window_destroy(gw->bw);
			break;
		default:
			break;
		}
	}
	return true;
}

/* ---- the loop ---- */

static void run(void)
{
	struct gui_window *gw;
	int t;
	bool more;

	while (!quitting && window_list != NULL) {
		if (desktop && !events())
			break;
		t = schedule_run();
		more = false;
		for (gw = window_list; gw != NULL; gw = gw->next) {
			paint(gw);
			if (pending(gw) && !(gw->win != 0 && (gw->waiting || !gw->sized)))
				more = true;
		}
		if (shot_file != NULL && shot_ready && !more && (t < 0 || t > 1000)) {
			write_shot(window_list, shot_file);
			break;
		}
		if (more)
			t = 0;
		if (desktop) {
			struct pollfd p;
			wkapp_flush();
			p.fd = wkapp_fd();
			p.events = POLLIN;
			p.revents = 0;
			if (t != 0)
				poll(&p, 1, t < 0 ? 60000 : t);
		} else if (t > 0)
			sleep_ms(t > 100 ? 100 : t);
	}
}

/* ---- NetSurf's tables ---- */

static struct gui_window *
gui_window_create(struct browser_window *bw, struct gui_window *existing, gui_window_create_flags flags)
{
	struct gui_window *gw;
	int w = fewidth, h = feheight;

	gw = calloc(1, sizeof(struct gui_window));
	if (gw == NULL)
		return NULL;
	gw->bw = bw;
	gw->nsfb = framebuffer_initialise("ram", w, h, 32);
	if (gw->nsfb == NULL) {
		free(gw);
		return NULL;
	}
	gw->w = w;
	gw->h = h;
	if (desktop) {
		gw->win = wkapp_window(w, h, WF_RESIZABLE, "NetSurf");
		if (gw->win == 0) {
			nsfb_free(gw->nsfb);
			free(gw);
			return NULL;
		}
		open_chrome(gw);
		lend(gw);
		wkapp_flush();
	} else {
		gw->sized = true;
	}
	gw->next = window_list;
	if (window_list != NULL)
		window_list->prev = gw;
	window_list = gw;
	queue_redraw(gw, 0, 0, w, h);
	return gw;
}

static void gui_window_destroy(struct gui_window *gw)
{
	if (gw->prev != NULL)
		gw->prev->next = gw->next;
	else
		window_list = gw->next;
	if (gw->next != NULL)
		gw->next->prev = gw->prev;
	if (gw->win > 0) {
		wkapp_close(gw->win);
		wkapp_flush();
	}
	if (gw->link != NULL)
		nsurl_unref(gw->link);
	free(gw->status);
	framebuffer_set_surface(NULL);   /* paint() names the surface each time */
	nsfb_free(gw->nsfb);
	free(gw);
}

static nserror gui_window_invalidate(struct gui_window *gw, const struct rect *rect)
{
	if (rect == NULL)
		queue_redraw(gw, 0, 0, gw->w, gw->h);
	else
		queue_redraw(gw, rect->x0 - gw->sx, rect->y0 - gw->sy, rect->x1 - gw->sx, rect->y1 - gw->sy);
	return NSERROR_OK;
}

static bool gui_window_get_scroll(struct gui_window *gw, int *sx, int *sy)
{
	*sx = gw->sx + gw->panx;
	*sy = gw->sy + gw->pany;
	return true;
}

static nserror gui_window_set_scroll(struct gui_window *gw, const struct rect *rect)
{
	scroll_to(gw, rect->x0, rect->y0);
	return NSERROR_OK;
}

static nserror gui_window_get_dimensions(struct gui_window *gw, int *width, int *height)
{
	*width = gw->nw != 0 ? gw->nw : gw->w;
	*height = gw->nw != 0 ? gw->nh : gw->h;
	return NSERROR_OK;
}

static void gui_window_set_title(struct gui_window *gw, const char *title)
{
	char buf[256];
	if (gw->win <= 0)
		return;
	snprintf(buf, sizeof(buf), "%s - NetSurf", title);
	wkapp_title(gw->win, buf);
}

static nserror gui_window_set_url(struct gui_window *gw, nsurl *url)
{
	if (gw->win > 0) {
		wkapp_widget(gw->win, W_URL, WW_FIELD, 0, 0, 0, 1, (char *)nsurl_access(url));
		sync_buttons(gw);
	}
	return NSERROR_OK;
}

static void gui_window_set_status(struct gui_window *gw, const char *text)
{
	set_status_text(gw, text);
}

static void gui_window_set_pointer(struct gui_window *gw, gui_pointer_shape shape)
{
	int p;
	switch (shape) {
	case GUI_POINTER_POINT: p = P_HAND; break;
	case GUI_POINTER_CARET: p = P_TEXT; break;
	case GUI_POINTER_MOVE: p = P_MOVE; break;
	case GUI_POINTER_WAIT: case GUI_POINTER_PROGRESS: p = P_WAIT; break;
	case GUI_POINTER_CROSS: p = P_CROSS; break;
	default: p = P_ARROW; break;
	}
	if (gw->win <= 0 || p == gw->pointer)
		return;
	gw->pointer = p;
	wkapp_pointer(gw->win, p);
}

static void remove_caret(struct gui_window *gw)
{
	if (!gw->caret)
		return;
	gw->caret = false;
	queue_redraw(gw, gw->cx - gw->sx, gw->cy - gw->sy, gw->cx - gw->sx + 1, gw->cy - gw->sy + gw->ch);
}

static void gui_window_place_caret(struct gui_window *gw, int x, int y, int height, const struct rect *clip)
{
	remove_caret(gw);
	gw->caret = true;
	gw->cx = x;
	gw->cy = y;
	gw->ch = height;
	queue_redraw(gw, x - gw->sx, y - gw->sy, x - gw->sx + 1, y - gw->sy + height);
}

static nserror gui_window_event(struct gui_window *gw, enum gui_window_event event)
{
	switch (event) {
	case GW_EVENT_UPDATE_EXTENT:
		scroll_by(gw, 0, 0);
		sync_bars(gw);
		break;
	case GW_EVENT_REMOVE_CARET:
		remove_caret(gw);
		break;
	case GW_EVENT_START_THROBBER:
		gw->throbbing = true;
		sync_throbber(gw);
		break;
	case GW_EVENT_STOP_THROBBER:
		gw->throbbing = false;
		shot_ready = true;
		sync_throbber(gw);
		sync_buttons(gw);
		break;
	default:
		break;
	}
	return NSERROR_OK;
}

static struct gui_window_table c4ix_window_table = {
	.create = gui_window_create,
	.destroy = gui_window_destroy,
	.invalidate = gui_window_invalidate,
	.get_scroll = gui_window_get_scroll,
	.set_scroll = gui_window_set_scroll,
	.get_dimensions = gui_window_get_dimensions,
	.event = gui_window_event,

	.set_title = gui_window_set_title,
	.set_url = gui_window_set_url,
	.set_status = gui_window_set_status,
	.set_pointer = gui_window_set_pointer,
	.place_caret = gui_window_place_caret,
};

static void gui_get_clipboard(char **buffer, size_t *length)
{
	*buffer = NULL;
	*length = 0;
	if (clip_len == 0)
		return;
	*buffer = malloc(clip_len);
	if (*buffer != NULL) {
		memcpy(*buffer, clip, clip_len);
		*length = clip_len;
	}
}

static void gui_set_clipboard(const char *buffer, size_t length, nsclipboard_styles styles[], int n_styles)
{
	char *c = malloc(length + 1);
	if (c == NULL)
		return;
	memcpy(c, buffer, length);
	c[length] = '\0';
	free(clip);
	clip = c;
	clip_len = length;
	if (desktop)
		wkapp_copy(clip, (int)length);
}

static struct gui_clipboard_table c4ix_clipboard_table = {
	.get = gui_get_clipboard,
	.set = gui_set_clipboard,
};

static void gui_quit(void)
{
	/* not framebuffer_finalise(): each window's surface went with it */
	urldb_save_cookies(nsoption_charp(cookie_jar));
}

static struct gui_misc_table c4ix_misc_table = {
	.schedule = framebuffer_schedule,
	.quit = gui_quit,
};

/* ---- starting ---- */

static nserror set_defaults(struct nsoption_s *defaults)
{
	nsoption_setnull_charp(cookie_file, strdup("~/.netsurf/Cookies"));
	nsoption_setnull_charp(cookie_jar, strdup("~/.netsurf/Cookies"));
	if (nsoption_charp(cookie_file) == NULL || nsoption_charp(cookie_jar) == NULL)
		return NSERROR_BAD_PARAMETER;
	/* the system colours the framebuffer front end has */
	nsoption_set_colour(sys_colour_ActiveBorder, 0x00000000);
	nsoption_set_colour(sys_colour_ActiveCaption, 0x00ddddcc);
	nsoption_set_colour(sys_colour_AppWorkspace, 0x00eeeeee);
	nsoption_set_colour(sys_colour_Background, 0x00aa0000);
	nsoption_set_colour(sys_colour_ButtonFace, 0x00dddddd);
	nsoption_set_colour(sys_colour_ButtonHighlight, 0x00cccccc);
	nsoption_set_colour(sys_colour_ButtonShadow, 0x00bbbbbb);
	nsoption_set_colour(sys_colour_ButtonText, 0x00000000);
	nsoption_set_colour(sys_colour_CaptionText, 0x00000000);
	nsoption_set_colour(sys_colour_GrayText, 0x00777777);
	nsoption_set_colour(sys_colour_Highlight, 0x00ee0000);
	nsoption_set_colour(sys_colour_HighlightText, 0x00000000);
	nsoption_set_colour(sys_colour_InactiveBorder, 0x00000000);
	nsoption_set_colour(sys_colour_InactiveCaption, 0x00ffffff);
	nsoption_set_colour(sys_colour_InactiveCaptionText, 0x00cccccc);
	nsoption_set_colour(sys_colour_InfoBackground, 0x00aaaaaa);
	nsoption_set_colour(sys_colour_InfoText, 0x00000000);
	nsoption_set_colour(sys_colour_Menu, 0x00aaaaaa);
	nsoption_set_colour(sys_colour_MenuText, 0x00000000);
	nsoption_set_colour(sys_colour_Scrollbar, 0x00aaaaaa);
	nsoption_set_colour(sys_colour_ThreeDDarkShadow, 0x00555555);
	nsoption_set_colour(sys_colour_ThreeDFace, 0x00dddddd);
	nsoption_set_colour(sys_colour_ThreeDHighlight, 0x00aaaaaa);
	nsoption_set_colour(sys_colour_ThreeDLightShadow, 0x00999999);
	nsoption_set_colour(sys_colour_ThreeDShadow, 0x00777777);
	nsoption_set_colour(sys_colour_Window, 0x00aaaaaa);
	nsoption_set_colour(sys_colour_WindowFrame, 0x00000000);
	nsoption_set_colour(sys_colour_WindowText, 0x00000000);
	return NSERROR_OK;
}

static bool nslog_stream_configure(FILE *fptr)
{
	setbuf(fptr, NULL);
	return true;
}

/* -f and -b are the framebuffer front end's, kept for its callers: the
 * surface is always 32 bits of memory */
static bool process_cmdline(int argc, char **argv)
{
	int opt, option_index;
	static struct option long_options[] = { { 0, 0, 0, 0 } };

	febpp = 32;
	fewidth = nsoption_int(window_width);
	feheight = nsoption_int(window_height);
	fesized = fewidth > 0 || feheight > 0;
	if (fewidth <= 0)
		fewidth = 800;
	if (feheight <= 0)
		feheight = 600;
	feurl = home_url();
	while ((opt = getopt_long(argc, argv, "f:b:w:h:s:", long_options, &option_index)) != -1) {
		switch (opt) {
		case 'f': break;
		case 'b': febpp = atoi(optarg); break;
		case 'w': fewidth = atoi(optarg); fesized = true; break;
		case 'h': feheight = atoi(optarg); fesized = true; break;
		case 's': shot_file = optarg; break;
		default:
			fprintf(stderr, "Usage: %s [-w width] [-h height] [-s shot.ppm] <url>\n", argv[0]);
			return false;
		}
	}
	if (febpp != 32) {
		fprintf(stderr, "%s: only 32 bits a pixel\n", argv[0]);
		return false;
	}
	if (fewidth < 100) fewidth = 100;
	if (feheight < 100) feheight = 100;
	if (optind < argc)
		feurl = argv[optind];
	return true;
}

int main(int argc, char **argv)
{
	char *options, *messages;
	nserror ret;
	struct netsurf_table c4ix_table = {
		.misc = &c4ix_misc_table,
		.window = &c4ix_window_table,
		.clipboard = &c4ix_clipboard_table,
		.fetch = NULL,
		.utf8 = NULL,
		.bitmap = NULL,
		.layout = NULL,
	};
	c4ix_table.fetch = framebuffer_fetch_table;
	c4ix_table.utf8 = framebuffer_utf8_table;
	c4ix_table.bitmap = framebuffer_bitmap_table;
	c4ix_table.layout = framebuffer_layout_table;

	ret = netsurf_register(&c4ix_table);
	if (ret != NSERROR_OK)
		die("NetSurf operation table failed registration");
	respaths = fb_init_resource_path(NETSURF_FB_RESPATH ":" NETSURF_FB_FONTPATH);
	nslog_init(nslog_stream_configure, &argc, argv);
	ret = nsoption_init(set_defaults, &nsoptions, &nsoptions_default);
	if (ret != NSERROR_OK)
		die("Options failed to initialise");
	options = filepath_find(respaths, "Choices");
	nsoption_read(options, nsoptions);
	free(options);
	nsoption_commandline(&argc, argv, nsoptions);
	messages = filepath_find(respaths, "Messages");
	ret = messages_add_from_file(messages);
	free(messages);
	if (ret != NSERROR_OK)
		fprintf(stderr, "Message translations failed to load\n");
	ret = netsurf_init(NULL);
	if (ret != NSERROR_OK)
		die("NetSurf failed to initialise");
	/* the core's own menus for SELECT: the desktop has no list control */
	nsoption_set_bool(core_select_menu, true);
	if (process_cmdline(argc, argv) != true)
		die("unable to process command line.\n");
	if (shot_file == NULL) {
		if (!wkapp_open())
			die("netsurf: no desktop to open a window on (-s FILE draws a page into a picture)");
		desktop = true;
		wkapp_events(WM_MOVE | WM_BUTTONS | WM_KEYS | WM_WHEEL | WM_CLOSE);
		/* 800x600 unless asked, but within the screen with the window's
		 * frame, menu bar, toolbar and status line, and the taskbar */
		if (!fesized) {
			int sw, sh;
			wkapp_screen(&sw, &sh);
			if (sw > 0 && fewidth > sw - 40)
				fewidth = sw - 40;
			if (sh > 0 && feheight > sh - 150)
				feheight = sh - 150;
		}
	}
	if (fb_font_init() == false)
		die("Unable to initialise the font system");
	urldb_load_cookies(nsoption_charp(cookie_file));

	ret = new_window(feurl);
	if (ret != NSERROR_OK)
		fprintf(stderr, "netsurf: %s\n", messages_get_errorcode(ret));
	else
		run();
	/* windows the core still has */
	while (window_list != NULL)
		browser_window_destroy(window_list->bw);
	if (desktop)
		wkapp_flush();

	netsurf_exit();
	fb_font_finalise();
	nsoption_finalise(nsoptions, nsoptions_default);
	nslog_finalise();
	return 0;
}
