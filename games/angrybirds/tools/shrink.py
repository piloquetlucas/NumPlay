#!/usr/bin/env python3
"""Angry Birds, small: src/data.bin, src/data.h and src/names.c from the full data.bin of tools/pack.py.

    python3 -I tools/shrink.py FULL_DATA_BIN FULL_DATA_H [--preview DIR]

The full build (all 429 levels, every picture at full size) is about 1.6 MB; this one is meant to fit NumPlay's
budget (about 100 KB of data). It keeps:
  * the first EPISODES episodes (Poached Eggs and Mighty Hoax: 105 levels), and only what they use: their object
    types, materials, shapes, themes and pictures. The others need the full build.
  * every picture at half its size (a quarter of its pixels), drawn twice as big (Pic.k), in 15 colours and a
    see-through one, the pictures of one object sharing their colours (D_PALETTES; one set for all the wood, stone,
    ice, pigs and ground). The menus' backdrop at a third of its size in 4 colours (2 bits a pixel). The comics of
    the story are left out.
  * the levels coded with an adaptive range coder (tools/rc.py, tools/levels.py; src/lvl.c reads them): positions to
    2 mm (LEVEL_Q; they were to the mm), angles to the hundredth of a degree. The ground's merged rectangles and which
    objects are scenery are worked out again when a level loads (src/lvl.c), as tools/pack.py did.
The save keeps room for all 429 levels (SAVE_LEVELS), so a save of the full game stays good.
"""
import os
import re
import struct
import sys
from collections import Counter

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import levels as levelcode  # noqa: E402
import rc  # noqa: E402

ROOT = os.path.dirname(HERE)
EPISODES = int(os.environ.get("EPISODES", "2"))
STORIES = os.environ.get("STORIES", "0") == "1"
# the pictures the game's code draws by name (and the ones it may draw: the stars of the result)
UI = ["LOGO", "MENU_BG", "LEVELOVERWIN_BUTTON_RESTART", "LEVELOVERWIN_BUTTON_MENU", "LEVELOVERWIN_BUTTON_NEXTLEVEL",
      "LEVELSELECTION_LOCK", "ASSET_FEATHER", "LEVELEND_FEATHER", "BIRD_SARDINE", "SMOKE_BIG_2", "SMOKE_SMALL_1",
      "EXPLOSION_3", "SLINGSHOT_01_BACK", "SLINGSHOT_01_FRONT"]
# drawn at their size on the screen (no smaller), and in 2 bits a pixel
FULL_SIZE = {"LEVELSELECTION_LOCK", "ASSET_FEATHER", "BIRD_SARDINE"}
TWO_BITS = {"MENU_BG"}
THIRD = {"MENU_BG"}   # (at a third of its size: the menus' backdrop)
# types the code names
NEEDED_TYPES = ["GROUND_HILLS", "SLINGSHOT", "BIRD_SARDINE", "BIRD_ME", "MISC_FOOD_EGG", "BIRD_WHITE", "BIRD_GREEN"]
SAVE_LEVELS = 429
SHARED_PALETTES = {"WOOD", "STONE", "ICE", "PIG", "TERRAIN"}


def rgb565(r, g, b):
    return (int(r) >> 3) << 11 | (int(g) >> 2) << 5 | int(b) >> 3


def rgb_of(c):
    return ((c >> 11) & 31) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31


