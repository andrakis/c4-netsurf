# NetSurf for C4IX

NetSurf 3.11's framebuffer front end, built by c4lc against C4IX's libc, as
C4IX's web browser: `/bin/netsurf`, Go > Accessories > Web Browser
(NetSurf), in a window of its own on the desktop. This is c4's port of it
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
  - `c4/gen`: the front end's images, by `c4/gen-images.py` (NetSurf's
    `tools/convert_image.c` needs libpng; this writes what it writes, and
    Pillow reads the same pixels), its internal font (`tools/convert_font.c`,
    built with gcc), and `testament.h`, fixed;
  - `frontends/framebuffer/res/en/Messages`, the English messages for the
    framebuffer (`tools/split-messages.pl`).
- The changes:
  - libsvgtiny parses with hubbub (`SVGTINY_USE_HUBBUB`), not expat: the
    first `<svg>` in the document;
  - libnsfb has a surface of C4IX's, `src/surface/c4ix.c`: the desktop's
    window (c4's `src/c4ix/include/window.h`). It takes 8-bit frames with a
    palette, so the surface is NSFB_FMT_I8 with libnsfb's own palette, which
    its plotters dither to, and a frame goes when the last one has been drawn.
    The canvas follows the window's size; the desktop draws the pointer. It
    is the default surface (the lowest numbered: NSFB_SURFACE_C4IX); `-f ram`
    still draws in memory;
  - the front end's `-s FILE`: once the page has loaded and been drawn, the
    screen goes to FILE as a binary PPM and NetSurf quits; the status bar is
    left empty then, as it says how long the page took. c4's test compares
    those pictures;
  - the front end picks the lowest numbered surface by default, as it meant
    to: it took the last one registered.
- `c4.mk`, `c4-images.sh`, `c4ix.vfs.txt`: c4's build (below).
- `c4/units.txt`: the C files c4 compiles, GROUP PATH a line, made by
  `c4/mkunits.py` from the makefiles' lists (read as text: upstream's
  makefiles are not run).
- `c4/tests`: `make test-netsurf`.

## The build

c4lc compiles each unit with its library's flags (its group, `NSF_*` in
`c4.mk`) and the switches a framebuffer build has (`NS_DEFS`): no
JavaScript, PNG, JPEG, WebP or PDF; BMP, GIF, SVG, the public suffix list,
utf8proc and the internal font (no FreeType); logging compiled in from
warnings up. On C4IX it fetches with curl (`ports/curl`, which uses
`ports/zlib`), whose TLS is C4IX's libtls over BearSSL: `c4-images.sh`
links NetSurf with libcurl, libz and the libtls and BearSSL objects
build-images.sh makes for fetch. 32-bit only so far: the 64-bit disk has no
NetSurf.

Its resources are in `/usr/share/netsurf`: the messages, the style sheets,
and the pages about:welcome (its home page), about:credits and
about:licence show. It reads `~/.netsurf/Choices` if there is one.

## The test

`make test-netsurf` (c4/tests/test-netsurf.sh): the pages in
`c4/tests/pages` (text, a layout of tables, floats, flex and positions, and
GIF, BMP and SVG images) and about:welcome, each drawn by C4IX's
`/bin/netsurf` on the RAM surface at 640x480, 32 bits a pixel, and by gcc's
build of the same source on the host (`.netsurf/host/netsurf`, without curl,
as its pages are files): the two pictures must be the same bytes. The
toolbar has no URL bar there, as the host's pages are at another path.
