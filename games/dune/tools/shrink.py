#!/usr/bin/env python3
"""src/art.c and src/art.h made smaller: the pictures and fonts tools/data.py wrote, packed for the calculator.

    python3 -I tools/shrink.py          (src/art.c as tools/data.py writes it, or as this already made it: then the
                                         pictures come from art/full.bin)
    python3 -I tools/shrink.py --full FILE    (the pictures of runs from FILE, an art.c as tools/data.py writes it)

tools/data.py runs it at its end. What changes:
  * the pictures of runs (the landscapes' skies, layers and grounds, the shop's cards and previews) are packed with
    games/common/np_px.py, a landscape's (or the shop's) unpacked into RAM as rows of runs when it shows (src/unpack.c);
    the most detailed at their full size with their 16 colours, the rest at half (or a third of) their size, box
    filtered from the full size and given 15 colours of their own again, drawn 2 (or 3) times as big (dn_rle's z:
    draw.c's rle_row() and rle_decode() widen the runs, the rows are shared): their size on the screen doesn't change.
    Their full size is kept in art/full.bin;
  * the Play and Shop buttons, the guide and the shop's category icons at half their size, drawn as big as before
    (dn_mask's z: mask_scaled());
  * one picture for each ball, the shop's (28 pixels), drawn smaller in the ride;
  * the fonts' coverage in 2 bits instead of 4.
Only pictures already there are scaled down, packed or shared: nothing is drawn anew.
"""
import os
import re
import struct
import sys
import zlib
from collections import Counter

import numpy as np
from PIL import Image

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
sys.path.insert(0, os.path.join(ROOT, "..", "common"))
import np_px  # noqa: E402  (the packer of games/common/np_px.h)

FULL_BIN = os.path.join(ROOT, "art", "full.bin")
HALF_RAW = {"art_play", "art_shop"}
HALF_MASK = {"art_guide", "art_cat_balls", "art_cat_lands"}

# which pictures are unpacked together: each landscape's (its sky, layers and ground), the shop's cards, and each
# landscape's preview on its own (src/unpack.c)
LANDS = [["art_sky0_pic", "art_dunes", "art_moon", "art_earth0"],
         ["art_sky1_pic", "art_land1", "art_land2", "art_sun", "art_earth1"],
         ["art_hills_far", "art_vulcan", "art_vulcan_fire", "art_hills_close", "art_earth2"],
         ["art_mush1", "art_mush_far", "art_mush_purple", "art_mush_close", "art_earth3"],
         ["art_sky4_pic", "art_stars"] + ["art_planet%d" % i for i in range(5)] + ["art_earth4"],
         ["art_sky5_pic", "art_snow_far", "art_flakes2", "art_snow_close", "art_flakes1"],
         ["art_candy1", "art_candy2", "art_candy3", "art_candy_far", "art_candy_close", "art_cloud", "art_earth6"]]
CARDS = ["art_card%d" % i for i in range(7)]
PREVIEWS = ["art_preview%d" % i for i in range(7)]
GROUPS = LANDS + [CARDS] + [[p] for p in PREVIEWS]
# each picture's z: 1 (its full size) or 2 or 3 (a half or a third); the rest at half their size. The ones that
# show big and near (the grounds, the layers in front, the shop's) at their full size; the skies, the far layers and
# the big soft ones at half
ZOOM = {"art_land2": 1, "art_candy_close": 1, "art_snow_close": 1, "art_mush_close": 1, "art_hills_close": 1,
        "art_dunes": 1, "art_moon": 1, "art_sun": 1, "art_flakes1": 1, "art_flakes2": 1, "art_sky0_pic": 1, "art_vulcan": 1,
        "art_earth0": 1}
ZOOM.update({k: int(v) for k, v in (kv.split("=") for kv in os.environ.get("DUNE_ZOOM", "").split() if "=" in kv)})


def nibbles(b, n):
    return [v for x in b for v in (x >> 4, x & 15)][:n]


def pack(idx):
    return [(idx[i] << 4) | (idx[i + 1] if i + 1 < len(idx) else 0) for i in range(0, len(idx), 2)]


