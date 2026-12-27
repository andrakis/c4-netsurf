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
 * tabs once it has two, its status line and its scroll bars, and the page
 * is a 32-bit surface of NetSurf's memory, which the desktop borrows once
 * and draws from where it lies. A window's tabs share its surface: the one
 * in front draws there. The page is drawn by the framebuffer front end's
 * plotters (framebuffer.c, on a libnsfb RAM surface whose buffer is that
 * memory), with its bitmaps, its internal font, its scheduler, fetch table
 * and resource paths; not fbtk. Downloads (download.c), Settings
 * (prefs.c) and the core's history, bookmarks and cookies windows
 * (corewin.c) are app windows and dialogs too.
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
 *
 * What it keeps is in ~/.netsurf: Choices (Settings), Cookies, URLs (the
 * global history) and Hotlist (the bookmarks); downloads go to
 * ~/Downloads unless Settings says another folder.
 */

#include <stdint.h>
#include <limits.h>
#include <getopt.h>
#include <string.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <sys/select.h>
#include <sys/stat.h>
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
#include "desktop/hotlist.h"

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
#include "c4ix/c4ix.h"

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
void wkapp_draw(int win, int *ops, int n) { }
void wkapp_raise(int win) { }
void wkapp_size(int win, int w, int h) { }
void wkapp_widget(int win, int id, int kind, int row, int flags, int value, int weight, char *text) { }
void wkapp_scroll(int win, int which, int total, int visible, int pos) { }
void wkapp_dialog(int win, int id, int kind, int flags, char *text) { }
void wkapp_flush() { }
int wkapp_poll(int *ev, char *text, int max) { return -1; }
int wkapp_fd() { return -1; }
void wkapp_screen(int *w, int *h) { *w = *h = 0; }
#endif

/* the desktop's pointer shapes (gui.h in c4) */
enum { P_ARROW = 0, P_TEXT = 1, P_HAND = 3, P_MOVE = 4, P_WAIT = 5, P_CROSS = 6 };

/* the toolbar's, tabs' and status line's widgets */
enum { W_BACK = 1, W_FORWARD = 2, W_RELOAD = 3, W_HOME = 4, W_URL = 10, W_THROB = 11,
       W_TABS = 12, W_STATUS = 13 };
/* the surface each window has */
enum { SID = 1 };
#define MAX_TABS 16

/* what the menus, the pop-up menu and the keys do */
enum cmd {
	C_NONE, C_NEWWIN, C_NEWTAB, C_OPENFILE, C_OPENLOC, C_SAVEPAGE, C_CLOSETAB, C_CLOSE, C_QUIT,
	C_CUT, C_COPY, C_PASTE, C_SELALL, C_SETTINGS,
	C_RELOAD, C_STOP, C_ZIN, C_ZOUT, C_ZNORM,
	C_BACK, C_FORWARD, C_HOME, C_LOCALHIST, C_GLOBALHIST, C_ADDBOOK, C_BOOKMARKS,
	C_DOWNLOADS, C_COOKIES,
	C_ABOUT, C_LICENCE, C_WELCOME,
	C_LINKTAB, C_LINKWIN, C_LINKSAVE, C_LINKCOPY
};

/* the menu bar: its menus, and each one's items (separators counted) */
static const char *menu_titles[] = { "File", "Edit", "View", "Navigate", "Help" };
#define N_MENUS 5
static const struct mitem { int menu; const char *label; enum cmd cmd; } menu_items[] = {
	{ 0, "New Window\tCtrl+N", C_NEWWIN },
	{ 0, "New Tab\tCtrl+T", C_NEWTAB },
	{ 0, "Open File...\tCtrl+O", C_OPENFILE },
	{ 0, "Open Location\tCtrl+L", C_OPENLOC },
	{ 0, "-", C_NONE },
	{ 0, "Save Page As...\tCtrl+S", C_SAVEPAGE },
	{ 0, "-", C_NONE },
	{ 0, "Close Tab\tCtrl+W", C_CLOSETAB },
	{ 0, "Close Window\tCtrl+Shift+W", C_CLOSE },
	{ 0, "Quit\tCtrl+Q", C_QUIT },
	{ 1, "Cut\tCtrl+X", C_CUT },
	{ 1, "Copy\tCtrl+C", C_COPY },
	{ 1, "Paste\tCtrl+V", C_PASTE },
	{ 1, "-", C_NONE },
	{ 1, "Select All\tCtrl+A", C_SELALL },
	{ 1, "-", C_NONE },
	{ 1, "Settings...", C_SETTINGS },
	{ 2, "Reload\tF5", C_RELOAD },
	{ 2, "Stop\tEsc", C_STOP },
	{ 2, "-", C_NONE },
	{ 2, "Zoom In\tCtrl++", C_ZIN },
	{ 2, "Zoom Out\tCtrl+-", C_ZOUT },
	{ 2, "Normal Size\tCtrl+0", C_ZNORM },
	{ 3, "Back\tAlt+Left", C_BACK },
	{ 3, "Forward\tAlt+Right", C_FORWARD },
	{ 3, "Home\tAlt+Home", C_HOME },
	{ 3, "-", C_NONE },
	{ 3, "Local History", C_LOCALHIST },
	{ 3, "Global History\tCtrl+H", C_GLOBALHIST },
	{ 3, "-", C_NONE },
	{ 3, "Add Bookmark\tCtrl+D", C_ADDBOOK },
	{ 3, "Bookmarks\tCtrl+B", C_BOOKMARKS },
	{ 3, "-", C_NONE },
	{ 3, "Downloads\tCtrl+J", C_DOWNLOADS },
	{ 3, "Cookies", C_COOKIES },
	{ 4, "About NetSurf", C_ABOUT },
	{ 4, "Licence", C_LICENCE },
	{ 4, "Welcome", C_WELCOME },
};
#define N_ITEMS ((int)(sizeof(menu_items) / sizeof(menu_items[0])))
/* the items whose greying follows the page: Navigate's Back and Forward,
 * View's Stop */
enum { MI_NAV = 3, MI_BACK = 0, MI_FORWARD = 1, MI_VIEW = 2, MI_STOP = 1 };
#define POP_MAX 12

