#!/usr/bin/env python3
"""Shrinks Among Us' art for the calculator: reads art/full.bin and art/full.h (the full-size art tools/pack.py made
from the game's own pictures) and writes the small src/data.bin and src/data.h the game is built with:

    python3 -I tools/shrink.py

Everything is only resampled, requantised, packed or dropped, nothing drawn anew:
* the ship's floor at half its size (drawn 2x), 40 colours for the whole ship, in blocks of 32x32 texels each packed
  on its own (games/common/np_px.py, from probabilities trained on all of them), unpacked into a cache around the
  camera (res.c); the consoles' outlines at that size too, the masks of what stands in front at a quarter
* the tasks' panels at a third of their size (drawn 3x), 8 colours (the wires' 16), their pieces at half size or
  full size when small, 8 colours; the meeting's tablet, the kill's flames, the title's logo, the map...: smaller,
  16 colours or fewer. Packed together by screen ("banks", unpacked into RAM when the screen shows): their heads and
  colours as they are, their pixels as pictures (games/common/np_px.py: each pixel from its neighbours)
* the players: 16 mixes of body, visor and shadow (4 bits a pixel), half the walk's frames, a third of the ghost's;
  the kill: a third of its frames at half size; the doors and vents: a third of their frames at half size
* the fonts: 2-bit coverage; the huge one dropped (the big one drawn 2x instead)
* what the game draws all the time (players, doors, vents, fonts, masks) packed in one "core", unpacked at start
* the pictures nothing draws dropped
Python 3 with Pillow and NumPy."""
import math
import os
import re
import struct
import sys
import zlib

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "common"))
import np_px  # noqa: E402  (the packer of games/common/np_px.h)

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
FULL_BIN = os.path.join(ROOT, "art", "full.bin")
FULL_H = os.path.join(ROOT, "art", "full.h")
OUT_BIN = os.path.join(ROOT, "src", "data.bin")
OUT_H = os.path.join(ROOT, "src", "data.h")

SHIP_S = 2          # the ship's floor: a texel is 2x2 screen pixels
SHIP_BLOCK = 32     # texels a block side
SHIP_COLORS = 40
SHIP_BITS = 6       # (SHIP_COLORS of them)
SHIP_INIT = [0]     # where the ship's starting probabilities are in its blob
MASK_S = 4          # what stands in front (drawn again over who's behind it): a bit for 4x4 screen pixels

# (knobs for trying sizes: SHRINK="bg_s=3 bg_c=8")
KNOB = dict(bg_s=3, bg_c=8, part_c=8, part_area=200, hud_c=8, flame_s=3, kill_step=3)
for _kv in os.environ.get("SHRINK", "").split():
    KNOB[_kv.split("=")[0]] = int(_kv.split("=")[1])

P_4BIT, P_OPAQUE, P_MIX, P_2BIT = 1, 2, 4, 8


# ---- reading the full-size data (the format tools/pack.py writes) ----

def c565(v):
    return ((v >> 11) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31)


def rgb565(r, g, b):
    return ((int(r) >> 3) << 11) | ((int(g) >> 2) << 5) | (int(b) >> 3)


def unzip(b):
    size = struct.unpack_from("<I", b)[0]
    out = zlib.decompressobj(-15).decompress(b[4:])
    assert len(out) == size
    return out


