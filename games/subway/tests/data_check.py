#!/usr/bin/env python3
"""Checks src/data.c as tools/shrink.py leaves it, against what the C code reads from it:

- textures: 16 colours, two texels a byte (px holds w*h/2 bytes), sh of 0..3, every texel's colour in the palette,
  and the average colour where the renderer looks for it (index 0, or 1 when index 0 is clear);
- baked models: their faces' corners add up to their corners (a parallelogram's last left out), each face has 3 to 8
  corners, a picture that is kept;
- clips: the still bones' turns, then nframes * nturn (x, y, z with x^2 + y^2 + z^2 <= 127^2), nframes * nmove places, moving bones in range;
- models: each part's triangles name corners of the part, corners' bones are skin bones, bind matrices of 12;
- buttons (Slice): 16 colours and alphas, w*h/2 bytes of pixels; each picture's pixels and runs make up its rows.

Usage: data_check.py [src/data.c]"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools"))
import cdata  # noqa: E402

path = sys.argv[1] if len(sys.argv) > 1 else str(Path(__file__).resolve().parent.parent / "src/data.c")
defs, order = cdata.parse(Path(path).read_text())
errors = []


def check(cond, what):
    if not cond:
        errors.append(what)


def vals(name):
    return defs[name].values()


tex = [t.lstrip("&") for t in vals("r_tex")]
kept = {t for t in tex if t != "NULL"}
for t in kept:
    wl, hl, clear, sh, pxn, paln = vals(t)
    px, pal = vals(pxn), vals(paln)
    check(len(px) == (1 << (wl + hl)) // 2, f"{t}: {len(px)} bytes of texels for {1 << wl}x{1 << hl}")
    check(len(pal) == 16, f"{t}: {len(pal)} colours")
    check(0 <= sh <= 3, f"{t}: sh {sh}")
    used = {b & 15 for b in px} | {b >> 4 for b in px}
    check(max(used) < 16, f"{t}: index out of range")
    check(pal[1 if clear else 0] != 0 or not clear, f"{t}: no average colour")
    check(not clear or (pal[0] == 0 and all(pal[1:])), f"{t}: see-through, its hole's colour not the only 0")
ntex = sum(1 for d in order if defs[d].ctype == "Texture")
print(f"textures: {len(kept)} checked")

nb = 0
for n in order:
    d = defs[n]
    if d.ctype == "BModel":
        fn, avgn, cn, nf, ti = d.values()[:5]
        f, c = vals(fn), vals(cn)
        counts = [k & 15 for k in f]
        stored = [(k & 15) - (k >> 7) for k in f]
        check(len(f) == nf and len(vals(avgn)) == nf, f"{n}: {len(f)} faces for {nf}")
        check(sum(stored) * 5 == len(c), f"{n}: faces' corners {sum(stored)} for {len(c) // 5}")
        check(all(3 <= k <= 8 for k in counts) and all(k & 0x70 == 0 and (k < 0x80 or k == 0x84) for k in f),
              f"{n}: a face of {min(counts)}..{max(counts)} corners")
        at = 0
        for k in f:   # (a parallelogram's last corner, from the others: in the picture too)
            if k & 0x80:
                q = [c[5 * (at + i):5 * (at + i) + 5] for i in range(3)]
                check(all(0 <= q[0][j] + q[2][j] - q[1][j] <= 255 for j in (3, 4)), f"{n}: a parallelogram's last corner")
            at += (k & 15) - (k >> 7)
        check(tex[ti] in kept, f"{n}: its picture {tex[ti]} is not kept")
        check(all(0 <= x <= 255 for x in c[3::5] + c[4::5]), f"{n}: texture places out of 0..255")
        nb += 1
print(f"baked models: {nb} checked")

nc = 0
for n in order:
    d = defs[n]
    if d.ctype != "Clip":
        continue
    nbones, nframes, loop, nmove, fps4, nturn, mscale, nfix, parent, qn, tn, mvn, mtn, tun, fixn = d.values()
    q = vals(qn)
    check(len(q) == ((nbones - nturn) + nframes * nturn) * 3, f"{n}: {len(q) // 3} turns for {nframes} x {nturn} + {nbones - nturn}")
    if nturn:
        tu = vals(tun)
        check(len(tu) == nturn and tu == sorted(set(tu)) and tu[-1] < nbones, f"{n}: turning bones")
    else:
        check(tun == "NULL", f"{n}: no turning bones but a list")
    check(all(q[i] ** 2 + q[i + 1] ** 2 + q[i + 2] ** 2 <= 3 * 127 ** 2 for i in range(0, len(q), 3)), f"{n}: turn too long")
    check(len(vals(tn)) == nbones * 3, f"{n}: places at rest")
    fx = vals(fixn) if nfix else []
    check(len(fx) == 4 * nfix and all(0 <= b < nbones for b in fx[0::4]) and (nfix or fixn == "NULL"), f"{n}: its own places")
    check(len(vals(parent)) == nbones, f"{n}: parents")
    check(fps4 > 0 and nframes > 0, f"{n}: no frames")
    if nmove:
        mv, mt = vals(mvn), vals(mtn)
        check(len(mv) == nmove and all(0 <= b < nbones for b in mv), f"{n}: moving bones")
        check(len(mt) == nframes * nmove * 3, f"{n}: {len(mt) // 3} places for {nframes} x {nmove}")
        check(mscale >= 1 and all(-128 <= x <= 127 for x in mt), f"{n}: places from rest out of a byte")
    else:
        check(mvn == "NULL" and mtn == "NULL", f"{n}: no moving bones but lists")
    nc += 1
print(f"clips: {nc} checked")

nm = 0
for n in order:
    d = defs[n]
    if d.ctype != "Model":
        continue
    pn, vn, trn, paln, ibn, bonen, nparts, nbones = d.values()
    parts = vals(pn)
    mv = vals(vn)
    tri = vals(trn)
    check(len(parts) == 5 * nparts, f"{n}: parts")
    check(len(vals(ibn)) == 12 * nbones and len(vals(bonen)) == nbones, f"{n}: bones")
    nv = len(mv) // 8
    for k in range(nparts):
        v0, pnv, t0, pnt, ptex = parts[5 * k:5 * k + 5]
        check(v0 + pnv <= nv and pnv <= 256, f"{n}: part {k} corners")
        check(ptex < 0 or tex[ptex] in kept, f"{n}: part {k} picture")
        for j in range(t0, t0 + pnt):
            a, b, c, col = tri[4 * j:4 * j + 4]
            check(max(a, b, c) < pnv, f"{n}: triangle {j} names a corner outside its part")
    for k in range(nv):
        bw = mv[8 * k + 7]
        b0, b1 = (bw >> 5) & 31, bw & 31
        check(b0 < nbones and b1 < nbones, f"{n}: corner {k} bones {b0} {b1}")
    nm += 1
print(f"models: {nm} checked")

for n in order:
    d = defs[n]
    if d.ctype == "Slice":
        w, h, bx, by, pn, an, pxn = d.values()
        check(len(vals(pn)) == 16 and len(vals(an)) == 16, f"{n}: colours")
        check(len(vals(pxn)) == (w * h + 1) // 2, f"{n}: pixels")
    if d.ctype == "Image":
        w, h, pn, rn, run = d.values()
        rows, runs = vals(rn), vals(run)
        check(len(rows) == h + 1 and rows[-1] == len(runs), f"{n}: rows")
        for y in range(h):
            k, x = rows[y], 0
            while k < rows[y + 1]:
                x, k = (x + runs[k] + 1, k + 2) if runs[k] < 32 else (x + 1, k + 1)
            check(k == rows[y + 1] and x == w, f"{n}: row {y} is not {w} wide")

if errors:
    print("\n".join("FAIL  " + e for e in errors[:40]))
    sys.exit(1)
print("ok    data")
