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
 * NetSurf, c4/README.md; c4's plan-fonts F2).
 *
 * The faces are .c4f files (c4's ports/fonts: Liberation and DejaVu), and
 * the font list is every NAME.map beside them: a line a face (its file,
 * family, style, weight, italic and monospaced), the names pages use for a
 * family (alias|Arial|Liberation Sans), and the families each generic one
 * takes, in order (generic|serif|10|Liberation Serif). They are found in
 * c4ix/ or in a folder of the resource path (/usr/share/fonts/c4ix on C4IX),
 * the first that has a .map; a face is read the first time a character of
 * it is needed.
 *
 * Text takes the page's families in order (by name, or by an alias), else
 * its generic family's list; of a family, the face nearest in slant and
 * weight. A character that face has not got comes from the next of the
 * generic family's list, then from any face that has it, then from the
 * internal bitmap font (font_internal.c). Glyphs are filled by c4's
 * src/c4pc/c4f.c, included here, every step integer arithmetic, so that
 * C4IX's NetSurf (c4lc) and gcc's (c4's test-netsurf) draw a page the same,
 * to the byte. */

#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>

#include <libnsfb.h>
#include <libnsfb_plot.h>
#include <libwapcaplet/libwapcaplet.h>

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

/* ---- the font list ---- */

struct face {
	char file[64], family[64];
	int weight, italic;
	int state;              /* 0 not read yet, 1 read, -1 could not be */
	c4f_face f;
	unsigned char *data;
};
struct alias { char name[64], family[64]; };
struct generic { int kind, prio; char family[64]; };

#define MAXFACES 64
#define MAXALIASES 64
#define MAXGENERIC 64
static struct face faces[MAXFACES];
static int nfaces;
static struct alias aliases[MAXALIASES];
static int naliases;
static struct generic generics[MAXGENERIC];
static int ngenerics;
static char fontdir[512];

/* the generic families, as plot_font_generic_family_t has them */
static int generic_kind(const char *s)
{
	if (!strcasecmp(s, "sans-serif")) return PLOT_FONT_FAMILY_SANS_SERIF;
	if (!strcasecmp(s, "serif")) return PLOT_FONT_FAMILY_SERIF;
	if (!strcasecmp(s, "monospace")) return PLOT_FONT_FAMILY_MONOSPACE;
	if (!strcasecmp(s, "cursive")) return PLOT_FONT_FAMILY_CURSIVE;
	if (!strcasecmp(s, "fantasy")) return PLOT_FONT_FAMILY_FANTASY;
	return -1;
}

static void copy(char *dst, const char *src, size_t n)
{
	size_t k = strlen(src);
	if (k >= n) k = n - 1;
	memcpy(dst, src, k);
	dst[k] = '\0';
}

/* a line's fields, split at its | (in place) */
static int fields(char *line, char **f, int max)
{
	int n = 0;
	char *s = line;
	while (n < max) {
		f[n++] = s;
		s = strchr(s, '|');
		if (s == NULL)
			break;
		*s++ = '\0';
	}
	return n;
}

static void read_map(const char *path)
{
	FILE *fp = fopen(path, "r");
	char line[512], *f[8];
	int n, k;
	if (fp == NULL)
		return;
	while (fgets(line, sizeof(line), fp) != NULL) {
		k = strlen(line);
		while (k > 0 && (line[k - 1] == '\n' || line[k - 1] == '\r'))
			line[--k] = '\0';
		if (line[0] == '#' || line[0] == '\0')
			continue;
		n = fields(line, f, 8);
		if (n >= 7 && !strcmp(f[0], "face") && nfaces < MAXFACES) {
			struct face *fc = &faces[nfaces++];
			memset(fc, 0, sizeof(*fc));
			copy(fc->file, f[1], sizeof(fc->file));
			copy(fc->family, f[2], sizeof(fc->family));
			fc->weight = atoi(f[4]);
			fc->italic = atoi(f[5]) != 0;
		} else if (n >= 3 && !strcmp(f[0], "alias") && naliases < MAXALIASES) {
			copy(aliases[naliases].name, f[1], 64);
			copy(aliases[naliases].family, f[2], 64);
			naliases++;
		} else if (n >= 4 && !strcmp(f[0], "generic") && ngenerics < MAXGENERIC &&
			   generic_kind(f[1]) >= 0) {
			generics[ngenerics].kind = generic_kind(f[1]);
			generics[ngenerics].prio = atoi(f[2]);
			copy(generics[ngenerics].family, f[3], 64);
			ngenerics++;
		}
	}
	fclose(fp);
}

static bool ends_with(const char *s, const char *t)
{
	size_t a = strlen(s), b = strlen(t);
	return a >= b && !strcmp(s + a - b, t);
}

/* the .map files of DIR, read in their names' order; false when it has none */
static bool read_maps(const char *dir)
{
	DIR *d = opendir(dir);
	struct dirent *e;
	char names[16][128], path[700], t[128];
	int n = 0, i, j;
	if (d == NULL)
		return false;
	while ((e = readdir(d)) != NULL && n < 16)
		if (ends_with(e->d_name, ".map") && strlen(e->d_name) < sizeof(names[0]))
			copy(names[n++], e->d_name, sizeof(names[0]));
	closedir(d);
	if (n == 0)
		return false;
	for (i = 1; i < n; i++)
		for (j = i; j > 0 && strcmp(names[j - 1], names[j]) > 0; j--) {
			copy(t, names[j], sizeof(t));
			copy(names[j], names[j - 1], sizeof(names[j]));
			copy(names[j - 1], t, sizeof(names[j - 1]));
		}
	for (i = 0; i < n; i++) {
		snprintf(path, sizeof(path), "%s/%s", dir, names[i]);
		read_map(path);
	}
	copy(fontdir, dir, sizeof(fontdir));
	/* the generic lists by their order, each kind's lowest first */
	for (i = 1; i < ngenerics; i++)
		for (j = i; j > 0 && generics[j - 1].prio > generics[j].prio; j--) {
			struct generic g = generics[j];
			generics[j] = generics[j - 1];
			generics[j - 1] = g;
		}
	return true;
}

/* the face read, the first time */
static bool face_ready(int k)
{
	struct face *fc = &faces[k];
	char path[700];
	FILE *fp;
	long len;

	if (fc->state != 0)
		return fc->state > 0;
	fc->state = -1;
	snprintf(path, sizeof(path), "%s/%s", fontdir, fc->file);
	fp = fopen(path, "rb");
	if (fp == NULL)
		return false;
	fseek(fp, 0, SEEK_END);
	len = ftell(fp);
	fseek(fp, 0, SEEK_SET);
	fc->data = malloc(len > 0 ? len : 1);
	if (fc->data == NULL || fread(fc->data, 1, len, fp) != (size_t)len ||
	    !c4f_open(&fc->f, fc->data, len)) {
		fclose(fp);
		free(fc->data);
		fc->data = NULL;
		return false;
	}
	fclose(fp);
	fc->state = 1;
	return true;
}

/* the face of FAMILY nearest to the weight and slant asked for, or -1 */
static int nearest(const char *family, int weight, bool italic)
{
	int k, best = -1, score, bs = 0;
	for (k = 0; k < nfaces; k++) {
		if (strcasecmp(faces[k].family, family) != 0)
			continue;
		score = (faces[k].italic != italic) * 1000 + abs(faces[k].weight - weight);
		if (best < 0 || score < bs) {
			best = k;
			bs = score;
		}
	}
	return best;
}

static const char *unalias(const char *name)
{
	int k;
	for (k = 0; k < naliases; k++)
		if (!strcasecmp(aliases[k].name, name))
			return aliases[k].family;
	return name;
}

/* ---- a style's faces, in the order a character is looked for ---- */

#define CHAIN 24
struct chain {
	char key[256];
	int n;
	int face[CHAIN];
};
#define CHAINS 64
static struct chain chains[CHAINS];
static int chain_next;

static void chain_add(struct chain *c, int k)
{
	int i;
	if (k < 0 || c->n >= CHAIN)
		return;
	for (i = 0; i < c->n; i++)
		if (c->face[i] == k)
			return;
	c->face[c->n++] = k;
}

static const struct chain *chain_of(const plot_font_style_t *fs)
{
	char key[256];
	int at, i, k;
	bool italic = (fs->flags & FONTF_ITALIC) || (fs->flags & FONTF_OBLIQUE);
	int kind = fs->family == PLOT_FONT_FAMILY_CURSIVE || fs->family == PLOT_FONT_FAMILY_FANTASY ||
		   fs->family == PLOT_FONT_FAMILY_SERIF || fs->family == PLOT_FONT_FAMILY_MONOSPACE ?
		   (int)fs->family : PLOT_FONT_FAMILY_SANS_SERIF;
	struct chain *c;

	at = snprintf(key, sizeof(key), "%d|%d|%d", kind, fs->weight, italic);
	for (i = 0; fs->families != NULL && fs->families[i] != NULL && at < (int)sizeof(key) - 2; i++)
		at += snprintf(key + at, sizeof(key) - at, "|%.*s", (int)lwc_string_length(fs->families[i]),
			       lwc_string_data(fs->families[i]));
	for (i = 0; i < CHAINS; i++)
		if (chains[i].n > 0 && !strcmp(chains[i].key, key))
			return &chains[i];
	c = &chains[chain_next];
	chain_next = (chain_next + 1) % CHAINS;
	copy(c->key, key, sizeof(c->key));
	c->n = 0;
	/* the page's families, by name or alias */
	for (i = 0; fs->families != NULL && fs->families[i] != NULL; i++) {
		char name[128];
		size_t len = lwc_string_length(fs->families[i]);
		if (len >= sizeof(name))
			len = sizeof(name) - 1;
		memcpy(name, lwc_string_data(fs->families[i]), len);
		name[len] = '\0';
		chain_add(c, nearest(unalias(name), fs->weight, italic));
	}
	/* the generic family's, in order */
	for (i = 0; i < ngenerics; i++)
		if (generics[i].kind == kind)
			chain_add(c, nearest(generics[i].family, fs->weight, italic));
	/* and every other family's nearest */
	for (k = 0; k < nfaces; k++)
		chain_add(c, nearest(faces[k].family, fs->weight, italic));
	return c;
}

/* ---- sizes ---- */

/* the em in 1/64 pixels */
static int em64(const plot_font_style_t *fs)
{
	int v = (int)(((long long)fs->size * browser_get_dpi() * 64) / (72 * PLOT_STYLE_SCALE));
	return v < 64 ? 64 : v > 64 * 200 ? 64 * 200 : v;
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

/* the glyph of UCS4 from the first face of the chain that has it, filled
 * once; NULL when none has */
static const c4f_glyph *glyph(const struct chain *c, int em, uint32_t ucs4)
{
	const unsigned char *gl = NULL;
	uint32_t h, i;
	struct slot *sl;
	int k, face = -1;

	for (k = 0; k < c->n; k++)
		if (face_ready(c->face[k]) && (gl = c4f_find(&faces[c->face[k]].f, (int)ucs4)) != NULL) {
			face = c->face[k];
			break;
		}
	if (face < 0)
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
		if (!c4f_fill(&faces[face].f, gl, em, &sl->g)) {
			sl->g.a = NULL;
			sl->g.adv64 = c4f_advance64(&faces[face].f, gl, em);
		}
		nused++;
		return &sl->g;
	}
}

/* the internal font's size for this one: 1 or 2 */
static int fallback_scale(int em) { return em >= 64 * 24 ? 2 : 1; }

/* how far the pen goes after UCS4, in 1/64 pixels */
static int advance64(const struct chain *c, int em, uint32_t ucs4)
{
	const c4f_glyph *g;
	if (!codepoint_displayable(ucs4))
		return 0;
	g = glyph(c, em, ucs4);
	if (g != NULL)
		return g->adv64;
	return FB_FONT_WIDTH * fallback_scale(em) * 64;
}

/* ---- NetSurf's ---- */

bool fb_font_init(void)
{
	char dir[600];
	int k;
	/* each folder of the resource path: its c4ix/, then itself */
	for (k = 0; respaths != NULL && respaths[k] != NULL; k++) {
		char base[560];
		copy(base, respaths[k], sizeof(base));
		if (strlen(base) > 1 && base[strlen(base) - 1] == '/')
			base[strlen(base) - 1] = '\0';
		snprintf(dir, sizeof(dir), "%s/c4ix", base);
		if (read_maps(dir) || read_maps(base))
			break;
	}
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
	for (k = 0; k < nfaces; k++) {
		if (faces[k].state > 0)
			c4f_close(&faces[k].f);
		free(faces[k].data);
		faces[k].data = NULL;
		faces[k].state = 0;
	}
	nfaces = naliases = ngenerics = 0;
	return true;
}

/* the string drawn with its pen at (x, y), on the baseline */
nserror fb_c4_plot_text(nsfb_t *nsfb, const plot_font_style_t *fs, int x, int y, const char *text, size_t length)
{
	const struct chain *c = chain_of(fs);
	int em = em64(fs), pen = 0, px;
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
		g = glyph(c, em, ucs4);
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
	const struct chain *c = chain_of(fs);
	int em = em64(fs), pen = 0;
	size_t nxt = 0;
	while (nxt < length) {
		pen += advance64(c, em, utf8_to_ucs4(string + nxt, length - nxt));
		nxt = utf8_next(string, length, nxt);
	}
	*width = (pen + 32) >> 6;
	return NSERROR_OK;
}

/* the character boundary nearest X */
nserror fb_font_position(const plot_font_style_t *fs, const char *string, size_t length,
			 int x, size_t *char_offset, int *actual_x)
{
	const struct chain *c = chain_of(fs);
	int em = em64(fs), pen = 0, a;
	size_t nxt = 0;
	while (nxt < length) {
		a = advance64(c, em, utf8_to_ucs4(string + nxt, length - nxt));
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
	const struct chain *c = chain_of(fs);
	int em = em64(fs), pen = 0, last_space_x = 0;
	size_t nxt = 0, last_space_idx = 0;

	*actual_x = 0;
	while (nxt < length) {
		if (string[nxt] == ' ') {
			last_space_x = *actual_x;
			last_space_idx = nxt;
		}
		pen += advance64(c, em, utf8_to_ucs4(string + nxt, length - nxt));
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
