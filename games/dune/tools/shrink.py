#!/usr/bin/env python3
"""src/art.c and src/art.h made smaller: the pictures and fonts tools/data.py wrote, kept at a lower resolution.

    python3 -I tools/shrink.py            (reads src/art.c as tools/data.py writes it, rewrites src/art.c and art.h)

tools/data.py (from the web build) runs it at its end. What changes:
  * the pictures of runs (the landscapes' layers, skies, grounds, the shop's cards and previews) are kept at a half
    or a third of their size, with 6 colours, and drawn 2 or 3 times as big (dn_rle's z: draw.c's rle_row() and
    rle_decode() widen the runs, the rows are shared): their size on the screen doesn't change;
  * the Play and Shop buttons, the guide and the shop's category icons at half their size, drawn as big as before
    (dn_mask's z: mask_scaled());
  * one picture for each ball, the shop's (28 pixels), drawn smaller in the ride;
  * the fonts' coverage in 2 bits instead of 4.
Only pictures already there are scaled down or shared: nothing is drawn anew.
"""
import os
import re
import sys
from collections import Counter

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
COLOURS = 6
# the pictures kept at a third of their size (the far backgrounds and things that move slowly over them); the
# other pictures of runs at half
THIRD = {"art_sky1_pic", "art_sky5_pic", "art_planet0", "art_planet1", "art_planet2", "art_planet3", "art_planet4",
         "art_stars", "art_candy1", "art_candy2", "art_candy3", "art_vulcan_fire", "art_mush1", "art_cloud"}
HALF_RAW = {"art_play", "art_shop"}
HALF_MASK = {"art_guide", "art_cat_balls", "art_cat_lands"}


def nibbles(b, n):
    return [v for x in b for v in (x >> 4, x & 15)][:n]


def pack(idx):
    return [(idx[i] << 4) | (idx[i + 1] if i + 1 < len(idx) else 0) for i in range(0, len(idx), 2)]


def rle_row(row):
    """tools/data.py's runs: a byte >= 128 is a run of (byte - 127) pixels of the colour in the next byte; below 128,
    (byte + 1) pixels follow, two to a byte."""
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
    return (round(c[0]) >> 3) << 11 | (round(c[1]) >> 2) << 5 | round(c[2]) >> 3


def fewer_colours(idx, pal, n):
    """the picture's colours merged two by two, the closest (weighed by how much they're used) first, until n are
    left; then numbered 1.. in the order of use; returns (palette, indices)"""
    count = Counter(v for v in idx if v)
    cols = {k: rgb(pal[k]) for k in count}
    into = {k: k for k in count}
    live = dict(count)
    while len(live) > n:
        best = None
        keys = sorted(live)
        for i, a in enumerate(keys):
            for b in keys[i + 1:]:
                d = sum((p - q) ** 2 for p, q in zip(cols[a], cols[b])) * min(live[a], live[b])
                if best is None or d < best[0]:
                    best = (d, a, b)
        _, a, b = best
        if live[a] < live[b]:
            a, b = b, a
        wa, wb = live[a], live[b]
        cols[a] = tuple((p * wa + q * wb) / (wa + wb) for p, q in zip(cols[a], cols[b]))
        live[a] += live.pop(b)
        for k in into:
            if into[k] == b:
                into[k] = a
    order = sorted(live, key=lambda k: -live[k])
    number = {k: i + 1 for i, k in enumerate(order)}
    merged = [0] + [pal[k] if all(into[j] != k or j == k for j in into) else rgb565(cols[k]) for k in order]
    return merged, [number[into[v]] if v else 0 for v in idx]


