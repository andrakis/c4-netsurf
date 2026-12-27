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

/* Downloads (gui.c says what the front end is). What the core cannot show
 * goes straight to the downloads folder (~/Downloads, or Settings' folder),
 * under its own name, or name.1, name.2 when that is taken; Save As's goes
 * where the file box said. The Downloads window, an app window, opens with
 * the first and lists them all, the desktop drawing the list from a display
 * list of ours (WA_DRAW): each one's name, a bar of how much has come, and
 * its bytes and where it went, or what went wrong. Closed, it opens again
 * from Navigate > Downloads; the downloads go on without it. */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <nsutils/time.h>

#include "utils/errors.h"
#include "utils/nsurl.h"
#include "netsurf/download.h"
#include "desktop/download.h"

#include "c4ix/c4ix.h"

struct gui_download_window {
	download_context *ctx;
	FILE *f;
	char *path;
	char *name;
	unsigned long long got, total;
	int state;              /* 0 coming, 1 saved, 2 failed */
	char *error;
	struct gui_download_window *next;
};

char *download_save_as;
static struct gui_download_window *dls, **dls_end = &dls;
static int dl_win;                     /* the Downloads window (0: closed) */
static int dl_w = 460, dl_h = 120;     /* its size */
static bool dl_dirty;
static uint64_t dl_drawn;              /* when the list last went */
enum { DL_ROW = 46, DL_MS = 250 };

static bool exists(const char *p)
{
	struct stat st;
	return stat(p, &st) == 0;
}

static void open_window(void)
{
	if (dl_win != 0 || !c4ix_desktop)
		return;
	dl_win = wkapp_window(dl_w, dl_h, WF_RESIZABLE, "Downloads");
	dl_dirty = true;
}

void download_open_window(void)
{
	open_window();
	wkapp_raise(dl_win);
}

static struct gui_download_window *download_create(download_context *ctx, struct gui_window *parent)
{
	struct gui_download_window *dw;
	const char *name = download_context_get_filename(ctx);
	char *dir, *path;
	int k;

	dw = calloc(1, sizeof(*dw));
	if (dw == NULL)
		return NULL;
	if (name == NULL || name[0] == '\0')
		name = "download";
	if (download_save_as != NULL) {
		path = download_save_as;
		download_save_as = NULL;
	} else {
		dir = c4ix_downloads_dir();
		if (dir == NULL) {
			free(dw);
			return NULL;
		}
		c4ix_mkdirs(dir);
		path = malloc(strlen(dir) + strlen(name) + 16);
		if (path == NULL) {
			free(dir);
			free(dw);
			return NULL;
		}
		sprintf(path, "%s/%s", dir, name);
		for (k = 1; exists(path) && k < 1000; k++)
			sprintf(path, "%s/%s.%d", dir, name, k);
		free(dir);
	}
	dw->f = fopen(path, "wb");
	dw->path = path;
	dw->name = strdup(strrchr(path, '/') != NULL ? strrchr(path, '/') + 1 : path);
	dw->ctx = ctx;
	dw->total = download_context_get_total_length(ctx);
	*dls_end = dw;
	dls_end = &dw->next;
	if (dw->f == NULL) {
		dw->state = 2;
		dw->error = strdup("can't write the file");
		download_context_abort(ctx);
	}
	if (parent != NULL)
		c4ix_set_status(parent, "Downloading");
	open_window();
	dl_dirty = true;
	return dw;
}

static nserror download_data(struct gui_download_window *dw, const char *data, unsigned int size)
{
	if (dw->f == NULL)
		return NSERROR_SAVE_FAILED;
	if (fwrite(data, 1, size, dw->f) != size) {
		fclose(dw->f);
		dw->f = NULL;
		dw->state = 2;
		dw->error = strdup("can't write the file");
		dl_dirty = true;
		return NSERROR_SAVE_FAILED;
	}
	dw->got += size;
	dl_dirty = true;
	return NSERROR_OK;
}

static void download_error(struct gui_download_window *dw, const char *error_msg)
{
	if (dw->f != NULL)
		fclose(dw->f);
	dw->f = NULL;
	dw->state = 2;
	free(dw->error);
	dw->error = strdup(error_msg != NULL ? error_msg : "failed");
	dl_dirty = true;
}

static void download_done(struct gui_download_window *dw)
{
	if (dw->f != NULL) {
		fclose(dw->f);
		dw->f = NULL;
		if (dw->state == 0)
			dw->state = 1;
	}
	dw->ctx = NULL;   /* the core frees it */
	dl_dirty = true;
}

static struct gui_download_table download_table = {
	.create = download_create,
	.data = download_data,
	.error = download_error,
	.done = download_done,
};
struct gui_download_table *c4ix_download_table = &download_table;

