# libs

The libraries NetSurf 3.11 is built with, as netsurf-all-3.11.tar.gz (the
NetSurf project's source release, which bundles them) has them, one
directory each, unchanged in the commit that brought them. Left out: the
release's `buildsystem` (its makefiles, which C4IX's build does not use)
and RISC OS's own `libpencil`, `librosprite` and `librufl`.

| directory | what it is |
|---|---|
| `libcss` | CSS parser and selection engine |
| `libdom` | the DOM |
| `libhubbub` | HTML5 parser |
| `libnsbmp` | BMP and ICO decoder |
| `libnsfb` | the framebuffer library the framebuffer front end draws with |
| `libnsgif` | GIF decoder |
| `libnslog` | logging |
| `libnspsl` | the public suffix list |
| `libnsutils` | small utilities |
| `libparserutils` | the parsers' input streams and character sets |
| `libsvgtiny` | SVG Tiny |
| `libutf8proc` | Unicode (utf8proc) |
| `libwapcaplet` | interned strings |
| `nsgenbind` | the JavaScript bindings' generator (a host tool) |
