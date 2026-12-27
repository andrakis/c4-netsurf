# c4.mk -- NetSurf's part of c4's Makefile. c4 includes it from
# ports/netsurf/c4.mk, its submodule, and runs it from c4's root, with c4's
# tools and variables (ports/README.md in c4). Without it, c4 builds
# everything else.

# NetSurf's C4IX front end (frontends/c4ix: app windows on the desktop,
# drawn by the framebuffer front end's plotters) and the libraries it is
# built on (vendored under libs/), compiled by c4lc against C4IX's libc, 32-bit:
# the units c4/units.txt names, each with its library's flags (its group,
# NSF_GROUP below) and the switches a framebuffer build of NetSurf has
# (NS_DEFS: c4/README.md). make builds the objects (netsurf-objs, in
# PORT_OBJS); c4-images.sh links them, with ports/curl's libcurl,
# ports/zlib's libz and C4IX's libtls and BearSSL, as /bin/netsurf. curl's
# and zlib's c4.mk come before or after this one (make reads them by name),
# so what takes their flags is expanded late (=).
NS        := ports/netsurf
NS_UNITS  := $(shell awk '{print $$2}' $(NS)/c4/units.txt)
NS_HDRS   := $(shell find $(NS)/libs $(NS)/content $(NS)/desktop $(NS)/utils $(NS)/include \
               $(NS)/frontends/framebuffer $(NS)/frontends/c4ix $(NS)/c4/gen -name '*.h' -o -name '*.inc') \
             $(wildcard src/c4ix/libc/include/*.h src/c4ix/libc/include/*/*.h) \
             src/c4ix/include/wkapp.h src/c4ix/include/wkapp.c src/c4pc/c4f.h src/c4pc/c4f.c $(NS)/c4.mk
NS_LIBS   := libparserutils libwapcaplet libhubbub libcss libdom libnsutils libnsgif libnsbmp \
             libnsfb libsvgtiny libutf8proc libnslog libnspsl
NS_INC    := $(NS_LIBS:%=-I $(NS)/libs/%/include) -I $(NS)/c4/inc -I $(NS)/c4/gen
# the libraries buildsystem gives a compiler without gccs attributes
# _ALIGNED as nothing (Makefile.norcroft), and c4lc is one: so here, and for
# gcc too, so that the two lay structs out alike
NS_INC    += -D_ALIGNED=
# the libraries as a release build of them is, with NDEBUG (without it,
# libhubbub prints every step of its tree builder); NetSurf's own code keeps
# its assertions
NS_REL    := -D NDEBUG
# what NetSurf's Makefile, Makefile.defaults and frontends/framebuffer/Makefile
# give every file of a framebuffer build: no JavaScript, PNG, JPEG, WebP or
# PDF; BMP, GIF, SVG (libsvgtiny, parsed by hubbub), the public suffix list,
# utf8proc and the internal font; logging compiled in from warnings up. The
# quoted ones are for the shell; $$ is make's $.
NS_DEFS   := -D nsframebuffer -D small -D NO_IPV6 -D _POSIX_TIMERS=1 -D _POSIX_MONOTONIC_CLOCK=1 \
             -D WITH_BMP -D WITH_GIF -D WITH_NS_SVG -D WITH_NSLOG -D WITH_NSPSL -D WITH_UTF8PROC \
             -D NETSURF_LOG_LEVEL=WARNING \
             '-DNETSURF_UA_FORMAT_STRING="Mozilla/5.0 (%s) NetSurf/%d.%d"' \
             '-DNETSURF_HOMEPAGE="about:welcome"' \
             '-DNETSURF_BUILTIN_LOG_FILTER="(level:WARNING || cat:jserrors)"' \
             '-DNETSURF_BUILTIN_VERBOSE_FILTER="(level:VERBOSE || cat:jserrors)"' \
             '-DNETSURF_FB_RESPATH="$${HOME}/.netsurf/:$${NETSURFRES}:/usr/share/netsurf/:./frontends/framebuffer/res"' \
             '-DNETSURF_FB_FONTPATH="/usr/share/fonts"'
# each library's own (its makefiles' CFLAGS), and NetSurf's core and front end
NSF_parserutils = $(NS_REL) -I $(NS)/libs/libparserutils/src -D WITHOUT_ICONV_FILTER
NSF_wapcaplet   = $(NS_REL) -I $(NS)/libs/libwapcaplet/src
NSF_hubbub      = $(NS_REL) -I $(NS)/libs/libhubbub/src
NSF_css         = $(NS_REL) -I $(NS)/libs/libcss/src
NSF_dom         = $(NS_REL) -I $(NS)/libs/libdom/src -I $(NS)/libs/libdom/bindings/hubbub
NSF_nsutils     = $(NS_REL) -I $(NS)/libs/libnsutils/src
NSF_nsgif       = $(NS_REL) -I $(NS)/libs/libnsgif/src
NSF_nsbmp       = $(NS_REL) -I $(NS)/libs/libnsbmp/src
NSF_svgtiny     = $(NS_REL) -I $(NS)/libs/libsvgtiny/src -D SVGTINY_USE_HUBBUB
NSF_nspsl       = $(NS_REL) -I $(NS)/libs/libnspsl/src
NSF_utf8proc    = $(NS_REL) -I $(NS)/libs/libutf8proc/include/libutf8proc -I $(NS)/libs/libutf8proc/src
NSF_nsfb        = $(NS_REL) -I $(NS)/libs/libnsfb/src -I src/c4ix/include
NSF_nslog       = $(NS_REL) -I $(NS)/libs/libnslog/src -I $(NS)/libs/libnslog/build
NSF_core        = -I $(NS) -I $(NS)/include -I $(NS)/frontends -I $(NS)/content/handlers $(NS_DEFS)
NSF_fb          = $(NSF_core) -I $(NS)/frontends/framebuffer -D FB_USE_C4FONT -I src/c4pc
NSF_c4ix        = $(NSF_core) -I src/c4ix/include -D FB_USE_C4FONT
# a unit's group by where it is
NS_DIRS   := libs/libparserutils/:parserutils libs/libwapcaplet/:wapcaplet libs/libhubbub/:hubbub \
             libs/libcss/:css libs/libdom/:dom libs/libnsutils/:nsutils libs/libnsgif/:nsgif \
             libs/libnsbmp/:nsbmp libs/libsvgtiny/:svgtiny libs/libnspsl/:nspsl libs/libutf8proc/:utf8proc \
             libs/libnsfb/:nsfb libs/libnslog/:nslog content/:core desktop/:core utils/:core \
             frontends/framebuffer/:fb c4/gen/:fb frontends/c4ix/:c4ix

