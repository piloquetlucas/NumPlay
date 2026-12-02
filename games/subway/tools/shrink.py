#!/usr/bin/env python3
"""Makes src/data.c small enough for NumPlay, from the full one tools/apk.py makes (by default the one in git's
HEAD, or the file given). Nothing new is drawn: the game's own data is resampled or left out.

- textures: 1/2 or 1/4 of their width and height, or their full size where they show most (the barriers: box
  filtered; on see-through ones a texel is clear when most of what it stands for is), 16 colours (k-means, the average
  colour kept where the renderer looks for it; see-through, the hole's colour 0 and no other 0), two texels a byte. Texture.sh tells the renderer how much smaller a picture is than its places (texels of the full picture);
- animation clips: fewer frames a second (blended between frames anyway), turns without their w (w >= 0, rebuilt),
  the bones that keep their turn through a clip with it once, the moving bones' places a byte each (from their places
  at rest, in steps of a few mm), the places at rest once a rig (and a clip's own where they differ);
- only Jake runs (Tricky, Fresh and Spike are left out), and the city's right side is its left side mirrored (the
  renderer mirrors bm_*_l), with fewer kinds of street;
- the faces of each baked model past what is worth drawing on a calculator's screen are left out;
- the screens' pictures: a pixel on its own in a byte, a run in two.

Usage: shrink.py [full data.c] [-o src/data.c]"""
import argparse
import math
import re
import subprocess
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import cdata  # noqa: E402
import decimate  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent

# how much smaller each texture gets (log2: 1 half, 2 a quarter), by name; the rest TEX_SH
TEX_SH = 2
TEX_SH_OF = {
    "jake": 1, "inspector": 1, "props": 1, "p_board": 1, "p_bouncer": 1, "p_daredevil": 1, "coin": 1,
    "tube_end": 1, "barrier_jump": 0, "barrier_roll": 0, "barrier_standard": 0,
    "car_sub": 1, "car_standard": 1, "car_freight": 1, "car_ramp": 1,
}
COLOURS = 16
# what is left out (C names); everything only they use goes with them
DROP = {"model_tricky", "model_fresh", "model_spike", "im_coin", "im_trophy", "im_gift", "im_timer", "im_mystery_s",
        "im_headstart_s", "im_booster_s", "im_lock_s", "im_gift_s", "im_timer_s",
        "bm_station_start", "bm_station_mid", "bm_station_end"}
STREETS = ["low_01", "med_01", "high_01"]          # the kinds of street kept (their left sides)
DROP_TEX = set()
# clips: frames a second at most (a clip slower than that keeps its own), and some slower
CLIP_FPS = 12
CLIP_FPS_OF = {"clip_runner_run": 15, "clip_runner_idle": 6, "clip_inspector_catch": 8, "clip_dog_catch": 8, "clip_inspector_run": 12,
               "clip_dog_run": 12}
# a moving bone that moves less than this (mm) in a clip stays put there (at its mean place)
CLIP_STILL = 12
# meshes: the part of their triangles kept (tools/decimate.py), by model
MESH_KEEP = {"p_jetpack": 0.45, "p_mystery": 0.3, "p_key": 0.5, "p_daredevil": 0.5, "p_board": 0.7, "p_bouncer": 0.7,
             "jake": 0.8, "inspector": 0.75, "dog": 0.8}


def rgb565_to_rgb(c):
    c = np.asarray(c, dtype=np.int64)
    r = (c >> 11) & 31
    g = (c >> 5) & 63
    b = c & 31
    return np.stack([r * 255 / 31, g * 255 / 63, b * 255 / 31], -1).astype(np.float64)


