/*
 * Copyright 2026 The c4 authors
 *
 * This file is part of libnsfb, http://www.netsurf-browser.org/
 * Licenced under the MIT License,
 *                http://www.opensource.org/licenses/mit-license.php
 */

/* The C4IX desktop's window as a libnsfb surface (c4/README.md).
 *
 * A program the desktop runs in a window draws through its own stdout
 * and reads its stdin (src/c4ix/include/window.h in c4): the window
 * takes 8-bit frames with a palette of 256 colours (win_fb), which the
 * desktop scales to the canvas, and tells the program when it has drawn
 * one (WIN_FRAME). So the surface is NSFB_FMT_I8 with libnsfb's own
 * 8-bit palette, which its plotters dither to. libnsfb's update calls
 * only mark the frame changed; a frame goes when the last one has been
 * drawn, so the window never queues them. The desktop draws the mouse
 * pointer itself, so this one plots none: NetSurf's would be a second.
 *
 * The canvas follows the window's size (win_resizable): each new size
 * comes as an NSFB_EVENT_RESIZE. Keys come as the desktop's key codes
 * and characters, and go to NetSurf as the keys fbtk's keymap would turn
 * back into those characters, with Shift or Ctrl around them as needed.
 */

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "libnsfb.h"
#include "libnsfb_plot.h"
#include "libnsfb_event.h"

#include "nsfb.h"
#include "surface.h"
#include "palette.h"
#include "plot.h"
#include "cursor.h"

#include "window.h"

struct c4ix_priv {
    int pal[256];               /* 0x00RRGGBB, as win_fb takes it */
    bool dirty;                 /* drawn into since the last frame went */
    bool waiting;               /* a frame went and is not drawn yet */
    nsfb_event_t queue[8];      /* what one window event becomes */
    int qhead, qlen;
};

static void queue(struct c4ix_priv *p, enum nsfb_event_type_e type, int key)
{
    nsfb_event_t *e;
    if (p->qlen >= 8)
        return;
    e = &p->queue[(p->qhead + p->qlen) % 8];
    e->type = type;
    e->value.keycode = key;
    p->qlen++;
}

static void queue_move(struct c4ix_priv *p, int x, int y)
{
    nsfb_event_t *e;
    if (p->qlen >= 8)
        return;
    e = &p->queue[(p->qhead + p->qlen) % 8];
    e->type = NSFB_EVENT_MOVE_ABSOLUTE;
    e->value.vector.x = x;
    e->value.vector.y = y;
    e->value.vector.z = 0;
    p->qlen++;
}

static void make_palette(nsfb_t *nsfb, struct c4ix_priv *p)
{
    int i, c;
    nsfb_palette_generate_nsfb_8bpp(nsfb->palette);
    for (i = 0; i < 256; i++) {
        c = nsfb->palette->data[i];             /* 0x00BBGGRR */
        p->pal[i] = ((c & 0xff) << 16) | (c & 0xff00) | ((c >> 16) & 0xff);
    }
}

static int c4ix_defaults(nsfb_t *nsfb)
{
    nsfb->width = WIN_W;
    nsfb->height = WIN_H;
    nsfb->format = NSFB_FMT_I8;
    select_plotters(nsfb);
    return 0;
}

static int c4ix_buffer(nsfb_t *nsfb)
{
    uint8_t *fbptr;
    nsfb->format = NSFB_FMT_I8;
    select_plotters(nsfb);
    fbptr = realloc(nsfb->ptr, nsfb->width * nsfb->height);
    if (fbptr == NULL)
        return -1;
    nsfb->ptr = fbptr;
    nsfb->linelen = nsfb->width;
    return 0;
}

static int c4ix_initialise(nsfb_t *nsfb)
{
    struct c4ix_priv *p;

    if (!win_here()) {
        /* the console: no desktop to draw in */
        return -1;
    }
    p = calloc(1, sizeof *p);
    if (p == NULL)
        return -1;
    nsfb->surface_priv = p;
    if (c4ix_buffer(nsfb) != 0)
        return -1;
    memset(nsfb->ptr, 0, nsfb->width * nsfb->height);
    if (!nsfb_palette_new(&nsfb->palette, nsfb->width))
        return -1;
    make_palette(nsfb, p);
    if (!win_open("NetSurf"))
        return -1;
    win_resizable();
    return 0;
}