/* a window of the desktop's: its tabs, each a browser window of the core's */
struct bwin {
	struct surf s;
	struct gui_window *tab[MAX_TABS];
	int ntabs, front;
	struct bwin *next;
	int sbar[2][3];         /* the scroll bars as sent: total, visible, position */
	int back, forward;      /* as the toolbar shows them (-1 not yet) */
	int throb;              /* ... and the throbber */
	int pointer;
	char *status;
	char *tabtext;          /* the tabs' labels as sent */
	nsurl *link;            /* the pop-up menu's link */
	enum cmd pop[POP_MAX];
};

struct gui_window {
	struct browser_window *bw;
	struct bwin *b;
	int sx, sy;             /* the scroll, as drawn */
	int panx, pany;         /* the scroll yet to come */
	bool caret;
	int cx, cy, ch;         /* the caret, in the page */
	bool throbbing;
	char *title;
	char *status;
	int drag, button, dx, dy;   /* a press, perhaps becoming a drag */
	uint64_t last_click;
	int clicks;
};

static struct bwin *bwins;
static bool quitting;
bool c4ix_desktop;              /* windows are the desktop's */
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

/* ~/.netsurf/LEAF; with no HOME, /tmp/.netsurf/LEAF */
char *c4ix_path(const char *leaf)
{
	const char *h = getenv("HOME");
	char *p;
	if (h == NULL || h[0] == '\0')
		h = "/tmp";
	p = malloc(strlen(h) + strlen(leaf) + 12);
	if (p != NULL)
		sprintf(p, "%s/.netsurf/%s", h, leaf);
	return p;
}

char *c4ix_downloads_dir(void)
{
	const char *d = nsoption_charp(c4ix_downloads);
	const char *h = getenv("HOME");
	char *p;
	if (d != NULL && d[0] != '\0')
		return strdup(d);
	if (h == NULL || h[0] == '\0')
		h = "/tmp";
	p = malloc(strlen(h) + 12);
	if (p != NULL)
		sprintf(p, "%s/Downloads", h);
	return p;
}

void c4ix_mkdirs(const char *path)
{
	char buf[512];
	size_t k;
	if (strlen(path) >= sizeof(buf))
		return;
	strcpy(buf, path);
	for (k = 1; buf[k] != '\0'; k++) {
		if (buf[k] != '/')
			continue;
		buf[k] = '\0';
		mkdir(buf, 0755);
		buf[k] = '/';
	}
	mkdir(buf, 0755);
}

struct browser_window *c4ix_bw(struct gui_window *gw)
{
	return gw->bw;
}

static struct bwin *bwin_of(int win)
{
	struct bwin *b;
	for (b = bwins; b != NULL; b = b->next)
		if (b->s.win == win)
			return b;
	return NULL;
}

static struct gui_window *front(struct bwin *b)
{
	return b->ntabs > 0 ? b->tab[b->front] : NULL;
}

static bool in_front(struct gui_window *gw)
{
	return gw->b != NULL && front(gw->b) == gw;
}

/* ---- surfaces (c4ix.h) ---- */

bool surf_init(struct surf *s, int win, int w, int h)
{
	memset(s, 0, sizeof(*s));
	s->nsfb = framebuffer_initialise("ram", w, h, 32);
	if (s->nsfb == NULL)
		return false;
	s->win = win;
	s->w = w;
	s->h = h;
	s->sized = win == 0;
	surf_lend(s);
	return true;
}

void surf_free(struct surf *s)
{
	framebuffer_set_surface(NULL);   /* whoever draws names its surface each time */
	if (s->nsfb != NULL)
		nsfb_free(s->nsfb);
	s->nsfb = NULL;
}

void surf_lend(struct surf *s)
{
	uint8_t *ptr;
	int linelen;
	if (s->win <= 0)
		return;
	nsfb_get_buffer(s->nsfb, &ptr, &linelen);
	wkapp_surface(s->win, SID, (char *)ptr, s->w, s->h, linelen, 32, NULL);
}

void surf_queue(struct surf *s, int x0, int y0, int x1, int y1)
{
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > s->w) x1 = s->w;
	if (y1 > s->h) y1 = s->h;
	if (x0 >= x1 || y0 >= y1)
		return;
	if (!s->redraw) {
		s->x0 = x0; s->y0 = y0; s->x1 = x1; s->y1 = y1;
		s->redraw = true;
		return;
	}
	if (x0 < s->x0) s->x0 = x0;
	if (y0 < s->y0) s->y0 = y0;
	if (x1 > s->x1) s->x1 = x1;
	if (y1 > s->y1) s->y1 = y1;
}

bool surf_take_size(struct surf *s)
{
	int nw = s->nw, nh = s->nh;
	s->nw = 0;
	if (nw < 1 || nh < 1 || (nw == s->w && nh == s->h))
		return false;
	if (framebuffer_resize(s->nsfb, nw, nh, 32) == false)
		return false;
	s->w = nw;
	s->h = nh;
	surf_lend(s);
	s->redraw = false;
	surf_queue(s, 0, 0, nw, nh);
	return true;
}

bool surf_ready(struct surf *s)
{
	return s->win == 0 || (s->win > 0 && s->sized && !s->waiting);
}

void surf_present(struct surf *s, bool all)
{
	int r[4];
	if (s->win <= 0)
		return;
	if (all) {
		r[0] = 0; r[1] = 0; r[2] = s->w; r[3] = s->h;
	} else {
		r[0] = s->x0; r[1] = s->y0; r[2] = s->x1 - s->x0; r[3] = s->y1 - s->y0;
	}
	wkapp_present(s->win, SID, WP_ASIS, 1, r);
	s->waiting = true;
}

void surf_size_event(struct surf *s, int w, int h)
{
	s->sized = true;
	s->nw = w;
	s->nh = h;
	if (w == s->w && h == s->h)
		s->nw = 0;
}

/* ---- drawing a page ---- */

/* a box of the page's window to draw again: only the tab in front draws */
static void queue_redraw(struct gui_window *gw, int x0, int y0, int x1, int y1)
{
	if (in_front(gw))
		surf_queue(&gw->b->s, x0, y0, x1, y1);
}

static void extents(struct gui_window *gw, int *cw, int *ch)
{
	if (browser_window_get_extents(gw->bw, true, cw, ch) != NSERROR_OK) {
		*cw = 0;
		*ch = 0;
	}
}

