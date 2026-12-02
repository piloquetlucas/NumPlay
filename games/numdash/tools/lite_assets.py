#!/usr/bin/env python3
"""NumPlay's NumDash: a smaller copy of the artwork in src/assets.c and
src/assets_lv.c (run after tools/assets.py and tools/assets_lv.py, and after
tools/levels.py, whose levels/lite.json lists the object sprites it keeps).

NumDash.nwa (ND_EXTRA_LEVELS) keeps the artwork as made. Without it, the
files hold a second set, from the same pictures:

- only the sprites NumPlay's NumDash can draw: its objects' (lite.json), the
  ones the C code names (src/*.c), the faces it counts through and the glyphs;
  the others become empty (0 x 0);
- every sprite PAL4 (gfx.h): an A4 sprite keeps its pixels with a palette of
  white at the 16 coverages, an LA44 one gets its luminance and alpha pairs
  clustered into 15 greys (they are tinted the same way);
- sprites of at least HALF_AREA pixels (not the glyphs) and the glyphs of
  the HALF_FONTS stored at half their size in both directions (FMT_HALF),
  each stored pixel the palette colour nearest to the 2 x 2 it covers: gfx.c
  draws them at their full size (the glyphs smoothed); but the FULL ones,
  what is on the screen all through a level (the player's icons, the blocks,
  the spikes, the orbs and the pads), kept at their full size.

  python3 tools/lite_assets.py
"""
import json
import re
import sys
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(ROOT.parents[1] / 'tools'))
from share import share  # noqa: E402

HALF_AREA = 0            # sprites this big (w x h) or bigger are stored at half size
# but these (src/assets*.h names), at their full size: sharp where the eye is, for a few kilobytes
FULL = set('''SPR_CUBE1_P SPR_CUBE1_S SPR_SHIP1_P SPR_SHIP1_S SPR_BALL1_P SPR_BALL1_S SPR_UFO1_P SPR_UFO1_S
SPR_UFO1_DOME SPR_WAVE1_P SPR_WAVE1_S SPR_ROBOT1_P SPR_ROBOT1_S SPR_SPIDER1_P SPR_SPIDER1_S SPR_SWING1_P
SPR_SWING1_S SPR_BLOCK SPR_GRID_T SPR_GRID_TL SPR_GRID_C SPR_GRID_NONE SPR_GRID_LTR SPR_GRID_LR SPR_GLOW_ALL
SPR_GLOW_T SPR_GLOW_TL SPR_GLOW_C SPR_GLOW_LTR SPR_GLOW_LR SPR_SPIKE SPR_SPIKE_MED SPR_SPIKE_SMALL SPR_GLOW_SPIKE
SPR_GLOW_SPIKE_MED SPR_GLOW_SPIKE_SMALL SPR_ORB_YELLOW SPR_ORB_BLUE SPR_ORB_PINK SPR_GLOW_ORB_YELLOW
SPR_GLOW_ORB_BLUE SPR_GLOW_ORB_PINK SPR_PAD_YELLOW SPR_PAD_BLUE SPR_PAD_PINK SPR_GLOW_PAD_YELLOW SPR_GLOW_PAD_BLUE
SPR_GLOW_PAD_PINK SPR_COIN0 SPR_COIN1 SPR_COIN2 SPR_COIN3 SPR_PIT0 SPR_PIT1 SPR_PIT2 SPR_SLAB0 SPR_SLAB1 SPR_SLAB2
SPR_SLAB3 SPR_PLANK SPR_GLOW_PLANK SPR_DSPIKES3 SPR_DSPIKES4 SPR_CHAIN SPR_ROD1 SPR_ROD2 SPR_ROD3 SPR_ROD_BALL'''.split())
HALF_FONTS = ('huge', 'big')   # and the glyphs of these fonts (tools/fonts.py)
FMT_HALF = 4             # gfx.h
# sprites the code reaches by arithmetic on another's id (menu.c: the difficulty faces)
FAMILIES = {'SPR_FACE1': 5}
MARK = '#if ND_EXTRA_LEVELS /* tools/lite_assets.py: NumDash.nwa keeps the artwork as made */'
END = '#endif /* tools/lite_assets.py */'


def rgb565_to(c):
    return np.array([((c >> 11) & 31) * 255 / 31, ((c >> 5) & 63) * 255 / 63, (c & 31) * 255 / 31])


