#!/usr/bin/env python3
"""src/data.bin made small enough for NumPlay: tools/pack.py's pictures and fonts (format 1), resampled and packed again.

    python3 -I tools/shrink.py IN OUT [--png DIR]     (IN: the data.bin pack.py writes; OUT: src/data.bin, and
                                                       src/data.h is written again next to it)
    python3 -I tools/shrink.py --check src/data.bin   (every picture and font of the small one read back)

tools/pack.py makes the big data.bin from the game's own pictures (1.2 MB: 256 colours, 44 pixels a meter); this keeps
what a calculator's screen shows of it, in about 50 KB:
- the pictures of the road (vehicles, Bill, coins...) at half their size or less (their pixels a meter and pivots with
  them, so they are drawn as big as before), the stages' ground and surface strips at a quarter or half, the menus'
  pictures smaller and drawn bigger again (zoom), each in 16 colours or fewer (k-means), packed 1, 2 or 4 bits a pixel;
  pictures alike share their colours (one palette);
- not kept: the garage's and title's vehicle pictures (the game draws the vehicle itself, from its parts), the
  pickers' small pictures and the stages' cards (drawn from the stage's sky, ground and surface), START;
- the fonts: the small and middle ones, 2 bits a pixel (nothing, outline half, outline, letter); the large and the
  extra large are those two drawn twice as big.

data.bin, format 2: "HCRD", the number of pictures and fonts (u32 each), 0, then where each one starts (u32), then:
- palettes: ncolors colours as premultiplied R, G, B, A bytes, then for an opaque picture's the same as RGB565 (u16);
- a picture: w, h (u16), ncolors, flags (u8: 1 opaque, 2 cropped, 4 tiled, bits 4-5 the bits a pixel: 1 << them),
  clear colour, zoom (u8: the screen pixels a pixel of a menu's picture is drawn), pixels a meter x 4 (u16, 0: the
  menus'), pivot x 4 (s16, s16), its palette's offset in 4 bytes from the start of data.bin (u16); a cropped one's
  box (x, y, w, h: u8 each); its pixels row by row, each row starting on a byte, or tiled as format 1 (res.h);
- a font: first character, count, line height, ascent (u8 each), then a glyph each (w, h, x and y of its top-left,
  advance, 0, offset of its bitmap: u8 u8 s8 s8 u8 u8 u16) and the bitmaps, 2 bits a pixel, high bits first."""
import math
import os
import re
import struct
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))

# ------------------------------------------------------------------ format 1 (tools/pack.py)


def read_v1(path, hpath):
    d = open(path, "rb").read()
    assert d[:4] == b"HCRD"
    names = [n for n in re.findall(r"^\s+IMG_(\w+),", open(hpath).read(), re.M)]
    nimg, nf = struct.unpack_from("<II", d, 4)
    assert len(names) == nimg, "data.h does not go with data.bin"
    offs = list(struct.unpack_from("<%dI" % (nimg + nf), d, 16)) + [len(d)]
    pics = []
    for i in range(nimg):
        o = offs[i]
        w, h, n, fl, ppm, px, py, cl = struct.unpack_from("<HHHHHhhH", d, o)
        pal = np.frombuffer(d, np.uint8, 4 * n, o + 16).reshape(n, 4).astype(np.float32)
        at = o + 16 + 4 * n + (2 * n if fl & 1 else 0)
        cx, cy, cw, ch = (0, 0, w, h)
        if fl & 2:
            cx, cy, cw, ch = d[at:at + 4]
            at += 4
        if fl & 4:
            idx = untile(d, at, cw, ch)
        else:
            idx = np.frombuffer(d, np.uint8, cw * ch, at).reshape(ch, cw)
        full = np.full((h, w), cl if fl & 2 else 0, np.uint8)
        full[cy:cy + ch, cx:cx + cw] = idx
        rgba = pal[full]
        if fl & 1:
            rgba[..., 3] = 255
        a = rgba[..., 3:4]
        rgb = np.where(a > 0, rgba[..., :3] * 255 / np.maximum(a, 1), 0)
        img = np.clip(np.concatenate([rgb, a], -1), 0, 255).round().astype(np.uint8)
        pics.append(dict(name=names[i], img=img, ppm4=ppm, px4=px, py4=py, opaque=bool(fl & 1)))
    fonts = [d[offs[nimg + j]:offs[nimg + j + 1]] for j in range(nf)]
    return pics, fonts


