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

/* Settings (gui.c says what the front end is): the desktop's form dialog
 * (wkapp's WD_FORM), modal to the window that asked, on four pages --
 * General (the home page, the downloads folder), Content (images, adverts,
 * the font sizes), Privacy (Do Not Track, the referrer) and Network (a
 * proxy, the memory cache). OK and Apply set NetSurf's options, lay the
 * pages out again, and write ~/.netsurf/Choices, which NetSurf reads when
 * it starts. There is no JavaScript to turn on: the build has none. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "utils/errors.h"
#include "utils/nsoption.h"

#include "c4ix/c4ix.h"

/* the form's controls: their ids, the option each sets */
enum { F_HOME = 1, F_DL, F_IMG, F_BGIMG, F_ADS, F_FSIZE, F_FMIN, F_DNT, F_REF,
       F_PROXY, F_PHOST, F_PPORT, F_CACHE };

static void field(char *buf, size_t n, int id, const char *label, const char *v)
{
	size_t at = strlen(buf);
	snprintf(buf + at, n - at, "field|%d|%s|%s\n", id, label, v != NULL ? v : "");
}
static void check(char *buf, size_t n, int id, const char *label, bool v)
{
	size_t at = strlen(buf);
	snprintf(buf + at, n - at, "check|%d|%s|%d\n", id, label, v ? 1 : 0);
}
static void number(char *buf, size_t n, int id, const char *label, int v, int lo, int hi)
{
	size_t at = strlen(buf);
	snprintf(buf + at, n - at, "number|%d|%s|%d|%d-%d\n", id, label, v, lo, hi);
}
static void page(char *buf, size_t n, const char *name)
{
	size_t at = strlen(buf);
	snprintf(buf + at, n - at, "tab||%s\n", name);
}

void prefs_open(int win)
{
	char buf[4096], *dl = c4ix_downloads_dir();
	const char *home = nsoption_charp(homepage_url);
	size_t n = sizeof(buf);

	strcpy(buf, "Settings\n");
	page(buf, n, "General");
	field(buf, n, F_HOME, "Home page", home != NULL && home[0] != '\0' ? home : NETSURF_HOMEPAGE);
	field(buf, n, F_DL, "Downloads folder", dl);
	page(buf, n, "Content");
	check(buf, n, F_IMG, "Load images", nsoption_bool(foreground_images));
	check(buf, n, F_BGIMG, "Load background images", nsoption_bool(background_images));
	check(buf, n, F_ADS, "Hide adverts", nsoption_bool(block_advertisements));
	number(buf, n, F_FSIZE, "Font size (points)", (nsoption_int(font_size) + 5) / 10, 6, 48);
	number(buf, n, F_FMIN, "Minimum font size (points)", (nsoption_int(font_min_size) + 5) / 10, 0, 48);
	page(buf, n, "Privacy");
	check(buf, n, F_DNT, "Ask sites not to track me", nsoption_bool(do_not_track));
	check(buf, n, F_REF, "Send the referring page's address", nsoption_bool(send_referer));
	page(buf, n, "Network");
	check(buf, n, F_PROXY, "Use an HTTP proxy", nsoption_bool(http_proxy));
	field(buf, n, F_PHOST, "Proxy host", nsoption_charp(http_proxy_host));
	number(buf, n, F_PPORT, "Proxy port", nsoption_int(http_proxy_port), 1, 65535);
	number(buf, n, F_CACHE, "Memory cache (MB)", nsoption_int(memory_cache_size) / (1024 * 1024), 1, 512);
	free(dl);
	wkapp_dialog(win, D_SETTINGS, WD_FORM, WDF_APPLY, buf);
}

static char *dup_or_null(const char *v)
{
	return v[0] != '\0' ? strdup(v) : NULL;
}

/* the form's answer: ID=VALUE a line */
void prefs_answer(int result, char *text)
{
	char *line, *next, *eq, *dl;
	int id;

	if (result != D_YES && result != D_APPLY)
		return;
	for (line = text; line != NULL && *line != '\0'; line = next) {
		next = strchr(line, '\n');
		if (next != NULL)
			*next++ = '\0';
		eq = strchr(line, '=');
		if (eq == NULL)
			continue;
		*eq++ = '\0';
		id = atoi(line);
		switch (id) {
		case F_HOME: nsoption_set_charp(homepage_url, dup_or_null(eq)); break;
		case F_DL:
			/* the default is nothing kept: ~/Downloads as HOME has it then */
			nsoption_set_charp(c4ix_downloads, NULL);
			dl = c4ix_downloads_dir();
			if (dl != NULL && strcmp(dl, eq) != 0)
				nsoption_set_charp(c4ix_downloads, dup_or_null(eq));
			free(dl);
			break;
		case F_IMG: nsoption_set_bool(foreground_images, atoi(eq) != 0); break;
		case F_BGIMG: nsoption_set_bool(background_images, atoi(eq) != 0); break;
		case F_ADS: nsoption_set_bool(block_advertisements, atoi(eq) != 0); break;
		case F_FSIZE: if (atoi(eq) > 0) nsoption_set_int(font_size, atoi(eq) * 10); break;
		case F_FMIN: nsoption_set_int(font_min_size, atoi(eq) * 10); break;
		case F_DNT: nsoption_set_bool(do_not_track, atoi(eq) != 0); break;
		case F_REF: nsoption_set_bool(send_referer, atoi(eq) != 0); break;
		case F_PROXY: nsoption_set_bool(http_proxy, atoi(eq) != 0); break;
		case F_PHOST: nsoption_set_charp(http_proxy_host, dup_or_null(eq)); break;
		case F_PPORT: if (atoi(eq) > 0) nsoption_set_int(http_proxy_port, atoi(eq)); break;
		case F_CACHE: if (atoi(eq) > 0) nsoption_set_int(memory_cache_size, atoi(eq) * 1024 * 1024); break;
		default: break;
		}
	}
	c4ix_choices_write();
	c4ix_redraw_all();
}

/* ~/.netsurf/Choices: what differs from the defaults */
nserror c4ix_choices_write(void)
{
	char *dir = c4ix_path(""), *path = c4ix_path("Choices");
	nserror ret = NSERROR_NOT_FOUND;
	if (dir != NULL && path != NULL) {
		c4ix_mkdirs(dir);
		ret = nsoption_write(path, NULL, NULL);
	}
	free(dir);
	free(path);
	return ret;
}
