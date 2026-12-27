# NetSurf for C4IX

NetSurf 3.11 with a front end of C4IX's (`frontends/c4ix`), built by c4lc
against C4IX's libc, as C4IX's web browser: `/bin/netsurf`, Go >
Accessories > Web Browser (NetSurf), in a window of its own on the desktop,
with the desktop's menu bar, toolbar, status line and scroll bars. This is c4's port of it
(c4's `ports/README.md`), the branch `c4` of andrakis/c4-netsurf, on
release/3.11.

## What is here

- `libs/`: the libraries netsurf-all-3.11 bundles (libhubbub, libdom,
  libcss, libnsfb, libsvgtiny, libnslog, libparserutils, libwapcaplet,
  libnsutils, libnsbmp, libnsgif, libnspsl, libutf8proc), as the release
  has them, but for the commits below. Not their RISC OS ones.
- What their makefiles and NetSurf's would make at build time, made once and
  committed, so the build needs no tool but c4's:
  - libhubbub's element types and libsvgtiny's colour names (gperf),
    libnslog's filter lexer and parser (flex, bison), libhubbub's entities
    and libparserutils's charset aliases (their perl), libcss's property
    parsers (its own generator);
  - `c4/gen`: the framebuffer front end's images, by `c4/gen-images.py`
    (NetSurf's `tools/convert_image.c` needs libpng; this writes what it
    writes, and Pillow reads the same pixels; no longer built: they were
    fbtk's), its internal font (`tools/convert_font.c`, built with gcc), and
    `testament.h`, fixed;
  - `frontends/framebuffer/res/en/Messages`, the English messages for the
    framebuffer (`tools/split-messages.pl`).
- The changes:
  - libsvgtiny parses with hubbub (`SVGTINY_USE_HUBBUB`), not expat: the
    first `<svg>` in the document;
  - the front end, `frontends/c4ix`: each browser window is an app window
    on the desktop (c4's `src/c4ix/include/wkapp.h`; c4's
    plan-native-windows N7 and N8). The desktop draws its menus (File, Edit,
    View, Navigate, Help), its toolbar (Back, Forward, Reload or Stop, Home,
    the address field and the throbber), its tabs once it has two, its
    status line, its scroll bars and its pop-up menu; the page is a 32-bit
    surface of NetSurf's memory, which the desktop borrows once and draws
    from where it lies, the tab in front drawing there. `gui.c` is the
    windows, tabs and loop; `download.c` the downloads (to `~/Downloads`, or
    Settings' folder, or where Save Link As or Save Page As said) and their
    Downloads window, a list the desktop draws (WA_DRAW); `prefs.c` Settings,
    the desktop's form dialog, written to `~/.netsurf/Choices`; `corewin.c`
    the core's Global History, Bookmarks, Cookies and Local History windows.
    NetSurf keeps `~/.netsurf/Cookies`, `URLs` (the global history) and
    `Hotlist` (the bookmarks); with no HOME, `/tmp/.netsurf`. The page is drawn
    there by the framebuffer front end's plotters (`framebuffer.c`, on a
    libnsfb RAM surface whose buffer is that memory), with its bitmaps, its
    scheduler, fetch table and resource paths; not fbtk.
    What NetSurf asks to have redrawn is drawn at the next turn of the loop
    and presented as that rectangle alone, scrolling moves the rows that stay,
    and the loop sleeps until the desktop says something or a job is due.
    With no desktop it says so and stops, unless it has `-s`;
  - text in outline faces (`frontends/framebuffer/font_c4.c`, with
    `FB_USE_C4FONT`): c4's `ports/fonts` -- Liberation Sans, Serif and Mono,
    DejaVu Sans, Serif and Sans Mono -- as `.c4f` files in
    `/usr/share/fonts/c4ix` (the packages `fonts-liberation`, which `netsurf`
    depends on, and `fonts-dejavu`, which it recommends), with their font
    list, each family's `NAME.map`: its faces, the names pages use for it
    (Arial, Times New Roman and Courier New are Liberation's), the generic
    families it serves. Text takes the page's families in order, by name or
    alias, else its generic family's list, and of a family the face nearest
    in slant and weight; a character that face has not got comes from the
    next family of the list, then from any face that has it, then from the
    internal bitmap font. A face is read when it is first needed. The files
    are C4F2, read and filled by c4's `src/c4pc/c4f.c`, which font_c4.c
    includes and c4pc's display is to share (plan-fonts): 4 x 4 samples a
    pixel as coverage, every step integer arithmetic, so that c4lc's NetSurf
    and gcc's draw a page alike, to the byte;
  - its `-s FILE`: with no desktop, the page drawn in a surface of `-w` x
    `-h` goes to FILE once it has loaded, as a binary PPM, and NetSurf quits.
    c4's test compares those pictures. gcc's build of the front end has this
    alone (it is built without `NS_C4IX_DESKTOP`);
  - libnsfb has a surface of C4IX's, `src/surface/c4ix.c`, which the
    framebuffer front end drew in until N7 (the desktop's window by
    `window.h`, 8-bit frames with a palette): kept, not built;
  - the framebuffer front end's `-s FILE` and its pick of the lowest
    numbered surface: kept, not built.
- `c4.mk`, `c4-images.sh`, `c4ix.vfs.txt`: c4's build (below).
- `c4/units.txt`: the C files c4 compiles, GROUP PATH a line, made by
  `c4/mkunits.py` from the makefiles' lists (read as text: upstream's
  makefiles are not run).
- `c4/tests`: `make test-netsurf`.

## The build

c4lc compiles each unit with its library's flags (its group, `NSF_*` in
`c4.mk`) and the switches a framebuffer build has (`NS_DEFS`): no
JavaScript, PNG, JPEG, WebP or PDF; BMP, GIF, SVG, the public suffix list,
utf8proc, the outline faces above and the internal font (no FreeType); logging compiled in from
warnings up. On C4IX it fetches with curl (`ports/curl`, which uses
`ports/zlib`), whose TLS is C4IX's libtls over BearSSL: `c4-images.sh`
links NetSurf with libcurl, libz and the libtls and BearSSL objects
build-images.sh makes for fetch. A 32-bit program: on the 64-bit C4IX it runs
as one (compat32; `pkg` installs `netsurf-32` there, with the 32-bit system's
libraries in /lib32), and draws there as on the 32-bit (test-netsurf). The
64-bit disk has no NetSurf of its own.

Its resources are in `/usr/share/netsurf`: the messages, the style sheets,
and the pages about:welcome (its home page), about:credits and
about:licence show. It reads `~/.netsurf/Choices` if there is one.

## The test

`make test-netsurf` (c4/tests/test-netsurf.sh): the pages in
`c4/tests/pages` (text, a layout of tables, floats, flex and positions, and
GIF, BMP and SVG images) and about:welcome, each drawn by C4IX's
`/bin/netsurf` with `-s` (no desktop, so the page alone) at 640x480, 32
bits a pixel, and by gcc's build of the same source on the host
(`.netsurf/host/netsurf`, without curl, as its pages are files): the two
pictures must be the same bytes. `unicode.html` is text beyond Latin-1 in
the three families, and characters the faces have not got; `fontnames.html`
families by name, by alias and by generic family. The same
NetSurf then draws them on the 64-bit C4IX (c4pc-host64w, compat32): the
same bytes again. c4's test-c4ix-appwin shows its window on the 64-bit
desktop.

c4's `make test-desktop-netsurf` (`libjs/tests/test-desktop-netsurf.mjs`)
runs it on the desktop, in node: its window, menus, field and status line;
a page's colours where the display draws them from NetSurf's memory; a link
followed, Back and Forward, the wheel, a resize; tabs; downloads the same
bytes as their files, and the Downloads window; the history and bookmarks
windows; Settings kept across a restart; idle, it draws nothing and runs
almost nothing; Quit leaves no task. c4's `make test-tls` draws a page over
https with `-s` (the 32-bit disk's NetSurf), the same picture as gcc's
build draws of the file.
