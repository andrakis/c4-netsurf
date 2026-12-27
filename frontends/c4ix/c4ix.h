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

/* The C4IX front end's parts (gui.c says what it is): the browser windows
 * and the loop (gui.c), downloads (download.c), Settings (prefs.c), and
 * the core's own windows -- history, bookmarks, cookies (corewin.c). */

#ifndef NETSURF_C4IX_H
#define NETSURF_C4IX_H

#include <stdbool.h>
#include <libnsfb.h>

#include "utils/errors.h"

/* wkapp's declarations: its functions are gui.c's (wkapp.h includes
 * wkapp.c there, or stubs them for the gcc build) */
#ifndef __C4IX_WKAPP_H
#define C4IX_SHARED 1
#include "wkapp.h"
#endif

struct gui_window;
struct browser_window;
struct gui_download_table;
struct nsurl;

/* dialogs the windows ask for (WA_DIALOG's ids) */
enum { D_OPEN = 1, D_SAVE = 2, D_SETTINGS = 3 };
enum { D_NO = 0, D_YES = 1, D_APPLY = 2 };   /* an answer: winkit's WK_NO, WK_YES, Apply */

/* the desktop's key codes (the browser's keyCodes) and modifiers */
enum { K_BACK = 8, K_TAB = 9, K_ENTER = 13, K_ESC = 27, K_PGUP = 33, K_PGDN = 34,
       K_END = 35, K_HOME = 36, K_LEFT = 37, K_UP = 38, K_RIGHT = 39, K_DOWN = 40,
       K_DEL = 46, K_0 = 48, K_F4 = 115, K_F5 = 116, K_PLUS = 107, K_MINUS = 109,
       K_EQUALS = 187, K_DASH = 189,
       M_SHIFT = 1, M_CTRL = 2, M_ALT = 4 };

/* A surface of the program's that a desktop window shows (wkapp's
 * WA_SURFACE): its memory a libnsfb RAM surface, what is to be drawn of it,
 * and the frame not yet read */
struct surf {
	int win;                /* the desktop's window (0: none, -s) */
	nsfb_t *nsfb;
	int w, h;               /* its size: the pane's */
	int nw, nh;             /* a size the desktop gave, not taken yet */
	bool sized;             /* the desktop has said its size */
	bool waiting;           /* presented, not read yet */
	bool redraw;            /* the box needs drawing */
	int x0, y0, x1, y1;
};
bool surf_init(struct surf *s, int win, int w, int h);
void surf_free(struct surf *s);
void surf_lend(struct surf *s);
bool surf_take_size(struct surf *s);           /* true: its size changed */
void surf_queue(struct surf *s, int x0, int y0, int x1, int y1);
bool surf_ready(struct surf *s);               /* may be drawn into now */
void surf_present(struct surf *s, bool all);
void surf_size_event(struct surf *s, int w, int h);

/* gui.c's */
extern bool c4ix_desktop;
extern struct gui_download_table *c4ix_download_table;
char *c4ix_path(const char *leaf);             /* ~/.netsurf/LEAF (no HOME: /tmp's), malloc's */
char *c4ix_downloads_dir(void);                /* malloc's */
void c4ix_mkdirs(const char *path);            /* PATH's folders, as mkdir -p */
int c4ix_nskey(int code, int ch, int mods);    /* a key as NetSurf's (NS_KEY_*, UCS4), or -1 */
void c4ix_redraw_all(void);                    /* every page laid out again and drawn */
void c4ix_set_status(struct gui_window *gw, const char *text);
void c4ix_navigate(struct gui_window *gw, const char *text);
struct browser_window *c4ix_bw(struct gui_window *gw);
void c4ix_new_window(const char *url);

/* download.c's */
void download_open_window(void);
bool download_event(int kind, int *ev, const char *text);
void download_paint(void);
void download_close(void);
extern char *download_save_as;                 /* the next download's path, from Save As */

/* prefs.c's */
void prefs_open(int win);
void prefs_answer(int result, char *text);
nserror c4ix_choices_write(void);

/* corewin.c's: the core's windows on app windows */
enum cw_kind { CW_GLOBAL, CW_HOTLIST, CW_COOKIES, CW_LOCAL };
void corewin_open(enum cw_kind kind, struct gui_window *gw);
bool corewin_event(int kind, int *ev, const char *text);
bool corewin_paint(void);                      /* true: more to draw and nothing to wait for */
void corewin_close_all(void);
void corewin_forget(struct gui_window *gw);    /* its local history window goes with it */

#endif
