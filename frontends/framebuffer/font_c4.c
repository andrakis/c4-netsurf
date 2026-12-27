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

/* Outline faces for the framebuffer plotters, with FB_USE_C4FONT (c4's
 * NetSurf, c4/README.md): the .c4f files c4's src/c4pc/mkfont.py writes
 * (Liberation Sans, Serif and Mono, each regular, bold, italic and bold
 * italic), found as c4ix/NAME.c4f or NAME.c4f along the resource path
 * (/usr/share/fonts on C4IX). A glyph is filled at the size asked with 4 x
 * 4 samples a pixel under the nonzero rule, as coverage (anti-aliased,
 * unhinted), and kept; the advance widths are the face's, in 1/64 pixels,
 * and a string's width and positions are what drawing it gives. A
 * character a face has not got, or a face not found, is the internal
 * bitmap font's (font_internal.c).
 *
 * Every step is integer arithmetic, so that C4IX's NetSurf (c4lc) and
 * gcc's (c4's test-netsurf) draw a page the same, to the byte. */

#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <libnsfb.h>
#include <libnsfb_plot.h>

#include "utils/utf8.h"
#include "utils/filepath.h"
#include "utils/nsoption.h"
#include "netsurf/utf8.h"
#include "netsurf/layout.h"
#include "netsurf/plot_style.h"
#include "netsurf/browser.h"

#include "framebuffer/findfile.h"
#include "framebuffer/font.h"

/* a face: its glyphs by character, their contours and points */
struct c4face {
	int upem;
	int n;
	const uint8_t *glyphs;  /* n x 12 bytes: character, advance, contours, first contour */
	int *cstart;            /* each contour's first point */
	const uint8_t *cnt;     /* each contour's points, u16 */
	const uint8_t *pts;     /* i16 x, y pairs */
	uint8_t *data;
};

static const char *face_names[] = {
	"sans", "sans-italic", "sans-bold", "sans-bolditalic",
	"serif", "serif-italic", "serif-bold", "serif-bolditalic",
	"mono", "mono-italic", "mono-bold", "mono-bolditalic",
};
#define NFACES 12
static struct c4face faces[NFACES];

