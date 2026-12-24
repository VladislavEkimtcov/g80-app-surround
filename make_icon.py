#!/usr/bin/env python3
"""The launcher icon: a listener's seat with sound around it, white on transparent, 140x140.  make_icon.py data/icon.png"""
import sys
from PIL import Image, ImageDraw
K, S = 4, 560
im = Image.new('RGBA', (S, S), (0, 0, 0, 0))
d = ImageDraw.Draw(im)
W = (255, 255, 255, 255)
c = S / 2
for r, a in ((236, 24), (180, 30)):
    for m in (45, 135, 225, 315):
        d.arc([c - r, c - r, c + r, c + r], m - a, m + a, fill=W, width=22)
d.ellipse([c - 72, c + 22, c - 2, c + 80], fill=W)          # a note in the middle
d.rectangle([c - 22, c - 96, c - 2, c + 50], fill=W)
d.polygon([(c - 22, c - 96), (c + 66, c - 66), (c + 66, c - 18), (c - 22, c - 48)], fill=W)
im.resize((140, 140), Image.LANCZOS).save(sys.argv[1])
