#!/usr/bin/env python3
"""Checks of NumDrive on a computer (make host test): the game decodes every record of its pack (src/lzma.c) to
what tools/shrink.py reads from it, every level loads and drives, random keys (menus, cards, levels) never
crash it, the host build drives First Gear with the gas held, and Mobile
Home (level 25) to its finish with the host's driver (ND_BOT), which gives gas up to a speed and eases off or brakes
when the house leans back too far, as a player would. Mobile Home must be won with at least one of three such
drivers (a lean of 50 or 55 degrees, braking or not): the house's wobbles are chaotic, and another compiler's
rounding can tip one run either way.
The slow calculators' frames (ND_SLOW: the world drawn at half size, as on an N0110) must show the picture the full
size ones do, and drawing must leave the game as it was.

    python3 host/check.py host/nd"""
import os
import random
import re
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
import shrink  # noqa: E402

ND = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "host/nd")
failures = []


def run(level, frames, **env):
    e = dict(os.environ, ND_LEVEL=str(level), ND_FRAMES=str(frames), ND_NORENDER="1", ND_OUTCOME="1", **env)
    with tempfile.TemporaryDirectory() as d:
        out = subprocess.run([ND], capture_output=True, text=True, env=e, cwd=d, timeout=600).stdout
    m = re.search(r"(WIN|LOSE) at frame (\d+)", out)
    return (m.group(1), int(m.group(2))) if m else (None, frames)


def check(name, ok, detail):
    print(f"{'ok  ' if ok else 'FAIL'} {name}: {detail}")
    if not ok:
        failures.append(name)


# the pack: every record as the game decodes it
recs, _ = shrink.read_pack(open(os.path.join(os.path.dirname(ND), "..", "src", "pack.bin"), "rb").read())
with tempfile.TemporaryDirectory() as d:
    dump = os.path.join(d, "dump")
    rc = subprocess.run([ND], env=dict(os.environ, ND_PACKDUMP=dump), cwd=d, timeout=600).returncode
    got, data, p = [], open(dump, "rb").read() if rc == 0 else b"", 0
    while p < len(data):
        n = struct.unpack_from("<I", data, p)[0]
        got.append(data[p + 4:p + 4 + n])
        p += 4 + n
check("pack decoded", rc == 0 and got == recs, f"{len(got)} of {len(recs)} records the same")

# every level loads and drives (a level that fails to load ends the game at once, exit code 1)
nlevels = shrink.rd16(recs[0], 7 + shrink.rd16(recs[0], 5))
bad = []
for lv in range(nlevels):
    e = dict(os.environ, ND_LEVEL=str(lv), ND_FRAMES="240", ND_NORENDER="1", ND_KEYS="RIGHT:0:240")
    with tempfile.TemporaryDirectory() as d:
        p = subprocess.run([ND], capture_output=True, text=True, env=e, cwd=d, timeout=600)
    if p.returncode != 0 or "OOM" in p.stderr:
        bad.append(lv)
check("every level loads", not bad, f"{nlevels - len(bad)} of {nlevels} levels" + (f", failed: {bad}" if bad else ""))

# random keys: pause cards, the level list, the quit question, driving (no Home: it quits)
crashes = []
for seed in range(3):
    rnd = random.Random(seed)
    spec, t = [], 0
    while t < 4000 and len(",".join(spec)) < 3900:
        k = rnd.choice(["RIGHT", "LEFT", "UP", "DOWN", "OK", "BACK", "EXE", "RIGHT", "RIGHT"])
        d = rnd.choice([1, 2, 3, 8, 30, 90])
        spec.append(f"{k}:{t}:{t + d}")
        t += d + rnd.choice([0, 1, 5, 20])
    e = dict(os.environ, ND_LEVEL=str(rnd.randrange(nlevels)), ND_FRAMES=str(t), ND_KEYS=",".join(spec))
    with tempfile.TemporaryDirectory() as d:
        p = subprocess.run([ND], capture_output=True, text=True, env=e, cwd=d, timeout=600)
    if p.returncode != 0 or "OOM" in p.stderr:
        crashes.append((seed, p.returncode, p.stderr[-200:]))
check("random keys", not crashes, f"3 runs of 4000 frames" + (f", failed: {crashes}" if crashes else ""))