static int
c4ix_set_geometry(nsfb_t *nsfb, int width, int height, enum nsfb_format_e format)
{
    struct c4ix_priv *p = nsfb->surface_priv;
    (void)format;
    if (width > 0)
        nsfb->width = width;
    if (height > 0)
        nsfb->height = height;
    if (p == NULL) {
        /* before initialise: only the numbers */
        nsfb->format = NSFB_FMT_I8;
        select_plotters(nsfb);
        nsfb->linelen = nsfb->width;
        return 0;
    }
    if (c4ix_buffer(nsfb) != 0)
        return -1;
    /* the dither's row buffers are as wide as the screen */
    nsfb_palette_free(nsfb->palette);
    nsfb->palette = NULL;
    if (!nsfb_palette_new(&nsfb->palette, nsfb->width))
        return -1;
    make_palette(nsfb, p);
    p->dirty = true;
    return 0;
}

static int c4ix_finalise(nsfb_t *nsfb)
{
    if (nsfb->surface_priv != NULL) {
        win_close();
        free(nsfb->surface_priv);
        nsfb->surface_priv = NULL;
    }
    free(nsfb->ptr);
    nsfb->ptr = NULL;
    return 0;
}

static void send_frame(nsfb_t *nsfb, struct c4ix_priv *p)
{
    if (!p->dirty || p->waiting)
        return;
    win_fb((char *)nsfb->ptr, nsfb->width, nsfb->height, nsfb->linelen, p->pal);
    win_present();       /* shown at present (op p), which flushes too */
    p->dirty = false;
    p->waiting = true;
}

/* a typed character as the key, and the Shift, fbtk's keymap wants for it */
static int key_for(int ch, bool *shift)
{
    static const char plain[] = " !\"#$&'()*+,-./0123456789:;<=>?@[\\]~_`";
    static const char shifted[] = "%^{|}";
    static const char base[] = "56[\\]";
    const char *s;

    *shift = false;
    if (ch >= 'a' && ch <= 'z')
        return ch;
    if (ch >= 'A' && ch <= 'Z') {
        *shift = true;
        return ch - 'A' + 'a';
    }
    if (ch > 0 && ch < 128 && (s = strchr(plain, ch)) != NULL)
        return ch;
    if (ch > 0 && ch < 128 && (s = strchr(shifted, ch)) != NULL) {
        *shift = true;
        return base[s - shifted];
    }
    return NSFB_KEY_UNKNOWN;
}

/* the desktop's key codes (the browser's keyCode) for keys with no character */
static int key_for_code(int code)
{
    switch (code) {
    case 8: return NSFB_KEY_BACKSPACE;
    case 9: return NSFB_KEY_TAB;
    case 13: return NSFB_KEY_RETURN;
    case 27: return NSFB_KEY_ESCAPE;
    case 33: return NSFB_KEY_PAGEUP;
    case 34: return NSFB_KEY_PAGEDOWN;
    case 35: return NSFB_KEY_END;
    case 36: return NSFB_KEY_HOME;
    case 37: return NSFB_KEY_LEFT;
    case 38: return NSFB_KEY_UP;
    case 39: return NSFB_KEY_RIGHT;
    case 40: return NSFB_KEY_DOWN;
    case 45: return NSFB_KEY_INSERT;
    case 46: return NSFB_KEY_DELETE;
    }
    return NSFB_KEY_UNKNOWN;
}

static void typed(struct c4ix_priv *p, int code, int ch, int mods)
{
    bool shift = false;
    int key = NSFB_KEY_UNKNOWN;

    if (ch >= 32 && ch != 127)
        key = key_for(ch, &shift);
    if (key == NSFB_KEY_UNKNOWN)
        key = key_for_code(code);
    if (key == NSFB_KEY_UNKNOWN)
        return;
    if (mods & WIN_CTRL) {
        /* Ctrl+letter: the letter itself, as fbtk's shortcuts read it */
        shift = false;
        if (key >= 'A' && key <= 'Z')
            key = key - 'A' + 'a';
        queue(p, NSFB_EVENT_KEY_DOWN, NSFB_KEY_LCTRL);
    }
    if (shift)
        queue(p, NSFB_EVENT_KEY_DOWN, NSFB_KEY_LSHIFT);
    queue(p, NSFB_EVENT_KEY_DOWN, key);
    queue(p, NSFB_EVENT_KEY_UP, key);
    if (shift)
        queue(p, NSFB_EVENT_KEY_UP, NSFB_KEY_LSHIFT);
    if (mods & WIN_CTRL)
        queue(p, NSFB_EVENT_KEY_UP, NSFB_KEY_LCTRL);
}

