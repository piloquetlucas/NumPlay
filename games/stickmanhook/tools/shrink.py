#!/usr/bin/env python3
"""src/art.c and src/art.h made smaller: the pictures tools/data.py wrote, packed tighter.

    python3 -I tools/shrink.py            (reads src/art.c as tools/data.py writes it, rewrites src/art.c and art.h)

tools/data.py (from the web build) runs it at its end. What changes:
  * every picture is packed with a small adaptive range coder (draw.c's unpack()): each pixel's 4 bits are read
    one at a time, with odds learnt per (the pixel on its left, whether the one above is empty), starting from
    sh_prior; unpacked by draw.c the first time it's on the screen, and kept while there's room;
  * the dances (on the victory's platform and in the shop) are kept at half their size and drawn twice as big (a
    sprite's `palette` holds that zoom in its top bits); the zoomed victory pose and the shop's thumbnails keep theirs;
  * the title's swinging poses are the level's own, drawn twice as big (the same pictures at half the size).
Only pictures already there are scaled down or shared: nothing is drawn anew.
"""
import os
import re
import sys
from collections import Counter

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
# the menus' big pictures kept at half their size (the others keep theirs: the zoomed victory pose and the shop's
# thumbnails are seen big and often)
HALF = {"dance"}
NODES = 16       # a pixel's 4 bits: the binary tree's nodes 1..15
CONTEXTS = 32    # (left pixel) x 2 + (pixel above empty)
BITS = 12        # odds of a 0, of 4096
SHIFT = 4        # how fast they learn


# ---------------------------------------------------------------- the range coder (LZMA's), draw.c reads it

def contexts(w, h, idx):
    for y in range(h):
        for x in range(w):
            left = idx[y * w + x - 1] if x else 0
            up = idx[(y - 1) * w + x] if y else 0
            yield left * 2 + (up == 0), idx[y * w + x]


class Encoder:
    def __init__(self):
        self.low, self.range, self.cache, self.size, self.out = 0, 0xFFFFFFFF, 0, 1, bytearray()

    def shift(self):
        if self.low < 0xFF000000 or self.low >= 1 << 32:
            carry, temp = self.low >> 32, self.cache
            while True:
                self.out.append((temp + carry) & 255)
                temp = 255
                self.size -= 1
                if not self.size:
                    break
            self.cache = (self.low >> 24) & 255
        self.size += 1
        self.low = (self.low & 0x00FFFFFF) << 8

    def bit(self, p, b):
        bound = (self.range >> BITS) * p
        if b:
            self.low += bound
            self.range -= bound
        else:
            self.range = bound
        while self.range < 1 << 24:
            self.range = (self.range << 8) & 0xFFFFFFFF
            self.shift()

    def flush(self):
        for _ in range(5):
            self.shift()
        return bytes(self.out[1:])   # (the first byte is always 0: the decoder starts on the next 4)


def start(prior):
    return [[v << 4 | 8 for v in row] for row in prior]


def adapt(p, b):
    return p - (p >> SHIFT) if b else p + (((1 << BITS) - p) >> SHIFT)


def encode(w, h, idx, prior):
    prob, e = start(prior), Encoder()
    for c, v in contexts(w, h, idx):
        node = 1
        for k in range(3, -1, -1):
            b = v >> k & 1
            e.bit(prob[c][node], b)
            prob[c][node] = adapt(prob[c][node], b)
            node = node * 2 + b
    return e.flush()


def decode(w, h, blob, at, prior):
    """draw.c's unpack(), byte for byte (it reads past the picture's end: what follows it in sh_pixels)."""
    prob = start(prior)
    rng, code, p = 0xFFFFFFFF, int.from_bytes(blob[at:at + 4], "big"), at + 4
    idx = []
    for y in range(h):
        for x in range(w):
            left = idx[-1] if x else 0
            up = idx[-w] if y else 0
            c, node = left * 2 + (up == 0), 1
            for _ in range(4):
                q = prob[c][node]
                bound = (rng >> BITS) * q
                if code < bound:
                    rng, node = bound, node * 2
                    prob[c][node >> 1] = adapt(q, 0)
                else:
                    code, rng, node = code - bound, rng - bound, node * 2 + 1
                    prob[c][node >> 1] = adapt(q, 1)
                while rng < 1 << 24:
                    rng, code = (rng << 8) & 0xFFFFFFFF, ((code << 8) | (blob[p] if p < len(blob) else 0)) & 0xFFFFFFFF
                    p += 1
            idx.append(node - 16)
    return idx