r = run(0, 1500, ND_KEYS="RIGHT:0:1500")
check("First Gear, gas held", r[0] == "WIN", f"{r[0] or 'no end'} at frame {r[1]}")


# the slow calculators' frames (ND_SLOW: as on an N0110, the world drawn at half size and made twice as big, Scale2x,
# the HUD at full size): the same picture as the full size one, drawing leaves the game as it was, and random keys
# never crash it
def frames(level, shots, frames, **env):
    e = dict(os.environ, ND_LEVEL=str(level), ND_FRAMES=str(frames), ND_SHOTS=",".join(map(str, shots)), ND_OUTCOME="1",
             **env)
    with tempfile.TemporaryDirectory() as d:
        out = subprocess.run([ND], capture_output=True, text=True, env=dict(e, ND_OUT=d), cwd=d, timeout=600).stdout
        imgs = []
        for t in shots:
            data = open(os.path.join(d, f"f{t:05d}.ppm"), "rb").read()
            imgs.append(data[len(b"P6\n320 240\n255\n"):])
    m = re.search(r"(WIN|LOSE) at frame (\d+)", out)
    return imgs, (m.group(1), int(m.group(2))) if m else (None, frames)


def px(img, x, y):
    return img[3 * (y * 320 + x):3 * (y * 320 + x) + 3]


bad, worst, outcomes = [], 0.0, []
for lv, keys in ((0, "RIGHT:0:400"), (12, "RIGHT:0:400"), (30, "RIGHT:0:400")):
    full, of = frames(lv, (40, 70), 400, ND_KEYS=keys)
    half, oh = frames(lv, (40, 70), 400, ND_KEYS=keys, ND_SLOW="1")
    outcomes.append((lv, run(lv, 400, ND_KEYS=keys), of, oh))
    for a, b in zip(full, half):
        # below the HUD's top band: whole 2 x 2 blocks but at the edges (render.c, scale2x_row: their corners take a
        # neighbour's colour), and each block about the average of the full size one's
        blocks = same = 0
        diff = 0
        for y in range(40, 240, 2):
            for x in range(0, 320, 2):
                q = [px(b, x + i, y + j) for j in (0, 1) for i in (0, 1)]
                blocks += 1
                same += q.count(q[0]) == 4
                avg = [sum(px(a, x + i, y + j)[k] for j in (0, 1) for i in (0, 1)) / 4 for k in range(3)]
                diff += sum(abs(avg[k] - q[0][k]) for k in range(3)) / 3
        diff /= blocks
        worst = max(worst, diff)
        if same < 0.85 * blocks or diff > 12:
            bad.append((lv, f"{same}/{blocks} blocks, mean difference {diff:.1f}"))
check("half size frames", not bad, f"2 x 2 pixels, mean difference from the full size frames {worst:.1f} of 255"
      + (f", failed: {bad}" if bad else ""))
check("drawing leaves the game as it was", all(r == f == h for _, r, f, h in outcomes),
      ", ".join(f"level {lv + 1}: {h[0] or 'no end'} at frame {h[1]}" for lv, r, f, h in outcomes))
e = dict(os.environ, ND_SLOW="1", ND_LEVEL="5", ND_FRAMES="1500",
         ND_KEYS="RIGHT:0:300,OK:310:311,RIGHT:330:331,OK:340:341,LEFT:400:700,BACK:800:801,OK:820:821,RIGHT:900:1500")
with tempfile.TemporaryDirectory() as d:
    p = subprocess.run([ND], capture_output=True, text=True, env=e, cwd=d, timeout=600)
check("half size, menus and driving", p.returncode == 0, f"exit code {p.returncode}")

# lean (degrees), dip, top speed (units/s), brake, look ahead (s)
drivers = ["55,25,8,1,0.2", "55,25,8,0,0.2", "50,25,8,1,0.2"]
results = [(d, run(24, 3600, ND_BOT=d)) for d in drivers]
for d, (o, f) in results:
    print(f"     Mobile Home, driver {d}: {o or 'no end'} at frame {f}")
check("Mobile Home finished", any(o == "WIN" for _, (o, _f) in results),
      f"{sum(o == 'WIN' for _, (o, _f) in results)} of {len(drivers)} drivers won")

if failures:
    print(f"{len(failures)} failed")
    sys.exit(1)
print("all passed")