def to565(r, g, b):
    return (int(round(r * 31 / 255)) << 11) | (int(round(g * 63 / 255)) << 5) | int(round(b * 31 / 255))


class Set:
    """One of the two sprite sets: its definitions in a generated .c file."""

    def __init__(self, path, suffix):
        self.path = path
        self.sfx = suffix
        src = path.read_text()
        if MARK in src:
            a = src.index(MARK)
            b = src.index(END) + len(END) + 1
            full = src[a + len(MARK) + 1:src.index('#else\n', a)]
            rest = src[:a] + src[b:]
        else:
            full, rest = src, src
        self.defs = {}
        for key, pat in self.patterns().items():
            m = re.search(pat, full, re.S)
            assert m, '%s: %s not found' % (path.name, key)
            self.defs[key] = m.group(0)
            rest = rest.replace(m.group(0), '')
        self.rest = rest
        self.sprites = [tuple(map(int, t)) for t in re.findall(r'\{(-?\d+),(-?\d+),(-?\d+),(-?\d+),(\d+),(\d+),(\d+)\}',
                                                                  self.defs['sprites'])]
        self.count = re.search(r'\[(\w+)\] = \{', self.defs['sprites']).group(1)
        self.pal_rgb = [[int(v, 16) for v in re.findall(r'0x([0-9a-f]{4})', row)]
                        for row in re.findall(r'\{(0x[^}]*)\}', self.defs['pal_rgb'])]
        self.pal_a = [[v >> (4 * k) & 15 for v in map(int, row.split(',')) for k in (0, 1)]
                      for row in re.findall(r'\{([\d,]+)\}', self.defs['pal_a'])]
        body = self.defs['blob'].split('{', 1)[1].rsplit('}', 1)[0]
        self.blob = bytes(int(v) for v in body.replace('\n', '').split(',') if v.strip())

    def patterns(self):
        s = self.sfx
        return {'sprites': r'const Sprite sprites%s\[\w+\] = \{.*?\n\};\n' % s,
                'pal_rgb': r'const uint16_t sprite_pal_rgb%s\[\]\[16\] = \{.*?\n\};\n' % s,
                'pal_a': r'const uint8_t sprite_pal_a%s\[\]\[8\] = \{.*?\n\};\n' % s,
                'blob': r'const uint8_t sprite_blob%s\[\] = \{.*?\n\};\n' % s}

    def pixels(self, i):
        """-> (index image h x w, palette rgb (16 x 3), palette alpha (16), fmt)"""
        w, h, ax, ay, fmt, pal, off = self.sprites[i]
        if fmt == 1:
            raw = np.frombuffer(self.blob[off:off + w * h], np.uint8).reshape(h, w)
            return raw, None, None, 1
        stride = (w + 1) // 2
        raw = np.frombuffer(self.blob[off:off + stride * h], np.uint8).reshape(h, stride)
        idx = np.zeros((h, stride * 2), np.uint8)
        idx[:, 0::2] = raw & 15
        idx[:, 1::2] = raw >> 4
        idx = idx[:, :w]
        if fmt == 0:
            return idx, np.full((16, 3), 255.0), np.arange(16), 0
        return idx, np.array([rgb565_to(c) for c in self.pal_rgb[pal]]), np.array(self.pal_a[pal]), 2


def nibbles(idx):
    h, w = idx.shape
    if w & 1:
        idx = np.concatenate([idx, np.zeros((h, 1), np.uint8)], 1)
    return (idx[:, 0::2] | (idx[:, 1::2] << 4)).astype(np.uint8).tobytes()


def halve_rgba(rgb, a):
    """premultiplied 2 x 2 means of an h x w x 3 colour and h x w alpha (0..15): -> rgb, a at half size"""
    h, w = a.shape
    H, W = (h + 1) // 2, (w + 1) // 2
    pa = np.zeros((H * 2, W * 2))
    pc = np.zeros((H * 2, W * 2, 3))
    pa[:h, :w] = a
    pc[:h, :w] = rgb * a[..., None]
    sa = pa.reshape(H, 2, W, 2).sum((1, 3))
    sc = pc.reshape(H, 2, W, 2, 3).sum((1, 3))
    out = np.where(sa[..., None] > 0, sc / np.maximum(sa, 1e-9)[..., None], 0)
    return out, sa / 4


