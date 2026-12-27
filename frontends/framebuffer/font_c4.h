/*
 * Copyright 2026 The c4 authors
 *
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/* Outline faces for the plotters (font_c4.c, FB_USE_C4FONT), the internal
 * font's glyphs (font_internal.h) their fallback */
#ifndef NETSURF_FB_FONT_C4_H
#define NETSURF_FB_FONT_C4_H

#include <libnsfb.h>

/* the string drawn with its pen at (x, y), on the baseline */
nserror fb_c4_plot_text(nsfb_t *nsfb, const struct plot_font_style *fs, int x, int y,
			const char *text, size_t length);

#endif