static int view_w(struct gui_window *gw) { return gw->b->s.nw != 0 ? gw->b->s.nw : gw->b->s.w; }
static int view_h(struct gui_window *gw) { return gw->b->s.nw != 0 ? gw->b->s.nh : gw->b->s.h; }

/* the scroll to come: to (x, y) in the page, kept within it */
static void scroll_to(struct gui_window *gw, int x, int y)
{
	int cw, ch;
	extents(gw, &cw, &ch);
	if (x > cw - view_w(gw)) x = cw - view_w(gw);
	if (y > ch - view_h(gw)) y = ch - view_h(gw);
	if (x < 0) x = 0;
	if (y < 0) y = 0;
	gw->panx = x - gw->sx;
	gw->pany = y - gw->sy;
}

static void scroll_by(struct gui_window *gw, int dx, int dy)
{
	scroll_to(gw, gw->sx + gw->panx + dx, gw->sy + gw->pany + dy);
}

/* the scroll bars, as the page in front and its scroll are: down the side
 * always, across only when the page is wider than the window */
static void sync_bars(struct bwin *b)
{
	struct gui_window *gw = front(b);
	int cw, ch, v[2][3], k;
	if (b->s.win <= 0 || gw == NULL)
		return;
	extents(gw, &cw, &ch);
	v[0][0] = ch > b->s.h ? ch : b->s.h;
	v[0][1] = b->s.h;
	v[0][2] = gw->sy + gw->pany;
	v[1][0] = cw > b->s.w ? cw : 0;
	v[1][1] = b->s.w;
	v[1][2] = gw->sx + gw->panx;
	for (k = 0; k < 2; k++) {
		if (memcmp(v[k], b->sbar[k], sizeof(v[k])) == 0)
			continue;
		memcpy(b->sbar[k], v[k], sizeof(v[k]));
		wkapp_scroll(b->s.win, k, v[k][0], v[k][1], v[k][2]);
	}
}

/* move what stays of the page, and draw the strip that is new
 * (fb_pan's way) */
static void pan(struct gui_window *gw)
{
	struct surf *s = &gw->b->s;
	int w = s->w, h = s->h;
	int px = gw->panx, py = gw->pany;
	nsfb_bbox_t src, dst;

	gw->panx = 0;
	gw->pany = 0;
	if (py >= h || py <= -h || px >= w || px <= -w) {
		gw->sx += px;
		gw->sy += py;
		surf_queue(s, 0, 0, w, h);
		return;
	}
	/* what was to be drawn has moved with the rows */
	if (s->redraw) {
		s->redraw = false;
		surf_queue(s, s->x0 - px, s->y0 - py, s->x1 - px, s->y1 - py);
	}
	if (py < 0) {
		src.x0 = 0; src.y0 = 0; src.x1 = w; src.y1 = h + py;
		dst.x0 = 0; dst.y0 = -py; dst.x1 = w; dst.y1 = h;
		nsfb_plot_copy(s->nsfb, &src, s->nsfb, &dst);
		surf_queue(s, 0, 0, w, -py);
	} else if (py > 0) {
		src.x0 = 0; src.y0 = py; src.x1 = w; src.y1 = h;
		dst.x0 = 0; dst.y0 = 0; dst.x1 = w; dst.y1 = h - py;
		nsfb_plot_copy(s->nsfb, &src, s->nsfb, &dst);
		surf_queue(s, 0, h - py, w, h);
	}
	gw->sy += py;
	if (px < 0) {
		src.x0 = 0; src.y0 = 0; src.x1 = w + px; src.y1 = h;
		dst.x0 = -px; dst.y0 = 0; dst.x1 = w; dst.y1 = h;
		nsfb_plot_copy(s->nsfb, &src, s->nsfb, &dst);
		surf_queue(s, 0, 0, -px, h);
	} else if (px > 0) {
		src.x0 = px; src.y0 = 0; src.x1 = w; src.y1 = h;
		dst.x0 = 0; dst.y0 = 0; dst.x1 = w - px; dst.y1 = h;
		nsfb_plot_copy(s->nsfb, &src, s->nsfb, &dst);
		surf_queue(s, w - px, 0, w, h);
	}
	gw->sx += px;
}

/* draw what is to be drawn of the tab in front, and present it */
static void paint(struct bwin *b)
{
	struct redraw_context ctx = {
		.interactive = true,
		.background_images = true,
		.plot = &fb_plotters
	};
	struct gui_window *gw = front(b);
	struct surf *s = &b->s;
	struct rect clip;
	nsfb_bbox_t box;
	bool all = false;
	int k;

	if (gw == NULL || !surf_ready(s))
		return;
	if (s->nw != 0 && surf_take_size(s)) {
		for (k = 0; k < b->ntabs; k++)
			browser_window_schedule_reformat(b->tab[k]->bw);
		scroll_by(gw, 0, 0);
	}
	framebuffer_set_surface(s->nsfb);
	if (gw->panx != 0 || gw->pany != 0) {
		pan(gw);
		all = true;
		sync_bars(b);
	}
	if (!s->redraw)
		return;
	box.x0 = s->x0; box.y0 = s->y0; box.x1 = s->x1; box.y1 = s->y1;
	nsfb_claim(s->nsfb, &box);
	clip.x0 = box.x0; clip.y0 = box.y0; clip.x1 = box.x1; clip.y1 = box.y1;
	browser_window_redraw(gw->bw, -gw->sx, -gw->sy, &clip, &ctx);
	if (gw->caret) {
		nsfb_bbox_t line;
		nsfb_plot_pen_t pen;
		nsfb_plot_set_clip(s->nsfb, &box);
		line.x0 = line.x1 = gw->cx - gw->sx;
		line.y0 = gw->cy - gw->sy;
		line.y1 = line.y0 + gw->ch;
		pen.stroke_type = NFSB_PLOT_OPTYPE_SOLID;
		pen.stroke_width = 1;
		pen.stroke_colour = 0xFF0000FF;
		nsfb_plot_line(s->nsfb, &line, &pen);
	}
	nsfb_update(s->nsfb, &box);
	surf_present(s, all);
	s->redraw = false;
}

static bool pending(struct bwin *b)
{
	struct gui_window *gw = front(b);
	return b->s.redraw || b->s.nw != 0 || (gw != NULL && (gw->panx != 0 || gw->pany != 0));
}

