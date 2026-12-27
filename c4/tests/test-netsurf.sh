#!/bin/bash
# test-netsurf.sh: c4/tests/pages drawn by NetSurf under C4IX (the disk's
# /bin/netsurf, which c4-images.sh linked, and its /usr/share/netsurf) and by
# the gcc build of the same source (.netsurf/host/netsurf), each on libnsfb's
# RAM surface at 640x480, 32 bits a pixel: NetSurf's -s draws the page with
# no desktop (no toolbar, status or scroll bars: frontends/c4ix) and writes
# it once the page has loaded, and quits. The two pictures of each page must
# be the same bytes: C4IX says each one's CRC-32 and size (crc32), the host
# works its own out. Both draw text in the faces ports/fonts makes
# (.fonts/c4ix: frontends/framebuffer/font_c4.c), with their font list (the
# .map files), the host's from
# its ~/.netsurf, C4IX's from the disk's /usr/share/fonts (or NS_PROG's
# resources); unicode.html is Greek, Cyrillic, punctuation and symbols, and
# characters the faces have not got (the internal font's). And
# about:welcome, NetSurf's home page. Run from c4's root
# (make test-netsurf). Its disk, links to the images' files, is
# .netsurf/disk; the pictures and logs are in .netsurf/test, both kept when
# a page differs.
#   NS_DISK, NS_KERNEL   the disk and kernel (default: c4bb-images's)
#   NS_PROG              a program to test, with the tree's resources, on a
#                        disk that has no NetSurf of its own
#   NS_PAGES, NS_URLS    other pages, and the URLs to draw (file:///nstest/NAME.html)
#   NS_MEM, NS_TIMEOUT   the machine's memory in MB (256), and how long it may take (1800 s)
#   NS_64=0              not the 64-bit run: the same NetSurf, a 32-bit program, on
#                        the 64-bit kernel and disk (c4pc-host64w, .c4pc/disk64;
#                        compat32, the 32-bit system's libraries in /lib32), whose
#                        pictures must be gcc's too
NS=ports/netsurf
D0=${NS_DISK:-src/c4bb/images/disk}
K=${NS_KERNEL:-src/c4bb/images/c4ix32.c4r}
P=${NS_PAGES:-$NS/c4/tests/pages}
R=$NS/frontends/framebuffer/res
RES="Messages default.css adblock.css internal.css quirks.css welcome.html credits.html licence.html netsurf.png favicon.png"
T=.netsurf/test
F=.fonts/c4ix
[ -f $F/stamp ] || { echo "test-netsurf: no $F (ports/fonts: make fonts-objs)"; exit 1; }
rm -rf $T; mkdir -p $T/home/.netsurf $T/res
cp -r $F $T/home/.netsurf/c4ix
if [ -n "$NS_PROG" ]; then
  # the resources and the faces, side by side in /nstest/res
  for f in $RES; do cp $R/$f $T/res/; done
  cp $F/*.c4f $F/*.map $T/res/
  EXTRA="--prog $NS_PROG --res $T/res $RES $(cd $F && ls *.c4f *.map) --" RUN=/nstest/netsurf PRE="export NETSURFRES=/nstest/res/"
else
  [ -f $D0/c4ix-netsurf.c4r ] || { echo "test-netsurf: no $D0/c4ix-netsurf.c4r (make c4bb-images)"; exit 1; }
  EXTRA= RUN=netsurf PRE=
fi
# NetSurf's own options (--NAME=VALUE) come before the front end's
ARGS="-w 640 -h 480"
URLS=${NS_URLS:-"file:///nstest/text.html file:///nstest/layout.html file:///nstest/images.html file:///nstest/unicode.html file:///nstest/fontnames.html about:welcome"}
name() { echo $1 | sed 's|.*/||; s|\.html$||; s|^about:||'; }
# the host's: the same pages from this tree, its resources from the source
for u in $URLS; do
  n=$(name $u)
  hu=$(echo $u | sed "s|file:///nstest/|file://$(cd $P && pwd)/|")
  HOME=$PWD/$T/home NETSURFRES=$PWD/$R/ timeout 300 .netsurf/host/netsurf $ARGS -s $T/$n.ppm "$hu" > $T/$n.host.log 2>&1
  [ -f $T/$n.ppm ] || { echo "test-netsurf: the gcc build drew no $n.ppm"; tail -5 $T/$n.host.log; exit 1; }
  python3 -I -c 'import sys, zlib; d = open(sys.argv[1], "rb").read(); print("%08x %d %s" % (zlib.crc32(d), len(d), sys.argv[2]))' \
    $T/$n.ppm /tmp/$n.ppm >> $T/host.txt
