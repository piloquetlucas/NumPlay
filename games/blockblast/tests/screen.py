#!/usr/bin/env python3
"""The C game's screen against the owner's Python game's (python/), drawn with a kandinsky that paints a
320 x 222 RGB565 picture as the calculator's does: the same scenarios (boards, pieces, a ghost, a line about to
clear, a placement with its popup and combo, the end screen), pixel for pixel. Also newset() against the
Python's, given the same random numbers.

Usage: tests/screen.py build/play [OUT_DIR] (OUT_DIR: PNGs of both screens and their differences)."""
import os
import subprocess
import sys
sys.dont_write_bytecode = True
import types

HERE = os.path.dirname(os.path.abspath(__file__))
PY = os.path.join(HERE, "..", "python")
sys.path.insert(0, PY)
W, H = 320, 222
canvas = [0] * (W * H)
texts = []


def fill_rect(x, y, w, h, c):
    if w < 0:
        x, w = x + w, -w
    if h < 0:
        y, h = y + h, -h
    x0, y0, x1, y1 = max(x, 0), max(y, 0), min(x + w, W), min(y + h, H)
    v = (int(c[0]) >> 3) << 11 | (int(c[1]) >> 2) << 5 | int(c[2]) >> 3
    for j in range(y0, y1):
        canvas[j * W + x0:j * W + x1] = [v] * (x1 - x0)


def draw_string(s, x, y, f, b):  # (the firmware's font: left out of the comparison)
    texts.append((x, y, 10 * len(s), 18))


kd = types.ModuleType("kandinsky")
kd.fill_rect, kd.draw_string = fill_rect, draw_string
ion = types.ModuleType("ion")
ion.keydown = lambda k: False
sys.modules["kandinsky"], sys.modules["ion"] = kd, ion
SRC = open(os.path.join(PY, "blockblast.py")).read()
assert SRC.rstrip().endswith("lp()")
SRC = SRC.rstrip()[:-4]


def python_screen(ops):
    canvas[:] = [0] * (W * H)
    texts.clear()
    g = {"__name__": "bb"}
    exec(SRC, g)

    def drain():
        while g["J"][0]:
            try:
                next(g["J"][0])
            except StopIteration:
                g["J"][0] = 0
    for op in ops:
        o, a = op[0], op[1:]
        if o == "B":
            g["B"][:] = a
        elif o == "P":
            g["PC"] = [[a[2 * i], a[2 * i + 1]] if a[2 * i] >= 0 else 0 for i in range(3)]
        elif o == "S":
            g["sc"], g["sw"], g["be"], g["cm"] = a
        elif o == "scr":
            g["scr"]()
        elif o == "pk":
            g["pk"](a[0])
        elif o == "sel":
            g["sel"] = a[0]
        elif o == "mv":
            g["gx"], g["gy"] = a
            g["pv"]()
        elif o == "pl":
            g["pl"]()
            drain()
        elif o == "pu":
            g["pu"](a[0])
            drain()
        elif o == "up":
            g["up"]()
            drain()
        elif o == "over":
            g["sw"] = g["sc"]
            g["st"]()
            g["J"][0] = 0
            g["RQ"][:] = []
            g["FR"].clear()
            g["po"] = g["pq"] = 0
            g["DR"] = (6, 66, 164, 88)
            g["DZ"] = .9
            g["DC"].clear()
            for k in range(64):
                g["ce"](k)
            s = "Score " + str(g["sc"])
            draw_string("PLUS DE PLACE", 22, 80, 0, 0)
            draw_string(s, 87 - 5 * len(s), 102, 0, 0)
            draw_string("OK: rejouer", 32, 124, 0, 0)
    return list(canvas), list(texts)


def c_screen(play, ops):
    text = "\n".join(" ".join(str(x) for x in op) for op in ops) + "\nend\n"
    out = subprocess.run([play, "screen"], input=text.encode(), capture_output=True, check=True).stdout
    assert len(out) == W * H * 2, len(out)
    return [out[2 * i] | out[2 * i + 1] << 8 for i in range(W * H)]


def png(px, path):
    from PIL import Image
    im = Image.new("RGB", (W, H))
    im.putdata([((v >> 11) << 3, ((v >> 5) & 63) << 2, (v & 31) << 3) for v in px])
    im.save(path)