/* the page as a binary PPM (-s) */
static void write_shot(struct surf *s, const char *path)
{
	uint8_t *ptr;
	int linelen, x, y;
	uint32_t v;
	FILE *f;

	nsfb_get_buffer(s->nsfb, &ptr, &linelen);
	f = fopen(path, "wb");
	if (f == NULL) {
		fprintf(stderr, "can't write %s\n", path);
		return;
	}
	fprintf(f, "P6\n%d %d\n255\n", s->w, s->h);
	for (y = 0; y < s->h; y++) {
		for (x = 0; x < s->w; x++) {
			uint8_t rgb[3];
			v = ((uint32_t *)(ptr + y * linelen))[x];
			rgb[0] = (v >> 16) & 0xff; rgb[1] = (v >> 8) & 0xff; rgb[2] = v & 0xff;
			fwrite(rgb, 1, 3, f);
		}
	}
	fclose(f);
	fprintf(stderr, "netsurf: %dx%d shot written to %s\n", s->w, s->h, path);
}

/* every page laid out again and drawn (Settings changed) */
void c4ix_redraw_all(void)
{
	struct bwin *b;
	int k;
	for (b = bwins; b != NULL; b = b->next) {
		for (k = 0; k < b->ntabs; k++)
			browser_window_schedule_reformat(b->tab[k]->bw);
		surf_queue(&b->s, 0, 0, b->s.w, b->s.h);
	}
}

/* ---- the toolbar, tabs, menus and status ---- */

static void show_status(struct bwin *b, const char *text)
{
	if (b->s.win <= 0 || text == NULL)
		return;
	if (b->status != NULL && strcmp(b->status, text) == 0)
		return;
	free(b->status);
	b->status = strdup(text);
	wkapp_widget(b->s.win, W_STATUS, WW_STATUS, 2, 0, 0, 1, (char *)text);
}

void c4ix_set_status(struct gui_window *gw, const char *text)
{
	if (text == NULL)
		return;
	free(gw->status);
	gw->status = strdup(text);
	if (in_front(gw))
		show_status(gw->b, text);
}

/* Back, Forward and Reload or Stop, greyed or not as the page in front is */
static void sync_buttons(struct bwin *b)
{
	struct gui_window *gw = front(b);
	int bk, f, t;
	if (b->s.win <= 0 || gw == NULL)
		return;
	bk = browser_window_back_available(gw->bw);
	f = browser_window_forward_available(gw->bw);
	t = gw->throbbing;
	if (bk != b->back) {
		b->back = bk;
		wkapp_widget(b->s.win, W_BACK, WW_BUTTON, 0, bk ? 0 : WWF_GREY, WIC_BACK, 0, "Back");
		wkapp_itemset(b->s.win, MI_NAV, MI_BACK, bk ? 0 : WI_GREY);
	}
	if (f != b->forward) {
		b->forward = f;
		wkapp_widget(b->s.win, W_FORWARD, WW_BUTTON, 0, f ? 0 : WWF_GREY, WIC_FORWARD, 0, "Forward");
		wkapp_itemset(b->s.win, MI_NAV, MI_FORWARD, f ? 0 : WI_GREY);
	}
	if (t != b->throb) {
		b->throb = t;
		wkapp_widget(b->s.win, W_RELOAD, WW_BUTTON, 0, 0, t ? WIC_STOP : WIC_RELOAD, 0, t ? "Stop" : "Reload");
		wkapp_widget(b->s.win, W_THROB, WW_THROBBER, 0, 0, t ? 1 : 0, 0, "");
		wkapp_itemset(b->s.win, MI_VIEW, MI_STOP, t ? 0 : WI_GREY);
	}
}

/* the tabs' row, once there are two; the window's title, the page in front's */
static void sync_tabs(struct bwin *b)
{
	char buf[MAX_TABS * 34 + 1], *t;
	struct gui_window *gw = front(b);
	int k, n = 0;
	if (b->s.win <= 0)
		return;
	if (gw != NULL) {
		snprintf(buf, sizeof(buf), "%s - NetSurf", gw->title != NULL ? gw->title : "NetSurf");
		wkapp_title(b->s.win, buf);
	}
	buf[0] = '\0';
	for (k = 0; k < b->ntabs; k++) {
		const char *title = b->tab[k]->title != NULL ? b->tab[k]->title : "New Tab";
		int len = strlen(title);
		if (len > 30) len = 30;
		memcpy(buf + n, title, len);
		n += len;
		buf[n++] = k + 1 < b->ntabs ? '\n' : '\0';
	}
	buf[n] = '\0';
	if (b->ntabs < 2)
		buf[0] = '\0';
	t = b->tabtext;
	if (t != NULL && strcmp(t, buf) == 0)
		return;
	free(b->tabtext);
	b->tabtext = strdup(buf);
	if (b->ntabs < 2)
		wkapp_widget(b->s.win, W_TABS, 0, 1, 0, 0, 0, "");
	else
		wkapp_widget(b->s.win, W_TABS, WW_TABS, 1, 0, b->front, 1, buf);
}

static void show_url(struct gui_window *gw)
{
	nsurl *u;
	if (!in_front(gw) || gw->b->s.win <= 0)
		return;
	if (browser_window_get_url(gw->bw, true, &u) == NSERROR_OK) {
		wkapp_widget(gw->b->s.win, W_URL, WW_FIELD, 0, 0, 0, 1, (char *)nsurl_access(u));
		nsurl_unref(u);
	}
}

/* tab K to the front: the toolbar, field, status and bars are its */
static void to_front(struct bwin *b, int k)
{
	struct gui_window *gw;
	if (k < 0 || k >= b->ntabs)
		return;
	b->front = k;
	gw = b->tab[k];
	/* its scroll came while it was behind: no rows to move */
	gw->sx += gw->panx;
	gw->sy += gw->pany;
	gw->panx = gw->pany = 0;
	scroll_by(gw, 0, 0);
	b->s.redraw = false;
	surf_queue(&b->s, 0, 0, b->s.w, b->s.h);
	free(b->tabtext);
	b->tabtext = NULL;
	sync_tabs(b);
	show_url(gw);
	show_status(b, gw->status != NULL ? gw->status : "");
	sync_buttons(b);
	sync_bars(b);
	if (b->pointer != P_ARROW) {
		b->pointer = P_ARROW;
		wkapp_pointer(b->s.win, P_ARROW);
	}
}