/* ---- the Downloads window's list ---- */

static int *ops;
static int nops, capops;

static void put(int v)
{
	if (nops >= capops) {
		int c = capops ? capops * 2 : 512;
		int *o = realloc(ops, c * sizeof(int));
		if (o == NULL)
			return;
		ops = o;
		capops = c;
	}
	ops[nops++] = v;
}

/* window.h's ops, as WA_DRAW takes them: [len, op, numbers...] */
static void rect(int x, int y, int w, int h, int rgb)
{
	put(7); put('r'); put(x); put(y); put(w); put(h); put(rgb);
}
static void frame(int x, int y, int w, int h, int rgb)
{
	put(7); put('R'); put(x); put(y); put(w); put(h); put(rgb);
}
static void text(int x, int y, int rgb, int size, const char *s)
{
	int n = strlen(s), k, w;
	if (n > 200)
		n = 200;
	put(7 + (n + 3) / 4); put('t'); put(x); put(y); put(rgb); put(size); put(n);
	for (k = 0; k < n; k += 4) {
		w = (unsigned char)s[k];
		if (k + 1 < n) w |= (unsigned char)s[k + 1] << 8;
		if (k + 2 < n) w |= (unsigned char)s[k + 2] << 16;
		if (k + 3 < n) w |= (unsigned char)s[k + 3] << 24;
		put(w);
	}
}

/* N with commas */
static void commas(char *buf, unsigned long long n)
{
	char t[32];
	int len, k, o = 0;
	len = sprintf(t, "%llu", n);
	for (k = 0; k < len; k++) {
		buf[o++] = t[k];
		if ((len - k - 1) % 3 == 0 && k + 1 < len)
			buf[o++] = ',';
	}
	buf[o] = '\0';
}

static void draw_list(void)
{
	struct gui_download_window *dw;
	char line[700], a[32], b[32];
	int y = 8, bw = dl_w - 20;

	nops = 0;
	put(3); put('c'); put(0xffffff);
	if (dls == NULL)
		text(10, y, 0x808080, 12, "No downloads");
	for (dw = dls; dw != NULL; dw = dw->next) {
		text(10, y, 0x000000, 12, dw->name);
		frame(10, y + 17, bw, 8, 0x808080);
		if (dw->state == 1)
			rect(11, y + 18, bw - 2, 6, 0x2e9e3e);
		else if (dw->total > 0 && dw->state == 0)
			rect(11, y + 18, (int)((unsigned long long)(bw - 2) * (dw->got > dw->total ? dw->total : dw->got) / dw->total), 6, 0x3070d0);
		commas(a, dw->got);
		commas(b, dw->total);
		if (dw->state == 2)
			snprintf(line, sizeof(line), "Failed: %s", dw->error != NULL ? dw->error : "");
		else if (dw->state == 1)
			snprintf(line, sizeof(line), "%s bytes, saved to %s", a, dw->path);
		else if (dw->total > 0)
			snprintf(line, sizeof(line), "%s of %s bytes", a, b);
		else
			snprintf(line, sizeof(line), "%s bytes", a);
		text(10, y + 28, dw->state == 2 ? 0xc02020 : 0x505050, 11, line);
		y += DL_ROW;
	}
	wkapp_draw(dl_win, ops, nops);
}

/* the list sent again when it changed: a coming download's at most four
 * times a second */
void download_paint(void)
{
	uint64_t now;
	struct gui_download_window *dw;
	bool coming = false;
	if (dl_win <= 0 || !dl_dirty)
		return;
	for (dw = dls; dw != NULL; dw = dw->next)
		if (dw->state == 0)
			coming = true;
	nsu_getmonotonic_ms(&now);
	if (coming && now - dl_drawn < DL_MS)
		return;
	dl_drawn = now;
	dl_dirty = false;
	draw_list();
}

bool download_event(int kind, int *ev, const char *text)
{
	if (dl_win == 0 || ev[0] != dl_win)
		return false;
	switch (kind) {
	case WE_SIZE:
		dl_w = ev[1];
		dl_h = ev[2];
		dl_dirty = true;
		break;
	case WE_CLOSE:
		wkapp_close(dl_win);
		dl_win = 0;
		break;
	case WE_GONE:
		dl_win = 0;
		break;
	case WE_KEY:
		/* Esc closes it */
		if (ev[1] && ev[2] == K_ESC) {
			wkapp_close(dl_win);
			dl_win = 0;
		}
		break;
	default:
		break;
	}
	return true;
}

void download_close(void)
{
	if (dl_win > 0)
		wkapp_close(dl_win);
	dl_win = 0;
}
