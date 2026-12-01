#!/usr/bin/env python3
"""src/icon.png (55 x 56): a few of the game's bevelled blocks (its own palettes and bevel, python/bbgfx.py) on
its blue, in a 3 x 3 corner of the board, with the rounded corners of NumPlay's icons."""
import os
import sys
sys.dont_write_bytecode = True
import types

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
sys.path.insert(0, os.path.join(ROOT, "python"))
k = types.ModuleType("kandinsky")
k.fill_rect = k.draw_string = lambda *a: None
sys.modules["kandinsky"] = k
import bbgfx as G  # noqa: E402

S = 4  # drawn 4 times as big, then made smaller
im = Image.new("RGB", (55 * S, 56 * S), G.BG)
d = ImageDraw.Draw(im)


def block(x, y, pal):
    """a 19 x 19 block as the game draws it (RU), at 19 x 19 of the big picture's pixels each S"""
    b = Image.new("RGB", (19, 19))
    bd = ImageDraw.Draw(b)
    for rx, ry, w, h, i in G.RU:
        bd.rectangle([rx, ry, rx + w - 1, ry + h - 1], fill=G.pc(pal, i))
    im.paste(b.resize((14 * S, 14 * S), Image.LANCZOS), (x, y))


# the board's corner: its frame, its gaps, then the cells
x0, y0, cell = 5 * S, 6 * S, 15 * S
d.rectangle([x0 - 2 * S, y0 - 2 * S, x0 + 3 * cell + S, y0 + 3 * cell + S], fill=(43, 74, 134))
d.rectangle([x0 - S, y0 - S, x0 + 3 * cell, y0 + 3 * cell], fill=G.GAP)
grid = [[2, 2, None], [None, 5, 1], [4, 4, 1]]
for r in range(3):
    for c in range(3):
        x, y = x0 + c * cell, y0 + r * cell
        if grid[r][c] is None:
            d.rectangle([x, y, x + 14 * S - 1, y + 14 * S - 1], fill=G.EMP)
        else:
            block(x, y, G.PA[grid[r][c]])
im = im.resize((55, 56), Image.LANCZOS).convert("RGBA")
# rounded corners, as the other games' icons
mask = Image.new("L", (55 * S, 56 * S), 0)
ImageDraw.Draw(mask).rounded_rectangle([0, 0, 55 * S - 1, 56 * S - 1], radius=9 * S, fill=255)
im.putalpha(mask.resize((55, 56), Image.LANCZOS))
im.save(os.path.join(ROOT, "src", "icon.png"))
print("src/icon.png")
