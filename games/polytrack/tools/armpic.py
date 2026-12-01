#!/usr/bin/env python3
"""The picture on the calculator's processor (tools/emu.py) against the computer's: armpic.py build/armperf.nwa
build/play [OUT]. For each track, a few moments of its recorded run (and qualities), the race's picture drawn by
tests/armperf.c on the Cortex-M7 (its rasteriser's hand-written two-pixel loop) and by tests/play.c's view on the
computer (plain C) must be the same, pixel for pixel. OUT: where the pictures that differ are saved."""
import os
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ProcessPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "tools"))
import emu  # noqa: E402

# (track, ms into its run, quality)
VIEWS = [(0, 1, 6), (0, 12000, 6), (0, 20000, 2), (1, 1, 6), (1, 12000, 6), (1, 20000, 0), (2, 1, 6), (2, 8000, 6),
         (2, 20000, 3)]


def device(args):
    nwa, t, ms, q = args
    emu.configure("n0110")
    c = emu.Calculator(nwa)
    c.run(100)  # (the app starts, then waits)
    for name, v in (("perf_track", t), ("perf_q", q + 1), ("perf_view", ms + 1), ("perf_go", 1)):
        c.uc.mem_write(c.symbols[name], struct.pack("<I", v))
    while c.now_ms < 60000 and not struct.unpack("<I", bytes(c.uc.mem_read(c.symbols["perf_done"], 4)))[0]:
        c.run(c.now_ms + 200)
    return bytes(c.screen)


def computer(play, t, ms, q):
    with tempfile.TemporaryDirectory() as d:
        subprocess.run([play, "view", d, str(t), str(ms), str(q)], check=True, capture_output=True)
        data = open(os.path.join(d, "view.ppm"), "rb").read()
    return data[data.index(b"255\n") + 4:]


def rgb(screen):
    out = bytearray()
    for i in range(0, len(screen), 2):
        c = screen[i] | screen[i + 1] << 8
        out += bytes(((c >> 11) * 255 // 31, (c >> 5 & 63) * 255 // 63, (c & 31) * 255 // 31))
    return bytes(out)


def main():
    nwa, play = sys.argv[1], sys.argv[2]
    out = sys.argv[3] if len(sys.argv) > 3 else None
    bad = 0
    with ProcessPoolExecutor(max_workers=4) as ex:
        shots = list(ex.map(device, [(nwa, t, ms, q) for t, ms, q in VIEWS]))
    for (t, ms, q), shot in zip(VIEWS, shots):
        a, b = rgb(shot), computer(play, t, ms, q)
        diff = sum(1 for i in range(0, len(a), 3) if a[i:i + 3] != b[i:i + 3])
        print(f"track {t + 1}, {ms:5} ms, quality {q}: " + ("the same" if not diff else f"{diff} pixels differ"))
        if diff:
            bad += 1
            if out:
                os.makedirs(out, exist_ok=True)
                for name, px in (("calculator", a), ("computer", b)):
                    with open(os.path.join(out, f"t{t + 1}_{ms}_{name}.ppm"), "wb") as f:
                        f.write(b"P6 320 240 255\n" + px)
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
