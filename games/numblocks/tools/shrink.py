#!/usr/bin/env python3
"""Makes tools/pack.py's tables smaller, in place (src/data.c, src/data_dims.c): run after it (make data).

- block textures: 16 x 16 texels to 8 x 8 (tex_at reads texel u, v of 16 at u / 2, v / 2), but for the ones that
  fill most of the view (HD: the ground, stone, ores, logs, leaves, water...), kept at 16 x 16: all in one pool
  (tex_pool, a texture's texels at tex_off[n], TEX_HD for 16 x 16; the last stage, hd);
- the inventory's icons (blocks' and items', 16 x 16): 8 x 8, drawn at twice their size (spr_alpha bit 2), and
  so the screens' buttons, the creative tabs and the player in the inventory;
- the clouds' map: 256 x 256 cells to 128 x 128 (each cell twice as wide, cloud_at in render.c);
- the mobs' skins: 64 x 32 to 32 x 16 (skin_px[n][256], box_texel in render.c);
- the textures' and the sprites' colours: a byte each, from one palette of 256 for all (gpal);
- the icons of whole blocks and of plants: made from their textures when drawn (derived);
- the blocks' boxes: each different pair of them once (box_set, blk_bi);
- the recipes' ingredients: a byte each, in a pool (rc_pool, rc_ing).

Each 2 x 2 texels become the one of them nearest their mean colour (so a texel keeps its palette index, and
the tint that goes with it); see-through where fewer than `keep` of them are not (textures 2, icons 1: the
thin lines of tools and sticks stay). A file already made smaller is left as it is.
"""
import os
import re
import sys

DATA_H = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "data.h")


def find(src, name):
    """(start, end, dims, values) of the array `name` in the C source"""
    m = re.search(r"const (?:uint8_t|uint16_t|int8_t) " + name + r"((?:\[[^\]]*\])+) = \{", src)
    if not m:
        return None
    end = src.index("};", m.end()) + 2
    body = src[m.end():end - 2]
    vals = [int(v, 0) for v in re.findall(r"0x[0-9A-Fa-f]+|-?\d+", body)]
    return m.start(), end, m.group(1), vals


def put(src, name, ctype, dims, vals, per_line=None, hexa=False):
    s, e, _, _ = find(src, name)
    fmt = (lambda v: "0x%04X" % v) if hexa else str
    if per_line:
        rows = ["  {" + ",".join(fmt(v) for v in vals[i:i + per_line]) + "}," for i in range(0, len(vals), per_line)]
        text = "const %s %s%s = {\n%s\n};" % (ctype, name, dims, "\n".join(rows))
    else:
        text = "const %s %s%s = {%s};" % (ctype, name, dims, ",".join(fmt(v) for v in vals))
    return src[:s] + text + src[e:]


def rgb(c):
    return ((c >> 11) & 31) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31


def half(px, w, h, pal, keep):
    """px: palette indices, w x h (0 see-through when keep): (w / 2) x (h / 2)"""
    out = []
    for y in range(0, h, 2):
        for x in range(0, w, 2):
            q = [px[(y + dy) * w + x + dx] for dy in (0, 1) for dx in (0, 1)]
            solid = [i for i in q if i] if keep else q
            if keep and len(solid) < keep:
                out.append(0)
                continue
            cs = [rgb(pal[i]) for i in solid]
            mean = [sum(c[k] for c in cs) / len(cs) for k in range(3)]
            best = min(solid, key=lambda i: (sum((a - b) ** 2 for a, b in zip(rgb(pal[i]), mean)), -solid.count(i)))
            out.append(best)
    return out


def nibbles(b, n):
    out = []
    for v in b:
        out += [v & 15, v >> 4]
    return out[:n]


def pack4(px, w, h):
    """rows of 4-bit texels, a row (w + 1) / 2 bytes, the first texel in the low nibble"""
    out = []
    for y in range(h):
        row = px[y * w:(y + 1) * w] + [0] * (w & 1)
        out += [row[i] | row[i + 1] << 4 for i in range(0, len(row), 2)]
    return out


def textures(src):
    t = find(src, "tex_px")
    if t[2].endswith("[32]"):
        return src
    n = int(re.match(r"\[(\d+)\]", t[2]).group(1))
    pal = find(src, "tex_pal")[3]
    flags = find(src, "tex_flags")[3]
    tex = []
    for k in range(n):
        px = nibbles(t[3][k * 128:(k + 1) * 128], 256)
        see = flags[k] & 0x20
        tex += pack4(half(px, 16, 16, pal[k * 16:(k + 1) * 16], 2 if see else 0), 8, 8)
    return put(src, "tex_px", "uint8_t", "[%d][32]" % n, tex, per_line=32)