# a board in play: colours 1-7, the bottom row all but its last cell, column 0 all but its top
BOARD = [0] * 64
for k in range(64):
    x, y = k % 8, k // 8
    if (x * 7 + y * 3) % 5 < 2 and 0 < x < 7 and y < 6:
        BOARD[k] = 1 + (x + 2 * y) % 7
for x in range(7):
    BOARD[56 + x] = 1 + x % 7
for y in range(1, 7):
    BOARD[8 * y] = 3
BOARD[63] = 0
P3 = ("P", 0, 4, 10, 1, 21, 6)
SCENES = {
    "start": [("B",) + (0,) * 64, ("P", 10, 0, 3, 4, 20, 6), ("S", 0, 0, 0, 0), ("scr",), ("pk", 0)],
    "ghost_line": [("B",) + tuple(BOARD), P3, ("S", 1234, 1234, 98765, 0), ("scr",), ("pk", 0), ("mv", 7, 7)],
    "ghost_bad": [("B",) + tuple(BOARD), P3, ("S", 50, 50, 7, 0), ("scr",), ("pk", 1), ("mv", 1, 1)],
    "place_combo": [("B",) + tuple(BOARD), P3, ("S", 400, 400, 400, 2), ("scr",), ("pk", 0), ("mv", 7, 7), ("pl",)],
    "popup": [("B",) + tuple(BOARD), P3, ("S", 9, 9, 999, 0), ("scr",), ("pu", 81)],
    "popup_gone": [("B",) + tuple(BOARD), P3, ("S", 9, 9, 999, 3), ("scr",), ("pu", 1081), ("up",)],
    "over": [("B",) + tuple(BOARD), ("P", -1, 0, 10, 1, 7, 6), ("S", 31337, 0, 40000, 0), ("scr",), ("over",)],
}


def main():
    play = sys.argv[1]
    out = sys.argv[2] if len(sys.argv) > 2 else None
    if out:
        os.makedirs(out, exist_ok=True)
    bad = 0
    for name, ops in SCENES.items():
        p, tx = python_screen(ops)
        c = c_screen(play, ops)
        skip = set()
        for x, y, w, h in tx:
            skip.update(j * W + i for j in range(y, min(y + h, H)) for i in range(x, min(x + w, W)))
        diff = [i for i in range(W * H) if p[i] != c[i] and i not in skip]
        # the corner where four cells meet is drawn by each: the last one drawn gives it its colour, and the
        # Python goes through its sets in its own order (CPython's here, MicroPython's on the calculator)
        corners = [i for i in diff if (i % W - 7) % 20 == 0 and (i // W - 28) % 20 == 0 and i % W < 170 and i // W < 190]
        diff = [i for i in diff if i not in corners]
        print(f"screen {name:12s} " + (f"{len(diff)} pixels differ, first at {diff[0] % W},{diff[0] // W}" if diff else
              "same" + (f" (but {len(corners)} cell corners, drawn in another order)" if corners else "")))
        bad += bool(diff)
        if out:
            png(p, os.path.join(out, f"{name}_python.png"))
            png(c, os.path.join(out, f"{name}_c.png"))
    # newset, the same random numbers
    import bblogic as L
    st = [0]

    def rnd():
        s = st[0]
        s ^= s << 13 & 0xFFFFFFFF
        s ^= s >> 17
        s ^= s << 5 & 0xFFFFFFFF
        st[0] = s
        return s
    L.randrange = lambda n: rnd() % n
    r = 7
    same = 0
    for n in range(300):
        b = 0
        for k in range(64):
            r = (r * 1103515245 + 12345) & 0xFFFFFFFF
            if (r >> 16) % 64 < n % 45:
                b |= 1 << k
        B = [b >> k & 1 for k in range(64)]
        n_, cells = L.fl(B)
        for k in cells:
            B[k] = 0
        b = sum(v << k for k, v in enumerate(B))
        seed = r | 1
        st[0] = seed
        want = [v for pair in L.newset(B) for v in pair]
        got = [int(v) for v in subprocess.run([play, "newset", str(seed), f"{b:x}"], capture_output=True,
                                              check=True, text=True).stdout.split()]
        same += want == got
        if want != got and bad < 20:
            print("newset differs:", f"{b:016x}", want, got)
    print(f"newset: {same} of 300 sets as the Python's")
    bad += same != 300
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