def train(pictures):
    """the odds every picture starts from: how often each bit is 0, over all of them"""
    n = [[[1, 1] for _ in range(NODES)] for _ in range(CONTEXTS)]
    for w, h, idx in pictures:
        for c, v in contexts(w, h, idx):
            node = 1
            for k in range(3, -1, -1):
                b = v >> k & 1
                n[c][node][b] += 1
                node = node * 2 + b
    return [[max(1, min(255, round(256 * z / (z + o)))) for z, o in row] for row in n]


# ---------------------------------------------------------------- the pictures as tools/data.py writes them

def lz_unpack(z):
    out, i = bytearray(), 0
    while i < len(z):
        flags = z[i]
        i += 1
        for b in range(8):
            if i >= len(z):
                break
            if flags >> b & 1:
                out.append(z[i])
                i += 1
            else:
                d, n = (z[i] | (z[i + 1] & 15) << 8) + 1, (z[i + 1] >> 4) + 3
                i += 2
                for _ in range(n):
                    out.append(out[-d])
    return bytes(out)


def array(src, name):
    m = re.search(r"\b" + name + r"\[[^\]]*\]\s*=\s*\{(.*?)\};", src, re.S)
    return [int(x) for x in re.findall(r"-?\d+", m.group(1))]


def half(w, h, x, y, idx):
    """half the size: each 2 x 2 block is its most common colour when 2 of its 4 pixels or more are drawn; the
    anchor stays where it was (an odd edge gets an empty pixel first)"""
    px, py = x & 1, y & 1
    W, H = (w + px + 1) // 2, (h + py + 1) // 2
    out = []
    for j in range(H):
        for i in range(W):
            c = Counter()
            for dy in (0, 1):
                for dx in (0, 1):
                    xx, yy = 2 * i + dx - px, 2 * j + dy - py
                    if 0 <= xx < w and 0 <= yy < h and idx[yy * w + xx]:
                        c[idx[yy * w + xx]] += 1
            out.append(max(c.items(), key=lambda kv: (kv[1], -kv[0]))[0] if sum(c.values()) >= 2 else 0)
    return W, H, (x - px) // 2, (y - py) // 2, out