static void open_chrome(struct bwin *b)
{
	int m, k;
	for (m = 0; m < N_MENUS; m++)
		wkapp_menu(b->s.win, m, (char *)menu_titles[m]);
	for (k = 0; k < N_ITEMS; k++)
		wkapp_item(b->s.win, menu_items[k].menu, 0, (char *)menu_items[k].label);
	b->back = b->forward = b->throb = -1;
	wkapp_widget(b->s.win, W_BACK, WW_BUTTON, 0, 0, WIC_BACK, 0, "Back");
	wkapp_widget(b->s.win, W_FORWARD, WW_BUTTON, 0, 0, WIC_FORWARD, 0, "Forward");
	wkapp_widget(b->s.win, W_RELOAD, WW_BUTTON, 0, 0, WIC_RELOAD, 0, "Reload");
	wkapp_widget(b->s.win, W_HOME, WW_BUTTON, 0, 0, WIC_HOME, 0, "Home");
	wkapp_widget(b->s.win, W_URL, WW_FIELD, 0, 0, 0, 1, "");
	wkapp_widget(b->s.win, W_THROB, WW_THROBBER, 0, 0, 0, 0, "");
	show_status(b, "");
	b->sbar[0][0] = b->sbar[1][0] = -1;
	wkapp_scroll(b->s.win, 0, b->s.h, b->s.h, 0);
}

/* ---- commands ---- */

static nserror create(const char *u, struct gui_window *beside, bool tab, bool foreground)
{
	struct browser_window *bw;
	nsurl *url;
	nserror ret = nsurl_create(u, &url);
	if (ret != NSERROR_OK)
		return ret;
	ret = browser_window_create(BW_CREATE_HISTORY | (tab ? BW_CREATE_TAB : 0) |
				    (foreground ? BW_CREATE_FOREGROUND : 0),
				    url, NULL, beside != NULL ? beside->bw : NULL, &bw);
	nsurl_unref(url);
	return ret;
}

void c4ix_new_window(const char *u)
{
	create(u, NULL, false, true);
}

void c4ix_navigate(struct gui_window *gw, const char *text)
{
	nsurl *url;
	nserror ret = search_web_omni(text, SEARCH_WEB_OMNI_NONE, &url);
	if (ret != NSERROR_OK)
		ret = nsurl_create(text, &url);
	if (ret != NSERROR_OK) {
		c4ix_set_status(gw, messages_get_errorcode(ret));
		return;
	}
	browser_window_navigate(gw->bw, url, NULL, BW_NAVIGATE_HISTORY, NULL, NULL, NULL);
	nsurl_unref(url);
}

/* Save As: the file box, starting at the downloads folder with the
 * page's or link's name; its answer is the download's path (D_SAVE) */
static nsurl *save_url;
static void save_as(struct gui_window *gw, nsurl *url)
{
	char *dir = c4ix_downloads_dir(), *leaf = NULL, buf[700];
	if (save_url != NULL)
		nsurl_unref(save_url);
	save_url = nsurl_ref(url);
	if (nsurl_nice(url, &leaf, false) != NSERROR_OK)
		leaf = NULL;
	snprintf(buf, sizeof(buf), "*\n%s/%s", dir != NULL ? dir : "/tmp", leaf != NULL ? leaf : "download");
	free(leaf);
	free(dir);
	wkapp_dialog(gw->b->s.win, D_SAVE, WD_FILE, WDF_SAVE, buf);
}

static void command(struct gui_window *gw, enum cmd c)
{
	struct bwin *b = gw->b;
	nsurl *u;
	char *t;
	int k;
	switch (c) {
	case C_NEWWIN: c4ix_new_window(home_url()); break;
	case C_NEWTAB: create(home_url(), gw, true, true); break;
	case C_OPENFILE:
		t = getenv("HOME");
		if (t == NULL || t[0] == '\0') t = "/";
		{
			char buf[600];
			snprintf(buf, sizeof(buf), "Pages (*.html)|*.html|All (*)|*\n%s/", t);
			wkapp_dialog(b->s.win, D_OPEN, WD_FILE, 0, buf);
		}
		break;
	case C_OPENLOC:
		/* the field empty, given the keys, for a location typed; Esc
		 * puts the page's back (widget()) */
		wkapp_widget(b->s.win, W_URL, WW_FIELD, 0, WWF_KEYS, 0, 1, "");
		break;
	case C_SAVEPAGE:
		if (browser_window_get_url(gw->bw, false, &u) == NSERROR_OK) {
			save_as(gw, u);
			nsurl_unref(u);
		}
		break;
	case C_CLOSETAB: browser_window_destroy(gw->bw); break;
	case C_CLOSE:
		for (k = b->ntabs - 1; k >= 0; k--)
			browser_window_destroy(b->tab[k]->bw);
		break;
	case C_QUIT: quitting = true; break;
	case C_CUT: browser_window_key_press(gw->bw, NS_KEY_CUT_SELECTION); break;
	case C_COPY: browser_window_key_press(gw->bw, NS_KEY_COPY_SELECTION); break;
	case C_PASTE: wkapp_paste(b->s.win); break;
	case C_SELALL: browser_window_key_press(gw->bw, NS_KEY_SELECT_ALL); break;
	case C_SETTINGS: prefs_open(b->s.win); break;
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
	case C_HOME: c4ix_navigate(gw, home_url()); break;
	case C_LOCALHIST: corewin_open(CW_LOCAL, gw); break;
	case C_GLOBALHIST: corewin_open(CW_GLOBAL, gw); break;
	case C_ADDBOOK:
		if (browser_window_get_url(gw->bw, false, &u) == NSERROR_OK) {
			hotlist_add_url(u);
			c4ix_set_status(gw, "Bookmarked");
			nsurl_unref(u);
		}
		break;
	case C_BOOKMARKS: corewin_open(CW_HOTLIST, gw); break;
	case C_DOWNLOADS: download_open_window(); break;
	case C_COOKIES: corewin_open(CW_COOKIES, gw); break;
	case C_ABOUT: c4ix_navigate(gw, "about:credits"); break;
	case C_LICENCE: c4ix_navigate(gw, "about:licence"); break;
	case C_WELCOME: c4ix_navigate(gw, "about:welcome"); break;
	case C_LINKTAB:
		if (b->link != NULL)
			create(nsurl_access(b->link), gw, true, false);
		break;
	case C_LINKWIN:
		if (b->link != NULL)
			c4ix_new_window(nsurl_access(b->link));
		break;
	case C_LINKSAVE:
		if (b->link != NULL)
			save_as(gw, b->link);
		break;
	case C_LINKCOPY:
		if (b->link != NULL)
			wkapp_copy((char *)nsurl_access(b->link), (int)nsurl_length(b->link));
		break;
	default: break;
	}
}