def rle_row(row):
    """tools/data.py's runs (and src/unpack.c's): a byte >= 128 is a run of (byte - 127) pixels of the colour in the
    next byte; below 128, (byte + 1) pixels follow, two to a byte."""
    out, x, w = [], 0, len(row)
    while x < w:
        e = x + 1
        while e < w and row[e] == row[x] and e - x < 128:
            e += 1
        if e - x >= 3 or row[x] == 0:
            out += [127 + e - x, row[x]]
            x = e
            continue
        s = x
        while x < w and x - s < 128:
            if row[x] == 0 or (x + 2 < w and row[x] == row[x + 1] == row[x + 2]):
                break
            x += 1
        out += [x - s - 1] + pack(row[s:x])
    return out


def unrle(data, a, b, w):
    out, q = [], a
    while q < b and len(out) < w:
        t = data[q]
        q += 1
        if t >= 128:
            out += [data[q]] * (t - 127)
            q += 1
        else:
            n = t + 1
            out += nibbles(data[q:q + (n + 1) // 2], n)
            q += (n + 1) // 2
    return out[:w]


def shrink(w, h, idx, f, mean=False):
    """f x f blocks: their most common value (the first, on a tie), or their mean (a mask's coverage)"""
    W, H = (w + f - 1) // f, (h + f - 1) // f
    out = []
    for j in range(H):
        for i in range(W):
            vals = [idx[y * w + x] for y in range(f * j, min(h, f * j + f)) for x in range(f * i, min(w, f * i + f))]
            if mean:
                out.append((sum(vals) * 2 + len(vals)) // (2 * len(vals)))
            else:
                c = Counter(vals)
                out.append(max(c.items(), key=lambda kv: (kv[1], -vals.index(kv[0])))[0])
    return W, H, out


def rgb(c):
    return ((c >> 11) << 3 | (c >> 13), ((c >> 5) & 63) << 2 | ((c >> 9) & 3), (c & 31) << 3 | ((c >> 2) & 7))


def rgb565(c):
    return (int(round(c[0])) >> 3) << 11 | (int(round(c[1])) >> 2) << 5 | int(round(c[2])) >> 3


def fnv(vals):
    f = 2166136261
    for v in vals:
        f = ((f ^ v) * 16777619) & 0xFFFFFFFF
    return f


def c_arrays(src):
    arrays = {}
    for m in re.finditer(r"(?:static )?const (\w+) (\w+)\[\d*\] = \{(.*?)\};", src, re.S):
        if m.group(1) in ("uint8_t", "uint16_t"):
            arrays[m.group(2)] = [int(v) for v in re.findall(r"\d+", m.group(3))]
    return arrays


def drop(text, name):   # an array's definition, gone
    return re.sub(r"(?:static )?const \w+ " + name + r"\[\d*\] = \{.*?\};\n", "", text, count=1, flags=re.S)


def put(text, typ, name, values, per=32):
    rows = ",\n".join(",".join(map(str, values[i:i + per])) for i in range(0, len(values), per))
    new = f"static const {typ} {name}[{len(values)}] = {{\n{rows}}};\n"
    return re.sub(r"(?:static )?const \w+ " + name + r"\[\d*\] = \{.*?\};\n", lambda m: new, text, count=1, flags=re.S)


# ---- the pictures of runs at their full size: art/full.bin ----

def full_pictures(src):
    """{name: (w, h, palette (16), indices (h, w))} of an art.c as tools/data.py writes it"""
    arrays = c_arrays(src)
    pics = {}
    for m in re.finditer(r"const dn_rle (\w+) = \{(\d+), (\d+), (\w+), (\w+), (\w+)\};", src):
        name, w, h, pal, rows, data = m.group(1), int(m.group(2)), int(m.group(3)), m.group(4), m.group(5), m.group(6)
        d, r = arrays[data], arrays[rows]
        idx = np.array([unrle(d, r[y], r[y + 1], w) for y in range(h)], np.uint8)
        pics[name] = (w, h, (arrays[pal] + [0] * 16)[:16], idx)
    return pics


def save_full(pics, small):
    """art/full.bin: "DNF3", the count, then each picture of runs: its name (a byte of length), w, h, 16 colours and a
    byte an index; the count of the small pictures' arrays, then each one: its name, its bits a pixel, how many
    pictures it holds and each one's w and h, its size and bytes (small_pictures()); all of it DEFLATE-packed"""
    out = bytearray(b"DNF3" + struct.pack("<I", len(pics)))
    for name, (w, h, pal, idx) in pics.items():
        out += bytes([len(name)]) + name.encode() + struct.pack("<HH16H", w, h, *pal) + idx.astype(np.uint8).tobytes()
    out += struct.pack("<I", len(small))
    for name, (bits, boxes, px) in small.items():
        out += bytes([len(name)]) + name.encode() + struct.pack("<BH", bits, len(boxes))
        out += b"".join(struct.pack("<HH", w, h) for w, h in boxes) + struct.pack("<I", len(px)) + bytes(px)
    os.makedirs(os.path.dirname(FULL_BIN), exist_ok=True)
    open(FULL_BIN, "wb").write(zlib.compress(bytes(out), 9))


def load_full():
    b = zlib.decompress(open(FULL_BIN, "rb").read())
    assert b[:4] == b"DNF3"
    n, = struct.unpack_from("<I", b, 4)
    p, pics, small = 8, {}, {}
    for _ in range(n):
        k = b[p]
        name = b[p + 1:p + 1 + k].decode()
        p += 1 + k
        w, h, *pal = struct.unpack_from("<HH16H", b, p)
        p += 36
        pics[name] = (w, h, list(pal), np.frombuffer(b, np.uint8, w * h, p).reshape(h, w).copy())
        p += w * h
    n, = struct.unpack_from("<I", b, p)
    p += 4
    for _ in range(n):
        k = b[p]
        name = b[p + 1:p + 1 + k].decode()
        p += 1 + k
        bits, nb = struct.unpack_from("<BH", b, p)
        p += 3
        boxes = [struct.unpack_from("<HH", b, p + 4 * i) for i in range(nb)]
        p += 4 * nb
        m, = struct.unpack_from("<I", b, p)
        small[name] = (bits, boxes, list(b[p + 4:p + 4 + m]))
        p += 4 + m
    return pics, small


# ---- the small pictures (dn_raw and dn_mask: the balls, the coins, the buttons, the icons) ----

def small_pictures(src):
    """{the pixels' array: (bits, [(w, h)], bytes)} of art.c's dn_raw and dn_mask pictures (4 bits, two pixels a byte,
    the first high) and fonts (2 bits, 4 pixels a byte, the first lowest, each glyph from a byte of its own)"""
    arrays = c_arrays(src)
    out = {}
    for m in re.finditer(r"const dn_raw (\w+) = \{(\d+), (\d+), (\w+), (\w+)\};", src):
        out[m.group(5)] = (4, [(int(m.group(2)), int(m.group(3)))], arrays[m.group(5)])
    for m in re.finditer(r"const dn_mask (\w+) = \{(\d+), (\d+), (\w+), (\d+)\};", src):
        out[m.group(4)] = (4, [(int(m.group(2)), int(m.group(3)))], arrays[m.group(4)])
    for m in re.finditer(r"static const dn_glyph (\w+)_g\[(\d+)\] = \{(.*?)\};", src):
        boxes, at = [], 0
        for g in re.findall(r"\{(-?\d+),(-?\d+),(-?\d+),(-?\d+),(-?\d+),(-?\d+)\}", m.group(3)):
            w, h, off = int(g[0]), int(g[1]), int(g[5])
            if w and h:
                assert off == at
                boxes.append((w, h))
                at += (w * h + 3) // 4
        px = arrays[m.group(1) + "_px"]
        assert len(px) == at
        out[m.group(1) + "_px"] = (2, boxes, px)
    return out


def small_images(bits, boxes, px):
    """each picture of a small pictures' array, its indices (h, w)"""
    out, at = [], 0
    for w, h in boxes:
        if bits == 4:
            v = nibbles(px[at:at + (w * h + 1) // 2], w * h)
            at += (w * h + 1) // 2
        else:
            v = [(px[at + (i >> 2)] >> (2 * (i & 3))) & 3 for i in range(w * h)]
            at += (w * h + 3) // 4
        out.append(np.array(v, np.int64).reshape(h, w))
    return out


def pack_small(small):
    """the small pictures' pixels packed in one stream (np_px_unpack()), unpacked into art_ram at the start"""
    segs, defs, at = [], [], 0
    for name, (bits, boxes, px) in small.items():
        for idx in small_images(bits, boxes, px):
            segs.append(("img", idx, bits, bits, bits == 4, False))
        defs.append("#define %s (art_ram + %d)" % (name, at))
        at += len(px)
    z, raw = np_px.pack(segs, 4, 4)
    assert len(raw) == at and list(raw) == [v for b, x, px in small.values() for v in px]
    rows = ",\n".join(",".join(map(str, z[i:i + 32])) for i in range(0, len(z), 32))
    c = ["/* the small pictures' pixels (the balls, the coins, the buttons, the icons, the fonts), packed (np_px.h):",
         "   unpacked into art_ram by unpack.c at the start */",
         "uint8_t art_ram[%d];" % at, "const uint8_t art_ram_z[%d] = {\n%s};" % (len(z), rows)] + defs
    return "\n".join(c) + "\n", at, len(z)


# ---- a picture at 1 / z of its size: box filtered, 15 colours of its own again ----

def smaller(w, h, pal, idx, z):
    cols = np.array([(0, 0, 0, 0)] + [rgb(c) + (255,) for c in pal[1:]], np.float64)
    rgba = cols[idx]
    H, W = (h + z - 1) // z, (w + z - 1) // z
    p = np.zeros((H * z, W * z, 4))
    p[:h, :w] = rgba
    a = p[:, :, 3:4] / 255
    pre = np.concatenate([p[:, :, :3] * a, a], 2).reshape(H, z, W, z, 4).mean((1, 3))
    solid = pre[:, :, 3] >= 0.5
    rgb_ = np.zeros((H, W, 3))
    ok = pre[:, :, 3] > 0
    rgb_[ok] = pre[ok, :3] / pre[ok, 3:4]
    px = np.clip(np.round(rgb_[solid]), 0, 255).astype(np.uint8)
    out = np.zeros((H, W), np.uint8)
    if not len(px):
        return [0] * 16, out
    k = min(15, len(np.unique(px, axis=0)))
    q = Image.fromarray(px.reshape(1, -1, 3)).quantize(colors=k, method=Image.Quantize.MEDIANCUT,
                                                      dither=Image.Dither.NONE)
    cpal = np.array(q.getpalette()[:3 * k], np.int64).reshape(-1, 3)
    # (k-means from there, a few rounds: the colours where the pixels are)
    for _ in range(6):
        d = ((px[:, None, :].astype(np.int64) - cpal[None]) ** 2 * np.array([3, 4, 2])).sum(2)
        lab = d.argmin(1)
        for j in range(k):
            if (lab == j).any():
                cpal[j] = np.round(px[lab == j].mean(0))
    d = ((px[:, None, :].astype(np.int64) - cpal[None]) ** 2 * np.array([3, 4, 2])).sum(2)
    lab = d.argmin(1)
    # (dark to light: neighbouring colours' numbers close, which packs a little better)
    order = np.argsort(cpal[:, 0] * 30 + cpal[:, 1] * 59 + cpal[:, 2] * 11, kind="stable")
    inv = np.empty_like(order)
    inv[order] = np.arange(k)
    out[solid] = inv[lab] + 1
    newpal = [0] + [rgb565(cpal[j]) for j in order]
    return (newpal + [0] * 16)[:16], out


# ---- the pictures of runs, packed ----

def pack_pictures(pics):
    """the C for the packed pictures, the numbers for art.h and the tests' sums"""
    names = [n for g in GROUPS for n in g]
    assert sorted(names) == sorted(pics), set(names) ^ set(pics)
    c, sums, info = [], [], {}
    c.append("/* ---- the pictures of runs, packed (games/common/np_px.h), unpacked into RAM as rows of runs when they "
             "show (unpack.c) ---- */")
    entries, group_at, ram = [], [], []
    widest = 0
    total = 0
    for g in GROUPS:
        group_at.append(len(entries))
        size = 0
        for name in g:
            w, h, pal, idx = pics[name]
            z = ZOOM.get(name, 2)
            if z > 1:
                pal, small = smaller(w, h, pal, idx, z)
            else:
                small = idx
            H, W = small.shape
            widest = max(widest, W)
            z_bytes = np_px.pack_image(small, 4, 4, 4)
            runs = sum(len(rle_row(list(small[y]))) for y in range(H))
            need = 2 * (H + 1) + runs
            need += need & 1
            size += need
            total += len(z_bytes) + 32
            c.append(f"static const uint16_t {name}_pal[16] = {{{','.join(map(str, pal))}}};")
            rows = ",\n".join(",".join(map(str, z_bytes[i:i + 32])) for i in range(0, len(z_bytes), 32))
            c.append(f"static const uint8_t {name}_z[{len(z_bytes)}] = {{\n{rows}}};")
            c.append(f"dn_rle {name} = {{{w}, {h}, {name}_pal, 0, 0, {z}}};")
            entries.append((name, len(z_bytes), need))
            info[name] = (z, len(z_bytes), need)
            # as drawn: each row of the full size, its pixels widened z times
            full = [int(small[y // z, x // z]) for y in range(h) for x in range(w)]
            sums.append((f"&{name}", w, h, fnv(full), -1))
        ram.append(size)
    group_at.append(len(entries))
    c.append("const dn_packed art_packed[%d] = {%s};" % (len(entries), ",\n  ".join(
        "{&%s, %s_z, %d, %d}" % (n, n, k, s) for n, k, s in entries)))
    c.append("const uint8_t art_groups[%d] = {%s};" % (len(group_at), ",".join(map(str, group_at))))
    numbers = dict(DN_LAND_RAM=max(ram[:7]), DN_CARDS_RAM=ram[7], DN_PREVIEW_RAM=max(ram[8:]), DN_PACKED_W=widest,
                   DN_PACKED=len(entries))
    return "\n".join(c) + "\n", numbers, sums, info, total


def glyph_sums(src, small):
    """each glyph's coverage as draw.c reads it (2 bits a pixel, 4 to a byte lowest first), for the tests"""
    sums = []
    for m in re.finditer(r"static const dn_glyph (\w+)_g\[(\d+)\] = \{(.*?)\};", src):
        name = m.group(1)
        px = small[name + "_px"][2]
        for k, g in enumerate(re.findall(r"\{(-?\d+),(-?\d+),(-?\d+),(-?\d+),(-?\d+),(-?\d+)\}", m.group(3))):
            w, h, off = int(g[0]), int(g[1]), int(g[5])
            two = [(px[off + (i >> 2)] >> (2 * (i & 3))) & 3 for i in range(w * h)]
            sums.append((f"&{name}", w, h, fnv([v * 5 for v in two]), k))
    return sums


def shrink_rest(src, hdr):
    """tools/data.py's art.c without its pictures of runs: the balls, the buttons, the masks and the fonts smaller"""
    arrays = c_arrays(src)
    out = src
    # ---- the balls: the shop's pictures, for the ride too
    for i in range(26):
        out = drop(out, f"art_ball{i}_pal")
        out = drop(out, f"art_ball{i}_px")
        out = re.sub(r"const dn_raw art_ball%d = \{.*?\};\n" % i, "", out)
    out = re.sub(r"const dn_raw \*const art_balls\[26\] = \{.*?\};",
                 "const dn_raw *const art_balls[26] = {" + ",".join(f"&art_shopball{i}" for i in range(26)) + "};", out)
    # ---- the buttons, at half their size (raw_scaled() draws them at the size asked)
    for m in re.finditer(r"const dn_raw (\w+) = \{(\d+), (\d+), (\w+), (\w+)\};", src):
        name, w, h, px = m.group(1), int(m.group(2)), int(m.group(3)), m.group(5)
        if name not in HALF_RAW:
            continue
        W, H, small = shrink(w, h, nibbles(arrays[px], w * h), 2)
        out = put(out, "uint8_t", px, pack(small))
        out = out.replace(m.group(0), f"const dn_raw {name} = {{{W}, {H}, {m.group(4)}, {px}}};")
    # ---- masks: some at half their size, drawn twice as big
    for m in re.finditer(r"const dn_mask (\w+) = \{(\d+), (\d+), (\w+)\};", src):
        name, w, h, px = m.group(1), int(m.group(2)), int(m.group(3)), m.group(4)
        z = 1
        if name in HALF_MASK:
            z = 2
            w, h, small = shrink(w, h, nibbles(arrays[px], w * h), 2, mean=True)
            out = put(out, "uint8_t", px, pack(small))
        out = out.replace(m.group(0), f"const dn_mask {name} = {{{w}, {h}, {px}, {z}}};")
    # ---- fonts: 2-bit coverage, each glyph from a byte of its own, its 4 pixels a byte lowest first
    for m in re.finditer(r"static const dn_glyph (\w+)_g\[(\d+)\] = \{(.*?)\};", src):
        name = m.group(1)
        glyphs = [[int(v) for v in g] for g in re.findall(r"\{(-?\d+),(-?\d+),(-?\d+),(-?\d+),(-?\d+),(-?\d+)\}", m.group(3))]
        px = arrays[name + "_px"]
        data, new = [], []
        for w, h, x, y, adv, off in glyphs:
            cov = nibbles(px[off:off + (w * h + 1) // 2], w * h)
            two = [(v * 3 + 7) // 15 for v in cov]
            new.append((w, h, x, y, adv, len(data)))
            for i in range(0, len(two), 4):
                data.append(sum(v << (2 * k) for k, v in enumerate(two[i:i + 4])))
        assert len(data) < 65536
        out = put(out, "uint8_t", name + "_px", data)
        out = out.replace(m.group(0), f"static const dn_glyph {name}_g[{len(new)}] = {{" +
                          ",".join("{%d,%d,%d,%d,%d,%d}" % g for g in new) + "};")
    hdr = hdr.replace("/* white pictures: 4-bit coverage */\ntypedef struct { uint16_t w, h; const uint8_t *px; } dn_mask;",
                      "/* white pictures: 4-bit coverage (drawn z times as big by mask_scaled(); z = 1 for mask()) */\n"
                      "typedef struct { uint16_t w, h; const uint8_t *px; uint8_t z; } dn_mask;")
    hdr = hdr.replace("/* Bango Pro: each glyph's box, its offset from the pen (y from the baseline), advance and coverage */",
                      "/* Bango Pro: each glyph's box, its offset from the pen (y from the baseline), advance and coverage (2 bits a\n"
                      "   pixel, 4 to a byte lowest first, from byte off) */")
    hdr = re.sub(r"extern const dn_raw art_ball\d+;\n", "", hdr)
    return out, hdr


def main():
    path_c, path_h = os.path.join(ROOT, "src", "art.c"), os.path.join(ROOT, "src", "art.h")
    src, hdr = open(path_c).read(), open(path_h).read()
    done = "tools/shrink.py" in src.split("\n", 1)[0]   # (already made smaller: its pictures from art/full.bin)
    if not done:
        pics = full_pictures(src)
    elif "--full" in sys.argv:
        pics = full_pictures(open(sys.argv[sys.argv.index("--full") + 1]).read())
    else:
        pics, small = load_full()
    if not done:
        src, hdr = shrink_rest(src, hdr)
    if not done or "--full" in sys.argv:
        small = small_pictures(src)
        save_full(pics, small)
    # the small pictures' pixels: packed at the top
    for name in small:
        src = drop(src, name)
    a = src.find("/* the small pictures' pixels")
    if a >= 0:
        src = src[:a] + src[src.index("\n", src.rindex("#define art_", a)) + 1:]
    sblock, sram, sz = pack_small(small)
    inc = src.index('#include "art.h"\n') + len('#include "art.h"\n')
    src = src[:inc] + sblock + src[inc:]
    if not done:
        src = src.replace("(tools/data.py: do not edit)", "(tools/data.py, then tools/shrink.py: do not edit)", 1)
        if "tools/shrink.py" not in src.split("\n", 1)[0]:
            src = "/* (made smaller by tools/shrink.py) */\n" + src
    # the pictures of runs: their arrays and definitions out, packed anew at the end
    arrays = list(re.finditer(r"const dn_rle (\w+) = \{(\d+), (\d+), (\w+), (\w+), (\w+)(?:, (\d+))?\};\n", src))
    for m in arrays:
        for k in (4, 5, 6):
            src = drop(src, m.group(k))
        src = src.replace(m.group(0), "")
    a = src.find("/* ---- the pictures of runs, packed")
    if a >= 0:
        src = src[:a]
    block, numbers, sums, info, total = pack_pictures(pics)
    src = src.rstrip("\n") + "\n" + block
    open(path_c, "w").write(src)

    hdr = re.sub(r"extern (?:const )?dn_rle (art_\w+);", r"extern dn_rle \1;", hdr)
    hdr = re.sub(r"/\* \(w, h: the size it's drawn at.*?\*/\n", "", hdr, flags=re.S)
    hdr = re.sub(r"/\* ---- the pictures of runs, packed.*?#endif\n", "#endif\n", hdr, flags=re.S)
    hdr = hdr.replace("typedef struct { uint16_t w, h; const uint16_t *pal; const uint16_t *rows; const uint8_t *data; } dn_rle;",
                      "typedef struct { uint16_t w, h; const uint16_t *pal; const uint16_t *rows; const uint8_t *data; uint8_t z; } dn_rle;")
    hdr = hdr.replace("typedef struct { uint16_t w, h; const uint16_t *pal; const uint16_t *rows; const uint8_t *data; uint8_t z; } dn_rle;",
                      "/* (w, h: the size it's drawn at; kept at 1 / z of it: rows holds h / z rows, rounded up, of w / z pixels;\n"
                      "   rows and data in RAM, unpacked from art_packed by unpack.c while its landscape or the shop shows) */\n"
                      "typedef struct { uint16_t w, h; const uint16_t *pal; const uint16_t *rows; const uint8_t *data; uint8_t z; } dn_rle;")
    tail = ["/* ---- the pictures of runs, packed (tools/shrink.py, games/common/np_px.h): art_groups[g] to art_groups[g + 1]"
            " in art_packed are",
            "   group g's: the landscapes' 0 to 6, the shop's cards 7, the previews 8 to 14. n: its packed bytes; ram: its rows"
            " and runs */",
            "typedef struct { dn_rle *p; const uint8_t *z; uint16_t n, ram; } dn_packed;",
            "extern const dn_packed art_packed[%d];" % numbers["DN_PACKED"],
            "extern const uint8_t art_groups[16];",
            "/* the small pictures' pixels (dn_raw's and dn_mask's px), unpacked from art_ram_z at the start */",
            "extern uint8_t art_ram[%d];" % sram, "extern const uint8_t art_ram_z[%d];" % sz]
    tail += ["#define %s %d" % kv for kv in numbers.items()]
    tail += ["/* the small pictures, then the pictures of a landscape, of the shop's cards, of a preview: unpacked if they"
             "   aren't (unpack.c) */", "void dn_art_start(void);",
             "void dn_art_land(int land);", "void dn_art_cards(void);", "void dn_art_preview(int i);",
             "/* (the tests) the group a picture is in, unpacked */", "void dn_art_of(const dn_rle *p);"]
    hdr = hdr.replace("#endif\n", "\n".join(tail) + "\n#endif\n")
    hdr = hdr.replace("/* Dune's pictures and font (art.c, made by tools/data.py from the web build). */",
                      "/* Dune's pictures and font (art.c, made by tools/data.py from the web build, then tools/shrink.py). */")
    open(path_h, "w").write(hdr)

    sums += glyph_sums(src, small)
    with open(os.path.join(ROOT, "tests", "art_sums.h"), "w") as f:
        f.write("/* Each picture of runs as drawn (its full size, colour indices) and each glyph (coverage 0 to 15): the FNV-1a\n"
                "   of its values, a byte each (tools/shrink.py: do not edit). */\n")
        f.write("static const struct { const dn_rle *p; uint16_t w, h; uint32_t sum; } rle_sums[] = {\n")
        f.write(",\n".join(f"{{{n},{w},{h},{s}u}}" for n, w, h, s, g in sums if g < 0) + "\n};\n")
        ram = [v for bits, boxes, px in small.values() for v in px]
        f.write("/* the small pictures' pixels as unpacked into art_ram */\n#define RAM_SUM %du\n" % fnv(ram))
        f.write("static const struct { const dn_font *f; uint8_t glyph, w, h; uint32_t sum; } glyph_sums[] = {\n")
        f.write(",\n".join(f"{{{n},{g},{w},{h},{s}u}}" for n, w, h, s, g in sums if g >= 0) + "\n};\n")
    for name, (z, n, need) in info.items():
        if "-v" in sys.argv:
            print(f"  {name:18s} z {z}  {n:6d} bytes packed, {need:6d} in RAM")
    print(f"art.c: the small pictures' {sram} bytes packed in {sz}")
    print(f"art.c: {len(info)} pictures packed in {total} bytes (with their colours); RAM: a landscape's "
          f"{numbers['DN_LAND_RAM']}, the cards' {numbers['DN_CARDS_RAM']}, a preview's {numbers['DN_PREVIEW_RAM']}")


if __name__ == "__main__":
    main()
