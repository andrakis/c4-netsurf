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
 * The faces are read and filled by c4's src/c4pc/c4f.c (plan-fonts),
 * included here, which c4pc's display shares: every step is integer
 * arithmetic, so that C4IX's NetSurf (c4lc) and gcc's (c4's test-netsurf)
 * draw a page the same, to the byte. */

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

#include "c4f.c"

/* the faces: by name, in face_of()'s order */
static const char *face_names[] = {
	"sans", "sans-italic", "sans-bold", "sans-bolditalic",
	"serif", "serif-italic", "serif-bold", "serif-bolditalic",
	"mono", "mono-italic", "mono-bold", "mono-bolditalic",
};
#define NFACES 12
static c4f_face faces[NFACES];
static unsigned char *face_data[NFACES];
static bool face_ok[NFACES];

static bool load(int k, const char *name)
{
	char leaf[64], *path;
	FILE *fp;
	long len;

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
	face_data[k] = malloc(len > 0 ? len : 1);
	if (face_data[k] == NULL || fread(face_data[k], 1, len, fp) != (size_t)len ||
	    !c4f_open(&faces[k], face_data[k], len)) {
		fclose(fp);
		free(face_data[k]);
		face_data[k] = NULL;
		return false;
	}
	fclose(fp);
	face_ok[k] = true;
	return true;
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


/* ---- glyphs filled, and kept ---- */

struct slot { int face, em, used; uint32_t ch; c4f_glyph g; };
#define SLOTS 4096
static struct slot *tab;
static int nused;

static void flush_all(void)
{
	int i;
	for (i = 0; i < SLOTS; i++) {
		c4f_glyph_free(&tab[i].g);
		tab[i].used = 0;
	}
	nused = 0;
}

/* the glyph of UCS4 in the face at EM, filled once; NULL when the face
 * has not got it */
static const c4f_glyph *glyph(int face, int em, uint32_t ucs4)
{
	const unsigned char *gl;
	uint32_t h, i;
	struct slot *sl;

	if (!face_ok[face] || (gl = c4f_find(&faces[face], (int)ucs4)) == NULL)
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
		if (!c4f_fill(&faces[face], gl, em, &sl->g)) {
			sl->g.a = NULL;
			sl->g.adv64 = c4f_advance64(&faces[face], gl, em);
		}
		nused++;
		return &sl->g;
	}
}

/* the internal font's size for this one: 1 or 2 */
static int fallback_scale(int em) { return em >= 64 * 24 ? 2 : 1; }

/* how far the pen goes after UCS4, in 1/64 pixels */
static int advance64(const plot_font_style_t *fs, int face, int em, uint32_t ucs4)
{
	const c4f_glyph *g;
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
		load(k, face_names[k]);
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
		if (face_ok[k])
			c4f_close(&faces[k]);
		free(face_data[k]);
		face_data[k] = NULL;
		face_ok[k] = false;
	}
	return true;
}

/* the string drawn with its pen at (x, y), on the baseline */
nserror fb_c4_plot_text(nsfb_t *nsfb, const plot_font_style_t *fs, int x, int y, const char *text, size_t length)
{
	int face = face_of(fs), em = em64(fs), pen = 0, px;
	size_t nxt = 0;
	uint32_t ucs4;
	const c4f_glyph *g;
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