def main():
    path_c, path_h = os.path.join(ROOT, "src", "art.c"), os.path.join(ROOT, "src", "art.h")
    src, hdr = open(path_c).read(), open(path_h).read()
    if "tools/shrink.py" in src:
        sys.exit("src/art.c is already made smaller by tools/shrink.py (run tools/data.py first)")
    arrays = {}
    for m in re.finditer(r"(?:static )?const (\w+) (\w+)\[\d*\] = \{(.*?)\};", src, re.S):
        if m.group(1) in ("uint8_t", "uint16_t"):
            arrays[m.group(2)] = [int(v) for v in re.findall(r"\d+", m.group(3))]

    def drop(text, name):   # an array's definition, gone
        return re.sub(r"(?:static )?const \w+ " + name + r"\[\d*\] = \{.*?\};\n", "", text, count=1, flags=re.S)

    def put(text, typ, name, values, per=32):
        rows = ",\n".join(",".join(map(str, values[i:i + per])) for i in range(0, len(values), per))
        new = f"static const {typ} {name}[{len(values)}] = {{\n{rows}}};\n"
        return re.sub(r"(?:static )?const \w+ " + name + r"\[\d*\] = \{.*?\};\n", lambda m: new, text, count=1, flags=re.S)

    sums = []   # for the tests: (picture or font, size, the FNV-1a of its pixels as draw.c reads them, glyph or -1)
    def fnv(vals):
        f = 2166136261
        for v in vals:
            f = ((f ^ v) * 16777619) & 0xFFFFFFFF
        return f

    out = src
    # ---- pictures of runs: smaller, fewer colours
    for m in re.finditer(r"const dn_rle (\w+) = \{(\d+), (\d+), (\w+), (\w+), (\w+)\};", src):
        name, w, h, pal, rows, data = m.group(1), int(m.group(2)), int(m.group(3)), m.group(4), m.group(5), m.group(6)
        d, r = arrays[data], arrays[rows]
        idx = [v for y in range(h) for v in unrle(d, r[y], r[y + 1], w)]
        z = 3 if name in THIRD else 2
        W, H, small = shrink(w, h, idx, z)
        palette, small = fewer_colours(small, arrays[pal], COLOURS)
        nd, nr = [], []
        for y in range(H):
            nr.append(len(nd))
            nd += rle_row(small[y * W:(y + 1) * W])
        nr.append(len(nd))
        assert len(nd) < 65536
        out = put(out, "uint16_t", pal, palette, 16)
        out = put(out, "uint16_t", rows, nr)
        out = put(out, "uint8_t", data, nd)
        out = out.replace(m.group(0), f"const dn_rle {name} = {{{w}, {h}, {pal}, {rows}, {data}, {z}}};")
        # as drawn: each row of the full size, its pixels widened z times
        full = [small[(y // z) * W + x // z] for y in range(h) for x in range(w)]
        sums.append((f"&{name}", w, h, fnv(full), -1))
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
            sums.append((f"&{name}", w, h, fnv([v * 5 for v in two]), len(new) - 1))
        assert len(data) < 65536
        out = put(out, "uint8_t", name + "_px", data)
        out = out.replace(m.group(0), f"static const dn_glyph {name}_g[{len(new)}] = {{" +
                          ",".join("{%d,%d,%d,%d,%d,%d}" % g for g in new) + "};")
    out = out.replace("(tools/data.py: do not edit)", "(tools/data.py, then tools/shrink.py: do not edit)", 1)
    if "tools/shrink.py" not in out.split("\n", 1)[0]:
        out = "/* (made smaller by tools/shrink.py) */\n" + out
    open(path_c, "w").write(out)

    hdr = hdr.replace("typedef struct { uint16_t w, h; const uint16_t *pal; const uint16_t *rows; const uint8_t *data; } dn_rle;",
                      "/* (w, h: the size it's drawn at; kept at 1 / z of it: rows holds h / z rows, rounded up, of w / z pixels) */\n"
                      "typedef struct { uint16_t w, h; const uint16_t *pal; const uint16_t *rows; const uint8_t *data; uint8_t z; } dn_rle;")
    hdr = hdr.replace("/* white pictures: 4-bit coverage */\ntypedef struct { uint16_t w, h; const uint8_t *px; } dn_mask;",
                      "/* white pictures: 4-bit coverage (drawn z times as big by mask_scaled(); z = 1 for mask()) */\n"
                      "typedef struct { uint16_t w, h; const uint8_t *px; uint8_t z; } dn_mask;")
    hdr = hdr.replace("/* Bango Pro: each glyph's box, its offset from the pen (y from the baseline), advance and coverage */",
                      "/* Bango Pro: each glyph's box, its offset from the pen (y from the baseline), advance and coverage (2 bits a\n"
                      "   pixel, 4 to a byte lowest first, from byte off) */")
    hdr = re.sub(r"extern const dn_raw art_ball\d+;\n", "", hdr)
    hdr = hdr.replace("/* Dune's pictures and font (art.c, made by tools/data.py from the web build). */",
                      "/* Dune's pictures and font (art.c, made by tools/data.py from the web build, then tools/shrink.py). */")
    open(path_h, "w").write(hdr)
    with open(os.path.join(ROOT, "tests", "art_sums.h"), "w") as f:
        f.write("/* Each picture of runs as drawn (its full size, colour indices) and each glyph (coverage 0 to 15): the FNV-1a\n"
                "   of its values, a byte each (tools/shrink.py: do not edit). */\n")
        f.write("static const struct { const dn_rle *p; uint16_t w, h; uint32_t sum; } rle_sums[] = {\n")
        f.write(",\n".join(f"{{{n},{w},{h},{s}u}}" for n, w, h, s, g in sums if g < 0) + "\n};\n")
        f.write("static const struct { const dn_font *f; uint8_t glyph, w, h; uint32_t sum; } glyph_sums[] = {\n")
        f.write(",\n".join(f"{{{n},{g},{w},{h},{s}u}}" for n, w, h, s, g in sums if g >= 0) + "\n};\n")
    print(f"art.c: {len(sums)} pictures and glyphs")


if __name__ == "__main__":
    main()