# for C4IX: c4lc, at 32 bits; on C4IX with curl for http and https, and
# the desktop's windows (NS_C4IX_DESKTOP: frontends/c4ix's wkapp calls)
NS_FLAGS  = -O $(IMG_G) -mfuse -conforming -fno-builtin -c -D __C4IX_UNSIGNED_SIZE_T=2 $(NS_INC) \
             -D WITH_CURL $(CURL_CFLAGS) -I src/c4ix/libc/include -D NS_C4IX_DESKTOP
define NS_RULE
.netsurf/32/$(1)%.c4o: $$(NS)/$(1)%.c $$(NS_HDRS) $$(C4LC_LISP) .img_g | $$(LC32_BIN)
	@mkdir -p $$(dir $$@)
	$$(call lc32,-c 16000000) $$(NS_FLAGS) $$(NSF_$(2)) $$< $$@ > /dev/null
endef
$(foreach d,$(NS_DIRS),$(eval $(call NS_RULE,$(word 1,$(subst :, ,$(d))),$(word 2,$(subst :, ,$(d))))))
NS_OBJS   := $(NS_UNITS:%.c=.netsurf/32/%.c4o)
netsurf-objs: $(NS_OBJS) .netsurf/fonts/c4ix/sans.c4f
# the faces NetSurf draws text in (frontends/framebuffer/font_c4.c): c4's
# mkfont.py writes them from the system's Liberation fonts, as it writes
# c4pc's (C4PC_FONTDIR), for /usr/share/fonts/c4ix (c4-images.sh)
NS_FACES := sans=LiberationSans-Regular sans-bold=LiberationSans-Bold sans-italic=LiberationSans-Italic \
            sans-bolditalic=LiberationSans-BoldItalic serif=LiberationSerif-Regular serif-bold=LiberationSerif-Bold \
            serif-italic=LiberationSerif-Italic serif-bolditalic=LiberationSerif-BoldItalic mono=LiberationMono-Regular \
            mono-bold=LiberationMono-Bold mono-italic=LiberationMono-Italic mono-bolditalic=LiberationMono-BoldItalic
.netsurf/fonts/c4ix/sans.c4f: src/c4pc/mkfont.py $(NS)/c4.mk
	python3 -I src/c4pc/mkfont.py --c4f .netsurf/fonts/c4ix $(foreach f,$(NS_FACES),$(word 1,$(subst =, ,$(f)))=$(C4PC_FONTDIR)/liberation/$(word 2,$(subst =, ,$(f))).ttf)
PORT_OBJS += netsurf-objs
PHONY += netsurf-objs

# ... and by gcc for the host, 32-bit as c4 is, for test-netsurf's reference:
# the same units but the curl fetcher, with ports/zlib's gcc build, and the
# front end with -s alone (no NS_C4IX_DESKTOP);
# curl.h, which content/fetch.c includes, but not libcurl: its pages are files
NS_HOSTCC  = gcc -m32 -O1 -w -fno-pie -std=gnu99 -D _GNU_SOURCE $(NS_INC) $(ZL_CFLAGS) -I $(CU)/include -D CURL_STATICLIB
NS_HUNITS := $(filter-out content/fetchers/curl.c,$(NS_UNITS))
define NS_HRULE
.netsurf/host/$(1)%.o: $$(NS)/$(1)%.c $$(NS_HDRS)
	@mkdir -p $$(dir $$@)
	$$(NS_HOSTCC) $$(NSF_$(2)) -c $$< -o $$@
endef
$(foreach d,$(NS_DIRS),$(eval $(call NS_HRULE,$(word 1,$(subst :, ,$(d))),$(word 2,$(subst :, ,$(d))))))
.netsurf/host/netsurf: $(NS_HUNITS:%.c=.netsurf/host/%.o) .zlib/host/libz.a
	gcc -m32 -no-pie -o $@ $^ -lm
netsurf-host: .netsurf/host/netsurf
PHONY += netsurf-host

# test-netsurf: c4/tests' pages drawn by /bin/netsurf under C4IX (the disk's,
# which c4-images.sh linked) and by the gcc build, as pictures of the page
# (-s, with no desktop): the same bytes; and by the same NetSurf on the
# 64-bit C4IX (compat32)
test-netsurf: .netsurf/host/netsurf .netsurf/fonts/c4ix/sans.c4f c4bb-images c4pc-host c4pc-host64w .c4pc/disk64.tar
	bash $(NS)/c4/tests/test-netsurf.sh
PORT_TESTS += test-netsurf
PHONY += test-netsurf