done
# C4IX's: the disk with the pages in /nstest
python3 -I $NS/c4/tests/mkdisk.py $D0 .netsurf/disk $EXTRA $P/*.html $P/*.gif $P/*.bmp $P/*.svg || exit 1
{
  [ -z "$PRE" ] || echo "$PRE"
  for u in $URLS; do
    n=$(name $u)
    echo "$RUN $ARGS -s /tmp/$n.ppm $u"
    echo "crc32 /tmp/$n.ppm"
    echo "rm /tmp/$n.ppm"
  done
  echo shutdown
} > $T/script.txt
s=$(date +%s)
timeout ${NS_TIMEOUT:-1800} ./c4pc-host -s --mmu -hz 200 -m ${NS_MEM:-256} -d .netsurf/disk $K < $T/script.txt 2>/dev/null | tr -d '\r' > $T/c4ix.log
echo "test-netsurf: C4IX took $(( $(date +%s) - s )) s"
grep -a -E '^[0-9a-f]{8} [0-9]+ /tmp/' $T/c4ix.log > $T/c4ix.txt
fail=0
for u in $URLS; do
  n=$(name $u)
  h=$(grep " /tmp/$n.ppm$" $T/host.txt) c=$(grep " /tmp/$n.ppm$" $T/c4ix.txt)
  if [ -n "$c" ] && [ "$h" = "$c" ]; then echo "test-netsurf: $u: as gcc's ($h) OK"
  else echo "test-netsurf: $u FAILED: gcc's $h, C4IX's ${c:-none}"; fail=1; fi
done
# the 64-bit C4IX: its disk's files as links, the pages and NetSurf in
# /nstest, its resources and faces in /nstest/res, the 32-bit system's
# shared libraries in /lib32 (under both their names)
D64=.c4pc/disk64
if [ "${NS_64:-1}" != 0 ]; then
  [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ] || { echo "test-netsurf: no c4pc-host64w or $D64 (make c4pc-host64w .c4pc/disk64.tar; NS_64=0 skips)"; exit 1; }
  # (made by mkdisk.py, as the 32-bit disk is: a folder the manifest does not
  # name can be opened by path, not stat'd, and NetSurf finds its resources by stat)
  rm -rf $T/disk64
  [ -n "$NS_PROG" ] || { for f in $RES; do cp $R/$f $T/res/; done; cp $F/*.c4f $F/*.map $T/res/; }
  python3 -I $NS/c4/tests/mkdisk.py $D64 $T/disk64 --prog ${NS_PROG:-$D0/c4ix-netsurf.c4r} --res $T/res $RES $(cd $F && ls *.c4f *.map) -- \
    $P/*.html $P/*.gif $P/*.bmp $P/*.svg || exit 1
  mkdir -p $T/disk64/lib32
  for l in $D0/c4ix-*.c4s; do n=$(basename $l); cp $l $T/disk64/lib32/$n; cp $l $T/disk64/lib32/${n#c4ix-}; done
  {
    echo "export NETSURFRES=/nstest/res/"
    for u in $URLS; do
      n=$(name $u)
      echo "/nstest/netsurf $ARGS -s /tmp/$n.ppm $u"
      echo "crc32 /tmp/$n.ppm"
      echo "rm /tmp/$n.ppm"
    done
    echo shutdown
  } > $T/script64.txt
  s=$(date +%s)
  timeout ${NS_TIMEOUT:-1800} ./c4pc-host64w -s --mmu -hz 200 -m ${NS_MEM:-256} -d $T/disk64 $D64/c4ix.c4r < $T/script64.txt 2>/dev/null | tr -d '\r' > $T/c4ix64.log
  echo "test-netsurf: 64-bit C4IX took $(( $(date +%s) - s )) s"
  grep -a -E '^[0-9a-f]{8} [0-9]+ /tmp/' $T/c4ix64.log > $T/c4ix64.txt
  for u in $URLS; do
    n=$(name $u)
    h=$(grep " /tmp/$n.ppm$" $T/host.txt) c=$(grep " /tmp/$n.ppm$" $T/c4ix64.txt)
    if [ -n "$c" ] && [ "$h" = "$c" ]; then echo "test-netsurf: $u on the 64-bit C4IX (compat32): as gcc's OK"
    else echo "test-netsurf: $u on the 64-bit C4IX FAILED: gcc's $h, C4IX's ${c:-none}"; fail=1; fi
  done
  [ $fail = 0 ] || { echo "test-netsurf: the 64-bit C4IX's output, its last lines:"; grep -a -v '^\s*$' $T/c4ix64.log | tail -15; }
fi
if [ $fail = 0 ]; then rm -rf .netsurf/disk $T
else echo "test-netsurf: C4IX's output, its last lines:"; grep -a -v '^\s*$' $T/c4ix.log | tail -15; fi
exit $fail