def main():
    src = open(os.path.join(ROOT, "src", "art.c")).read()
    hdr = open(os.path.join(ROOT, "src", "art.h")).read()
    if "sh_prior" in src:
        sys.exit("src/art.c is already packed by tools/shrink.py (run tools/data.py first)")
    names = re.findall(r"#define SPR_(\w+) (\d+)", hdr)
    names = [n.lower() for n, _ in sorted(names, key=lambda t: int(t[1]))]
    rows = array(src, "sh_sprites")
    pixels = bytes(array(src, "sh_pixels"))
    sprites = []
    for i in range(0, len(rows), 6):
        off, pal, w, h, x, y = rows[i:i + 6]
        o = off & 0x7FFFFFFF
        raw = lz_unpack(pixels[o + 2:o + 2 + (pixels[o] | pixels[o + 1] << 8)]) if off >> 31 else pixels[o:o + (w * h + 1) // 2]
        idx = [v for b in raw for v in (b >> 4, b & 15)][:w * h]
        sprites.append([pal, w, h, x, y, idx, 1])
    index = {n: i for i, n in enumerate(names)}
    for i, n in enumerate(names):
        m = re.match(r"skin(\d+)_(title_hooked(\d)|dance\d+|big_victory|mini)$", n)
        if not m:
            continue
        if m.group(3) is not None:   # the title's pose: the level's, twice as big
            sprites[i] = list(sprites[index[f"skin{m.group(1)}_hooked{m.group(3)}"]])
            sprites[i][6] = 2
        elif re.sub(r"\d+$", "", m.group(2)) in HALF:
            pal, w, h, x, y, idx, _ = sprites[i]
            w, h, x, y, idx = half(w, h, x, y, idx)
            sprites[i] = [pal, w, h, x, y, idx, 2]
    pics = {}
    for pal, w, h, x, y, idx, z in sprites:
        pics.setdefault((w, h, tuple(idx)), None)
    prior = train([(w, h, list(idx)) for w, h, idx in pics])
    blobs = {k: encode(k[0], k[1], list(k[2]), prior) for k in pics}
    # laid out from the last: each picture's packed bytes end as soon as what follows still reads the same
    order = list(pics)
    blob = bytes(4)
    offsets = {}
    for k in reversed(order):
        b = blobs[k]
        while len(b) > 1 and decode(k[0], k[1], b[:-1] + blob, 0, prior) == list(k[2]):
            b = b[:-1]
        blob = b + blob
        for o in offsets:
            offsets[o] += len(b)
        offsets[k] = 0
    for k in order:   # (checked again in place)
        assert decode(k[0], k[1], blob, offsets[k], prior) == list(k[2])
    assert len(blob) < 65536
    pal_len = len(array(src, "sh_palettes"))
    assert pal_len < 4096
    table = []
    for pal, w, h, x, y, idx, z in sprites:
        table.append(f"{{{offsets[(w, h, tuple(idx))]},{pal | z << 12},{w},{h},{x},{y}}}")
    body = ",\n".join(",".join(table[i:i + 6]) for i in range(0, len(table), 6))
    pixels_rows = ",\n".join(",".join(str(v) for v in blob[i:i + 40]) for i in range(0, len(blob), 40))
    out = src[:src.index("const sh_sprite sh_sprites")]
    out = out.replace("(tools/data.py: do not edit)", "(tools/data.py, then tools/shrink.py: do not edit)")
    out += f"const sh_sprite sh_sprites[{len(table)}] = {{\n{body}\n}};\n"
    out += f"const uint8_t sh_pixels[{len(blob)}] = {{\n{pixels_rows}\n}};\n"
    out += "const uint8_t sh_prior[32][16] = {" + ",".join("{" + ",".join(map(str, r)) + "}" for r in prior) + "};\n"
    rest = src[src.index("const uint16_t sh_palettes"):]
    out += rest
    open(os.path.join(ROOT, "src", "art.c"), "w").write(out)
    hdr = hdr.replace("(tools/data.py: do not edit)", "(tools/data.py, then tools/shrink.py: do not edit)")
    hdr = hdr.replace(
        "/* offset: in sh_pixels; with its top bit, packed (np_lz.h) after a 16-bit size */\n"
        "typedef struct { uint32_t offset; uint16_t palette; uint8_t w, h; int8_t x, y; } sh_sprite;",
        "/* offset: in sh_pixels, packed (tools/shrink.py, draw.c's unpack()); palette: in sh_palettes, and in its\n"
        "   top bits the zoom (1 to 3) it's drawn at; w, h, x, y: in its own pixels */\n"
        "typedef struct { uint16_t offset, palette; uint8_t w, h; int8_t x, y; } sh_sprite;\n"
        "#define SH_PALETTE(s) ((s)->palette & 0xFFF)\n#define SH_ZOOM(s) ((s)->palette >> 12)")
    hdr = hdr.replace("extern const uint8_t sh_pixels[];",
                      f"#define SH_PIXEL_BYTES {len(blob)}\n#define SH_PALETTE_ENTRIES {pal_len}\n"
        "extern const uint8_t sh_pixels[];\nextern const uint8_t sh_prior[32][16];   /* odds of a 0 bit, of 256 */")
    open(os.path.join(ROOT, "src", "art.h"), "w").write(hdr)
    # for the tests (tests/play.c): each picture's size and its pixels' FNV-1a, to unpack every one against
    sums = []
    for pal, w, h, x, y, idx, z in sprites:
        f = 2166136261
        for v in idx:
            f = ((f ^ v) * 16777619) & 0xFFFFFFFF
        sums.append(f"{{{w},{h},{f}u}}")
    open(os.path.join(ROOT, "tests", "art_sums.h"), "w").write(
        "/* Every picture's size and the FNV-1a of its 4-bit pixels, a byte each (tools/shrink.py: do not edit). */\n"
        "static const struct { uint8_t w, h; uint32_t sum; } art_sums[" + str(len(sums)) + "] = {\n" +
        ",\n".join(",".join(sums[i:i + 6]) for i in range(0, len(sums), 6)) + "\n};\n")
    print(f"art.c: {len(blob)} bytes of pixels, {len(pics)} pictures")


if __name__ == "__main__":
    main()
