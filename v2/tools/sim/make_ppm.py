#!/usr/bin/env python3
"""Convert the simulator's PPM frames to PNG (needs Pillow)."""
import glob
import os
import sys

from PIL import Image

here = os.path.dirname(os.path.abspath(__file__))
out = os.path.join(here, "..", "..", "docs", "screenshots")
os.makedirs(out, exist_ok=True)

for src in sorted(glob.glob(os.path.join(here, "*.ppm"))):
    name = os.path.splitext(os.path.basename(src))[0]
    img = Image.open(src)
    img = img.resize((img.width * 2, img.height * 2), Image.NEAREST)
    dst = os.path.join(out, name + ".png")
    img.save(dst)
    print("wrote", dst)
    os.remove(src)