def nearest(rgb, a, pal_rgb, pal_a):
    """palette index nearest each pixel (premultiplied colour and alpha)"""
    px = np.concatenate([rgb * (a[..., None] / 15), a[..., None] * 17], -1).reshape(-1, 4)
    pp = np.concatenate([pal_rgb * (pal_a[:, None] / 15), pal_a[:, None] * 17.0], -1)
    d = ((px[:, None, :] - pp[None]) ** 2).sum(-1)
    return d.argmin(1).astype(np.uint8).reshape(a.shape)


def grey_palette(lum, a):
    """LA44 pixels (lum, alpha 0..15) -> (index image, palette rgb565 list, alpha list): index 0 transparent,
    up to 15 greys from the (lum, alpha) pairs (k-means, farthest-point start: deterministic)"""
    vis = a > 0
    pts = np.stack([lum[vis], a[vis] * 1.5], 1).astype(float)
    uniq = np.unique(np.round(pts, 3), axis=0)
    k = min(15, len(uniq))
    idx = np.zeros(a.shape, np.uint8)
    if k == 0:
        return idx, [0] * 16, [0] * 16
    cent = [uniq[np.argmax(uniq[:, 1])]]
    for _ in range(1, k):
        dd = np.min([((uniq - c) ** 2).sum(1) for c in cent], axis=0)
        cent.append(uniq[np.argmax(dd)])
    cent = np.array(cent)
    for _ in range(12):
        lab = ((pts[:, None] - cent[None]) ** 2).sum(2).argmin(1)
        for j in range(k):
            if (lab == j).any():
                cent[j] = pts[lab == j].mean(0)
    lab = ((pts[:, None] - cent[None]) ** 2).sum(2).argmin(1)
    idx[vis] = lab + 1
    rgb, al = [0], [0]
    for l, a15 in cent:
        g = l * 255 / 15
        rgb.append(to565(g, g, g))
        al.append(max(1, min(15, int(round(a15 / 1.5)))))
    return idx, rgb + [0] * (16 - len(rgb)), al + [0] * (16 - len(al))


def lite(st, keep, glyphs, half_glyphs, full=()):
    """-> (sprite rows, palettes rgb, palettes alpha, blob) of the lite set"""
    pals_rgb, pals_a, pal_key = [], [], {}

    def pal_id(rgb, a):
        key = (tuple(rgb), tuple(a))
        if key not in pal_key:
            pal_key[key] = len(pals_rgb)
            pals_rgb.append(list(rgb))
            pals_a.append(list(a))
        return pal_key[key]

    rows, datas, cache = [], [], {}
    for i, (w, h, ax, ay, fmt, pal, off) in enumerate(st.sprites):
        if i not in keep:
            rows.append([0, 0, 0, 0, 2, 0, None])
            datas.append(b'')
            continue
        half = (i not in glyphs and i not in full and w * h >= HALF_AREA) or i in half_glyphs
        idx, prgb, pa, f = st.pixels(i)
        key = (off, w, h, fmt, half)
        if f == 1:
            lum, a = (idx >> 4).astype(float), (idx & 15).astype(float)
            if half:
                g, a = halve_rgba(np.repeat(lum[..., None], 3, -1), a)
                lum, a = g[..., 0], np.round(a)
            gi, grgb, ga = grey_palette(np.round(lum), a)
            data = nibbles(gi)
            p = pal_id(grgb, ga)
        else:
            if key not in cache:
                if half:
                    rgb, a = halve_rgba(prgb[idx], pa[idx].astype(float))
                    idx = nearest(rgb, a, prgb, pa)
                cache[key] = nibbles(idx)
            data = cache[key]
            p = pal_id([0xffff] * 16, list(range(16))) if f == 0 else pal_id(st.pal_rgb[pal], st.pal_a[pal])
        rows.append([w, h, ax, ay, 2 | (FMT_HALF if half else 0), p, None])
        datas.append(data)
    blob, offs = share([d for d in datas])
    assert len(blob) < 65536, 'Sprite.off is 16 bits'
    for r, o, d in zip(rows, offs, datas):
        r[6] = o if d else 0
    return rows, pals_rgb, pals_a, bytes(blob)