def untile(d, at, w, h):
    cols, rows = (w + 7) >> 3, (h + 7) >> 3
    out = np.zeros((rows * 8, cols * 8), np.uint8)
    tiles = at + 2 * cols * rows
    for ty in range(rows):
        for tx in range(cols):
            k = ty * cols + tx
            t = tiles + (d[at + 2 * k] | d[at + 2 * k + 1] << 8)
            n = d[t]
            t += 1
            tw, th = min(8, w - 8 * tx), min(8, h - 8 * ty)
            for pos in range(tw * th):
                if n == 0:
                    v = d[t + pos]
                elif n == 1:
                    v = d[t]
                else:
                    bits = 1 if n == 2 else 2 if n <= 4 else 4
                    bit = pos * bits
                    v = d[t + ((d[t + n + (bit >> 3)] >> (8 - bits - (bit & 7))) & ((1 << bits) - 1))]
                out[8 * ty + pos // tw, 8 * tx + pos % tw] = v
    return out[:h, :w]


def glyphs_v1(f):
    """A format 1 font: (first, height, ascent, [(w, h, x, y, adv, bitmap: fill << 4 | outline)])."""
    first, count, height, asc = f[:4]
    base = 4 + 12 * count
    out = []
    for g in range(count):
        w, h, x, y, adv, packed = struct.unpack_from("<BBbbBB", f, 4 + 12 * g)
        at = base + struct.unpack_from("<I", f, 4 + 12 * g + 8)[0]
        if packed:
            starts = struct.unpack_from("<%dH" % (h + 1), f, at)
            ops = at + 2 * (h + 1)
            rows = []
            for r in range(h):
                b, i, row = f[ops + starts[r]:ops + starts[r + 1]], 0, bytearray()
                while i < len(b):
                    op = b[i]
                    i += 1
                    if op & 128:
                        row += bytes([b[i]]) * ((op & 127) + 1)
                        i += 1
                    else:
                        row += b[i:i + op + 1]
                        i += op + 1
                rows.append(bytes(row[:w]))
            bm = np.frombuffer(b"".join(rows), np.uint8).reshape(h, w)
        else:
            bm = np.frombuffer(f, np.uint8, w * h, at).reshape(h, w)
        out.append((w, h, x, y, adv, bm))
    return first, height, asc, out

# ------------------------------------------------------------------ what is kept, and how


DROP = ("ICON_", "THUMB_", "STAGE_", "START")
BITS = ("SMOKE", "DIRT", "SNOW", "GRASS", "SLIME", "DIRT_MUD", "FIRE")   # (the run's bits: dust, smoke, fire)


def plan(name):
    """(the size kept: 1 / factor, colours, the palette it shares or None), or None: not kept"""
    if name.startswith(DROP):
        return None
    if name == "MENU_BG":
        return 8, 16, None
    if name.startswith("GROUND_"):   # (a few tones of rock or soil)
        return 4, 4, None
    if name.startswith("SURF_"):     # (the Highway's railing needs more)
        return 2, 16 if name == "SURF_HIGHWAY" else 4, None
    if name.startswith("PIT_"):
        return 4, 16, None
    if name.startswith("SKY"):
        return 1, 8, None
    if name.startswith("COIN"):
        return (1 if name == "COIN_ICON" else 2), 16, "coins"
    if name.startswith("WHEEL_"):
        return 2, 16, "wheels"
    if name.startswith(("BILL_", "PASS")):
        return 2, 16, "people"
    if name.startswith(("UP_", "LOCK")):
        return 2 if name.startswith("UP_") else 1, 16, "icons"
    if name.startswith(("PEDAL_", "METER_", "NEEDLE")):
        return 2 if name.startswith("PEDAL_") else 1 if name == "NEEDLE" else 2, 16, "dash"
    if name in BITS:   # (16 colours: drawn quicker)
        return 2, 16, "bits"
    if name in ("FUEL_ICON",):
        return 1, 16, None
    if name.startswith("CH_") or name.startswith("LAYER_"):
        return 2.5, 16, None
    return 2, 16, None

# ------------------------------------------------------------------ resampling and colours


def down(rgba, k):
    """The picture k times smaller (premultiplied box filter)."""
    if k == 1:
        return rgba
    h, w = rgba.shape[:2]
    nw, nh = max(1, round(w / k)), max(1, round(h / k))
    a = rgba[..., 3:4].astype(np.float32) / 255
    p = np.concatenate([rgba[..., :3] / 255 * a, a], -1).astype(np.float32)
    q = np.stack([np.asarray(Image.fromarray(p[..., i]).resize((nw, nh), Image.BOX)) for i in range(4)], -1)
    al = q[..., 3:4]
    rgb = np.where(al > 1e-4, q[..., :3] / np.maximum(al, 1e-4), 0)
    return (np.clip(np.concatenate([rgb, al], -1), 0, 1) * 255 + 0.5).astype(np.uint8)


WEIGHT = np.array([1.0, 1.3, 0.8, 1.2], np.float32)   # (green and alpha count more)


def premul(rgba, opaque):
    a = rgba[..., 3:4].astype(np.float32)
    p = np.concatenate([rgba[..., :3] * a / 255, a], -1).reshape(-1, 4)
    if opaque:
        p[:, 3] = 255
    return p


def kmeans(cols, cnt, k, iters=30):
    """k colours for these (weighted by cnt): k-means from a k-means++ start (the same every time)."""
    if len(cols) <= k:
        return cols.copy()
    rng = np.random.default_rng(1)
    x = cols * WEIGHT
    c = [x[np.argmax(cnt)]]
    d = ((x - c[0]) ** 2).sum(1)
    for _ in range(1, k):
        p = d * cnt
        i = rng.choice(len(x), p=p / p.sum()) if p.sum() > 0 else int(np.argmax(d))
        c.append(x[i])
        d = np.minimum(d, ((x - x[i]) ** 2).sum(1))
    c = np.array(c)
    for _ in range(iters):
        a = ((x[:, None, :] - c[None]) ** 2).sum(2).argmin(1)
        for j in range(k):
            m = a == j
            if m.any():
                c[j] = (x[m] * cnt[m, None]).sum(0) / cnt[m].sum()
    return c / WEIGHT


def palette(pixels, k, opaque):
    """k colours (premultiplied RGBA, uint8) for these pixels; the first fully clear when any pixel is."""
    clear = pixels[:, 3] < 6
    fixed = [] if opaque or not clear.any() else [np.zeros(4, np.float32)]
    sel = pixels if opaque else pixels[~clear]
    u, cnt = np.unique(np.round(sel).astype(np.int32), axis=0, return_counts=True)
    c = kmeans(u.astype(np.float32), cnt.astype(np.float32), k - len(fixed)) if len(u) else np.zeros((0, 4))
    pal = np.clip(np.round(np.concatenate([np.array(fixed).reshape(-1, 4), c])), 0, 255)
    pal[:, :3] = np.minimum(pal[:, :3], pal[:, 3:4])
    if opaque:
        pal[:, 3] = 255
    return pal.astype(np.uint8)


def indices(pixels, pal, opaque):
    idx = ((pixels[:, None, :] * WEIGHT - pal[None].astype(np.float32) * WEIGHT) ** 2).sum(2).argmin(1)
    if not opaque and pal[0, 3] == 0:
        idx[pixels[:, 3] < 6] = 0
    return idx.astype(np.uint8)

# ------------------------------------------------------------------ format 2


def rgb565(r, g, b):
    return (r >> 3) << 11 | (g >> 2) << 5 | b >> 3


def pal_bytes(pal, opaque):
    out = bytearray()
    for r, g, b, a in pal:
        out += bytes((int(r), int(g), int(b), int(a)))
    if opaque:
        for r, g, b, a in pal:
            out += struct.pack("<H", rgb565(int(r), int(g), int(b)))
    out += bytes(-len(out) % 4)
    return bytes(out)


def bits_for(n):
    return 0 if n <= 2 else 1 if n <= 4 else 2 if n <= 16 else 3


def pack_rows(idx, b):
    bpp = 1 << b
    out = bytearray()
    for row in idx:
        acc, nb = 0, 0
        for v in row:
            acc = acc << bpp | int(v)
            nb += bpp
            if nb == 8:
                out.append(acc)
                acc, nb = 0, 0
        if nb:
            out.append(acc << (8 - nb))
    return bytes(out)


def tile_pack(idx):
    """Format 1's tiles (res.h) of these indices."""
    h, w = idx.shape
    offs, tiles = [], bytearray()
    for ty in range(0, h, 8):
        for tx in range(0, w, 8):
            raw = idx[ty:ty + 8, tx:tx + 8].tobytes()
            cols = list(dict.fromkeys(raw))
            t = b"\0" + raw
            if len(cols) <= 16:
                bits = 0 if len(cols) == 1 else 1 if len(cols) == 2 else 2 if len(cols) <= 4 else 4
                packed = bytearray((len(cols),)) + bytes(cols)
                if bits:
                    k = 8 // bits
                    for i in range(0, len(raw), k):
                        packed.append(sum(cols.index(c) << (8 - bits * (j + 1)) for j, c in enumerate(raw[i:i + k])))
                if len(packed) < len(t):
                    t = packed
            offs.append(len(tiles))
            tiles += t
    if len(tiles) >= 65536:
        return None
    return b"".join(struct.pack("<H", o) for o in offs) + bytes(tiles)


def picture(p, pal, pal_word, idx, opaque, zoom, tileable):
    """A picture's bytes: header, crop box, pixels."""
    h, w = idx.shape
    n = len(pal)
    flags = 1 if opaque else 0
    clear = 0
    box = b""
    cut = idx
    if not opaque and pal[0, 3] == 0 and not p["name"].startswith(("GROUND_", "SURF_", "PIT_", "SKY")):
        ys, xs = np.nonzero(pal[idx][..., 3])
        if len(ys) and max(w, h) <= 255:
            x0, y0, x1, y1 = xs.min(), ys.min(), xs.max() + 1, ys.max() + 1
            if (x1 - x0) * (y1 - y0) < w * h:
                flags |= 2
                box = bytes((x0, y0, x1 - x0, y1 - y0))
                cut = idx[y0:y1, x0:x1]
    b = bits_for(n)
    px = pack_rows(cut, b)
    if tileable:
        t = tile_pack(cut)
        if t is not None and len(t) + 32 < len(px):
            px, flags = t, flags | 4
    flags |= b << 4
    head = struct.pack("<HHBBBBHhhH", w, h, n, flags, clear, zoom, p["ppm4"], p["px4"], p["py4"], pal_word)
    out = head + box + px
    return out + bytes(-len(out) % 4)


def font_v2(f):
    first, height, asc, gl = glyphs_v1(f)
    table, bits = bytearray(struct.pack("<BBBB", first, len(gl), height, asc)), bytearray()
    for w, h, x, y, adv, bm in gl:
        fq, lq = bm >> 4, bm & 15
        code = np.where(fq >= 8, 3, np.where((lq >= 8) | (fq >= 3), 2, np.where(lq >= 3, 1, 0))).astype(np.uint8)
        # (the glyph cut to its non-empty box)
        ys, xs = np.nonzero(code)
        if len(ys):
            code = code[ys.min():ys.max() + 1, xs.min():xs.max() + 1]
            x, y = x + int(xs.min()), y + int(ys.min())
            h, w = code.shape
        else:
            w = h = 0
        assert len(bits) < 65536
        table += struct.pack("<BBbbBBH", w, h, x, y, adv, 0, len(bits))
        flat = code.reshape(-1)
        acc = 0
        for i in range(0, len(flat), 4):
            q = list(flat[i:i + 4]) + [0] * (4 - len(flat[i:i + 4]))
            bits.append(q[0] << 6 | q[1] << 4 | q[2] << 2 | q[3])
            acc += 1
    out = table + bits
    return bytes(out + bytes(-len(out) % 4))


def shrink(src, hsrc, dst, hdst, png=None):
    pics, fonts = read_v1(src, hsrc)
    kept = []
    for p in pics:
        pl = plan(p["name"])
        if pl is None:
            continue
        k, ncol, group = pl
        img = down(p["img"], k)
        oh, ow = p["img"].shape[:2]
        h, w = img.shape[:2]
        q = dict(p)
        if p["ppm4"]:   # (as big in the world as before)
            s = w / ow
            q["ppm4"] = max(1, round(p["ppm4"] * s))
            q["px4"], q["py4"] = round(p["px4"] * s), round(p["py4"] * h / oh)
            zoom = 1
        else:           # (drawn k times bigger on the menus; the ground's, the strips' and the bits' (sized by their
            # width in src/run.c) scale is their size)
            q["px4"], q["py4"] = round(p["px4"] * w / ow), round(p["py4"] * h / oh)
            zoom = int(k) if k == int(k) and p["name"] not in BITS else 1
        assert not p["name"].startswith("GROUND_") or w == h <= 32, "src/gfx.c keeps a ground of 32 x 32 at most"
        q.update(img=img, ncol=ncol, group=group or p["name"], zoom=zoom)
        kept.append(q)
    # the palettes: one for each group, from all its pictures' pixels
    groups = {}
    for q in kept:
        groups.setdefault(q["group"], []).append(q)
    pal_blob = bytearray()
    for g, qs in groups.items():
        opaque = qs[0]["opaque"]
        assert all(q["opaque"] == opaque for q in qs), g
        allpx = np.concatenate([premul(q["img"], opaque) for q in qs])
        pal = palette(allpx, qs[0]["ncol"], opaque)
        for q in qs:
            q["idx"] = indices(premul(q["img"], opaque), pal, opaque).reshape(q["img"].shape[:2])
        used = sorted(set(np.concatenate([q["idx"].reshape(-1) for q in qs]).tolist()) | ({0} if pal[0, 3] == 0 else set()))
        remap = np.zeros(256, np.uint8)
        remap[used] = np.arange(len(used))
        pal = pal[used]
        for q in qs:
            q["idx"] = remap[q["idx"]]
            q["pal"] = pal
        qs[0]["palbytes"] = pal_bytes(pal, opaque)
    names = [q["name"] for q in kept]
    head = 16 + 4 * (len(kept) + 2)
    blob = bytearray(head)
    for g, qs in groups.items():
        word = len(blob) // 4
        assert word < 65536
        blob += qs[0]["palbytes"]
        for q in qs:
            q["palw"] = word
    offs = []
    for q in kept:
        offs.append(len(blob))
        # (tiled: the menus' pictures, not the backdrop, nor the run's: the sky, ground, dashboard, clouds)
        tileable = q["name"] in ("LOGO", "LOCK") or q["name"].startswith("UP_")
        blob += picture(q, q["pal"], q["palw"], q["idx"], q["opaque"], q["zoom"], tileable)
    for f in fonts[:2]:   # (the small and middle ones; the large ones are them twice as big)
        offs.append(len(blob))
        blob += font_v2(f)
    struct.pack_into("<4sIII", blob, 0, b"HCRD", len(kept), 2, 2)
    struct.pack_into("<%dI" % len(offs), blob, 16, *offs)
    open(dst, "wb").write(blob)
    h = ["/* Generated by tools/shrink.py: what src/data.bin holds. */", "#ifndef HC_DATA_H", "#define HC_DATA_H",
         "#include <stdint.h>", "", "enum {"]
    h += [f"  IMG_{n}," for n in names]
    h += ["  IMG_COUNT", "};", "/* FONT_L and FONT_XL: FONT_S and FONT_M twice as big */",
          "enum { FONT_S, FONT_M, FONT_L, FONT_XL, FONT_COUNT };", "#define FONT_STORED 2", "#endif", ""]
    open(hdst, "w").write("\n".join(h))
    print(f"{dst}: {len(blob)} bytes, {len(kept)} pictures ({len(groups)} palettes), 2 fonts")
    if png:
        dump(dst, hdst, png)
    return blob


# ------------------------------------------------------------------ reading format 2 back


def read_v2(path, hpath=None):
    d = open(path, "rb").read()
    magic, nimg, nf, ver = struct.unpack_from("<4sIII", d)
    assert magic == b"HCRD" and ver == 2, "not format 2"
    offs = struct.unpack_from("<%dI" % (nimg + nf), d, 16)
    names = re.findall(r"^\s+IMG_(\w+),", open(hpath).read(), re.M) if hpath else [str(i) for i in range(nimg)]
    pics = []
    for i in range(nimg):
        o = offs[i]
        w, h, n, fl, clear, zoom, ppm4, px4, py4, palw = struct.unpack_from("<HHBBBBHhhH", d, o)
        assert 0 < w <= 320 and 0 < h <= 240 and 0 < n <= 256 and zoom >= 1 and 4 * palw + 4 * n <= len(d), names[i]
        pal = np.frombuffer(d, np.uint8, 4 * n, 4 * palw).reshape(n, 4)
        at = o + 16
        cx, cy, cw, ch = 0, 0, w, h
        if fl & 2:
            cx, cy, cw, ch = d[at:at + 4]
            at += 4
            assert cx + cw <= w and cy + ch <= h and cw and ch, names[i]
        if fl & 4:
            idx = untile(d, at, cw, ch)
        else:
            b = 1 << (fl >> 4 & 3)
            stride = (cw * b + 7) // 8
            raw = np.frombuffer(d, np.uint8, stride * ch, at).reshape(ch, stride)
            bits = np.unpackbits(raw, axis=1).reshape(ch, -1)[:, :cw * b].reshape(ch, cw, b)
            idx = (bits * (1 << np.arange(b - 1, -1, -1))).sum(2).astype(np.uint8)
        assert idx.max() < n, names[i]
        full = np.full((h, w), clear, np.uint8)
        full[cy:cy + ch, cx:cx + cw] = idx
        pics.append(dict(name=names[i], w=w, h=h, n=n, flags=fl, zoom=zoom, ppm4=ppm4, pal=pal, idx=full))
    fonts = []
    for j in range(nf):
        o = offs[nimg + j]
        first, count, height, asc = d[o:o + 4]
        gl = []
        for g in range(count):
            w, h, x, y, adv, _, off = struct.unpack_from("<BBbbBBH", d, o + 4 + 8 * g)
            at = o + 4 + 8 * count + off
            nb = (w * h + 3) // 4
            assert at + nb <= len(d)
            q = np.unpackbits(np.frombuffer(d, np.uint8, nb, at)).reshape(-1, 2)
            gl.append((w, h, x, y, adv, (q[:, 0] * 2 + q[:, 1])[:w * h].reshape(h, w)))
        fonts.append((first, height, asc, gl))
    return pics, fonts


def dump(path, hpath, out):
    os.makedirs(out, exist_ok=True)
    pics, fonts = read_v2(path, hpath)
    for p in pics:
        pal = p["pal"].astype(np.float32)
        rgba = pal[p["idx"]]
        a = rgba[..., 3:4]
        rgb = np.where(a > 0, rgba[..., :3] * 255 / np.maximum(a, 1), 0)
        im = np.clip(np.concatenate([rgb, a], -1), 0, 255).astype(np.uint8)
        Image.fromarray(im, "RGBA").save(os.path.join(out, p["name"] + ".png"))


def check(path):
    hpath = os.path.join(os.path.dirname(path), "data.h")
    pics, fonts = read_v2(path, hpath)
    h = open(hpath).read()
    assert f"  IMG_{pics[-1]['name']},\n  IMG_COUNT" in h
    for first, height, asc, gl in fonts:
        assert len(gl) == 95 and first == 32
    print(f"{path}: {len(pics)} pictures, {len(fonts)} fonts read back")


if __name__ == "__main__":
    a = sys.argv[1:]
    if a[0] == "--check":
        check(a[1])
    else:
        png = a[a.index("--png") + 1] if "--png" in a else None
        src, dst = a[0], a[1]
        shrink(src, os.path.join(os.path.dirname(src), "data.h") if os.path.exists(
            os.path.join(os.path.dirname(src), "data.h")) else os.path.join(HERE, "..", "src", "data.h"),
            dst, os.path.join(os.path.dirname(dst), "data.h"), png)
