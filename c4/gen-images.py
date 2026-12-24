#!/usr/bin/python3
# gen-images.py OUTDIR NAME=PNG...: what NetSurf's tools/convert_image.c
# writes for each image (frontends/framebuffer/Makefile's FB_IMAGE_ list),
# without libpng: the build machines have none. The PNG is read here with
# zlib. As libpng is set up there: a palette, low-bit grey or a tRNS chunk
# become RGBA, 16-bit samples are cut to 8, grey becomes RGB, no alpha gets
# 0xff. Its gamma step is from the file's gamma to a screen's 2.2, which is
# no change for an sRGB file or one of gamma 1/2.2 (libpng skips a change
# that small), and those are all this takes: any other gamma, and an
# interlaced file, is refused, rather than drawn otherwise than libpng would.
# A pointer's hot spot is marked as convert_image looks for it: one green
# pixel each in the first row and column, the rest of them clear.
import os, struct, sys, zlib

def read_png(path):
    data = open(path, 'rb').read()
    if data[:8] != b'\x89PNG\r\n\x1a\n':
        sys.exit('%s: not a PNG' % path)
    p, idat, plte, trns, srgb, gama = 8, b'', None, None, False, None
    while p < len(data):
        n, kind = struct.unpack('>I4s', data[p:p + 8])
        body = data[p + 8:p + 8 + n]
        p += 12 + n
        if kind == b'IHDR':
            w, h, depth, ctype, comp, filt, inter = struct.unpack('>IIBBBBB', body)
        elif kind == b'PLTE': plte = body
        elif kind == b'tRNS': trns = body
        elif kind == b'IDAT': idat += body
        elif kind == b'sRGB': srgb = True
        elif kind == b'gAMA': gama = struct.unpack('>I', body)[0]
        elif kind == b'IEND': break
    if inter:
        sys.exit('%s: interlaced, which this does not read' % path)
    if not srgb and gama is not None and abs(gama - 45455) > 50:
        sys.exit('%s: gamma %d/100000, which libpng would change' % (path, gama))
    chans = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ctype]
    bpp = max(1, chans * depth // 8)
    stride = (w * chans * depth + 7) // 8
    raw = zlib.decompress(idat)
    rows, prev, q = [], bytearray(stride), 0
    for y in range(h):
        f = raw[q]; line = bytearray(raw[q + 1:q + 1 + stride]); q += 1 + stride
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if f == 1: line[i] = (line[i] + a) & 255
            elif f == 2: line[i] = (line[i] + b) & 255
            elif f == 3: line[i] = (line[i] + ((a + b) >> 1)) & 255
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 255
            elif f != 0: sys.exit('%s: filter %d' % (path, f))
        rows.append(line); prev = line
    def sample(line, i):                # the i'th sample of a row, at its bit depth
        if depth == 8: return line[i]
        if depth == 16: return line[2 * i]          # png_set_strip_16: the high byte
        per = 8 // depth
        v = (line[i // per] >> (8 - depth * (i % per + 1))) & ((1 << depth) - 1)
        return v
    out = []
    for line in rows:
        px = bytearray()
        for x in range(w):
            if ctype == 3:
                k = sample(line, x)
                r, g, b = plte[3 * k:3 * k + 3]
                a = trns[k] if trns is not None and k < len(trns) else 255
            elif ctype in (0, 4):
                v = sample(line, x * chans)
                if depth < 8: v = v * 255 // ((1 << depth) - 1)
                r = g = b = v
                if ctype == 4: a = sample(line, x * chans + 1)
                elif trns is not None and v == (struct.unpack('>H', trns[:2])[0] & 255 if depth == 16 else struct.unpack('>H', trns[:2])[0] * 255 // ((1 << depth) - 1)): a = 0
                else: a = 255
            else:
                r, g, b = (sample(line, x * chans + c) for c in range(3))
                if ctype == 6: a = sample(line, x * chans + 3)
                elif trns is not None and (r, g, b) == tuple(struct.unpack('>HHH', trns[:6])): a = 0
                else: a = 255
            px += bytes((r, g, b, a))
        out.append(px)
    return w, h, out

def hotspot(w, h, rows):                # convert_image's detect_hotspot
    R, G, B, A = 2, 1, 0, 3             # its offsets, as it names them
    green, hx, hy = 0, 0, 0
    for i in range(w):
        px = rows[0][4 * i:4 * i + 4]
        if px[A] == 255:
            if px[G] == 255: green += 1; hx = i
            if px[B] != 0 or px[R] != 0: return None
        elif px[A] != 0: return None
    if green != 1: return None
    for i in range(h):
        px = rows[i][0:4]
        if px[A] == 255:
            if px[G] == 255: green += 1; hy = i
            if px[B] != 0 or px[R] != 0: return None
        elif px[A] != 0: return None
    if green != 2: return None
    return hx, hy

def write_c(src, out, name):
    w, h, rows = read_png(src)
    hot = hotspot(w, h, rows)
    cursor = hot is not None
    W, H = (w - 1, h - 1) if cursor else (w, h)
    hx, hy = (hot[0] - 1, hot[1] - 1) if cursor else (0, 0)
    t = ['/* This file is auto-generated from %s\n' % src, ' *\n * Do not edit this file directly.\n */\n\n',
         '#include <sys/types.h>\n\n', '#include <stdint.h>\n\n', '#include <stdbool.h>\n\n',
         '#include <libnsfb.h>\n\n', '#include "netsurf/plot_style.h"\n', '#include "framebuffer/gui.h"\n',
         '#include "framebuffer/fbtk.h"\n\n', 'static uint8_t %s_pixdata[] = {\n' % name]
    for y in range(H):
        row = rows[y + 1][4:] if cursor else rows[y]
        t.append('\t' + ''.join('0x%02x, ' % b for b in row[:4 * W]) + '\n')
    t.append('};\n\n')
    t.append('struct fbtk_bitmap %s = {\n' % name)
    t.append('\t.width\t\t= %d,\n\t.height\t\t= %d,\n' % (W, H))
    t.append('\t.hot_x\t\t= %d,\n\t.hot_y\t\t= %d,\n' % (hx, hy))
    t.append('\t.pixdata\t= %s_pixdata,\n};\n\n' % name)
    with open(out, 'w') as f:
        f.write(''.join(t))
    return cursor

outdir = sys.argv[1]
os.makedirs(outdir, exist_ok=True)
for arg in sys.argv[2:]:
    name, src = arg.split('=', 1)
    c = write_c(src, os.path.join(outdir, 'image-%s.c' % name), name)
    print('image-%s.c from %s%s' % (name, src, ' (a pointer)' if c else ''))