def write(st, rows, pals_rgb, pals_a, blob):
    s = st.sfx
    c = [MARK]
    c += [st.defs[k].rstrip('\n') for k in ('sprites', 'pal_rgb', 'pal_a', 'blob')]
    c.append('#else')
    c.append('const Sprite sprites%s[%s] = {' % (s, st.count))
    c += ['  {%d,%d,%d,%d,%d,%d,%d},' % tuple(r) for r in rows]
    c.append('};')
    c.append('const uint16_t sprite_pal_rgb%s[][16] = {' % s)
    c += ['  {' + ','.join('0x%04x' % v for v in p) + '},' for p in pals_rgb or [[0] * 16]]
    c.append('};')
    c.append('const uint8_t sprite_pal_a%s[][8] = {' % s)
    c += ['  {' + ','.join(str(p[k] | p[k + 1] << 4) for k in range(0, 16, 2)) + '},' for p in pals_a or [[0] * 16]]
    c.append('};')
    c.append('const uint8_t sprite_blob%s[%d] = {' % (s, max(1, len(blob))))
    for i in range(0, len(blob), 32):
        c.append('  ' + ','.join(str(b) for b in blob[i:i + 32]) + ',')
    c.append('};')
    c.append(END)
    st.path.write_text(st.rest.rstrip('\n') + '\n' + '\n'.join(c) + '\n')


def main():
    names = {}
    for hdr, base in (('assets.h', 0), ('assets_lv.h', None)):
        for m in re.finditer(r'  (SPR_\w+) = (SPR_COUNT \+ )?(\d+),', (ROOT / 'src' / hdr).read_text()):
            names[m.group(1)] = int(m.group(3)) + (0 if base == 0 else 1 << 16)
    count = int(re.search(r'SPR_COUNT = (\d+)', (ROOT / 'src/assets.h').read_text()).group(1))
    gid = lambda n: names[n] if names[n] < 1 << 16 else count + names[n] - (1 << 16)
    lj = json.loads((ROOT / 'levels/lite.json').read_text())
    want = set(lj['sprites'])
    code = set()
    for f in sorted((ROOT / 'src').glob('*.[ch]')):
        if f.name.startswith(('assets', 'objdefs', 'leveldata')):
            continue
        code |= set(re.findall(r'\bSPR_\w+', f.read_text()))
    want |= {n for n in code if n in names}
    keep = {gid(n) for n in want}
    keep |= {gid(n) + k for n in lj['random3'] for k in (1, 2)}
    keep |= {gid(n) + k for n in lj['coin'] for k in (1, 2, 3)}
    keep |= {gid(n) + k for n, cnt in FAMILIES.items() for k in range(cnt)}
    named = {gid(n) for n in names}
    glyphs = {i for i in range(count) if i not in named}   # glyph_* sprites have no SPR_ name
    keep |= glyphs
    src = (ROOT / 'src/assets.c').read_text()
    half_glyphs = set()
    for name in HALF_FONTS:
        base = int(re.search(r'\{\d+,\d+,-?\d+,-?\d+,\d+,(\d+),adv_%s\}' % name, src).group(1))
        n = len(re.search(r'adv_%s\[\] = \{([\d,]*)\}' % name, src).group(1).split(','))
        half_glyphs |= set(range(base, base + n))
    total = 0
    for fname, sfx, base in (('assets.c', '', 0), ('assets_lv.c', '_lv', count)):
        st = Set(ROOT / 'src' / fname, sfx)
        k = {i - base for i in keep if base <= i < base + len(st.sprites)}
        g = {i - base for i in glyphs if base <= i < base + len(st.sprites)}
        hg = {i - base for i in half_glyphs if base <= i < base + len(st.sprites)}
        fl = {gid(n) - base for n in FULL if base <= gid(n) < base + len(st.sprites)}
        rows, pr, pa, blob = lite(st, k, g, hg, fl)
        write(st, rows, pr, pa, blob)
        total += len(blob)
        print('%s: %d of %d sprites, %d half size, blob %d -> %d bytes, %d palettes' % (
            fname, len(k), len(st.sprites), sum(1 for r in rows if r[4] & FMT_HALF), len(st.blob), len(blob), len(pr)))


if __name__ == '__main__':
    main()