def halve_sprites(src, ids):
    """sprites ids kept at half their size (spr_alpha bit 2: drawn at twice it), then spr_px packed again"""
    spx, off, w, h = find(src, "spr_px")[3], find(src, "spr_off")[3], find(src, "spr_w")[3], find(src, "spr_h")[3]
    alpha, po, pals = find(src, "spr_alpha")[3], find(src, "spr_po")[3], find(src, "spr_pals")[3]
    g = find(src, "gpal")
    colour = (lambda k: g[3][k]) if g else (lambda k: k)   # (after palette(): indices into gpal)
    out, at = [], {}
    offs = []
    for i in range(len(w)):
        st = (w[i] + 1) // 2
        data = spx[off[i]:off[i] + st * h[i]]
        if i in ids and not alpha[i] & 2:
            px = []
            for y in range(h[i]):
                px += nibbles(data[y * st:(y + 1) * st], w[i]) + [0] * (w[i] & 1)
            ww = w[i] + (w[i] & 1)
            if h[i] & 1:
                px += [0] * ww
            hh = h[i] + (h[i] & 1)
            pal = [colour(k) for k in pals[po[i]:po[i] + 16]] + [0] * 16
            data = pack4(half(px, ww, hh, pal, 1), ww // 2, hh // 2)
            w[i], h[i] = ww // 2, hh // 2
            alpha[i] |= 2
        key = bytes(data)
        if key not in at:
            # (shared with a sprite before it, or the end of what is there)
            j = bytes(out).find(key)
            if j < 0:
                j = len(out)
                out += data
            at[key] = j
        offs.append(at[key])
    src = put(src, "spr_px", "uint8_t", "[%d]" % len(out), out)
    src = put(src, "spr_off", "uint16_t", "[%d]" % len(offs), offs)
    src = put(src, "spr_w", "uint8_t", "[%d]" % len(w), w)
    src = put(src, "spr_h", "uint8_t", "[%d]" % len(h), h)
    return put(src, "spr_alpha", "uint8_t", "[%d]" % len(alpha), alpha)


def icons(src):
    """the blocks' and the items' icons (16 x 16)"""
    w, h = find(src, "spr_w")[3], find(src, "spr_h")[3]
    ids = set(v for v in find(src, "blk_icon")[3] + find(src, "it_icon")[3] if v < len(w) and w[v] == 16 and h[v] == 16)
    return halve_sprites(src, ids)


def gui(src):
    """the big pictures of the screens: the buttons, the creative tabs, the player in the inventory"""
    names = ("SP_BUTTON", "SP_BUTTON_HOVER", "SP_BUTTON_OFF", "SP_TAB_TOP", "SP_TAB_TOP_SEL", "SP_TAB_BOTTOM",
             "SP_TAB_BOTTOM_SEL", "SP_STEVE")
    defs = dict(re.findall(r"#define (SP_\w+) (\d+)", open(DATA_H).read()))
    return halve_sprites(src, set(int(defs[n]) for n in names))


def clouds(src):
    """a cell is cloud where 2 of its 4 were"""
    c = find(src, "clouds")[3]
    if len(c) != 8192:
        return src
    bit = lambda x, z: c[(z * 256 + x) >> 3] >> (x & 7) & 1
    cl = [0] * (128 * 128 // 8)
    for z in range(128):
        for x in range(128):
            if bit(2 * x, 2 * z) + bit(2 * x + 1, 2 * z) + bit(2 * x, 2 * z + 1) + bit(2 * x + 1, 2 * z + 1) >= 2:
                cl[(z * 128 + x) >> 3] |= 1 << (x & 7)
    return put(src, "clouds", "uint8_t", "[%d]" % len(cl), cl)


def skins(src):
    """the mobs' skins (64 x 32)"""
    sk = find(src, "skin_px")
    if sk[2].endswith("[256]"):
        return src
    ns = int(re.match(r"\[(\d+)\]", sk[2]).group(1))
    spal = find(src, "skin_pal")[3]
    skins = []
    for k in range(ns):
        px = nibbles(sk[3][k * 1024:(k + 1) * 1024], 2048)
        skins += pack4(half(px, 64, 32, spal[k * 16:(k + 1) * 16], 1), 32, 16)
    return put(src, "skin_px", "uint8_t", "[%d][256]" % ns, skins, per_line=256)


def palette(src):
    """the textures' and the sprites' colours: a byte each, from one palette of 256 (gpal): the colours
    they use, weighted by how much, brought together by k-means"""
    if "const uint8_t tex_pal" in src:
        return src
    import numpy as np
    tp, sp = find(src, "tex_pal")[3], find(src, "spr_pals")[3]
    n = len(tp) // 16
    t = find(src, "tex_px")[3]
    weight = {}
    for k in range(n):
        for i in nibbles(t[k * 32:(k + 1) * 32], 64):
            weight[tp[k * 16 + i]] = weight.get(tp[k * 16 + i], 0) + 1
    spx, off, w, h, po = (find(src, a)[3] for a in ("spr_px", "spr_off", "spr_w", "spr_h", "spr_po"))
    for i in range(len(w)):
        st = (w[i] + 1) // 2
        for j in nibbles(spx[off[i]:off[i] + st * h[i]], st * 2 * h[i]):
            if j:
                c = sp[po[i] + j]
                weight[c] = weight.get(c, 0) + 1
    for c in tp + sp:
        weight.setdefault(c, 0.1)
    cols = sorted(weight)
    X = np.array([rgb(c) for c in cols], float) * np.array([2.0, 3.0, 1.5]) ** 0.5
    W = np.array([weight[c] for c in cols], float)
    rng = np.random.default_rng(1)
    # k-means++ seeds, then weighted Lloyd
    C = [X[np.argmax(W)]]
    for _ in range(255):
        d = np.min(((X[:, None, :] - np.array(C)[None]) ** 2).sum(-1), 1)
        C.append(X[rng.choice(len(X), p=d * W / (d * W).sum())])
    C = np.array(C)
    for _ in range(30):
        lab = np.argmin(((X[:, None, :] - C[None]) ** 2).sum(-1), 1)
        for k in range(256):
            m = lab == k
            if m.any():
                C[k] = (X[m] * W[m, None]).sum(0) / W[m].sum()
    lab = np.argmin(((X[:, None, :] - C[None]) ** 2).sum(-1), 1)
    # each cluster's colour: its members' mean, back in RGB565
    g = []
    for k in range(256):
        m = lab == k
        if not m.any():
            g.append(0)
            continue
        rgbm = (np.array([rgb(cols[j]) for j in np.nonzero(m)[0]]) * W[m, None]).sum(0) / W[m].sum()
        r, gg, b = (int(round(v)) for v in rgbm)
        g.append((r * 31 // 255) << 11 | (gg * 63 // 255) << 5 | (b * 31 // 255))
    idx = {c: int(lab[j]) for j, c in enumerate(cols)}
    src = put(src, "tex_pal", "uint16_t", "[%d][16]" % n, [idx[c] for c in tp], per_line=16)
    src = src.replace("const uint16_t tex_pal[", "const uint8_t tex_pal[", 1)
    src = put(src, "spr_pals", "uint16_t", "[%d]" % len(sp), [idx[c] for c in sp])
    src = src.replace("const uint16_t spr_pals[", "const uint8_t spr_pals[", 1)
    s, e, _, _ = find(src, "tex_pal")
    gp = "/* the colours of the textures and the sprites (tex_pal, spr_pals: indices here; tools/shrink.py) */\n" \
         "const uint16_t gpal[256] = {%s};\n" % ",".join("0x%04X" % v for v in g)
    return src[:s] + gp + src[s:]


ICON_CUBE, ICON_FLAT = 0x4000, 0x8000   # (data.h)


def derived(src):
    """Icons made from the blocks' textures when drawn (render.c, icon_texel), their sprites dropped: a whole block's
    (its three faces as the inventory shows them: ICON_CUBE | block), a plant's (its texture, where the icon has
    the texture's shape: ICON_FLAT | block). The sprites' colours are then packed again, each only as far as its
    texels go."""
    bi = find(src, "blk_icon")[3]
    if any(v & ICON_CUBE and v != 0xFFFF for v in bi):
        return src
    bm, bt, fl = find(src, "blk_model")[3], find(src, "blk_tex")[3], find(src, "tex_flags")[3]
    t = find(src, "tex_px")[3]
    spx, off, w, h = find(src, "spr_px")[3], find(src, "spr_off")[3], find(src, "spr_w")[3], find(src, "spr_h")[3]
    alpha, po, pals = find(src, "spr_alpha")[3], find(src, "spr_po")[3], find(src, "spr_pals")[3]
    keep = set(range(len(w))) - set(v for v in bi if v != 0xFFFF)
    keep |= set(find(src, "it_icon")[3])
    for b, ic in enumerate(bi):
        if ic == 0xFFFF:
            continue
        if bm[b] in (1, 8, 9):   # M_CUBE, M_LEAVES, M_GLASS
            bi[b] = ICON_CUBE | b
            continue
        if bm[b] == 2 and w[ic] == 8:   # M_CROSS: its texture, if the icon has its shape
            tex = bt[b * 6 + 3]
            shape = [i != 0 for i in nibbles(t[tex * 32:(tex + 1) * 32], 64)]
            mine = [i != 0 for i in nibbles(spx[off[ic]:off[ic] + 32], 64)]
            if fl[tex] & 0x20 and sum(a == c for a, c in zip(shape, mine)) >= 58:
                bi[b] = ICON_FLAT | b
                continue
        keep.add(ic)
    out, at, offs, pool, pos = [], {}, [], [], []
    for i in range(len(w)):
        if i not in keep:
            w[i] = h[i] = 0
        st = (w[i] + 1) // 2
        data = spx[off[i]:off[i] + st * h[i]]
        key = bytes(data)
        if key not in at:
            j = bytes(out).find(key) if key else 0
            if j < 0:
                j = len(out)
                out += data
            at[key] = j
        offs.append(at[key])
        n = max(nibbles(data, st * 2 * h[i]), default=0) + 1
        pal = pals[po[i]:po[i] + n]
        j = next((k for k in range(len(pool) - n + 1) if pool[k:k + n] == pal), -1)
        if j < 0:
            # (overlapping the end of what is there, when it can)
            j = next(k for k in range(max(0, len(pool) - n), len(pool) + 1) if pool[k:] == pal[:len(pool) - k])
            pool += pal[len(pool) - j:]
        pos.append(j)
    src = put(src, "blk_icon", "uint16_t", find(src, "blk_icon")[2], bi)
    src = put(src, "spr_px", "uint8_t", "[%d]" % len(out), out)
    src = put(src, "spr_off", "uint16_t", "[%d]" % len(offs), offs)
    src = put(src, "spr_w", "uint8_t", "[%d]" % len(w), w)
    src = put(src, "spr_h", "uint8_t", "[%d]" % len(h), h)
    src = put(src, "spr_po", "uint16_t", "[%d]" % len(pos), pos)
    return put(src, "spr_pals", "uint8_t", "[%d]" % len(pool), pool)


def boxes(src):
    """the blocks' boxes (blk_box[n][2][6]): each different pair once (box_set), a block its pair's index (blk_bi)"""
    bb = find(src, "blk_box")
    if not bb:
        return src
    n = len(bb[3]) // 12
    sets, bi = [], []
    for b in range(n):
        pair = bb[3][b * 12:(b + 1) * 12]
        if pair not in sets:
            sets.append(pair)
        bi.append(sets.index(pair))
    assert len(sets) <= 256
    dims = re.match(r"\[(\w+)\]", bb[2]).group(1)
    text = "const int8_t box_set[%d][2][6] = {%s};\nconst uint8_t blk_bi[%s] = {%s};" % (
        len(sets), ",".join("{{%s},{%s}}" % (",".join(map(str, p[:6])), ",".join(map(str, p[6:]))) for p in sets),
        dims, ",".join(map(str, bi)))
    return src[:bb[0]] + text + src[bb[1]:]


def recipes(src):
    """the recipes' ingredients: in a pool (rc_pool, from Recipe.at), each an index into rc_ing (the different ones)"""
    m = re.search(r"const Recipe recipes\[(\d+)\] = \{(.*?)\};\n", src)
    if not m or "rc_pool" in src:
        return src
    recs = re.findall(r"\{(\d+),(\d+),(\d+),(\d+),\{([^}]*)\}\}", m.group(2))
    ing, pool, rows = [], [], []
    for r in recs:
        out, n, w, h = (int(v) for v in r[:4])
        ins = [int(v) for v in r[4].split(",")][:h if w == 0 else w * h]
        for v in ins:
            if v not in ing:
                ing.append(v)
        rows.append("{%d,%d,%d,%d,%d}" % (out, n, w, h, len(pool)))
        pool += [ing.index(v) for v in ins]
    assert len(ing) <= 256
    text = ("const Recipe recipes[%s] = {%s};\nconst uint8_t rc_pool[%d] = {%s};\nconst uint16_t rc_ing[%d] = {%s};\n"
            % (m.group(1), ",".join(rows), len(pool), ",".join(map(str, pool)), len(ing), ",".join(map(str, ing))))
    return src[:m.start()] + text + src[m.end():]


# the textures kept at 16 x 16 (data.h's TX_ names): what fills most of the view, the ground, stone, the ores,
# trees, water and lava, sand and snow, and the blocks a player puts down most (planks, cobblestone, glass, the
# crafting table and the furnace). Each costs 96 bytes more than at 8 x 8. (Not the plants: their finer holes
# send more rays on through them, a few percent of a frame in a meadow.)
HD = """STONE STONE_GRANITE STONE_DIORITE STONE_ANDESITE GRASS_TOP GRASS_SIDE DIRT GRASS_SIDE_OVERLAY
GRASS_SIDE_SNOWED COBBLESTONE PLANKS_OAK BEDROCK WATER_STILL WATER_FLOW LAVA_STILL LAVA_FLOW SAND GRAVEL GOLD_ORE
IRON_ORE COAL_ORE DIAMOND_ORE REDSTONE_ORE LAPIS_ORE LOG_OAK_TOP LOG_OAK LOG_SPRUCE_TOP LOG_SPRUCE LOG_BIRCH_TOP
LOG_BIRCH LEAVES_OAK LEAVES_SPRUCE LEAVES_BIRCH LEAVES_JUNGLE LEAVES_ACACIA LEAVES_BIG_OAK GLASS SANDSTONE_TOP
SANDSTONE_NORMAL SNOW CLAY CRAFTING_TABLE_TOP CRAFTING_TABLE_SIDE CRAFTING_TABLE_FRONT FURNACE_TOP
FURNACE_SIDE FURNACE_FRONT_OFF""".split()


def hd(src, full):
    """the HD textures' 16 x 16 texels (full: tools/pack.py's tex_px[n][128]) with the others' 8 x 8, in one pool"""
    if "tex_off" in src or not full:
        return src
    t = find(src, "tex_px")
    n = int(re.match(r"\[(\d+)\]", t[2]).group(1))
    ids = dict(re.findall(r"#define TX_(\w+) (\d+)", open(DATA_H).read()))
    keep = set(int(ids[name]) for name in HD)
    pool, offs = [], []
    for k in range(n):
        if k in keep:
            offs.append(len(pool) | 0x8000)
            pool += full[k * 128:(k + 1) * 128]
        else:
            offs.append(len(pool))
            pool += t[3][k * 32:(k + 1) * 32]
    assert len(pool) < 0x8000
    text = "const uint8_t tex_pool[%d] = {\n%s\n};\nconst uint16_t tex_off[%d] = {%s};" % (
        len(pool), "\n".join("  " + ",".join(map(str, pool[i:i + 32])) + "," for i in range(0, len(pool), 32)),
        n, ",".join(map(str, offs)))
    return src[:t[0]] + text + src[t[1]:]


# what tools/pack.py writes in src/data.h, and what it is once the tables are made smaller
HEADER = [
    ("#include <stdint.h>\n", "#include <stdbool.h>\n#include <stdint.h>\n"),
    ("extern const uint8_t tex_px[NTEX][128];\nextern const uint16_t tex_pal[NTEX][16];\n",
     "/* the textures' texels, 4 bits each (tools/shrink.py): texture n's at tex_off[n], 16 x 16 with TEX_HD, else\n"
     " * 8 x 8 (tex_at) */\n"
     "extern const uint8_t tex_pool[];\n"
     "extern const uint16_t tex_off[NTEX];\n"
     "#define TEX_HD 0x8000\n"
     "extern const uint16_t gpal[256];   /* the textures' and the sprites' colours (tools/shrink.py) */\n"
     "extern const uint8_t tex_pal[NTEX][16];   /* (gpal's) */\n"
     "#define TEX_COL(tex, i) (gpal[tex_pal[tex][i]])\n"),
    ("extern const int8_t blk_box[B_N][2][6];   /* the boxes, sixteenths: x0 y0 z0 x1 y1 z1 */\n",
     "extern const int8_t box_set[][2][6];   /* boxes, sixteenths: x0 y0 z0 x1 y1 z1 (each different pair once) */\n"
     "extern const uint8_t blk_bi[B_N];\n"
     "#define blk_box_of(b) (box_set[blk_bi[b]])   /* the boxes of block b */\n"),
    ("#define BF_OPAQUE 8\n",
     "/* texel (u, v) of a texture, u and v 0..15 as Minecraft's 16 x 16 (most kept at 8 x 8: texel u / 2, v / 2) */\n"
     "static inline __attribute__((always_inline)) int tex_at(int tex, int u, int v) {\n"
     "  unsigned o = tex_off[tex];\n"
     "  const uint8_t *p = tex_pool + (o & 0x7FFF);\n"
     "  if (o & TEX_HD) {\n"
     "    uint8_t b = p[v * 8 + (u >> 1)];\n"
     "    return (u & 1) ? b >> 4 : b & 15;\n"
     "  }\n"
     "  uint8_t b = p[(v >> 1) * 4 + (u >> 2)];\n"
     "  return (u & 2) ? b >> 4 : b & 15;\n"
     "}\n"
     "/* the clouds' map: 128 x 128 cells (two of Minecraft's 12-block cells across), a bit each */\n"
     "extern const uint8_t clouds[128 * 128 / 8];\n"
     "static inline bool cloud_at(int ix, int iz) {\n"
     "  ix = (ix >> 1) & 127, iz = (iz >> 1) & 127;\n"
     "  return clouds[(iz * 128 + ix) >> 3] >> (ix & 7) & 1;\n"
     "}\n"
     "#define BF_OPAQUE 8\n"),
    ("extern const uint16_t spr_pals[], spr_po[];\n"
     "#define SPR_PAL(i) (spr_pals + spr_po[i])   /* sprite i's colours, from 1 (0 is see-through) */\n"
     "extern const uint16_t blk_icon[B_N];   /* sprite of its icon */\n",
     "extern const uint8_t spr_pals[];   /* (gpal's) */\n"
     "extern const uint16_t spr_po[];\n"
     "#define SPR_PAL(i) (spr_pals + spr_po[i])   /* sprite i's colours (gpal's), from 1 (0 is see-through) */\n"
     "#define SPR_COL(i, k) (gpal[SPR_PAL(i)[k]])\n"
     "/* spr_alpha bit 2: an icon kept at half its size (8 x 8, tools/shrink.py), drawn at twice that */\n"
     "#define SPR_HALF(i) (spr_alpha[i] & 2)\n"
     "extern const uint16_t blk_icon[B_N];   /* sprite of its icon, or one made from its textures: */\n"
     "#define ICON_CUBE 0x4000   /* | block: a whole block, its top and two sides (render.c, icon_texel) */\n"
     "#define ICON_FLAT 0x8000   /* | block: a plant, its texture */\n"),
    ("typedef struct { uint16_t out; uint8_t n, w, h; uint16_t in[9]; } Recipe;   /* w 0: shapeless, h of them */\n",
     "/* w 0: shapeless, h of them; its ingredients rc_ing[rc_pool[at + k]] (tools/shrink.py): RC_IN */\n"
     "typedef struct { uint16_t out; uint8_t n, w, h; uint16_t at; } Recipe;\n"
     "extern const uint8_t rc_pool[];\n"
     "extern const uint16_t rc_ing[];\n"
     "#define RC_IN(rc, k) (rc_ing[rc_pool[(rc)->at + (k)]])\n"),
    ("extern const uint8_t skin_px[][1024];   /* mob skins, 64 x 32 */\n",
     "extern const uint8_t skin_px[][256];   /* mob skins, 64 x 32 kept at 32 x 16 (tools/shrink.py) */\n"),
]


def header(path):
    h = open(path).read()
    for old, new in HEADER:
        if new not in h:
            assert old in h, f"{path}: not as tools/pack.py writes it: {old!r}"
            h = h.replace(old, new, 1)
    open(path, "w").write(h)


def shrink(path, full_from=None):
    """full_from: tools/pack.py's data file to take the HD textures' 16 x 16 texels from, when path is made small
    already (by default path itself, as tools/pack.py writes it)"""
    src = open(path).read()
    t = find(open(full_from).read() if full_from else src, "tex_px")
    full = t[3] if t and t[2].endswith("[128]") else None
    for stage in (textures, icons, clouds, skins, palette, gui, derived, boxes, recipes):
        src = stage(src)
    src = hd(src, full)
    open(path, "w").write(src)
    print(f"{path}: done")


if __name__ == "__main__":
    # shrink.py src/data.c ... (as tools/pack.py writes them), or shrink.py --hd-from FULL.c src/data.c
    header(DATA_H)
    args = sys.argv[1:]
    full_from = None
    if args[:1] == ["--hd-from"]:
        full_from, args = args[1], args[2:]
    for p in args:
        shrink(p, full_from)
