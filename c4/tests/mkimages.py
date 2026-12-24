#!/usr/bin/python3
# mkimages.py DIR: images.html's pictures, made once with Pillow (committed):
# pattern.gif (32x24, 8 colours), tile.gif (16x16, 2 colours, for a tiled
# background) and pattern.bmp (24x24, 24-bit), all of our own making.
import sys
from PIL import Image
d = sys.argv[1]
cols = [(0, 0, 0), (255, 255, 255), (200, 40, 40), (40, 160, 40), (40, 40, 200), (240, 200, 0), (0, 180, 180), (160, 0, 160)]
im = Image.new('P', (32, 24))
im.putpalette([c for rgb in cols for c in rgb] + [0] * (768 - 3 * len(cols)))
for y in range(24):
    for x in range(32):
        im.putpixel((x, y), ((x // 4) + (y // 4)) % 8)
im.save(d + '/pattern.gif')
t = Image.new('P', (16, 16))
t.putpalette([230, 230, 250, 120, 120, 200] + [0] * 762)
for y in range(16):
    for x in range(16):
        t.putpixel((x, y), 1 if (x + y) % 8 < 2 else 0)
t.save(d + '/tile.gif')
b = Image.new('RGB', (24, 24))
for y in range(24):
    for x in range(24):
        b.putpixel((x, y), (x * 10, y * 10, 255 - x * 5 - y * 5))
b.save(d + '/pattern.bmp')
print('made pattern.gif, tile.gif, pattern.bmp')
