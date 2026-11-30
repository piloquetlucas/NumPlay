#!/usr/bin/env python3
"""The physics plays exactly as it did before its speed-ups (make physcheck): every level driven by scripted keys
for a few thousand steps by two builds of the game for this computer, one with the physics as it was
(host/physics_ref.c, kept as it was) and one with src/physics.c, each hashing after every step the whole physics
state (bodies, contacts, warm starts, joints and their solver state, collision events, objects) and every query
the game made of it (raycasts, collisions): host/phys_hash.h. The hashes must be the same at every step. Both are
also built with fused multiply-adds (-mfma -ffp-contract=fast, when this computer has them), as the calculator's
FPU makes them, where a change in how sums are formed shows.

    python3 host/physcheck.py [steps] [levels]   (levels: 3,15,17 or all; from host/: make nd_ph...)"""
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
STEPS = int(sys.argv[1]) if len(sys.argv) > 1 else 3000
NLEVELS = 37
LEVELS = list(range(NLEVELS)) if len(sys.argv) < 3 or sys.argv[2] == "all" else [int(x) for x in sys.argv[2].split(",")]
fma = "fma" in open("/proc/cpuinfo").read().split() if os.path.exists("/proc/cpuinfo") else False
pairs = [("nd_phref", "nd_phnew")] + ([("nd_phref_fma", "nd_phnew_fma")] if fma else [])
subprocess.run(["make", "-s", "-C", HERE] + [b for p in pairs for b in p], check=True)

# the drives: gas held; gas, coasting and braking in turn
n = STEPS
drives = {
    "gas": f"RIGHT:0:{n}",
    "mixed": ",".join(f"RIGHT:{t}:{t + 170},LEFT:{t + 200}:{t + 260},RIGHT:{t + 300}:{t + 520}" for t in range(0, n, 600)),
}


def run(binary, level, keys):
    with tempfile.TemporaryDirectory() as d:
        out = os.path.join(d, "hash")
        e = dict(os.environ, ND_LEVEL=str(level), ND_FRAMES=str(n), ND_NORENDER="1", ND_KEYS=keys, ND_PHASH=out)
        p = subprocess.run([os.path.join(HERE, binary)], capture_output=True, env=e, cwd=d, timeout=1200)
        return p.returncode, open(out).read().split("\n") if os.path.exists(out) else []


def job(args):
    (ref, new), level, (dname, keys) = args
    (rc0, a), (rc1, b) = run(ref, level, keys), run(new, level, keys)
    first = next((i for i, (x, y) in enumerate(zip(a, b)) if x != y), None)
    ok = rc0 == rc1 and len(a) == len(b) and first is None
    return ok, f"level {level + 1:2d} {dname:5s} {new:12s}: {len(a) - 1} steps" + (
        "" if ok else f", DIFFERENT (exit {rc0}/{rc1}, {len(a)}/{len(b)} lines, first at step {first})")


jobs = [(p, lv, d) for p in pairs for lv in LEVELS for d in drives.items()]
with ThreadPoolExecutor(os.cpu_count() or 2) as ex:
    results = list(ex.map(job, jobs))
bad = [r for ok, r in results if not ok]
for ok, r in results:
    if not ok or os.environ.get("VERBOSE"):
        print(r)
steps = sum(int(r.split(": ")[1].split()[0]) for _ok, r in results)
print(f"{'FAIL' if bad else 'ok  '} physics as it was: {len(results)} runs ({len(LEVELS)} levels, {len(drives)} drives, "
      f"{len(pairs)} builds{', with fused multiply-adds' if fma else ''}), {steps} steps, the same state at every step"
      if not bad else f"FAIL physics as it was: {len(bad)} of {len(results)} runs differ")
sys.exit(1 if bad else 0)