static void menu_picked(struct bwin *b, int menu, int item)
{
	struct gui_window *gw = front(b);
	int k, n = 0;
	if (gw == NULL)
		return;
	if (menu == 200) {   /* the pop-up menu (winkit's WK_POPUP) */
		if (item >= 0 && item < POP_MAX)
			command(gw, b->pop[item]);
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
	struct bwin *b = gw->b;
	struct browser_window_features f;
	char items[400];
	int n = 0;

	memset(&f, 0, sizeof(f));
	browser_window_get_features(gw->bw, x + gw->sx, y + gw->sy, &f);
	if (b->link != NULL) {
		nsurl_unref(b->link);
		b->link = NULL;
	}
	items[0] = '\0';
#define POP(label, c) do { strcat(items, label "\n"); b->pop[n++] = (c); } while (0)
	if (f.link != NULL) {
		b->link = nsurl_ref(f.link);
		POP("Open Link in New Tab", C_LINKTAB);
		POP("Open Link in New Window", C_LINKWIN);
		POP("Save Link As...", C_LINKSAVE);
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
	wkapp_popup(b->s.win, x, y, items);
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
			/* the middle button: a link in a new tab, behind */
			struct browser_window_features f;
			memset(&f, 0, sizeof(f));
			browser_window_get_features(gw->bw, px, py, &f);
			if (f.link != NULL) {
				create(nsurl_access(f.link), gw, true, false);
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

/* a key as NetSurf's: its editing and moving keys, or a character */
int c4ix_nskey(int code, int ch, int mods)
{
	bool ctrl = (mods & M_CTRL) != 0, shift = (mods & M_SHIFT) != 0;
	switch (code) {
	case K_BACK: return ctrl ? NS_KEY_DELETE_WORD_LEFT : NS_KEY_DELETE_LEFT;
	case K_DEL: return ctrl ? NS_KEY_DELETE_WORD_RIGHT : NS_KEY_DELETE_RIGHT;
	case K_TAB: return shift ? NS_KEY_SHIFT_TAB : NS_KEY_TAB;
	case K_ENTER: return NS_KEY_CR;
	case K_ESC: return NS_KEY_ESCAPE;
	case K_LEFT: return ctrl ? NS_KEY_WORD_LEFT : NS_KEY_LEFT;
	case K_RIGHT: return ctrl ? NS_KEY_WORD_RIGHT : NS_KEY_RIGHT;
	case K_UP: return NS_KEY_UP;
	case K_DOWN: return NS_KEY_DOWN;
	case K_PGUP: return NS_KEY_PAGE_UP;
	case K_PGDN: return NS_KEY_PAGE_DOWN;
	case K_HOME: return ctrl ? NS_KEY_TEXT_START : NS_KEY_LINE_START;
	case K_END: return ctrl ? NS_KEY_TEXT_END : NS_KEY_LINE_END;
	default: break;
	}
	if (!ctrl && ch >= 32 && ch != 127)
		return ch;
	return -1;
}

/* a key: the window's shortcuts first, then the page's keys; the
 * page's moving keys scroll the window when the page has no use for
 * them */
static void key(struct gui_window *gw, int code, int ch, int mods)
{
	struct bwin *b = gw->b;
	bool ctrl = (mods & M_CTRL) != 0, shift = (mods & M_SHIFT) != 0, alt = (mods & M_ALT) != 0;
	int k, step = 40, page = b->s.h - 40;

	if (ctrl && !alt) {
		switch (code) {
		case 'N': command(gw, C_NEWWIN); return;
		case 'T': command(gw, C_NEWTAB); return;
		case 'O': command(gw, C_OPENFILE); return;
		case 'L': command(gw, C_OPENLOC); return;
		case 'S': command(gw, C_SAVEPAGE); return;
		case 'W': command(gw, shift ? C_CLOSE : C_CLOSETAB); return;
		case 'Q': command(gw, C_QUIT); return;
		case 'X': command(gw, C_CUT); return;
		case 'C': command(gw, C_COPY); return;
		case 'V': command(gw, C_PASTE); return;
		case 'A': command(gw, C_SELALL); return;
		case 'R': command(gw, C_RELOAD); return;
		case 'H': command(gw, C_GLOBALHIST); return;
		case 'D': command(gw, C_ADDBOOK); return;
		case 'B': command(gw, C_BOOKMARKS); return;
		case 'J': command(gw, C_DOWNLOADS); return;
		case 'Z': browser_window_key_press(gw->bw, shift ? NS_KEY_REDO : NS_KEY_UNDO); return;
		case 'Y': browser_window_key_press(gw->bw, NS_KEY_REDO); return;
		case K_EQUALS: case K_PLUS: command(gw, C_ZIN); return;
		case K_DASH: case K_MINUS: command(gw, C_ZOUT); return;
		case K_0: command(gw, C_ZNORM); return;
		case K_TAB: case K_PGDN: case K_PGUP:
			/* the next tab, or the one before */
			if (b->ntabs > 1)
				to_front(b, (b->front + ((code == K_PGUP || (code == K_TAB && shift)) ? b->ntabs - 1 : 1)) % b->ntabs);
			return;
		case K_F4: command(gw, C_CLOSETAB); return;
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
	if (code == K_F5) {
		command(gw, C_RELOAD);
		return;
	}
	k = c4ix_nskey(code, ch, mods);
	if (k < 0)
		return;
	if (browser_window_key_press(gw->bw, k))
		return;
	switch (k) {
	case NS_KEY_ESCAPE: if (gw->throbbing) command(gw, C_STOP); break;
	case NS_KEY_LEFT: case NS_KEY_WORD_LEFT: scroll_by(gw, -step, 0); break;
	case NS_KEY_RIGHT: case NS_KEY_WORD_RIGHT: scroll_by(gw, step, 0); break;
	case NS_KEY_UP: scroll_by(gw, 0, -step); break;
	case NS_KEY_DOWN: scroll_by(gw, 0, step); break;
	case NS_KEY_PAGE_UP: scroll_by(gw, 0, -page); break;
	case NS_KEY_PAGE_DOWN: scroll_by(gw, 0, page); break;
	case NS_KEY_LINE_START: case NS_KEY_TEXT_START: scroll_to(gw, 0, 0); break;
	case NS_KEY_LINE_END: case NS_KEY_TEXT_END: scroll_to(gw, 0, INT_MAX / 2); break;
	case ' ': scroll_by(gw, 0, shift ? -page : page); break;
	default: break;
	}
}

static void widget(struct bwin *b, int id, int what, int value, const char *text)
{
	struct gui_window *gw = front(b);
	if (gw == NULL)
		return;
	if (id == W_TABS) {
		if (what == WV_TAB)
			to_front(b, value);
		else if (what == WV_TABCLOSE && value >= 0 && value < b->ntabs)
			browser_window_destroy(b->tab[value]->bw);
		else if (what == WV_TABNEW)
			command(gw, C_NEWTAB);
	} else if (what == WV_PRESS) {
		switch (id) {
		case W_BACK: command(gw, C_BACK); break;
		case W_FORWARD: command(gw, C_FORWARD); break;
		case W_RELOAD: command(gw, gw->throbbing ? C_STOP : C_RELOAD); break;
		case W_HOME: command(gw, C_HOME); break;
		default: break;
		}
	} else if (id == W_URL && what == WV_ENTER) {
		if (text[0] != '\0')
			c4ix_navigate(gw, text);
	} else if (id == W_URL && what == WV_ESCAPE) {
		show_url(gw);   /* the field as the page is */
	}
}

static void dialog(struct bwin *b, int id, int result, char *text)
{
	struct gui_window *gw = front(b);
	char buf[WKAPP_REC_MAX + 8];
	if (id == D_SETTINGS) {
		prefs_answer(result, text);
		return;
	}
	if (gw == NULL || result != D_YES || text[0] == '\0')
		return;
	if (id == D_OPEN) {
		snprintf(buf, sizeof(buf), "file://%s", text);
		c4ix_navigate(gw, buf);
	} else if (id == D_SAVE && save_url != NULL) {
		free(download_save_as);
		download_save_as = strdup(text);
		browser_window_navigate(gw->bw, save_url, NULL, BW_NAVIGATE_DOWNLOAD, NULL, NULL, NULL);
	}
}

/* what the desktop said, all of it; false once it has gone */
static bool events(void)
{
	int ev[8], k;
	struct bwin *b;
	struct gui_window *gw;

	while ((k = wkapp_poll(ev, evtext, sizeof(evtext))) != 0) {
		if (k < 0)
			return false;
		b = bwin_of(ev[0]);
		if (b == NULL) {
			if (!download_event(k, ev, evtext))
				corewin_event(k, ev, evtext);
			continue;
		}
		gw = front(b);
		if (gw == NULL)
			continue;
		switch (k) {
		case WE_SIZE:
			surf_size_event(&b->s, ev[1], ev[2]);
			break;
		case WE_READ:
			b->s.waiting = false;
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
			menu_picked(b, ev[1], ev[2]);
			break;
		case WE_PASTE:
			free(clip);
			clip_len = strlen(evtext);
			clip = strdup(evtext);
			browser_window_key_press(gw->bw, NS_KEY_PASTE);
			break;
		case WE_WIDGET:
			widget(b, ev[1], ev[2], ev[3], evtext);
			break;
		case WE_SCROLL:
			if (ev[1] == 0)
				scroll_to(gw, gw->sx + gw->panx, ev[2]);
			else
				scroll_to(gw, ev[2], gw->sy + gw->pany);
			break;
		case WE_DIALOG:
			dialog(b, ev[1], ev[2], evtext);
			break;
		case WE_CLOSE:
			command(gw, C_CLOSE);
			break;
		case WE_GONE:
			b->s.win = -b->s.win;   /* nothing more goes to it */
			command(gw, C_CLOSE);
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
	struct bwin *b;
	int t;
	bool more;

	while (!quitting && bwins != NULL) {
		if (c4ix_desktop && !events())
			break;
		t = schedule_run();
		more = false;
		for (b = bwins; b != NULL; b = b->next) {
			paint(b);
			if (pending(b) && surf_ready(&b->s))
				more = true;
		}
		if (c4ix_desktop) {
			download_paint();
			if (corewin_paint())
				more = true;
		}
		if (shot_file != NULL && shot_ready && !more && (t < 0 || t > 1000)) {
			write_shot(&bwins->s, shot_file);
			break;
		}
		if (more)
			t = 0;
		if (c4ix_desktop) {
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

static struct bwin *bwin_new(void)
{
	struct bwin *b = calloc(1, sizeof(struct bwin));
	int win = 0;
	if (b == NULL)
		return NULL;
	if (c4ix_desktop) {
		win = wkapp_window(fewidth, feheight, WF_RESIZABLE, "NetSurf");
		if (win == 0) {
			free(b);
			return NULL;
		}
	}
	if (!surf_init(&b->s, win, fewidth, feheight)) {
		if (win)
			wkapp_close(win);
		free(b);
		return NULL;
	}
	b->pointer = P_ARROW;
	if (win)
		open_chrome(b);
	b->next = bwins;
	bwins = b;
	return b;
}

static void bwin_free(struct bwin *b)
{
	struct bwin **p;
	for (p = &bwins; *p != NULL; p = &(*p)->next)
		if (*p == b) {
			*p = b->next;
			break;
		}
	if (b->s.win > 0)
		wkapp_close(b->s.win);
	if (b->link != NULL)
		nsurl_unref(b->link);
	free(b->status);
	free(b->tabtext);
	surf_free(&b->s);
	free(b);
}

static struct gui_window *
gui_window_create(struct browser_window *bw, struct gui_window *existing, gui_window_create_flags flags)
{
	struct gui_window *gw;
	struct bwin *b = NULL;

	if ((flags & GW_CREATE_TAB) && existing != NULL && existing->b->ntabs < MAX_TABS)
		b = existing->b;
	else if ((b = bwin_new()) == NULL)
		return NULL;
	gw = calloc(1, sizeof(struct gui_window));
	if (gw == NULL) {
		if (b->ntabs == 0)
			bwin_free(b);
		return NULL;
	}
	gw->bw = bw;
	gw->b = b;
	b->tab[b->ntabs++] = gw;
	if (b->ntabs == 1 || (flags & GW_CREATE_FOREGROUND))
		to_front(b, b->ntabs - 1);
	else
		sync_tabs(b);
	if (flags & GW_CREATE_FOCUS_LOCATION && in_front(gw))
		command(gw, C_OPENLOC);
	return gw;
}

static void gui_window_destroy(struct gui_window *gw)
{
	struct bwin *b = gw->b;
	int k, was = b->front;

	corewin_forget(gw);
	for (k = 0; k < b->ntabs && b->tab[k] != gw; k++)
		;
	if (k < b->ntabs) {
		memmove(&b->tab[k], &b->tab[k + 1], (b->ntabs - k - 1) * sizeof(b->tab[0]));
		b->ntabs--;
	}
	free(gw->title);
	free(gw->status);
	free(gw);
	if (b->ntabs == 0) {
		bwin_free(b);
		return;
	}
	if (k == was) {
		/* the next takes its place in front, or the last */
		to_front(b, k < b->ntabs ? k : b->ntabs - 1);
		return;
	}
	if (k < was)
		b->front = was - 1;
	sync_tabs(b);
}

static nserror gui_window_invalidate(struct gui_window *gw, const struct rect *rect)
{
	if (rect == NULL)
		queue_redraw(gw, 0, 0, gw->b->s.w, gw->b->s.h);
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
	*width = view_w(gw);
	*height = view_h(gw);
	return NSERROR_OK;
}

static void gui_window_set_title(struct gui_window *gw, const char *title)
{
	free(gw->title);
	gw->title = strdup(title);
	sync_tabs(gw->b);
}

static nserror gui_window_set_url(struct gui_window *gw, nsurl *url)
{
	if (in_front(gw) && gw->b->s.win > 0) {
		wkapp_widget(gw->b->s.win, W_URL, WW_FIELD, 0, 0, 0, 1, (char *)nsurl_access(url));
		sync_buttons(gw->b);
	}
	return NSERROR_OK;
}

static void gui_window_set_status(struct gui_window *gw, const char *text)
{
	/* a shot (-s) has no status line */
	c4ix_set_status(gw, text);
}

static void gui_window_set_pointer(struct gui_window *gw, gui_pointer_shape shape)
{
	struct bwin *b = gw->b;
	int p;
	switch (shape) {
	case GUI_POINTER_POINT: p = P_HAND; break;
	case GUI_POINTER_CARET: p = P_TEXT; break;
	case GUI_POINTER_MOVE: p = P_MOVE; break;
	case GUI_POINTER_WAIT: case GUI_POINTER_PROGRESS: p = P_WAIT; break;
	case GUI_POINTER_CROSS: p = P_CROSS; break;
	default: p = P_ARROW; break;
	}
	if (b->s.win <= 0 || !in_front(gw) || p == b->pointer)
		return;
	b->pointer = p;
	wkapp_pointer(b->s.win, p);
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
		if (in_front(gw))
			sync_bars(gw->b);
		break;
	case GW_EVENT_REMOVE_CARET:
		remove_caret(gw);
		break;
	case GW_EVENT_START_THROBBER:
		gw->throbbing = true;
		if (in_front(gw))
			sync_buttons(gw->b);
		break;
	case GW_EVENT_STOP_THROBBER:
		gw->throbbing = false;
		shot_ready = true;
		if (in_front(gw))
			sync_buttons(gw->b);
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
	if (c4ix_desktop)
		wkapp_copy(clip, (int)length);
}

static struct gui_clipboard_table c4ix_clipboard_table = {
	.get = gui_get_clipboard,
	.set = gui_set_clipboard,
};

static void gui_quit(void)
{
	/* not framebuffer_finalise(): each window's surface went with it */
	char *p = c4ix_path("URLs");
	urldb_save_cookies(nsoption_charp(cookie_jar));
	if (p != NULL && !shot_file)
		urldb_save(p);
	free(p);
}

static struct gui_misc_table c4ix_misc_table = {
	.schedule = framebuffer_schedule,
	.quit = gui_quit,
};

/* ---- starting ---- */

static nserror set_defaults(struct nsoption_s *defaults)
{
	char *c = c4ix_path("Cookies");
	if (c == NULL)
		return NSERROR_NOMEM;
	nsoption_setnull_charp(cookie_file, strdup(c));
	nsoption_setnull_charp(cookie_jar, c);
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
	char *options, *messages, *p;
	nserror ret;
	struct netsurf_table c4ix_table = {
		.misc = &c4ix_misc_table,
		.window = &c4ix_window_table,
		.clipboard = &c4ix_clipboard_table,
		.download = NULL,
		.fetch = NULL,
		.utf8 = NULL,
		.bitmap = NULL,
		.layout = NULL,
	};
	c4ix_table.download = c4ix_download_table;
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
		c4ix_desktop = true;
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
	/* the global history and the bookmarks: not for a shot */
	if (shot_file == NULL && (p = c4ix_path("URLs")) != NULL) {
		urldb_load(p);
		free(p);
	}
	if (shot_file == NULL && (p = c4ix_path("Hotlist")) != NULL) {
		char *dir = c4ix_path("");
		if (dir != NULL)
			c4ix_mkdirs(dir);
		free(dir);
		hotlist_init(p, p);
		free(p);
	}

	ret = create(feurl, NULL, false, true);
	if (ret != NSERROR_OK)
		fprintf(stderr, "netsurf: %s\n", messages_get_errorcode(ret));
	else
		run();
	/* windows the core still has */
	corewin_close_all();
	download_close();
	while (bwins != NULL && bwins->ntabs > 0)
		browser_window_destroy(bwins->tab[0]->bw);
	if (c4ix_desktop)
		wkapp_flush();
	if (shot_file == NULL)
		hotlist_fini();
	if (save_url != NULL)
		nsurl_unref(save_url);
	save_url = NULL;

	netsurf_exit();
	fb_font_finalise();
	nsoption_finalise(nsoptions, nsoptions_default);
	nslog_finalise();
	return 0;
}