static int u16le(const uint8_t *p) { return p[0] | (p[1] << 8); }
static int i16le(const uint8_t *p) { int v = u16le(p); return v >= 0x8000 ? v - 0x10000 : v; }
static uint32_t u32le(const uint8_t *p) { return p[0] | (p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

static bool load(struct c4face *f, const char *name)
{
	char leaf[64], *path;
	FILE *fp;
	long len;
	uint32_t ng, nc, np, k, at;

	snprintf(leaf, sizeof(leaf), "c4ix/%s.c4f", name);
	path = filepath_find(respaths, leaf);
	if (path == NULL) {
		snprintf(leaf, sizeof(leaf), "%s.c4f", name);
		path = filepath_find(respaths, leaf);
	}
	if (path == NULL)
		return false;
	fp = fopen(path, "rb");
	free(path);
	if (fp == NULL)
		return false;
	fseek(fp, 0, SEEK_END);
	len = ftell(fp);
	fseek(fp, 0, SEEK_SET);
	f->data = malloc(len > 0 ? len : 1);
	if (f->data == NULL || len < 24 || fread(f->data, 1, len, fp) != (size_t)len ||
	    memcmp(f->data, "C4F1", 4) != 0) {
		fclose(fp);
		free(f->data);
		f->data = NULL;
		return false;
	}
	fclose(fp);
	f->upem = u16le(f->data + 4);
	ng = u32le(f->data + 12);
	nc = u32le(f->data + 16);
	np = u32le(f->data + 20);
	at = 24;
	f->glyphs = f->data + at;
	at += ng * 12;
	f->cnt = f->data + at;
	at += (nc * 2 + 3) & ~3u;
	f->pts = f->data + at;
	if (f->upem <= 0 || at + np * 4 > (uint32_t)len) {
		free(f->data);
		f->data = NULL;
		return false;
	}
	f->cstart = malloc(sizeof(int) * (nc ? nc : 1));
	if (f->cstart == NULL) {
		free(f->data);
		f->data = NULL;
		return false;
	}
	for (k = 0, at = 0; k < nc; k++) {
		f->cstart[k] = at;
		at += u16le(f->cnt + 2 * k);
	}
	f->n = ng;
	return true;
}

/* the glyph's 12 bytes, or NULL */
static const uint8_t *find(const struct c4face *f, uint32_t ucs4)
{
	int lo = 0, hi = f->n - 1, mid;
	uint32_t c;
	while (lo <= hi) {
		mid = (lo + hi) / 2;
		c = u32le(f->glyphs + 12 * mid);
		if (c == ucs4)
			return f->glyphs + 12 * mid;
		if (c < ucs4)
			lo = mid + 1;
		else
			hi = mid - 1;
	}
	return NULL;
}

/* ---- sizes ---- */

/* the em in 1/64 pixels */
static int em64(const plot_font_style_t *fs)
{
	int v = (int)(((long long)fs->size * browser_get_dpi() * 64) / (72 * PLOT_STYLE_SCALE));
	return v < 64 ? 64 : v > 64 * 200 ? 64 * 200 : v;
}

static int face_of(const plot_font_style_t *fs)
{
	int k = 0;
	if (fs->family == PLOT_FONT_FAMILY_SERIF)
		k = 4;
	else if (fs->family == PLOT_FONT_FAMILY_MONOSPACE)
		k = 8;
	if ((fs->flags & FONTF_ITALIC) || (fs->flags & FONTF_OBLIQUE))
		k += 1;
	if (fs->weight >= 700)
		k += 2;
	return k;
}

/* a/b rounded, b > 0 */
static int div_round(int a, int b) { return a >= 0 ? (a + b / 2) / b : -((-a + b / 2) / b); }
static int div_floor(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
static int div_ceil(int a, int b) { return a >= 0 ? (a + b - 1) / b : -((-a) / b); }

/* ---- glyphs made, and kept ---- */

#define SS 4            /* samples a pixel, each way */
#define MAXDIM 256      /* pixels: a glyph bigger than this is not drawn */

struct cglyph {
	int x0, y0, w, h;   /* from the pen on the baseline, y down */
	int adv64;
	uint8_t *a;         /* w x h coverage; NULL: nothing to draw */
};
struct slot { int face, em, used; uint32_t ch; struct cglyph g; };
#define SLOTS 4096
static struct slot *tab;
static int nused;

static void flush_all(void)
{
	int i;
	for (i = 0; i < SLOTS; i++) {
		free(tab[i].g.a);
		tab[i].g.a = NULL;
		tab[i].used = 0;
	}
	nused = 0;
}

struct edge { int x0, y0, x1, y1, dir; };

/* the outline at EM, filled */
static void make(const struct c4face *f, const uint8_t *gl, int em, struct cglyph *g)
{
	int nc = u16le(gl + 6), c0 = u32le(gl + 8), c, k, n, st, ne, m;
	int minx = 0, maxx = 0, miny = 0, maxy = 0, any = 0, x0, y0, w, h;
	int row, sub, i, j, nx, wind, ca, cb, x, yc;
	struct edge *e;
	int *xs, *ds;
	int *acc;

	g->adv64 = div_round(u16le(gl + 4) * em, f->upem);
	g->a = NULL;
	g->x0 = g->y0 = g->w = g->h = 0;
	if (nc == 0)
		return;
	/* the bounds, in 1/64 pixels, y down */
	ne = 0;
	for (c = 0; c < nc; c++) {
		n = u16le(f->cnt + 2 * (c0 + c));
		st = f->cstart[c0 + c];
		ne += n;
		for (k = 0; k < n; k++) {
			int px = div_round(i16le(f->pts + 4 * (st + k)) * em, f->upem);
			int py = -div_round(i16le(f->pts + 4 * (st + k) + 2) * em, f->upem);
			if (!any || px < minx) minx = px;
			if (!any || px > maxx) maxx = px;
			if (!any || py < miny) miny = py;
			if (!any || py > maxy) maxy = py;
			any = 1;
		}
	}
	x0 = div_floor(minx, 64);
	y0 = div_floor(miny, 64);
	w = div_ceil(maxx, 64) - x0 + 1;
	h = div_ceil(maxy, 64) - y0 + 1;
	if (w <= 0 || h <= 0 || w > MAXDIM || h > MAXDIM)
		return;
	/* the edges, in 1/64 pixels from the box's corner */
	e = malloc(sizeof(*e) * (ne ? ne : 1));
	xs = malloc(sizeof(int) * (ne ? ne : 1));
	ds = malloc(sizeof(int) * (ne ? ne : 1));
	acc = malloc(sizeof(int) * w);
	g->a = malloc(w * h);
	if (e == NULL || xs == NULL || ds == NULL || acc == NULL || g->a == NULL) {
		free(e); free(xs); free(ds); free(acc); free(g->a);
		g->a = NULL;
		return;
	}
	m = 0;
	for (c = 0; c < nc; c++) {
		n = u16le(f->cnt + 2 * (c0 + c));
		st = f->cstart[c0 + c];
		for (k = 0; k < n; k++) {
			int a = st + k, b = st + (k + 1 == n ? 0 : k + 1);
			int ax = div_round(i16le(f->pts + 4 * a) * em, f->upem) - x0 * 64;
			int ay = -div_round(i16le(f->pts + 4 * a + 2) * em, f->upem) - y0 * 64;
			int bx = div_round(i16le(f->pts + 4 * b) * em, f->upem) - x0 * 64;
			int by = -div_round(i16le(f->pts + 4 * b + 2) * em, f->upem) - y0 * 64;
			if (ay == by)
				continue;
			if (ay < by) {
				e[m].x0 = ax; e[m].y0 = ay; e[m].x1 = bx; e[m].y1 = by; e[m].dir = 1;
			} else {
				e[m].x0 = bx; e[m].y0 = by; e[m].x1 = ax; e[m].y1 = ay; e[m].dir = -1;
			}
			m++;
		}
	}
	for (row = 0; row < h; row++) {
		memset(acc, 0, sizeof(int) * w);
		for (sub = 0; sub < SS; sub++) {
			yc = row * 64 + sub * (64 / SS) + (32 / SS);
			nx = 0;
			for (i = 0; i < m; i++) {
				if (yc < e[i].y0 || yc >= e[i].y1)
					continue;
				x = e[i].x0 + (yc - e[i].y0) * (e[i].x1 - e[i].x0) / (e[i].y1 - e[i].y0);
				/* in order by x, as they come */
				j = nx++;
				while (j > 0 && xs[j - 1] > x) {
					xs[j] = xs[j - 1];
					ds[j] = ds[j - 1];
					j--;
				}
				xs[j] = x;
				ds[j] = e[i].dir;
			}
			/* nonzero: inside while the winding is not 0; a sample is
			 * in when its centre is in [xa, xb) */
			wind = 0;
			for (i = 0; i + 1 < nx; i++) {
				wind += ds[i];
				if (wind == 0)
					continue;
				ca = div_ceil(xs[i] - 32 / SS, 64 / SS);
				cb = div_ceil(xs[i + 1] - 32 / SS, 64 / SS);
				if (ca < 0) ca = 0;
				if (cb > w * SS) cb = w * SS;
				for (k = ca; k < cb; k++)
					acc[k / SS]++;
			}
		}
		for (x = 0; x < w; x++) {
			int v = acc[x] * 255 / (SS * SS);
			g->a[row * w + x] = v > 255 ? 255 : v;
		}
	}
	free(e); free(xs); free(ds); free(acc);
	g->x0 = x0;
	g->y0 = y0;
	g->w = w;
	g->h = h;
}

/* the glyph of UCS4 in the face at EM, made once; NULL when the face
 * has not got it */
static const struct cglyph *glyph(int face, int em, uint32_t ucs4)
{
	const struct c4face *f = &faces[face];
	const uint8_t *gl;
	uint32_t h, i;
	struct slot *sl;

	if (f->data == NULL || (gl = find(f, ucs4)) == NULL)
		return NULL;
	if (tab == NULL) {
		tab = calloc(SLOTS, sizeof(*tab));
		if (tab == NULL)
			return NULL;
	}
	h = ((uint32_t)face * 2654435761u) ^ ((uint32_t)em * 40503u) ^ (ucs4 * 2246822519u);
	for (i = 0; i < SLOTS; i++) {
		sl = &tab[(h + i) & (SLOTS - 1)];
		if (!sl->used)
			break;
		if (sl->face == face && sl->em == em && sl->ch == ucs4)
			return &sl->g;
	}
	if (nused >= SLOTS * 3 / 4)
		flush_all();
	for (i = 0; ; i++) {
		sl = &tab[(h + i) & (SLOTS - 1)];
		if (sl->used)
			continue;
		sl->used = 1;
		sl->face = face;
		sl->em = em;
		sl->ch = ucs4;
		make(f, gl, em, &sl->g);
		nused++;
		return &sl->g;
	}
}

/* the internal font's size for this one: 1 or 2 */
static int fallback_scale(int em) { return em >= 64 * 24 ? 2 : 1; }

/* how far the pen goes after UCS4, in 1/64 pixels */
static int advance64(const plot_font_style_t *fs, int face, int em, uint32_t ucs4)
{
	const struct cglyph *g;
	if (!codepoint_displayable(ucs4))
		return 0;
	g = glyph(face, em, ucs4);
	if (g != NULL)
		return g->adv64;
	return FB_FONT_WIDTH * fallback_scale(em) * 64;
}

/* ---- NetSurf's ---- */

bool fb_font_init(void)
{
	int k;
	for (k = 0; k < NFACES; k++)
		load(&faces[k], face_names[k]);
	return true;
}

bool fb_font_finalise(void)
{
	int k;
	if (tab != NULL) {
		flush_all();
		free(tab);
		tab = NULL;
	}
	for (k = 0; k < NFACES; k++) {
		free(faces[k].data);
		free(faces[k].cstart);
		memset(&faces[k], 0, sizeof(faces[k]));
	}
	return true;
}

/* the string drawn with its pen at (x, y), on the baseline */
nserror fb_c4_plot_text(nsfb_t *nsfb, const plot_font_style_t *fs, int x, int y, const char *text, size_t length)
{
	int face = face_of(fs), em = em64(fs), pen = 0, px;
	size_t nxt = 0;
	uint32_t ucs4;
	const struct cglyph *g;
	nsfb_bbox_t loc;

	while (nxt < length) {
		ucs4 = utf8_to_ucs4(text + nxt, length - nxt);
		nxt = utf8_next(text, length, nxt);
		if (!codepoint_displayable(ucs4))
			continue;
		px = x + ((pen + 32) >> 6);
		g = glyph(face, em, ucs4);
		if (g != NULL) {
			if (g->a != NULL) {
				loc.x0 = px + g->x0;
				loc.y0 = y + g->y0;
				loc.x1 = loc.x0 + g->w;
				loc.y1 = loc.y0 + g->h;
				nsfb_plot_glyph8(nsfb, &loc, g->a, g->w, fs->foreground);
			}
			pen += g->adv64;
		} else {
			/* the internal font's, as its plotter puts it */
			int s = fallback_scale(em), w = FB_FONT_WIDTH * s, h = FB_FONT_HEIGHT * s;
			loc.x0 = px;
			loc.y0 = y - (h * 3) / 4 + 1;
			loc.x1 = loc.x0 + w;
			loc.y1 = loc.y0 + h;
			nsfb_plot_glyph1(nsfb, &loc, fb_get_glyph(ucs4, fb_get_font_style(fs), s),
					 FB_FONT_PITCH * s, fs->foreground);
			pen += w * 64;
		}
	}
	return NSERROR_OK;
}

nserror fb_font_width(const plot_font_style_t *fs, const char *string, size_t length, int *width)
{
	int face = face_of(fs), em = em64(fs), pen = 0;
	size_t nxt = 0;
	while (nxt < length) {
		pen += advance64(fs, face, em, utf8_to_ucs4(string + nxt, length - nxt));
		nxt = utf8_next(string, length, nxt);
	}
	*width = (pen + 32) >> 6;
	return NSERROR_OK;
}

/* the character boundary nearest X */
nserror fb_font_position(const plot_font_style_t *fs, const char *string, size_t length,
			 int x, size_t *char_offset, int *actual_x)
{
	int face = face_of(fs), em = em64(fs), pen = 0, a;
	size_t nxt = 0;
	while (nxt < length) {
		a = advance64(fs, face, em, utf8_to_ucs4(string + nxt, length - nxt));
		if (x * 64 < pen + a / 2)
			break;
		pen += a;
		nxt = utf8_next(string, length, nxt);
	}
	*actual_x = (pen + 32) >> 6;
	*char_offset = nxt;
	return NSERROR_OK;
}

/* where to split the string to fit X: at its last space that fits, else
 * where it no longer fits (font_internal.c's rule) */
static nserror fb_font_split(const plot_font_style_t *fs, const char *string, size_t length,
			     int x, size_t *char_offset, int *actual_x)
{
	int face = face_of(fs), em = em64(fs), pen = 0, last_space_x = 0;
	size_t nxt = 0, last_space_idx = 0;

	*actual_x = 0;
	while (nxt < length) {
		if (string[nxt] == ' ') {
			last_space_x = *actual_x;
			last_space_idx = nxt;
		}
		pen += advance64(fs, face, em, utf8_to_ucs4(string + nxt, length - nxt));
		*actual_x = (pen + 32) >> 6;
		if (*actual_x > x && last_space_idx != 0) {
			*actual_x = last_space_x;
			*char_offset = last_space_idx;
			return NSERROR_OK;
		}
		nxt = utf8_next(string, length, nxt);
	}
	*char_offset = nxt;
	return NSERROR_OK;
}

static struct gui_layout_table layout_table = {
	.width = fb_font_width,
	.position = fb_font_position,
	.split = fb_font_split,
};

struct gui_layout_table *framebuffer_layout_table = &layout_table;