static int button_key(int b)
{
    return b == 1 ? NSFB_KEY_MOUSE_2 : b == 2 ? NSFB_KEY_MOUSE_3 : NSFB_KEY_MOUSE_1;
}

/* one window event into the queue; false when there was none */
static bool take_event(nsfb_t *nsfb, struct c4ix_priv *p)
{
    int ev[3], kind;
    nsfb_event_t *e;

    kind = win_poll(ev);
    switch (kind) {
    case WIN_NONE:
        return false;
    case -1:
        /* the window was closed */
        queue(p, NSFB_EVENT_CONTROL, 0);
        p->queue[(p->qhead + p->qlen - 1) % 8].value.controlcode = NSFB_CONTROL_QUIT;
        return true;
    case WIN_FRAME:
        p->waiting = false;
        send_frame(nsfb, p);
        return true;
    case WIN_MOVE:
        queue_move(p, ev[0], ev[1]);
        return true;
    case WIN_DOWN:
    case WIN_UP:
        queue_move(p, ev[0], ev[1]);
        queue(p, kind == WIN_DOWN ? NSFB_EVENT_KEY_DOWN : NSFB_EVENT_KEY_UP, button_key(ev[2]));
        return true;
    case WIN_KEY:
        typed(p, ev[0], ev[1], ev[2]);
        return true;
    case WIN_SIZE:
        if (ev[0] > 0 && ev[1] > 0 && (ev[0] != nsfb->width || ev[1] != nsfb->height) && p->qlen < 8) {
            e = &p->queue[(p->qhead + p->qlen) % 8];
            e->type = NSFB_EVENT_RESIZE;
            e->value.resize.w = ev[0];
            e->value.resize.h = ev[1];
            p->qlen++;
        }
        return true;
    }
    /* key releases (each key is pressed and let go above), menus, locked mice */
    return true;
}

static bool c4ix_input(nsfb_t *nsfb, nsfb_event_t *event, int timeout)
{
    struct c4ix_priv *p = nsfb->surface_priv;
    int waited = 0;

    if (p == NULL)
        return false;
    for (;;) {
        send_frame(nsfb, p);
        while (p->qlen == 0 && take_event(nsfb, p))
            ;
        if (p->qlen > 0) {
            *event = p->queue[p->qhead];
            p->qhead = (p->qhead + 1) % 8;
            p->qlen--;
            return true;
        }
        if (timeout == 0)
            return false;
        if (timeout > 0 && waited >= timeout) {
            event->type = NSFB_EVENT_CONTROL;
            event->value.controlcode = NSFB_CONTROL_TIMEOUT;
            return true;
        }
        win_sleep(10);
        waited += 10;
    }
}

static int c4ix_claim(nsfb_t *nsfb, nsfb_bbox_t *box)
{
    (void)nsfb;
    (void)box;
    return 0;
}

static int c4ix_update(nsfb_t *nsfb, nsfb_bbox_t *box)
{
    struct c4ix_priv *p = nsfb->surface_priv;
    (void)box;
    if (p != NULL) {
        p->dirty = true;
        send_frame(nsfb, p);
    }
    return 0;
}

static int c4ix_cursor(nsfb_t *nsfb, struct nsfb_cursor_s *cursor)
{
    /* the desktop draws the pointer */
    (void)nsfb;
    (void)cursor;
    return true;
}

const nsfb_surface_rtns_t c4ix_rtns = {
    .defaults = c4ix_defaults,
    .initialise = c4ix_initialise,
    .finalise = c4ix_finalise,
    .input = c4ix_input,
    .claim = c4ix_claim,
    .update = c4ix_update,
    .cursor = c4ix_cursor,
    .geometry = c4ix_set_geometry,
};

NSFB_SURFACE_DEF(c4ix, NSFB_SURFACE_C4IX, &c4ix_rtns)

/*
 * Local variables:
 *  c-basic-offset: 4
 *  tab-width: 8
 * End:
 */