class Full:
    def __init__(self):
        D = self.D = open(FULL_BIN, "rb").read()
        magic, self.npics, self.nfonts, self.nb = struct.unpack_from("<4sIII", D, 0)
        assert magic == b"AUSD"
        self.offs = list(struct.unpack_from("<%dI" % self.nb, D, 16)) + [len(D)]
        self.lines = open(FULL_H).read().splitlines()
        self.defs = {}
        for l in self.lines:
            m = re.match(r"#define (\w+) (-?\d+)$", l.strip())
            if m:
                self.defs[m.group(1)] = int(m.group(2))
        self.packed_pics = set(range(self.defs["PIC_KILL_IMP"], self.defs["PIC_KILL_IMP"] + 2 * self.defs["N_KILL_IMP"]))

    def raw(self, i):
        return self.D[self.offs[i]:self.offs[i + 1]]

    def mix(self, blob):
        return np.frombuffer(self.raw(blob)[:1024], np.uint8).reshape(256, 4)

    def pic(self, i):
        """{w, h, ox, oy, mix: bool, rgba or mixw (h, w, 4) uint8}"""
        b = self.raw(i)
        if i in self.packed_pics:
            b = unzip(b)
        w, h, ox, oy, nc, fl, _ = struct.unpack_from("<HHhhBBH", b, 0)
        n = nc or 256
        p = 12
        if not fl & P_MIX:
            pal = struct.unpack_from("<%dH" % n, b, p)
            p += 2 * n
            alpha = b[p:p + n]
            p += n
            p += -p % 4
        if fl & P_4BIT:
            rw = (w + 1) // 2
            px = np.frombuffer(b[p:p + rw * h], np.uint8).reshape(h, rw)
            idx = np.empty((h, rw * 2), np.uint8)
            idx[:, 0::2], idx[:, 1::2] = px >> 4, px & 15
            idx = idx[:, :w]
        else:
            idx = np.frombuffer(b[p:p + w * h], np.uint8).reshape(h, w)
        if fl & P_MIX:
            return dict(w=w, h=h, ox=ox, oy=oy, mix=True, idx=idx)
        col = np.array([c565(v) + (a,) for v, a in zip(pal, alpha)], np.uint8)
        return dict(w=w, h=h, ox=ox, oy=oy, mix=False, rgba=col[idx])

    def tiles(self, i, packed):
        b = self.raw(i)
        if packed:
            b = unzip(b)
        tw, th, ox, oy, toff = struct.unpack_from("<HHhhI", b, 0)
        tmap = struct.unpack_from("<%dH" % (tw * th), b, 12)
        img = np.zeros((th * 16, tw * 16, 4), np.uint8)
        cache = {}
        for k, t in enumerate(tmap):
            if t == 0xFFFF:
                continue
            if t not in cache:
                d = b[toff + (t & 0x7FFF) * 160:]
                pal = struct.unpack_from("<16H", d, 0)
                px = np.frombuffer(d[32:160], np.uint8)
                idx = np.empty(256, np.uint8)
                idx[0::2], idx[1::2] = px >> 4, px & 15
                col = np.array([c565(p) + (255,) for p in pal], np.uint8)
                tile = col[idx].reshape(16, 16, 4).copy()
                if t & 0x8000:
                    tile[idx.reshape(16, 16) == 15, 3] = 0
                cache[t] = tile
            ty, tx = divmod(k, tw)
            img[ty * 16:ty * 16 + 16, tx * 16:tx * 16 + 16] = cache[t]
        return dict(rgba=img, ox=ox, oy=oy)

    def font(self, i):
        b = self.raw(i)
        first, count, height, ascent = struct.unpack_from("<BBBB", b, 0)
        bits = b[4 + 12 * count:]
        glyphs = []
        for k in range(count):
            w, h, x, y, adv, _, _, off = struct.unpack_from("<BBbbBBHI", b, 4 + 12 * k)
            n = w * h
            a = np.frombuffer(bits[off:off + (n + 1) // 2], np.uint8)
            v = np.zeros(2 * len(a), np.uint8)
            v[0::2], v[1::2] = a >> 4, a & 15
            glyphs.append(dict(w=w, h=h, x=x, y=y, adv=adv, cov=v[:n].reshape(h, w)))
        return dict(first=first, height=height, ascent=ascent, glyphs=glyphs)


# ---- colours: median cut, then k-means (tools/pack.py's) ----

def quantize(px, n, alpha=True):
    """px: (N, 4) uint8 RGBA. Returns (palette (K, 4) uint8, index (N,) uint8); entry 0 is clear when any pixel is."""
    px = np.asarray(px, dtype=np.uint8).reshape(-1, 4)
    clear = px[:, 3] < 8 if alpha else np.zeros(len(px), bool)
    solid = px[~clear].astype(np.int32)
    has_clear = bool(clear.any())
    k = n - (1 if has_clear else 0)
    if len(solid):
        if not alpha:
            solid[:, 3] = 255
        cols, inv, cnt = np.unique(solid, axis=0, return_inverse=True, return_counts=True)
        inv = inv.reshape(-1)
        if len(cols) <= k:
            centers = cols.astype(np.float64)
            lab = np.arange(len(cols))
        else:
            w = np.array([1.0, 1.2, 0.8, 1.5])
            pts = cols.astype(np.float64) * w
            boxes = [np.arange(len(cols))]
            while len(boxes) < k:
                best, bi = -1, -1
                for i, b in enumerate(boxes):
                    if len(b) < 2:
                        continue
                    rng = (pts[b].max(0) - pts[b].min(0)).max() * math.sqrt(cnt[b].sum())
                    if rng > best:
                        best, bi = rng, i
                if bi < 0:
                    break
                b = boxes.pop(bi)
                ch = np.argmax(pts[b].max(0) - pts[b].min(0))
                order = b[np.argsort(pts[b, ch], kind="stable")]
                cum = np.cumsum(cnt[order])
                cut = int(np.searchsorted(cum, cum[-1] / 2))
                cut = min(max(cut, 1), len(order) - 1)
                boxes += [order[:cut], order[cut:]]
            centers = np.array([(pts[b] * cnt[b, None]).sum(0) / cnt[b].sum() for b in boxes])
            for _ in range(10):
                lab = nearest(pts, centers)
                for j in range(len(centers)):
                    m = lab == j
                    if m.any():
                        centers[j] = (pts[m] * cnt[m, None]).sum(0) / cnt[m].sum()
            lab = nearest(pts, centers)
            centers = centers / w
        pal = np.clip(np.round(centers), 0, 255).astype(np.uint8)
        idx = np.zeros(len(px), np.uint8)
        idx[~clear] = lab[inv] + (1 if has_clear else 0)
    else:
        pal = np.zeros((0, 4), np.uint8)
        idx = np.zeros(len(px), np.uint8)
    if has_clear:
        pal = np.vstack([np.zeros((1, 4), np.uint8), pal])
    return pal, idx


def nearest(pts, centers):
    out = np.empty(len(pts), np.int64)
    for i in range(0, len(pts), 4096):
        d = ((pts[i:i + 4096, None, :] - centers[None, :, :]) ** 2).sum(2)
        out[i:i + 4096] = d.argmin(1)
    return out


def shrink_rgba(a, s):
    """box filter, s x s pixels to one (premultiplied alpha), the edges padded clear"""
    if s == 1:
        return a
    h, w = a.shape[:2]
    H, W = (h + s - 1) // s, (w + s - 1) // s
    p = np.zeros((H * s, W * s, 4), np.float64)
    p[:h, :w] = a
    al = p[:, :, 3:4] / 255.0
    pre = np.concatenate([p[:, :, :3] * al, al], 2)
    pre = pre.reshape(H, s, W, s, 4).mean((1, 3))
    out = np.zeros((H, W, 4))
    a1 = pre[:, :, 3]
    ok = a1 > 0
    out[ok, :3] = pre[ok, :3] / a1[ok, None]
    out[:, :, 3] = a1 * 255
    # nearly solid or nearly clear edges: snapped, fewer colours
    out[:, :, 3] = np.where(out[:, :, 3] > 240, 255, np.where(out[:, :, 3] < 12, 0, out[:, :, 3]))
    return np.clip(np.round(out), 0, 255).astype(np.uint8)


def pack_bits(idx, bpp):
    h, w = idx.shape
    per = 8 // bpp
    pw = (w + per - 1) // per * per
    idx = np.hstack([idx, np.zeros((h, pw - w), np.uint8)]).astype(np.uint8)
    out = np.zeros((h, pw // per), np.uint8)
    for k in range(per):
        out |= (idx[:, k::per] << (8 - bpp * (k + 1))).astype(np.uint8)
    return out.tobytes()


# ---- a picture: Pic {u16 w, h; i16 ox, oy; u8 ncolors, flags, scale, pad}, colours, alphas, pixels ----

def pic_bytes(w, h, ox, oy, scale, pal, idx, flags):
    """w, h, ox, oy on the screen; idx (h/scale, w/scale) stored pixels; pal (n, 4) RGBA or None (P_MIX). The
    picture as segments of np_px.pack(): its head and colours as they are, its pixels as a picture"""
    n = len(pal) if pal is not None else 16
    bpp = 2 if flags & P_2BIT else 4 if flags & P_4BIT else 8
    head = struct.pack("<HHhhBBBB", w, h, ox, oy, n & 255, flags, scale, 0)
    body = b""
    if not flags & P_MIX:
        body += struct.pack("<%dH" % len(pal), *[rgb565(*c[:3]) for c in pal])
        body += bytes(int(c[3]) for c in pal)
        body += b"\0" * (-(len(head) + len(body)) % 4)
    bits = max(1, (n - 1).bit_length())
    segs = [("raw", head + body), ("img", np.asarray(idx, np.int64), bits, bpp, True, True)]
    size = len(head) + len(body) + len(pack_bits(idx, bpp))
    if size % 4:
        segs.append(("raw", b"\0" * (-size % 4)))
    return segs


PX_MAXW = [0]   # the widest picture packed (np_px_unpack()'s rows)
PX_BITS, PX_LIT = 4, 4   # (np_px_unpack()'s pictures: 4 bits a pixel at most, their colours in the context of the left one's)


def packed_blob(segs):
    """a packed blob: its size unpacked, then np_px.pack()'s stream"""
    key = id(segs)
    if key not in _PACKED:
        for sg in segs:
            if sg[0] == "img":
                PX_MAXW[0] = max(PX_MAXW[0], np.asarray(sg[1]).shape[1])
        z, raw = np_px.pack(segs, PX_BITS, PX_LIT)
        _PACKED[key] = (segs, struct.pack("<I", len(raw)) + z)
    return _PACKED[key][1]


_PACKED = {}


def seg_len(segs):
    return sum(len(s[1]) if s[0] == "raw" else len(np_px.layout(s[1], s[3], s[4], s[5])) for s in segs)


def make_pic(rgba, ox, oy, scale=1, colors=16, opaque=False):
    a = shrink_rgba(rgba, scale)
    pal, idx = quantize(a.reshape(-1, 4), colors, alpha=not opaque)
    idx = idx.reshape(a.shape[:2])
    n = len(pal)
    bpp = 2 if n <= 4 else 4 if n <= 16 else 8
    flags = {2: P_2BIT, 4: P_4BIT, 8: 0}[bpp] | (P_OPAQUE if (pal[:, 3] == 255).all() else 0)
    H, W = idx.shape
    return pic_bytes(W * scale, H * scale, int(round(ox)), int(round(oy)), scale, pal, idx, flags)


class MixTable:
    """the players' pictures: each pixel one of a few mixes of body (r), visor (g), shadow (b) and alpha"""

    def __init__(self, table, n):
        self.table, self.n = table.astype(np.float64), n
        self.frames = []

    def add(self, key, P, scale=1):
        mw = self.table[P["idx"]]                       # (h, w, 4) weights 0-255
        if scale > 1:
            h, w = mw.shape[:2]
            H, W = (h + scale - 1) // scale, (w + scale - 1) // scale
            p = np.zeros((H * scale, W * scale, 4))
            p[:h, :w] = mw
            al = p[:, :, 3:4] / 255.0
            pre = np.concatenate([p[:, :, :3] * al, al], 2).reshape(H, scale, W, scale, 4).mean((1, 3))
            mw = np.zeros((H, W, 4))
            ok = pre[:, :, 3] > 0
            mw[ok, :3] = pre[ok, :3] / pre[ok, 3:4]
            mw[:, :, 3] = pre[:, :, 3] * 255
        self.frames.append((key, P, scale, mw))

    def pack(self):
        allw = np.vstack([f[3].reshape(-1, 4) for f in self.frames])
        allw = np.clip(np.round(allw), 0, 255).astype(np.uint8)
        pal, _ = quantize(allw, self.n)
        pf = pal.astype(np.float64)
        out = {}
        for key, P, scale, mw in self.frames:
            a = mw.reshape(-1, 4)
            d = ((a[:, None, :] - pf[None, :, :]) ** 2 * np.array([1, 1, 1, 2])).sum(2)
            idx = d.argmin(1).astype(np.uint8)
            idx[a[:, 3] < 8] = 0
            idx = idx.reshape(mw.shape[:2])
            H, W = idx.shape
            out[key] = pic_bytes(W * scale, H * scale, P["ox"], P["oy"], scale, None, idx, P_MIX | P_4BIT)
        table = b"".join(struct.pack("<4B", *[int(v) for v in c]) for c in pal)
        table += b"\0" * (4 * (16 - len(pal)))
        return out, table


# ---- the ship's floor: blocks of texels, 64 colours, each block packed ----

def make_ship(full):
    t = full.tiles(full.defs["BLOB_SHIP"], False)
    img = t["rgba"]
    H, W = img.shape[:2]
    # what's outside the ship: the black around it, reached from the edges (stars show through it)
    black = (img[:, :, :3].max(2) < 8) | (img[:, :, 3] < 8)
    outside = np.zeros_like(black)
    from collections import deque
    q = deque()
    for x in range(W):
        for y in (0, H - 1):
            if black[y, x] and not outside[y, x]:
                outside[y, x] = True
                q.append((y, x))
    for y in range(H):
        for x in (0, W - 1):
            if black[y, x] and not outside[y, x]:
                outside[y, x] = True
                q.append((y, x))
    while q:
        y, x = q.popleft()
        for dy, dx in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            ny, nx = y + dy, x + dx
            if 0 <= ny < H and 0 <= nx < W and black[ny, nx] and not outside[ny, nx]:
                outside[ny, nx] = True
                q.append((ny, nx))
    rgba = img.copy()
    rgba[:, :, 3] = np.where(outside, 0, 255)
    S = SHIP_S
    small = shrink_rgba(rgba, S)
    TH, TW = small.shape[:2]
    clear = small[:, :, 3] < 128
    pal, idx = quantize(small[~clear].reshape(-1, 4), SHIP_COLORS - 1, alpha=False)
    # (the colours from dark to light: the bits of neighbouring colours alike, which packs a little better)
    order = np.argsort(pal[:, 0].astype(int) * 30 + pal[:, 1].astype(int) * 59 + pal[:, 2].astype(int) * 11, kind="stable")
    inv = np.empty_like(order)
    inv[order] = np.arange(len(order))
    pal, idx = pal[order], inv[idx]
    full_idx = np.zeros((TH, TW), np.uint8)
    full_idx[~clear] = idx + 1
    pal = np.vstack([np.zeros((1, 4), np.uint8), pal])
    B = SHIP_BLOCK
    bw, bh = (TW + B - 1) // B, (TH + B - 1) // B
    grid = np.zeros((bh * B, bw * B), np.uint8)
    grid[:TH, :TW] = full_idx
    blocks = [[grid[by * B:(by + 1) * B, bx * B:(bx + 1) * B] for bx in range(bw)] for by in range(bh)]
    # each block packed on its own (np_px_image(), 6 bits), from probabilities trained on all of them
    init = np_px.train([(blk, SHIP_BITS) for row in blocks for blk in row if blk.any()], SHIP_BITS)
    # {u16 tw, th (texels), bw, bh (blocks); u16 colours[SHIP_COLORS]}, u32 where each row of blocks' streams starts
    # (bh + 1), u16 where each block's stream starts in its row and where the row ends (bh x (bw + 1): empty when
    # it ends where it starts), the starting probabilities, the streams
    head = struct.pack("<HHHH", TW, TH, bw, bh)
    head += struct.pack("<%dH" % SHIP_COLORS, *([rgb565(*c[:3]) for c in pal] + [0] * (SHIP_COLORS - len(pal))))
    n0 = len(head) + 4 * (bh + 1) + 2 * bh * (bw + 1)
    n0 += -n0 % 4
    init_at = n0
    pos = n0 + len(init)
    rows, rel, streams = [], [], b""
    for by in range(bh):
        rows.append(pos + len(streams))
        at = len(streams)
        for bx in range(bw):
            rel.append(len(streams) - at)
            blk = blocks[by][bx]
            if blk.any():
                z = np_px.pack_image(blk, SHIP_BITS, SHIP_BITS, 0, init, 2) or b"\0"
                streams += z
        rel.append(len(streams) - at)
        assert rel[-1] < 65536
    rows.append(pos + len(streams))
    blob = head + struct.pack("<%dI" % (bh + 1), *rows) + struct.pack("<%dH" % len(rel), *rel)
    blob += b"\0" * (n0 - len(blob)) + bytes(init) + streams
    print("ship: %dx%d texels (1/%d), %d colours, %dx%d blocks, %d stored, %d bytes" % (
        TW, TH, S, len(pal), bw, bh, sum(1 for row in blocks for blk in row if blk.any()), len(blob)))
    SHIP_INIT[0] = init_at
    return blob, (TW, TH), outside


def shrink_mask(bits_rows, w, h, S, x, y):
    """a mask at (x, y) in ship pixels (rows of whole bytes, lowest bit first) to texels: the texels it covers half"""
    m = np.unpackbits(np.frombuffer(bits_rows, np.uint8).reshape(h, -1), axis=1, bitorder="little")[:, :w]
    tx0, ty0 = x // S, y // S
    tx1, ty1 = (x + w + S - 1) // S, (y + h + S - 1) // S
    big = np.zeros(((ty1 - ty0) * S, (tx1 - tx0) * S), np.float64)
    big[y - ty0 * S:y - ty0 * S + h, x - tx0 * S:x - tx0 * S + w] = m
    t = big.reshape(ty1 - ty0, S, tx1 - tx0, S).mean((1, 3)) >= 0.5
    tw, th = tx1 - tx0, ty1 - ty0
    return [("img", t.astype(np.int64), 1, 1, False, True)], tx0, ty0, tw, th


# ---- fonts: Font {first, count, height, ascent}, Glyph {w, h, x, y, adv, u16 off}[], 2-bit coverage ----

def make_font(F):
    """the font as segments of np_px.pack(): its head and glyphs' boxes, then each glyph's coverage as a picture"""
    nbits = 0
    heads = b""
    imgs = []
    for g in F["glyphs"]:
        cov = g["cov"]
        if g["w"] == 0 or g["h"] == 0:
            heads += struct.pack("<BBbbBBH", 0, 0, 0, 0, g["adv"], 0, 0)
            continue
        q = (cov.astype(np.int64) * 3 + 7) // 15     # 0-15 to 0-3
        heads += struct.pack("<BBbbBBH", g["w"], g["h"], g["x"], g["y"], g["adv"], 0, nbits)
        imgs.append(("img", q, 2, 2, True, False))
        nbits += (q.size + 3) // 4
    head = struct.pack("<BBBB", F["first"], len(F["glyphs"]), F["height"], F["ascent"]) + heads
    segs = [("raw", head)] + imgs
    if (len(head) + nbits) % 4:
        segs.append(("raw", b"\0" * (-(len(head) + nbits) % 4)))
    return segs


# ---- what goes where ----

def main():
    full = Full()
    d = full.defs
    npics = full.npics
    blobs = []          # [bytes, packed]
    picdir = [None] * npics   # (blob, offset)
    extra_defs = []

    def add_blob(b, packed=False, tag="?"):
        blobs.append((b, packed, tag))
        return len(blobs) - 1

    class Bank:
        def __init__(self, name):
            self.name, self.items, self.segs, self.size = name, [], [], 0

        def put(self, pid, segs):
            self.items.append((pid, self.size))
            self.segs += segs
            self.size += seg_len(segs)

        def put_raw(self, segs):
            at = self.size
            self.put(None, segs)
            if self.size % 4:
                self.put(None, [("raw", b"\0" * (-self.size % 4))])
            return at

        def close(self):
            bi = add_blob(self.segs, True, "bank " + self.name)
            for pid, off in self.items:
                if pid is not None:
                    picdir[pid] = (bi, off)
            print("bank %-10s %6d bytes unpacked, %6d packed" % (self.name, self.size, len(packed_blob(self.segs))))
            return bi, self.size

    # what the game draws all the time, packed once and unpacked into RAM when it starts ("core"): the players, the
    # doors, the vents, the fonts, the masks
    core = Bank("core")

    def raw_pic(pid, b, tag="pic"):
        core.put(pid, b)

    # pictures nobody draws
    unused = {"PIC_UI_TASK", "PIC_MG_WIRES_SYM", "PIC_MG_SIMON_BUTTON", "PIC_MG_SIMON_LIGHT", "PIC_MG_UPLOAD_BAR",
              "PIC_MG_COMMS_LIGHT", "PIC_MG_KEYPAD_K1"} | {"PIC_X_ADMIN_KEYPAD_%d" % k for k in range(10)}

    # the players: one mix table, 16 mixes
    mixt = full.mix(d["BLOB_MIX"])
    mt = MixTable(mixt, 16)
    PW, PG, PJ = d["PIC_WALK"], d["PIC_GHOST"], d["PIC_JUMP"]
    keep = [d["PIC_IDLE"], d["PIC_DEAD"], d["PIC_PLATE_PLAYER"], d["PIC_VOTE_ICON"]]
    keep += [PW + k for k in range(0, 12, 2)]           # the walk: 6 frames of 12
    keep += [PG + k for k in range(0, 24, 3)]           # the ghost's bob: 8 of 24
    keep += [PJ + k for k in (0, 2, 4, 6)]              # the jump into a vent: 4 of 7
    for pid in keep:
        mt.add(pid, full.pic(pid))
    big = [d["PIC_IDLE_BIG"], d["PIC_DEADBODY_BIG"]]
    for pid in big:
        mt.add(pid, full.pic(pid), 2)
    mixpics, mixtable = mt.pack()
    for pid in keep:
        raw_pic(pid, mixpics[pid], "players")
    alias = {}
    for k in range(12):
        alias[PW + k] = PW + (k & ~1)
    for k in range(24):
        alias[PG + k] = PG + k // 3 * 3
    for k in range(7):
        alias[PJ + k] = PJ + min(6, (k + 1) // 2 * 2)

    # the doors: 4 of each 12 frames (shut, and 3 steps of opening) at half size; the vents' lids: 6 of 18
    PDS, PDF, PV = d["PIC_DOOR_SIDE"], d["PIC_DOOR_FRONT"], d["PIC_VENT"]
    nclose, nopen = d["DOOR_CLOSE_FRAMES"], d["DOOR_OPEN_FRAMES"]
    door_keep = [0, nclose - 1, nclose + 2, nclose + 5]
    for base in (PDS, PDF):
        for k in door_keep:
            P = full.pic(base + k)
            raw_pic(base + k, make_pic(P["rgba"], P["ox"], P["oy"], 2, 16), "doors")
        for k in range(nclose + nopen):
            if k not in door_keep:
                alias[base + k] = base + min(door_keep, key=lambda j: (abs(j - k), j))
    for k in range(0, d["N_VENT_FRAMES"], 3):
        P = full.pic(PV + k)
        raw_pic(PV + k, make_pic(P["rgba"], P["ox"], P["oy"], 2, 16), "vents")
        for j in range(3):
            if k + j < d["N_VENT_FRAMES"] and j:
                alias[PV + k + j] = PV + k

    def bank_pic(bank, pid, scale, colors=16, as_id=None):
        P = full.pic(pid)
        if P["mix"]:
            raise ValueError(pid)
        bank.put(pid if as_id is None else as_id, make_pic(P["rgba"], P["ox"], P["oy"], scale, colors))

    banks = {}
    next_id = [npics]

    def new_id(name):
        pid = next_id[0]
        next_id[0] += 1
        picdir.append(None)
        extra_defs.append("#define PIC_%s %d" % (name, pid))
        return pid

    # the buttons of the round (and How to Play): full size, 16 colours
    b = Bank("hud")
    for name in ["USEBUTTON", "REPORTBUTTON", "KILLBUTTON", "VENT", "SABOTAGE", "MAPADMIN", "SECURITY"]:
        bank_pic(b, d["PIC_UI_" + name], 1, KNOB["hud_c"])
    banks["hud"] = b.close()

    def tile_pic(bank, blob, packed, name, scale, colors=16):
        T = full.tiles(blob, packed)
        pid = new_id(name)
        bank.put(pid, make_pic(T["rgba"], T["ox"], T["oy"], scale, colors))
        return pid

    # the map, and the sabotage map's buttons
    b = Bank("map")
    bank_pic(b, d["PIC_UI_MAP"], 2, 4)
    for name in ["DOORS", "O2", "COMMS", "ELECTRICITY", "REACTOR"]:
        bank_pic(b, d["PIC_UI_SABOTAGE_" + name], 1, 16)
    banks["map"] = b.close()
    # the flames of the kill and the report, the report's pictures
    b = Bank("flames")
    tile_pic(b, d["BLOB_KILLBG"], True, "KILLBG", KNOB["flame_s"], 16)
    bank_pic(b, d["PIC_UI_BEFOREVOTING_DEADBODYTEXT"], 2, 16)
    bank_pic(b, d["PIC_UI_BEFOREVOTING_EMTEXT"], 2, 16)
    for pid in big:
        b.put(pid, mixpics[pid])
    bank_pic(b, d["PIC_UI_REPORTED"], 1, 16, new_id("UI_REPORTED_FLAMES"))
    banks["flames"] = b.close()
    # the meeting
    b = Bank("meeting")
    tile_pic(b, d["BLOB_MEETING"], True, "MEETING", 3, 8)
    for name in ["REPORTED", "VOTEPLAYERBASE", "DEADX_BORDER", "I_VOTED", "VOTECONFIRM", "VOTECANCEL", "BUTTON_SKIPVOTE_EDIT",
                 "SKIPPEDVOTINGTALLY"]:
        bank_pic(b, d["PIC_UI_" + name], 1, 16)
    banks["meeting"] = b.close()
    b = Bank("title")
    bank_pic(b, d["PIC_UI_BANNERLOGO_AMONGUS"], 2, 16)
    banks["title"] = b.close()
    b = Bank("shh")
    bank_pic(b, d["PIC_UI_NO_SHH"], 2, 16)
    banks["shh"] = b.close()

    # the tasks: each one's panel and pieces (pack.py's order: a panel's pieces follow it)
    mg_names = [k[len("BLOB_MG_"):] for k in sorted((k for k in d if k.startswith("BLOB_MG_")), key=lambda k: d[k])]
    first_pic = {}
    for k, v in d.items():
        m = re.match(r"PIC_MG_([A-Z0-9]+)_", k)
        if m and m.group(1) in mg_names:
            first_pic[m.group(1)] = min(first_pic.get(m.group(1), 1 << 30), v)
    starts = sorted((v, n) for n, v in first_pic.items())
    owned = {}
    for k, (v, n) in enumerate(starts):
        end = starts[k + 1][0] if k + 1 < len(starts) else npics
        owned[n] = list(range(v, end))
    # (the garbage chute throws the O2 filter's leaves too: one bank; fuel's two panels in one)
    leaves = [v for k, v in d.items() if k.startswith("PIC_X_O2_LEAF")]
    # (the panels without pieces of their own: their extras follow the panel before them)
    rbuttons = [v for k, v in d.items() if k.startswith("PIC_X_REACTORBUTTON")]
    for n in owned:
        owned[n] = [p for p in owned[n] if p not in leaves and p not in rbuttons]
    owned["MANIFOLDS"] = sorted(rbuttons)
    groups = []
    for n in mg_names:
        if n in ("LEAVES", "FUEL2"):
            continue
        g = [n] + (["LEAVES"] if n == "GARBAGE" else ["FUEL2"] if n == "FUEL1" else [])
        groups.append(g)
    names_by_id = {v: k for k, v in d.items() if k.startswith("PIC_")}
    mg_max = 0
    for g in groups:
        b = Bank("mg " + "+".join(g).lower())
        for n in g:
            tile_pic(b, d["BLOB_MG_" + n], True, "BG_" + n, KNOB["bg_s"], 16 if n == "WIRES" else KNOB["bg_c"])  # (its coloured wires)
            for pid in owned.get(n, []):
                if names_by_id.get(pid) in unused:
                    continue
                P = full.pic(pid)
                s = 2 if P["w"] * P["h"] >= KNOB["part_area"] else 1
                bank_pic(b, pid, s, KNOB["part_c"])
        if "GARBAGE" in g:
            for pid in sorted(leaves):
                bank_pic(b, pid, 2 if full.pic(pid)["w"] * full.pic(pid)["h"] >= KNOB["part_area"] else 1, KNOB["part_c"])
        bi, n = b.close()
        mg_max = max(mg_max, n)
    # the tongue kill: 12 of 24 frames, half size, 16 mixes; each frame packed on its own
    kt = MixTable(full.mix(d["BLOB_KMIX"]), 16)
    PKI, PKV, NK = d["PIC_KILL_IMP"], d["PIC_KILL_VICTIM"], d["N_KILL_IMP"]
    kills = [PKI + k for k in range(0, NK, KNOB["kill_step"])] + [PKV + k for k in range(0, NK, KNOB["kill_step"])]
    for pid in kills:
        kt.add(pid, full.pic(pid), 2)
    kpics, ktable = kt.pack()
    kill_max = 0
    for pid in kills:
        picdir[pid] = (add_blob(kpics[pid], True, "kill"), 0)
        kill_max = max(kill_max, seg_len(kpics[pid]))
    for k in range(NK):
        alias[PKI + k] = PKI + k // KNOB["kill_step"] * KNOB["kill_step"]
        alias[PKV + k] = PKV + k // KNOB["kill_step"] * KNOB["kill_step"]


    # fonts (the huge one: the big one drawn 2x)
    fonts = [full.font(npics + k) for k in range(3)]
    font_at = [core.put_raw(make_font(F)) for F in fonts]

    # the ship, what stands in front of the players, the consoles' outlines
    ship, (TW, TH), _ = make_ship(full)
    ship_blob = add_blob(ship, False, "ship")
    S = SHIP_S
    fm = full.raw(d["BLOB_FRONT_MASKS"])
    front_re = re.compile(r"static const FrontRec FRONT\[\d+\] = \{(.*)\};")
    fronts = []
    for l in full.lines:
        m = front_re.match(l)
        if m:
            fronts = [tuple(x.strip() for x in r.split(",")) for r in re.findall(r"\{([^{}]*)\}", m.group(1))]
    masks, mlen = [], 0
    new_front = []
    for off, x, y, w, h, z in fronts:
        off, x, y, w, h = int(off), int(x), int(y), int(w), int(h)
        stride = (w + 7) // 8
        mb, tx, ty, tw, th = shrink_mask(fm[off:off + stride * h], w, h, MASK_S, x, y)
        new_front.append((mlen, tx, ty, tw, th, z))
        masks += mb
        mlen += seg_len(mb)
    front_at = core.put_raw(masks)
    cm = full.raw(d["BLOB_CONS_MASKS"])
    cons_re = re.compile(r"static const ConsPic CONS_PIC\[\d+\] = \{(.*)\};")
    cons = []
    for l in full.lines:
        m = cons_re.match(l)
        if m:
            cons = [tuple(int(x) for x in r.split(",")) for r in re.findall(r"\{([^{}]*)\}", m.group(1))]
    cmasks, mlen = [], 0
    new_cons = []
    for off, x, y, w, h in cons:
        stride = (w + 7) // 8
        mb, tx, ty, tw, th = shrink_mask(cm[off:off + stride * h], w, h, SHIP_S, x, y)
        new_cons.append((mlen, tx, ty, tw, th))
        cmasks += mb
        mlen += seg_len(mb)
    cons_at = core.put_raw(cmasks)
    core_blob, core_size = core.close()
    # (the frames dropped: drawn as the one kept next to them)
    for a, to in alias.items():
        if a != to:
            assert picdir[to] is not None, to
            picdir[a] = picdir[to]
    mix_blob = add_blob(mixtable, False, "mix")
    kmix_blob = add_blob(ktable, False, "mix")

    # data.bin: "AUS3", the counts, where each blob starts (bit 31: packed: its size, then np_px.pack()'s stream), each
    # picture's blob and offset in it (bits 31-20 the blob, 19-0 the offset; all ones: none)
    npic_all = len(picdir)
    head_len = 16 + 4 * (len(blobs) + 1) + 4 * npic_all
    pos = head_len
    body = b""
    offs = []
    for b, packed, _ in blobs:
        if packed:
            b = packed_blob(b)
        body += b"\0" * (-(pos + len(body)) % 4)
        offs.append((pos + len(body)) | (0x80000000 if packed else 0))
        body += b
    body += b"\0" * (-(pos + len(body)) % 4)
    offs.append(pos + len(body))
    ent = []
    for e in picdir:
        if e is None:
            ent.append(0xFFFFFFFF)
        else:
            assert e[0] < 4096 and e[1] < (1 << 20)
            ent.append(e[0] << 20 | e[1])
    out = struct.pack("<4sIII", b"AUS3", len(blobs), npic_all, 0) + struct.pack("<%dI" % len(offs), *offs)
    out += struct.pack("<%dI" % npic_all, *ent) + body
    open(OUT_BIN, "wb").write(out)

    # data.h: full.h's numbers that still hold, the rest anew
    drop = re.compile(r"#define (N_PICS|N_FONTS|BLOB_\w+|N_MIX|N_KMIX|KILL_PIC_MAX|BIG_UNPACKED|SHIP_OX|SHIP_OY) |"
                      r"typedef struct \{ uint32_t off; int16_t x|static const FrontRec|#define N_FRONT|"
                      r"/\* where an object in front|/\* each console's picture|typedef struct \{ uint16_t off; int16_t x|"
                      r"static const ConsPic|#endif|#define PIC_(UI_TASK|MG_WIRES_SYM|MG_SIMON_BUTTON|MG_SIMON_LIGHT|"
                      r"MG_UPLOAD_BAR|MG_COMMS_LIGHT|MG_KEYPAD_K1|X_ADMIN_KEYPAD_\d) ")
    lines = [l for l in full.lines if not drop.match(l)]
    lines = [l.replace("made by tools/pack.py", "made by tools/shrink.py") for l in lines]
    i = next(k for k, l in enumerate(lines) if l.startswith("#include <stdint.h>")) + 1
    new = ["#define N_PICS %d" % npic_all, "#define N_FONTS 3", "#define CORE_BLOB %d" % core_blob,
           "#define CORE_SIZE %d   /* the core unpacked */" % core_size,
           "#define CORE_FONT %d, %d, %d   /* where each font starts in the core */" % tuple(font_at),
           "#define BLOB_SHIP %d" % ship_blob, "#define CORE_FRONT_MASKS %d" % front_at,
           "#define CORE_CONS_MASKS %d" % cons_at, "#define BLOB_MIX %d" % mix_blob, "#define N_MIX 16",
           "#define BLOB_KMIX %d" % kmix_blob, "#define N_KMIX 16", "#define KILL_PIC_MAX %d" % kill_max]
    bank_max = max([n for nm, (_, n) in banks.items()] + [mg_max])
    new.append("#define BANK_MAX %d   /* the largest bank unpacked */" % bank_max)
    new.append("/* the ship's floor: SHIP_S screen pixels a texel, blocks of SHIP_BLOCK texels; SHIP_OX, SHIP_OY: where"
               " the ship's (0, 0) is, in ship pixels (40 a unit) */")
    new.append("#define SHIP_S %d\n#define SHIP_BLOCK %d\n#define SHIP_COLORS %d" % (S, SHIP_BLOCK, SHIP_COLORS))
    new.append("#define SHIP_BITS %d\n#define SHIP_INIT %d   /* where the blocks' starting probabilities are */" % (
        SHIP_BITS, SHIP_INIT[0]))
    new.append("/* what stands in front: MASK_S screen pixels a bit (the consoles' outlines: SHIP_S) */\n#define MASK_S %d" % MASK_S)
    new.append("#define PX_MAXW %d   /* the widest picture packed */" % PX_MAXW[0])
    new.append("#define PX_BITS %d\n#define PX_LIT %d   /* the banks' pictures: their bits a pixel at most, and the"
               " colours' context */" % (PX_BITS, PX_LIT))
    new.append("#define SHIP_OX %d\n#define SHIP_OY %d" % (d["SHIP_OX"], d["SHIP_OY"]))
    new.append("/* where an object in front covers the floor, a bit for MASK_S x MASK_S pixels, rows of whole bytes, lowest"
               " bit first */")
    new.append("typedef struct { uint32_t off; int16_t x, y; uint16_t w, h; float z; } FrontRec;")
    new.append("#define N_FRONT %d\nstatic const FrontRec FRONT[%d] = {%s};" % (len(new_front), len(new_front), ", ".join(
        "{%d, %d, %d, %d, %d, %s}" % r for r in new_front)))
    new.append("/* each console's picture (world.h's order): where its mask starts, its top-left and size in texels */")
    new.append("typedef struct { uint16_t off; int16_t x, y; uint8_t w, h; } ConsPic;")
    new.append("static const ConsPic CONS_PIC[%d] = {%s};" % (len(new_cons), ", ".join(
        "{%d, %d, %d, %d, %d}" % r for r in new_cons)))
    lines = lines[:i] + new + lines[i:] + extra_defs + ["#endif"]
    open(OUT_H, "w").write("\n".join(lines) + "\n")
    tot = {"raw": 0, "packed": 0}
    cats = {}
    for b, packed, tag in blobs:
        n = len(packed_blob(b)) if packed else len(b)
        tot["packed" if packed else "raw"] += n
        t = tag.split()[0] if tag.startswith("bank mg") is False else "bank mg"
        cats[t] = cats.get(t, 0) + n
    print("  " + ", ".join("%s %d" % kv for kv in sorted(cats.items(), key=lambda kv: -kv[1])))
    print("data.bin: %d bytes (%d blobs: %d stored as they are, %d packed), %d pictures" % (
        len(out), len(blobs), tot["raw"], tot["packed"], npic_all))


if __name__ == "__main__":
    main()