# ------------------------------------------------------------------ the full data
def read_full(bin_path, h_path):
    d = open(bin_path, "rb").read()
    h = open(h_path).read()
    assert d[:4] == b"ABD1"
    ids = {k: int(v) for k, v in re.findall(r"#define D_(\w+) (\d+)", h)}
    defs = {k: int(v) for k, v in re.findall(r"#define (\w+) (-?\d+)\n", h)}
    sec = {k: struct.unpack_from("<II", d, 8 + 8 * i) for k, i in ids.items()}

    def raw(name):
        o, s = sec[name]
        return d[o:o + s]

    def rows(name, fmt):
        b = raw(name)
        n = struct.calcsize("<" + fmt)
        return [struct.unpack_from("<" + fmt, b, i * n) for i in range(len(b) // n)]

    F = dict(defs=defs)
    F["classes"] = re.findall(r"  C_(\w+),", h)
    F["type_names"] = re.findall(r"  T_(\w+),", h)
    F["pic_names"] = {int(v): k for k, v in re.findall(r"  P_(\w+) = (\d+),", h)}
    F["materials"] = rows("MATERIALS", "fffffB3x")
    F["pairs"] = rows("PAIRS", "BB2xff")
    F["shapes"] = rows("SHAPES", "BBhhhf12f")
    F["types"] = rows("TYPES", "HBBHBBf")
    F["type_art"] = rows("TYPE_SPRITES", "4H")
    F["episodes"] = rows("EPISODES", "HH")
    F["story_before"] = list(raw("STORY_BEFORE"))
    F["story_after"] = list(raw("STORY_AFTER"))
    F["episode_pics"] = [r[0] for r in rows("EPISODE_PICS", "H")]
    F["story_pics"] = [r[0] for r in rows("STORY_PICS", "H")]
    F["golden"] = list(raw("GOLDEN"))
    F["unlocks"] = [r[0] for r in rows("UNLOCKS", "H")]
    F["backgrounds"] = []
    bg = raw("BACKGROUNDS")
    for t in range(len(bg) // 168):
        sky, ground, n, _ = struct.unpack_from("<HHHH", bg, 168 * t)
        layers = [struct.unpack_from("<HHffff", bg, 168 * t + 8 + 20 * k) for k in range(n)]
        F["backgrounds"].append((sky, ground, layers))
    # the pictures, as RGBA
    pixels = raw("PIXELS")
    F["pics"] = []
    for off, w, h_, px4, py4, flags, _ in rows("PICTURES", "IHHhhHH"):
        pal = struct.unpack_from("<16H", pixels, off)
        b = np.frombuffer(pixels, dtype=np.uint8, count=(w * h_ + 1) // 2, offset=off + 32)
        idx = np.empty(b.size * 2, dtype=np.uint8)
        idx[0::2], idx[1::2] = b & 15, b >> 4
        idx = idx[:w * h_].reshape(h_, w)
        lut = np.array([rgb_of(c) + ((255,) if (k or flags & 1) else (0,)) for k, c in enumerate(pal)], np.uint8)
        F["pics"].append(dict(rgba=lut[idx], px4=px4, py4=py4, opaque=bool(flags & 1)))
    # the levels
    streams = raw("LEVEL_STREAMS")
    import zlib
    F["levels"] = []
    for row in rows("LEVELS", "IHHIIIBBBB8f"):
        off, packed, unpacked, silver, gold, eagle, theme, episode, birds, _ = row[:10]
        cam = row[10:]
        b = zlib.decompress(streams[off:off + packed], -15)
        n, nj, nr, nb, _ = struct.unpack_from("<HHHBB", b, 0)
        p = 8
        types = list(b[p:p + n])
        p += 2 * n
        vals = []
        for _ in range(3):
            planes = [b[p + k * n:p + (k + 1) * n] for k in range(4)]
            p += 4 * n
            vals.append([struct.unpack("<i", bytes(planes[k][j] for k in range(4)))[0] for j in range(n)])
        joints = []
        for _ in range(nj):
            j = struct.unpack_from("<BBHH8fI", b, p)
            p += 42
            joints.append((j[0], j[1], j[2], j[3], list(j[4:12]), j[12]))
        p += 20 * nr
        assert p == len(b)
        F["levels"].append(dict(objs=list(zip(types, vals[0], vals[1], vals[2])), birds=nb, joints=joints,
                                cam=list(cam), silver=silver, gold=gold, eagle=eagle, theme=theme, episode=episode))
    return F


# ------------------------------------------------------------------ pictures
def shrink_rgba(a, k):
    """k x k pixels to one (their average, weighted by how see-through they are); see-through under half"""
    if k == 1:
        return a.copy()
    h, w = a.shape[:2]
    H, W = -(-h // k), -(-w // k)
    pad = np.zeros((H * k, W * k, 4), np.float64)
    pad[:h, :w] = a
    blocks = pad.reshape(H, k, W, k, 4).transpose(0, 2, 1, 3, 4).reshape(H, W, k * k, 4)
    al = blocks[..., 3:4] / 255
    s = al.sum(axis=2)
    rgb = (blocks[..., :3] * al).sum(axis=2) / np.maximum(s, 1e-9)
    alpha = s[..., 0] / (k * k)
    out = np.zeros((H, W, 4), np.uint8)
    out[..., :3] = np.clip(np.round(rgb), 0, 255)
    out[..., 3] = np.where(alpha >= 0.5, 255, 0)
    return out


def palette_for(colours, n):
    """n colours for these RGB pixels: median cut, then a few rounds of k-means"""
    if len(colours) == 0:
        return np.zeros((1, 3))
    uniq, counts = np.unique(colours, axis=0, return_counts=True)
    if len(uniq) <= n:
        return uniq.astype(np.float64)
    im = Image.fromarray(colours.reshape(1, -1, 3).astype(np.uint8), "RGB")
    q = im.quantize(colors=n, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    pal = np.array(q.getpalette()[:3 * n], np.float64).reshape(-1, 3)
    pts, wt = uniq.astype(np.float64), counts.astype(np.float64)
    for _ in range(12):
        d = ((pts[:, None, :] - pal[None, :, :]) ** 2).sum(axis=2)
        near = d.argmin(axis=1)
        for c in range(len(pal)):
            m = near == c
            if m.any():
                pal[c] = (pts[m] * wt[m, None]).sum(axis=0) / wt[m].sum()
    return pal


def to565(pal):
    return [rgb565(*np.clip(np.round(c), 0, 255)) for c in pal]


class Packer:
    def __init__(self):
        self.rows = []          # (off, w, h, px4, py4, pal, flags, k)
        self.pixels = bytearray()
        self.palettes = []      # RGB565 colours
        self.pal_at = {}

    def palette(self, cols):
        key = tuple(cols)
        if key not in self.pal_at:
            self.pal_at[key] = len(self.palettes)
            self.palettes += cols
        return self.pal_at[key]

    def group(self, items, two_bits=False):
        """pictures sharing their colours: [(rgba, px4, py4, opaque, k)]; their indices"""
        bits = 2 if two_bits else 4
        opaque = all(o for _, _, _, o, _ in items)
        n = (1 << bits) - (0 if opaque else 1)
        small = [(shrink_rgba(a, k), px4, py4, o, k) for a, px4, py4, o, k in items]
        cols = np.concatenate([s[..., :3][s[..., 3] > 0] for s, *_ in small]) if small else np.zeros((0, 3))
        pal = palette_for(cols.reshape(-1, 3), n)
        pal565 = to565(pal)
        # (the colours as the screen shows them, to pick each pixel's)
        shown = np.array([rgb_of(c) for c in pal565], np.float64)
        full = pal565 if opaque else [0] + pal565
        full += [0] * ((1 << bits) - len(full))
        pal_index = self.palette(full)
        out = []
        for s, px4, py4, o, k in small:
            h, w = s.shape[:2]
            px = s[..., :3].reshape(-1, 3).astype(np.float64)
            d = ((px[:, None, :] - shown[None, :, :]) ** 2).sum(axis=2)
            idx = d.argmin(axis=1) + (0 if opaque else 1)
            if not opaque:
                idx[s[..., 3].reshape(-1) == 0] = 0
            idx = idx.astype(np.uint8)
            per = 8 // bits
            pad = (-idx.size) % per
            idx = np.concatenate([idx, np.zeros(pad, np.uint8)]).reshape(-1, per)
            packed = np.zeros(idx.shape[0], np.uint8)
            for j in range(per):
                packed |= idx[:, j] << (j * bits)
            while len(self.pixels) % 1:
                self.pixels.append(0)
            off = len(self.pixels)
            self.pixels += packed.tobytes()
            flags = (1 if opaque else 0) | (2 if two_bits else 0)
            self.rows.append((off, w, h, int(round(px4 / k)), int(round(py4 / k)), pal_index, flags, k))
            out.append(len(self.rows) - 1)
        return out

    def table(self):
        return b"".join(struct.pack("<IHHhhHBB", *r) for r in self.rows)

    def image(self, i):
        """a packed picture back as RGBA (for the preview)"""
        off, w, h, px4, py4, pal, flags, k = self.rows[i]
        bits = 2 if flags & 2 else 4
        per = 8 // bits
        b = np.frombuffer(bytes(self.pixels), np.uint8, count=-(-(w * h) // per), offset=off)
        idx = np.zeros(b.size * per, np.uint8)
        for j in range(per):
            idx[j::per] = (b >> (j * bits)) & ((1 << bits) - 1)
        idx = idx[:w * h].reshape(h, w)
        cols = self.palettes[pal:pal + (1 << bits)]
        lut = np.array([rgb_of(c) + ((255,) if (j or flags & 1) else (0,)) for j, c in enumerate(cols)], np.uint8)
        return lut[idx]


# ------------------------------------------------------------------ the scenery, as src/lvl.c finds it
def is_rect(shape):
    kind, n = shape[0], shape[1]
    v = shape[6:]
    if kind != 1 or n != 4:
        return False
    w, h = v[0], v[3]
    return v[0:8] == (w, -h, w, h, -w, h, -w, -h) and w > 0 and h > 0


def scenery(level, types, materials, shapes, classes):
    """which objects are scenery and the ground's merged rectangles (x0, y0, x1, y1, material)"""
    objs, nb = level["objs"], level["birds"]
    jointed = set()
    for j in level["joints"]:
        jointed.add(j[2])
        jointed.add(j[3])
    flags, rects = [], []
    for i, (t, x, y, a) in enumerate(objs):
        shape_i, mat_i, cls = types[t][0], types[t][1], types[t][2]
        m, s = materials[mat_i], shapes[shape_i]
        ok = (i < len(objs) - nb and m[5] and m[4] < 0 and is_rect(s) and i not in jointed
              and classes[cls] in ("STATICBLOCK", "BLOCK"))
        if ok:
            q, off = levelcode.centi(a * 1000)
            ok = abs(off) <= 1
        flags.append(1 if ok else 0)
        if ok:
            hw, hh = np.float32(s[6]), np.float32(s[9])
            if q & 1:
                hw, hh = hh, hw
            fx, fy = np.float32(x / 1000), np.float32(y / 1000)
            rects.append([fx - hw, fy - hh, fx + hw, fy + hh, mat_i])
    eps = np.float32(2e-3)
    alive = [True] * len(rects)
    changed = True
    while changed:
        changed = False
        for i in range(len(rects)):
            if not alive[i]:
                continue
            a = rects[i]
            for j in range(i + 1, len(rects)):
                b = rects[j]
                if not alive[j] or a[4] != b[4]:
                    continue
                if abs(a[1] - b[1]) < eps and abs(a[3] - b[3]) < eps and b[0] <= a[2] + eps and a[0] <= b[2] + eps:
                    a[0], a[2] = min(a[0], b[0]), max(a[2], b[2])
                elif abs(a[0] - b[0]) < eps and abs(a[2] - b[2]) < eps and b[1] <= a[3] + eps and a[1] <= b[3] + eps:
                    a[1], a[3] = min(a[1], b[1]), max(a[3], b[3])
                else:
                    continue
                alive[j] = False
                changed = True
    return flags, [r for r, ok in zip(rects, alive) if ok]


# ------------------------------------------------------------------ main
def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    preview = None
    if "--preview" in sys.argv:
        preview = sys.argv[sys.argv.index("--preview") + 1]
        args.remove(preview)
    F = read_full(args[0], args[1])
    names = F["type_names"]
    eps_rows = F["episodes"][:EPISODES]
    nlev = eps_rows[-1][0] + eps_rows[-1][1]
    assert all(r[0] == sum(x[1] for x in eps_rows[:i]) for i, r in enumerate(eps_rows))
    levels = F["levels"][:nlev]

    # what the kept levels use
    used = set(t for L in levels for t, *_ in L["objs"]) | {names.index(n) for n in NEEDED_TYPES}
    old_types = sorted(used)
    tmap = {t: i for i, t in enumerate(old_types)}
    old_mats = sorted({F["types"][t][1] for t in old_types})
    mmap = {m: i for i, m in enumerate(old_mats)}
    old_shapes = sorted({F["types"][t][0] for t in old_types})
    smap = {s: i for i, s in enumerate(old_shapes)}
    themes_old = sorted({L["theme"] for L in levels})
    thmap = {t: i for i, t in enumerate(themes_old)}

    out_mats = b"".join(struct.pack("<fffffB3x", *F["materials"][m]) for m in old_mats)
    pairs = sorted((mmap[a], mmap[b], dm, vm) for a, b, dm, vm in F["pairs"] if a in mmap and b in mmap)
    out_pairs = b"".join(struct.pack("<BB2xff", *p) for p in pairs)
    out_shapes = b"".join(struct.pack("<BBhhhf12f", *F["shapes"][s]) for s in old_shapes)
    new_types = [(smap[sh], mmap[m], c, sc, df, fr, mh) for sh, m, c, sc, df, fr, mh in
                 (F["types"][t] for t in old_types)]
    out_types = b"".join(struct.pack("<HBBHBBf", *t) for t in new_types)

    # ---- pictures
    P = Packer()
    pic_names = F["pic_names"]
    by_name = {v: k for k, v in pic_names.items()}
    pmap = {}

    def add_group(old, two_bits=False, k=2):
        old = [o for o in old if o not in pmap]
        if not old:
            return
        items = [(F["pics"][o]["rgba"], F["pics"][o]["px4"], F["pics"][o]["py4"], F["pics"][o]["opaque"], k)
                 for o in old]
        for o, n in zip(old, P.group(items, two_bits)):
            pmap[o] = n

    # the objects' pictures, a palette for each type's (one for all the blocks of a material, and all the pigs)
    groups = {}
    for t in old_types:
        first, count, fly, power = F["type_art"][t]
        group = []
        if first != 0xFFFF:
            group += list(range(first, first + count))
        group += [x for x in (fly, power) if x != 0xFFFF]
        head = names[t].split("_")[0]
        key = head if head in SHARED_PALETTES else names[t]
        groups.setdefault(key, []).extend(o for o in group if o not in groups.get(key, []))
    for key, group in groups.items():
        add_group(group)
    for n in UI:
        o = by_name[n]
        add_group([o], two_bits=n in TWO_BITS, k=1 if n in FULL_SIZE else 3 if n in THIRD else 2)
    for e in range(EPISODES):
        add_group([F["episode_pics"][e]])
    story_ids = sorted({s for s in F["story_before"][:nlev] + F["story_after"][:nlev] if s != 0xFF}) if STORIES else []
    for s in story_ids:
        add_group([F["story_pics"][s]], two_bits=True, k=2)
    # the themes' layers
    big = 2500   # (layers bigger than this, at half size, in 2 bits a pixel)
    for t in themes_old:
        for L in F["backgrounds"][t][2]:
            a = F["pics"][L[0]]["rgba"]
            add_group([L[0]], two_bits=a.shape[0] * a.shape[1] / 4 > big)
    out_bgs = bytearray()
    for t in themes_old:
        sky, ground, layers = F["backgrounds"][t]
        out_bgs += struct.pack("<HHHH", sky, ground, len(layers), 0)
        for pic, flags, par, x, y, q in layers:
            out_bgs += struct.pack("<HHffff", pmap[pic], flags, par, x, y, q / P.rows[pmap[pic]][7])
        out_bgs += bytes(20 * (8 - len(layers)))
    out_art = b""
    for t in old_types:
        first, count, fly, power = F["type_art"][t]
        m = lambda p: pmap[p] if p != 0xFFFF else 0xFFFF  # noqa: E731
        if first != 0xFFFF:
            assert all(pmap[first + j] == pmap[first] + j for j in range(count))
        out_art += struct.pack("<4H", m(first), count, m(fly), m(power))

    # ---- levels
    freq = Counter(tmap[t] for L in levels for t, *_ in L["objs"])
    order = [t for t, _ in freq.most_common()] + [t for t in range(len(old_types)) if t not in freq]
    streams = bytearray()
    header = bytearray()
    max_objects = max_joints = max_rects = max_scenery = 0
    for L in levels:
        lev = dict(objs=[(tmap[t], x, y, a) for t, x, y, a in L["objs"]], birds=L["birds"], joints=L["joints"],
                   cam=L["cam"])
        b = levelcode.encode(lev, order)
        back = levelcode.decode(b, order)
        assert [o[0] for o in back["objs"]] == [o[0] for o in lev["objs"]] and back["joints"] == [
            (k, f, a, bb, [round(v * 1000) / 1000 for v in fl[:4]] + [float(np.float32(v)) for v in fl[4:]], tm)
            for k, f, a, bb, fl, tm in lev["joints"]], "the level comes back"
        for s in ("silver", "gold", "eagle"):
            assert L[s] % 100 == 0 and L[s] // 100 < 65536
        header += struct.pack("<IHHHBB", len(streams), L["silver"] // 100, L["gold"] // 100, L["eagle"] // 100,
                              thmap[L["theme"]], L["episode"])
        streams += b
        fl, rects = scenery(dict(objs=[(t, x / 1000 * 1000, y, (a if a is not None else 0))
                                       for t, x, y, a in back["objs"]], birds=back["birds"], joints=back["joints"]),
                            new_types, [F["materials"][m] for m in old_mats], [F["shapes"][s] for s in old_shapes],
                            F["classes"])
        max_objects = max(max_objects, len(lev["objs"]))
        max_joints = max(max_joints, len(lev["joints"]))
        max_rects = max(max_rects, len(rects))
        max_scenery = max(max_scenery, sum(fl))

    # ---- episodes, stories, eggs
    out_episodes = b"".join(struct.pack("<HH", *r) for r in eps_rows)
    smap_story = {s: i for i, s in enumerate(story_ids)}
    sb = [smap_story.get(s, 0xFF) for s in F["story_before"][:nlev]]
    sa = [smap_story.get(s, 0xFF) for s in F["story_after"][:nlev]]
    golden = [g for g in F["golden"]] if EPISODES > 5 else []
    unlocks = [u for u in F["unlocks"]] if EPISODES > 8 else []
    sections = [
        ("MATERIALS", out_mats), ("PAIRS", out_pairs), ("SHAPES", out_shapes), ("TYPES", out_types),
        ("TYPE_SPRITES", out_art), ("TYPE_ORDER", bytes(order)), ("LEVELS", header), ("LEVEL_STREAMS", streams),
        ("EPISODES", out_episodes), ("STORY_BEFORE", bytes(sb)), ("STORY_AFTER", bytes(sa)),
        ("EPISODE_PICS", struct.pack(f"<{EPISODES}H", *[pmap[F["episode_pics"][e]] for e in range(EPISODES)])),
        ("STORY_PICS", struct.pack(f"<{len(story_ids)}H", *[pmap[F["story_pics"][s]] for s in story_ids])),
        ("GOLDEN", bytes(golden)), ("UNLOCKS", struct.pack(f"<{len(unlocks)}H", *unlocks)),
        ("PICTURES", P.table()), ("PIXELS", bytes(P.pixels)),
        ("PALETTES", struct.pack(f"<{len(P.palettes)}H", *P.palettes)), ("BACKGROUNDS", bytes(out_bgs)),
    ]
    blob = bytearray(b"ABD2")
    blob += struct.pack("<I", len(sections))
    table_at = len(blob)
    blob += bytes(8 * len(sections))
    for i, (name, data) in enumerate(sections):
        while len(blob) % 4:
            blob.append(0)
        struct.pack_into("<II", blob, table_at + 8 * i, len(blob), len(data))
        blob += data
    with open(os.path.join(ROOT, "src", "data.bin"), "wb") as f:
        f.write(blob)

    # ---- data.h, names.c
    def ident(s):
        return re.sub(r"[^A-Z0-9]+", "_", s.upper()).strip("_")

    h = ["/* Generated by tools/shrink.py (from tools/pack.py's full data): what src/data.bin holds (res.h). */",
         "#ifndef AB_DATA_H", "#define AB_DATA_H", ""]
    h += [f"#define D_{name} {i}" for i, (name, _) in enumerate(sections)]
    h += ["", f"#define LEVEL_COUNT {nlev}", f"#define SAVE_LEVELS {SAVE_LEVELS}   /* the save's room: the full game's",
          "                               levels */", f"#define EPISODE_COUNT {EPISODES}",
          f"#define TYPE_COUNT {len(old_types)}", f"#define MATERIAL_COUNT {len(old_mats)}",
          f"#define SHAPE_COUNT {len(old_shapes)}", f"#define PAIR_COUNT {len(pairs)}",
          f"#define THEME_COUNT {len(themes_old)}", f"#define STORY_COUNT {len(story_ids)}",
          f"#define GOLDEN_COUNT {len(golden)}", f"#define MAX_OBJECTS {max_objects}",
          f"#define MAX_JOINTS {max_joints}", f"#define MAX_RECTS {max_rects}", f"#define MAX_SCENERY {max_scenery}",
          f"#define LEVEL_Q {levelcode.Q}   /* mm a unit of the levels' x and y */", ""]
    h += ["enum {"] + [f"  C_{c}," for c in F["classes"]] + ["};", ""]
    h += ["enum {"] + [f"  T_{ident(names[t])}," for t in old_types] + ["};", ""]
    h += [f"#define PICTURE_COUNT {len(P.rows)}", "enum {"]
    for n in UI:
        h.append(f"  P_{n} = {pmap[by_name[n]]},")
    h += ["};", "", "extern const char *const episode_names[EPISODE_COUNT];", "#endif", ""]
    with open(os.path.join(ROOT, "src", "data.h"), "w") as f:
        f.write("\n".join(h))
    full_names = open(os.path.join(os.path.dirname(os.path.abspath(args[1])), "names.c")).read() \
        if os.path.exists(os.path.join(os.path.dirname(os.path.abspath(args[1])), "names.c")) else None
    ep_names = re.findall(r'  "(.*)",', full_names)[:EPISODES] if full_names else [f"Episode {e + 1}"
                                                                                     for e in range(EPISODES)]
    c = ["/* Generated by tools/shrink.py: the episodes' names. */", '#include "data.h"', "",
         "const char *const episode_names[EPISODE_COUNT] = {"] + [f'  "{n}",' for n in ep_names] + ["};", ""]
    with open(os.path.join(ROOT, "src", "names.c"), "w") as f:
        f.write("\n".join(c))

    sizes = {n: len(d) for n, d in sections}
    pix_parts = Counter()
    for o, n in pmap.items():
        kind = "objects" if o < min(by_name.values()) else "backgrounds" if o >= 468 else "ui"
        r = P.rows[n]
        pix_parts[kind] += -(-(r[1] * r[2]) // (4 if r[6] & 2 else 2))
    print(f"data.bin: {len(blob)} bytes; levels {nlev} ({sizes['LEVEL_STREAMS']} + {sizes['LEVELS']}), "
          f"pictures {len(P.rows)} ({sizes['PIXELS']} pixels {dict(pix_parts)}, {sizes['PALETTES']} colours, "
          f"{sizes['PICTURES']} table), types {len(old_types)}, at most {max_objects} objects, {max_joints} joints, "
          f"{max_rects} rectangles, {max_scenery} scenery", file=sys.stderr)
    print("sections:", sizes, file=sys.stderr)
    if preview:
        os.makedirs(preview, exist_ok=True)
        for o, n in pmap.items():
            a = P.image(n)
            k = P.rows[n][7]
            Image.fromarray(a, "RGBA").resize((a.shape[1] * k, a.shape[0] * k), Image.Resampling.NEAREST).save(
                os.path.join(preview, f"{o:03d}_{pic_names.get(o, '')}.png"))


if __name__ == "__main__":
    main()
