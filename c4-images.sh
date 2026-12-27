# c4-images.sh c4ix|c4ix64 -- NetSurf's part of c4's build-images.sh (c4ix)
# and of c4pc's src/c4pc/disk64.sh (c4ix64), which source it from c4's root
# (ports/README.md in c4), after curl's and zlib's (c4/needs.txt). NetSurf
# linked from make's objects (c4.mk) with libcurl, libz, and the libtls and
# BearSSL objects build-images.sh has just made for fetch ($OUT/build-bearssl),
# and C4IX's libiconv,
# against C4IX's libc, as c4ix-netsurf.c4r, which c4ix.vfs.txt names
# /bin/netsurf; its resources as c4ix-netsurf-*, /usr/share/netsurf, and its
# faces (c4.mk's .netsurf/fonts) as c4ix-netsurf-font-*, /usr/share/fonts/c4ix. Only the
# 32-bit disk has it so far (c4/README.md).
NS_RES="Messages default.css adblock.css internal.css quirks.css welcome.html credits.html licence.html netsurf.png favicon.png"
case "$1" in
c4ix)
    rm -f $DISK/c4ix-netsurf.c4r $DISK/c4ix-netsurf-*
    BRO=$OUT/build-bearssl
    if [ -f .netsurf/32/frontends/c4ix/gui.c4o ] && [ -f .curl/32/libcurl.c4l ] && [ -f .zlib/32/libz.c4l ] &&
       [ -f $BRO/src_c4ix_tls_tls.c4o ] && [ -f $PB/lib/libiconv.c4l ] && [ -f $PB/lib/libc.c4s ]; then
        say "linking NetSurf for C4IX"
        ./c4rlink32 $(sed 's|^[a-z0-9]* \(.*\)\.c$|.netsurf/32/\1.c4o|' ports/netsurf/c4/units.txt) \
            .curl/32/libcurl.c4l .zlib/32/libz.c4l $PB/lib/libiconv.c4l $BRO/src_c4ix_tls_tls.c4o $BRO/src_c4ix_tls_tlsaccel.c4o \
            --start-lib $(sed -n 's|^lib |third_party/bearssl/|p' third_party/bearssl/FILES | tr / _ | sed "s|^|$BRO/|; s|\.c\$|.c4o|") --end-lib \
            -l $PB/lib/libc.c4s -o $DISK/c4ix-netsurf.c4r > /dev/null
        for f in $NS_RES; do cp ports/netsurf/frontends/framebuffer/res/$f $DISK/c4ix-netsurf-$f; done
        for f in .netsurf/fonts/c4ix/*.c4f .netsurf/fonts/c4ix/README; do
            [ -f $f ] && cp $f $DISK/c4ix-netsurf-font-$(basename $f)
        done
    fi ;;
c4ix64) ;;
esac
