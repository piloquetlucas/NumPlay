#!/usr/bin/env python3
"""Checks of NumDrive on a computer (make host test): the game decodes every record of its pack (src/lzma.c) to
what tools/shrink.py reads from it, every level loads and drives, random keys (menus, cards, levels) never
crash it, the host build drives First Gear with the gas held, and Mobile
Home (level 25) to its finish with the host's driver (ND_BOT), which gives gas up to a speed and eases off or brakes
when the house leans back too far, as a player would. Mobile Home must be won with at least one of three such
drivers (a lean of 50 or 55 degrees, braking or not): the house's wobbles are chaotic, and another compiler's
rounding can tip one run either way.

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