def rgb_to_565(rgb):
    rgb = np.clip(np.round(rgb), 0, 255).astype(np.int64)
    return ((rgb[..., 0] * 31 + 127) // 255) << 11 | ((rgb[..., 1] * 63 + 127) // 255) << 5 | ((rgb[..., 2] * 31 + 127) // 255)


def kmeans(points, weights, k, fixed, iters=24, w=None):
    """k colours for points (n x d, with weights); fixed: colours that stay (at the first places); w: each
    coordinate's weight in the distance"""
    nf = len(fixed)
    uniq = len(points)
    if uniq <= k - nf:
        cents = np.concatenate([np.array(fixed, dtype=np.float64).reshape(-1, points.shape[1]), points]) if nf else points.copy()
        return cents
    # start: the heaviest colours spread out (k-means++ on weights)
    rng = np.random.default_rng(1)
    cents = [np.array(f, dtype=np.float64) for f in fixed]
    if not cents:
        cents.append(points[np.argmax(weights)])
    while len(cents) < k:
        d = np.min(((points[:, None, :] - np.array(cents)[None]) ** 2).sum(-1), 1) * weights
        cents.append(points[rng.choice(len(points), p=d / d.sum())] if d.sum() > 0 else points[0])
    cents = np.array(cents)
    w3 = np.array([0.3, 0.59, 0.11]) * 3 if w is None else w   # (closer in green: what the eye sees most)
    for _ in range(iters):
        d = (((points[:, None, :] - cents[None]) ** 2) * w3).sum(-1)
        lab = d.argmin(1)
        for j in range(nf, k):
            m = lab == j
            if m.any():
                cents[j] = (points[m] * weights[m, None]).sum(0) / weights[m].sum()
    return cents


def texture(px, pal, wl, hl, clear, sh):
    """(new px bytes, new palette, new wl, hl)"""
    w, h = 1 << wl, 1 << hl
    idx = np.array(px, dtype=np.int64).reshape(h, w)
    rgb = rgb565_to_rgb(pal)[idx]
    f = 1 << sh
    nw, nh = w // f, h // f
    blk = rgb.reshape(nh, f, nw, f, 3).transpose(0, 2, 1, 3, 4).reshape(nh, nw, f * f, 3)
    if clear:
        op = (idx != 0).reshape(nh, f, nw, f).transpose(0, 2, 1, 3).reshape(nh, nw, f * f)
        cnt = op.sum(-1)
        hole = cnt * 2 < f * f
        col = (blk * op[..., None]).sum(2) / np.maximum(cnt, 1)[..., None]
    else:
        hole = np.zeros((nh, nw), bool)
        col = blk.mean(2)
    avg = rgb565_to_rgb([pal[1 if clear else 0]])[0]
    pts = col[~hole].reshape(-1, 3)
    q = np.round(pts).astype(np.int64)
    keys, inv, cnt = np.unique(q[:, 0] << 16 | q[:, 1] << 8 | q[:, 2], return_inverse=True, return_counts=True)
    upts = np.stack([keys >> 16, (keys >> 8) & 255, keys & 255], -1).astype(np.float64)
    k = COLOURS - (1 if clear else 0)
    cents = kmeans(upts, cnt.astype(np.float64), k, [avg])
    w3 = np.array([0.3, 0.59, 0.11])
    lab = ((((pts[:, None, :] - cents[None]) ** 2) * w3).sum(-1)).argmin(1)
    out = np.zeros((nh, nw), np.int64)
    out[~hole] = lab + (1 if clear else 0)
    newpal = [0] * COLOURS if clear else []
    p565 = [int(c) for c in rgb_to_565(cents)]
    if clear:
        # (see-through: colour 0 is the hole's, and no colour of the picture is 0: black is the black 1 above it, so
        # that the renderer finds the hole in the colour it reads)
        newpal = [0] + [c or 1 for c in p565] + [1] * (COLOURS - 1 - len(p565))
    else:
        newpal = p565 + [0] * (COLOURS - len(p565))
    newpal[1 if clear else 0] = pal[1 if clear else 0]   # (the average exactly as it was)
    flat = out.flatten()
    if len(flat) % 2:
        flat = np.append(flat, 0)
    data = (flat[0::2] | flat[1::2] << 4).astype(np.int64).tolist()
    return data, newpal[:COLOURS], wl - sh, hl - sh


# ---------------------------------------------------------------- clips
def qnorm(q):
    n = math.sqrt(sum(x * x for x in q))
    return [x / n for x in q] if n > 1e-9 else [0, 0, 0, 1]


def clip(defs, name, c):
    """resample clip c: returns (frames, fps4, q list [frame][bone][3], mt list [frame][m][3])"""
    nb, n, loop, nmove, fps = c[0], c[1], c[2], c[3], c[4]
    q = defs[c[6]].values() if c[6] != "NULL" else []
    q = [q[i:i + 4] for i in range(0, len(q), 4)]
    mt = defs[c[9]].values() if nmove and c[9] != "NULL" else []
    mt = [mt[i:i + 3] for i in range(0, len(mt), 3)]
    target = min(fps, CLIP_FPS_OF.get(name, CLIP_FPS))
    if loop:
        dur = n / fps
        n2 = max(2, round(dur * target))
        fps4 = round(4 * n2 / dur)
    else:
        dur = (n - 1) / fps
        n2 = max(1, round(dur * target) + 1)
        fps4 = round(4 * (n2 - 1) / dur) if n2 > 1 else 4 * fps
    fps4 = max(1, min(255, fps4))

    def at(frame_f):
        f = frame_f
        if loop:
            f %= n
            i0 = int(f)
            i1 = (i0 + 1) % n
        else:
            f = min(max(f, 0), n - 1)
            i0 = int(f)
            i1 = min(i0 + 1, n - 1)
        a = f - i0
        qs = []
        for k in range(nb):
            q0, q1 = q[i0 * nb + k], q[i1 * nb + k]
            if sum(x * y for x, y in zip(q0, q1)) < 0:
                q1 = [-x for x in q1]
            qq = qnorm([x * (1 - a) + y * a for x, y in zip(q0, q1)])
            if qq[3] < 0:
                qq = [-x for x in qq]
            qs.append([max(-127, min(127, round(x * 127))) for x in qq[:3]])
        ms = []
        for m in range(nmove):
            t0, t1 = mt[i0 * nmove + m], mt[i1 * nmove + m]
            ms.append([round(x * (1 - a) + y * a) for x, y in zip(t0, t1)])
        return qs, ms

    frames = []
    for j in range(n2):
        t = j / (fps4 / 4)               # seconds
        frames.append(at(t * fps))
    # the moving bones that hardly move: still, at their mean place (into t)
    tt = defs[c[7]].values()
    tt = [tt[i:i + 3] for i in range(0, len(tt), 3)]
    move = defs[c[8]].values() if nmove else []
    keep = []
    for m in range(nmove):
        pts = [mt[f * nmove + m] for f in range(n)]
        if max(max(p[k] for p in pts) - min(p[k] for p in pts) for k in range(3)) < CLIP_STILL:
            tt[move[m]] = [round(sum(p[k] for p in pts) / n) for k in range(3)]
        else:
            keep.append(m)
    return n2, fps4, [f[0] for f in frames], [[f[1][m] for m in keep] for f in frames], [move[m] for m in keep], tt


# ---------------------------------------------------------------- writing C
def carray(ctype, name, dims, vals, per=24, static=True):
    d = "".join(f"[{x}]" for x in dims)
    lines = [f"{'static ' if static else ''}const {ctype} {name}{d} = {{"]
    if len(dims) == 2:
        rows = [vals[i:i + dims[1]] for i in range(0, len(vals), dims[1])]
        items = ["{" + ",".join(str(v) for v in r) + "}" for r in rows]
        for i in range(0, len(items), max(1, per // dims[1])):
            lines.append("  " + ", ".join(items[i:i + max(1, per // dims[1])]) + ",")
    else:
        for i in range(0, len(vals), per):
            lines.append("  " + ",".join(str(v) for v in vals[i:i + per]) + ",")
    lines.append("};")
    return "\n".join(lines) + "\n"


def refs(body):
    return set(re.findall(r"[A-Za-z_]\w*", body))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("src", nargs="?")
    ap.add_argument("-o", default=str(ROOT / "src/data.c"))
    a = ap.parse_args()
    if a.src:
        text = Path(a.src).read_text()
    else:
        text = subprocess.run(["git", "show", "HEAD:games/subway/src/data.c"], cwd=ROOT, capture_output=True, text=True,
                              check=True).stdout
    defs, order = cdata.parse(text)
    new = {}       # name -> replacement text
    stats = {}

    # textures
    rtex = defs["r_tex"].values()
    tex_names = [t.lstrip("&") for t in rtex]
    keep_tex = set(tex_names)
    for street in ["low_01", "low_02", "med_01", "med_02", "med_03", "high_01", "high_02", "high_03"]:
        keep_tex.discard(f"tx_{street}_r")
        if street not in STREETS:
            keep_tex.discard(f"tx_{street}_l")
    for m in DROP:
        if defs[m].ctype != "Model":
            continue
        md = defs[m].values()
        for pi, part in enumerate(defs[md[0]].values()[4::5]):
            if part >= 0:
                keep_tex.discard(tex_names[part])
    keep_tex -= DROP_TEX
    keep_tex -= {f"tx_{m[3:]}" for m in DROP if m.startswith("bm_")}
    for tn in tex_names:
        if tn not in keep_tex:
            continue
        wl, hl, clear, _pad, pxn, paln = defs[tn].values()
        sh = TEX_SH_OF.get(tn[3:], TEX_SH)
        data, pal, nwl, nhl = texture(defs[pxn].values(), defs[paln].values(), wl, hl, clear, sh)
        new[pxn] = carray("uint8_t", pxn, [len(data)], data)
        new[paln] = carray("uint16_t", paln, [len(pal)], pal, per=16)
        new[tn] = f"static const Texture {tn} = {{{nwl}, {nhl}, {clear}, {sh}, {pxn}, {paln}}};\n"
        stats[tn] = (1 << wl, 1 << hl, 1 << nwl, 1 << nhl, len(data))
    new["r_tex"] = "const Texture *const r_tex[%d] = {%s};\n" % (
        len(tex_names), ", ".join(f"&{t}" if t in keep_tex else "NULL" for t in tex_names))

    # baked models: corners' texture places 0..255 across the picture; faces without their first corner (they follow
    # one another), their corner counts and average colours apart (no room lost between them); a face of 4 corners
    # that is a parallelogram (in space and in its picture) without its last (BF_PARA: c0 + c2 - c1)
    for name in order:
        d = defs[name]
        if d.ctype != "BModel":
            continue
        fn, cn, nf, tex = d.values()[:4]
        wl, hl = defs[tex_names[tex]].values()[:2]
        W, H = 4 << wl, 4 << hl            # (its places were 1/4 texels)
        f = defs[fn].values()
        c = defs[cn].values()
        faces = [f[i:i + 3] for i in range(0, len(f), 3)]
        corners = [c[i:i + 5] for i in range(0, len(c), 5)]
        assert all(faces[i][0] == sum(x[1] for x in faces[:i]) for i in range(len(faces)))
        assert all(0 <= x[3] <= W and 0 <= x[4] <= H for x in corners), name
        nc = [[x, y, z, round(u * 255 / W), round(v * 255 / H)] for x, y, z, u, v in corners]
        kept, counts = [], []
        for first, n, _ in faces:
            q = nc[first:first + n]
            para = n == 4 and all(q[0][j] + q[2][j] == q[1][j] + q[3][j] for j in range(5))
            kept += q[:3] if para else q
            counts.append(n | (0x80 if para else 0))
        new[cn] = ("static const BCorner %s[%d] = {\n" % (cn, len(kept)) +
                   "".join("  " + " ".join("{%d,%d,%d,%d,%d}," % tuple(x) for x in kept[i:i + 8]) + "\n" for i in range(0, len(kept), 8))
                   + "};\n")
        avgn = fn[:-2] + "_avg" if fn.endswith("_f") else fn + "_avg"
        new[fn] = (carray("uint8_t", fn, [len(faces)], counts) + carray("uint16_t", avgn, [len(faces)], [a for _, _, a in faces], per=16))
        box = re.search(r"\{([-\d,\s]+)\}\s*\}?\s*$", d.body).group(1)
        new[name] = f"const BModel {name} = {{{fn}, {avgn}, {cn}, {nf}, {tex}, 0, {{{box}}}}};\n"

    # meshes: fewer triangles, and the corners they leave unused gone
    for name in order:
        d = defs[name]
        if d.ctype != "Model" or name in DROP:
            continue
        pn, vn, tn = d.values()[:3]
        keep = MESH_KEEP.get(name[len("model_"):].replace(".lto_priv.0", ""), 1)
        if keep >= 1:
            continue
        parts = defs[pn].values()
        parts = [parts[i:i + 5] for i in range(0, len(parts), 5)]
        mv = defs[vn].values()
        mv = [mv[i:i + 11] for i in range(0, len(mv), 11)]
        tri = defs[tn].values()
        tri = [tri[i:i + 4] for i in range(0, len(tri), 4)]
        nparts, nv, nt = [], [], []
        for v0, pnv, t0, pnt, ptex in parts:
            corners = mv[v0:v0 + pnv]
            faces = [t[:3] for t in tri[t0:t0 + pnt]]
            cols = [t[3] for t in tri[t0:t0 + pnt]]
            pos = np.array([c[:3] for c in corners], float) * 0.001
            uv = np.array([c[7:9] for c in corners], float) / 512 if ptex >= 0 and keep > 0.6 else None
            bone = np.array([c[9] if c[6] < 128 else c[10] for c in corners])
            target = max(4, round(pnt * keep))
            out, idx = decimate.decimate(pos, uv, bone, faces, target, with_index=True)
            used = sorted({c for f in out for c in f})
            remap = {c: i for i, c in enumerate(used)}
            nparts.append([len(nv), len(used), len(nt), len(out), ptex])
            nv += [corners[c] for c in used]
            nt += [[remap[a], remap[b], remap[c], cols[i]] for (a, b, c), i in zip(out.tolist(), idx)]
        flatp = [x for p in nparts for x in p]
        new[pn] = "static const MPart %s[%d] = {%s};\n" % (pn, len(nparts), " ".join("{%d,%d,%d,%d,%d}," % tuple(p) for p in nparts))
        new[vn] = ("static const MV %s[%d] = {\n" % (vn, len(nv)) +
                   "".join("  " + " ".join("{%s}," % ",".join(str(x) for x in c) for c in nv[i:i + 4]) + "\n" for i in range(0, len(nv), 4))
                   + "};\n")
        new[tn] = ("static const Tri %s[%d] = {\n" % (tn, len(nt)) +
                   "".join("  " + " ".join("{%d,%d,%d,%d}," % tuple(t) for t in nt[i:i + 8]) + "\n" for i in range(0, len(nt), 8))
                   + "};\n")
        stats[name] = (len(mv), len(nv), len(tri), len(nt))
        print(f"{name}: {len(mv)} corners, {len(tri)} triangles -> {len(nv)}, {len(nt)}")

    # buttons and panels: 16 colours with their alphas (k-means on both)
    for name in order:
        d = defs[name]
        if d.ctype != "Slice":
            continue
        w, h, bx, by, pxn, an = d.values()
        px, al = defs[pxn].values(), defs[an].values()
        pts = np.concatenate([rgb565_to_rgb(px), np.array(al, float)[:, None]], 1)
        keys, inv, cnt = np.unique(pts, axis=0, return_inverse=True, return_counts=True)
        cents = kmeans(keys, cnt.astype(float), 16, [[0, 0, 0, 0]], w=np.array([0.9, 1.77, 0.33, 1.5]))
        lab = (((pts[:, None, :] - cents[None]) ** 2) * np.array([0.9, 1.77, 0.33, 1.5])).sum(-1).argmin(1)
        lab = list(lab) + [0] * (len(lab) % 2)
        data = [int(lab[i] | lab[i + 1] << 4) for i in range(0, len(lab), 2)]
        pal = [int(c) for c in rgb_to_565(cents[:, :3])] + [0] * (16 - len(cents))
        alp = [int(max(0, min(255, round(c)))) for c in cents[:, 3]] + [0] * (16 - len(cents))
        base = name[len("sl_"):]
        pn, apn, ixn = f"sl_{base}_pal", f"sl_{base}_a", f"sl_{base}_px"
        new[pxn] = carray("uint8_t", ixn, [len(data)], data)
        new[an] = carray("uint16_t", pn, [16], pal, per=16) + carray("uint8_t", apn, [16], alp, per=16)
        new[name] = f"const Slice {name} = {{{w}, {h}, {bx}, {by}, {pn}, {apn}, {ixn}}};\n"

    # the logo: half its size (drawn twice as big: d_image2)
    w, h, paln, rowsn, runsn = defs["im_logo"].values()
    rows, runs = defs[rowsn].values(), defs[runsn].values()
    pal = rgb565_to_rgb(defs[paln].values())
    img = np.zeros((h, w, 4))
    for y in range(h):
        x = 0
        for k in range(rows[y], rows[y + 1], 2):
            n, v = runs[k], runs[k + 1]
            img[y, x:x + n, :3] = pal[v & 31]
            img[y, x:x + n, 3] = (v >> 5) / 7
            x += n
    h2, w2 = (h + 1) // 2, (w + 1) // 2
    img = np.pad(img, ((0, h2 * 2 - h), (0, w2 * 2 - w), (0, 0)))
    blk = img.reshape(h2, 2, w2, 2, 4).transpose(0, 2, 1, 3, 4).reshape(h2, w2, 4, 4)
    al = blk[..., 3].mean(-1)
    col = (blk[..., :3] * blk[..., 3:4]).sum(2) / np.maximum(blk[..., 3].sum(-1), 1e-9)[..., None]
    w3 = np.array([0.3, 0.59, 0.11])
    ci = (((col[:, :, None, :] - pal[None, None]) ** 2) * w3).sum(-1).argmin(-1)
    ai = np.clip(np.round(al * 7), 0, 7).astype(int)
    nrows, nruns = [0], []
    for y in range(h2):
        x = 0
        while x < w2:
            v = int(ai[y, x] << 5 | (ci[y, x] if ai[y, x] else 0))
            n = 1
            while x + n < w2 and n < 255 and int(ai[y, x + n] << 5 | (ci[y, x + n] if ai[y, x + n] else 0)) == v:
                n += 1
            nruns += [n, v]
            x += n
        nrows.append(len(nruns))
    new[runsn] = carray("uint8_t", runsn, [len(nruns)], nruns)
    new[rowsn] = carray("uint16_t", rowsn, [len(nrows)], nrows, per=16)
    new["im_logo"] = f"const Image im_logo = {{{w2}, {h2}, {paln}, {rowsn}, {runsn}}};\n"

    # the screens' pictures: a byte for a pixel on its own (alpha 1..7 << 5 | colour), a run as its length - 1 (0..31)
    # then its byte
    for name in order:
        d = defs[name]
        if d.ctype != "Image":
            continue
        w, h, paln, rowsn, runsn = cdata.parse(new[name])[0][name].values() if name in new else d.values()
        rows = cdata.parse(new[rowsn])[0][rowsn].values() if rowsn in new else defs[rowsn].values()
        runs = cdata.parse(new[runsn])[0][runsn].values() if runsn in new else defs[runsn].values()
        nrows, nruns = [0], []
        for y in range(h):
            for k in range(rows[y], rows[y + 1], 2):
                n, v = runs[k], runs[k + 1]
                if n == 1 and v >> 5:
                    nruns.append(v)
                    continue
                while n:
                    m = min(n, 32)
                    nruns += [m - 1, v]
                    n -= m
            nrows.append(len(nruns))
        assert len(nruns) < 65536
        new[runsn] = carray("uint8_t", runsn, [len(nruns)], nruns)
        new[rowsn] = carray("uint16_t", rowsn, [len(nrows)], nrows, per=16)

    # the ground's colours: RGB565, each kept once
    g = defs["ground_rgb"].values()
    g565 = [int(c) for c in rgb_to_565(np.array([[(v >> 16) & 255, (v >> 8) & 255, v & 255] for v in g], float))]
    # (its few colours once, then a byte each: ground_rgb is ground_pal[ground_px])
    gpal = sorted(set(g565))
    assert len(gpal) <= 256
    new["ground_rgb"] = (carray("uint16_t", "ground_pal", [len(gpal)], gpal, per=16, static=False) +
                         carray("uint8_t", "ground_px", [len(g565)], [gpal.index(c) for c in g565], static=False))

    # bind matrices: int16 (turns x16384, places in 1/8192 m)
    for name in order:
        d = defs[name]
        if d.ctype != "Model" or name in DROP:
            continue
        ibn = d.values()[4]
        ib = defs[ibn].values()
        out = []
        for i, x in enumerate(ib):
            k = 8192 if i % 4 == 3 else 16384
            assert abs(x * k) < 32767, (name, x)
            out.append(round(x * k))
        new[ibn] = carray("int16_t", ibn, [len(out) // 12, 12], out, per=12)

    # models' corners: 12 bytes (MV in models.h)
    for name in order:
        d = defs[name]
        if d.ctype != "Model" or name in DROP:
            continue
        pn, vn = d.values()[:2]
        parts = cdata.parse(new[pn])[0][pn].values() if pn in new else defs[pn].values()
        parts = [parts[i:i + 5] for i in range(0, len(parts), 5)]
        mv = cdata.parse(new[vn])[0][vn].values() if vn in new else defs[vn].values()
        mv = [mv[i:i + 11] for i in range(0, len(mv), 11)]
        out = [None] * len(mv)
        for v0, pnv, t0, pnt, ptex in parts:
            if ptex >= 0:
                wl, hl = defs[tex_names[ptex]].values()[:2]
                W, H = 4 << wl, 4 << hl
            else:
                W = H = 1 << 30
            for i in range(v0, v0 + pnv):
                x, y, z, nx, ny, nz, w, u, v, b0, b1 = mv[i]
                assert 0 <= u <= W and 0 <= v <= H or ptex < 0, (name, u, v, W, H)
                w5 = min(31, round(w / 8))
                if w5 == 0:
                    b1 = 0
                assert b0 < 32 and b1 < 32
                bw = (1 << 15 if nz < 0 else 0) | w5 << 10 | b0 << 5 | b1
                uu = round(u * 255 / W) if ptex >= 0 else 0
                vv = round(v * 255 / H) if ptex >= 0 else 0
                out[i] = (x, y, z, uu, vv, nx, ny, bw)
        new[vn] = ("static const MV %s[%d] = {\n" % (vn, len(out)) +
                   "".join("  " + " ".join("{%d,%d,%d,%d,%d,%d,%d,%d}," % c for c in out[i:i + 6]) + "\n" for i in range(0, len(out), 6))
                   + "};\n")

    # clips: each rig's bones' places at rest once (the commonest in its clips), each clip's own where they differ
    made = {}
    for name in order:
        if defs[name].ctype == "Clip":
            made[name] = clip(defs, name, defs[name].values())
    rest = {}
    for name, (n2, fps4, qs, ms, move, tt) in made.items():
        rest.setdefault(defs[name].values()[5], []).append(tt)
    for par, tts in rest.items():
        rest[par] = [max(set(tuple(t[b]) for t in tts), key=lambda v: (sum(tuple(t[b]) == v for t in tts), v))
                     for b in range(len(tts[0]))]
        rn = par.replace("_parent", "") + "_rest"
        new[par] = text[defs[par].span[0]:defs[par].span[1]] + carray("int16_t", rn, [len(rest[par]), 3],
                                                                    [x for t in rest[par] for x in t])
    for name in order:
        d = defs[name]
        if d.ctype != "Clip":
            continue
        c = d.values()
        n2, fps4, qs, ms, move, tt = made[name]
        rt = rest[c[5]]
        fix = [[b] + list(tt[b]) for b in range(len(tt)) if tuple(tt[b]) != tuple(rt[b])]
        # the bones that turn in it (their turns every frame), after those that stay as they are (once)
        nb = c[0]
        turn = [b for b in range(nb) if any(fr[b] != qs[0][b] for fr in qs)]
        flatq = [x for b in range(nb) if b not in turn for x in qs[0][b]] + [x for fr in qs for b in turn for x in fr[b]]
        qn = c[6]
        tun = qn[:-2] + "_turn" if qn.endswith("_q") else qn + "_turn"
        new[qn] = carray("int8_t", qn, [len(flatq) // 3, 3], flatq)
        fixn = c[7][:-2] + "_fix" if c[7].endswith("_t") else c[7] + "_fix"
        fixc = carray("int16_t", fixn, [len(fix), 4], [x for f in fix for x in f]) if fix else ""
        mvn, mtn = c[8], c[9]
        msc = 1
        if move:
            # the moving bones' places: from their places at rest (t), in steps of msc mm, a byte each
            dev = [[[x - tt[move[m]][k] for k, x in enumerate(b)] for m, b in enumerate(fr)] for fr in ms]
            msc = max(1, math.ceil(max(abs(x) for fr in dev for b in fr for x in b) / 127))
            flatm = [round(x / msc) for fr in dev for b in fr for x in b]
            new[mtn] = carray("int8_t", mtn, [len(flatm) // 3, 3], flatm)
            new[mvn] = carray("uint8_t", mvn, [len(move)], move)
        else:
            mvn = mtn = "NULL"
        if 0 < len(turn):
            new[qn] = carray("uint8_t", tun, [len(turn)], turn) + new[qn]
        else:
            tun = "NULL"
        new[qn] = fixc + new[qn]   # (with the turns: the clip's own places at rest, where its rig's differ)
        rn = c[5].replace("_parent", "") + "_rest"
        new[name] = (f"const Clip {name} = {{{c[0]}, {n2}, {c[2]}, {len(move)}, {fps4}, {len(turn)}, {msc}, {len(fix)}, "
                     f"{c[5]}, {c[6]}, {rn}, {mvn}, {mtn}, {tun}, {fixn if fix else 'NULL'}}};\n")

    # what is kept: the definitions reachable from the ones the game names (not static) but those dropped
    dropped = set(DROP)
    for street in ["low_01", "low_02", "med_01", "med_02", "med_03", "high_01", "high_02", "high_03"]:
        dropped.add(f"bm_{street}_r")
        if street not in STREETS:
            dropped.add(f"bm_{street}_l")
    roots = [n for n in order if not defs[n].static and n not in dropped]
    keep = set()
    todo = list(roots)
    while todo:
        n = todo.pop()
        if n in keep or n not in defs:
            continue
        keep.add(n)
        body = new.get(n, defs[n].body)
        todo.extend(r for r in refs(body) if r in defs)
    out = []
    pos = 0
    for n in order:
        d = defs[n]
        s, e = d.span
        out.append(text[pos:s])
        pos = e
        if n in keep:
            out.append(new.get(n, text[s:e]))
    out.append(text[pos:])
    res = re.sub(r"\n{3,}", "\n\n", "".join(out))
    res = res.replace("/* Made by tools/apk.py", "/* Made by tools/apk.py, then made smaller by tools/shrink.py")
    Path(a.o).write_text(res)
    # data.h: the names left out go
    hpath = Path(a.o).with_suffix(".h")
    h = hpath.read_text()
    for n in sorted(dropped):
        h = re.sub(rf"^extern const \w+ {n};\n", "", h, flags=re.M)
    h = re.sub(r"extern const uint(?:32|16)_t ground_rgb\[2 \* 384\];(.*)\n",
               lambda m: f"extern const uint16_t ground_pal[{len(gpal)}];\nextern const uint8_t ground_px[2 * 384];   "
               "/* between two sleepers, then on one (ground_pal[ground_px]: RGB565) */\n", h)
    hpath.write_text(h)
    tot = sum(s[4] for n, s in stats.items() if n.startswith("tx_"))
    print(f"textures: {len(stats)} kept, {tot} bytes of texels")


if __name__ == "__main__":
    main()
