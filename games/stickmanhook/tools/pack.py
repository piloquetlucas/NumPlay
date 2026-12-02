#!/usr/bin/env python3
"""The courses' tables and some of the pictures' (src/levels.c, src/art.c) packed into one stream, unpacked into RAM
when the game starts (game.c's sh_tables_unpack()): what is read every step is then read from RAM, and the flash holds
about half as much.

    python3 -I tools/pack.py      (after tools/data.py and tools/shrink.py, which run it at their end)

Each table is packed field by field: for each element a bit (is the field as in the element before?), then the fields
that are not, a byte at a time from the highest, each byte of the field with its own odds (a range coder, LZMA's, as
draw.c's pictures: 12-bit odds learnt as they go). Nothing changes but where the numbers are kept: the tables unpack to
the very bytes the compiler would have put in flash (tests/play.c checks a sum of each)."""
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from shrink import Encoder  # noqa: E402  (the range coder draw.c reads)

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
BITS, SHIFT = 12, 4
# (file, C type, table, its fields: name and struct format; None: an array of plain numbers)
TABLES = [
    ("levels.c", "sh_part", "sh_parts", [("spawn_x", "f"), ("spawn_y", "f"), ("finish", "f"), ("hook", "H"), ("bumper", "H"),
                                         ("wall", "H"), ("hooks", "B"), ("bumpers", "B"), ("walls", "B"), ("background", "B")]),
    ("levels.c", "sh_vec", "sh_hooks", [("x", "f"), ("y", "f")]),
    ("levels.c", "sh_bumper", "sh_bumpers", [("x", "f"), ("y", "f"), ("kind", "B")]),
    ("levels.c", "sh_bumper_kind", "sh_bumper_kinds", [("angle", "f"), ("c", "f"), ("s", "f"), ("bounce", "f"), ("force", "f"),
                                                       ("aim", "f"), ("aimed", "B")]),
    ("levels.c", "sh_wall", "sh_walls", [("x", "f"), ("y", "f"), ("turn", "B"), ("shape", "B")]),
    ("levels.c", "sh_edge", "sh_edges", [("x", "f"), ("y", "f"), ("dx", "f"), ("dy", "f"), ("nx", "f"), ("ny", "f"), ("inv", "f")]),
    ("art.c", "sh_sprite", "sh_sprites", [("offset", "H"), ("palette", "H"), ("w", "B"), ("h", "B"), ("x", "b"), ("y", "b")]),
    ("art.c", "uint16_t", "sh_gradients", None),
    ("art.c", "uint8_t", "sh_glyphs_small", None),
    ("art.c", "uint8_t", "sh_glyphs_big", None),
]
NUM = re.compile(r"-?(?:\d+\.?\d*|\.\d+)(?:e[-+]?\d+)?f?")


def bits_of(fmt, text):
    v = float(text.rstrip("f")) if fmt == "f" else int(text)
    return struct.pack("<" + fmt, v)


def adapt(p, b):
    return p - (p >> SHIFT) if b else p + (((1 << BITS) - p) >> SHIFT)


def encode(e, columns):
    """columns: each field's values as bytes (little end first), every element's"""
    for col in columns:
        flag = 1 << (BITS - 1)
        prev = bytes(len(col[0]))
        rest = []
        for v in col:
            same = v == prev
            e.bit(flag, same)
            flag = adapt(flag, same)
            if not same:
                rest.append(v)
            prev = v
        for k in range(len(col[0]) - 1, -1, -1):
            prob = [1 << (BITS - 1)] * 256
            for v in rest:
                node = 1
                for i in range(7, -1, -1):
                    b = v[k] >> i & 1
                    e.bit(prob[node], b)
                    prob[node] = adapt(prob[node], b)
                    node = node * 2 + b


def main():
    src = {f: open(os.path.join(ROOT, "src", f)).read() for f in ("levels.c", "art.c")}
    if "sh_packed" in src["levels.c"]:
        sys.exit("src/levels.c is already packed by tools/pack.py (run tools/data.py first)")
    e = Encoder()
    rows = []
    for f, ctype, name, fields in TABLES:
        m = re.search(r"^const " + ctype + r" " + name + r"((?:\[\d+\])+) = \{(.*?)\};\n", src[f], re.S | re.M)
        assert m, name
        dims = [int(d) for d in re.findall(r"\d+", m.group(1))]
        nums = NUM.findall(m.group(2))
        if fields is None:
            fmt = {"uint8_t": "B", "uint16_t": "H"}[ctype]
            columns = [[bits_of(fmt, t) for t in nums]]
            n = len(nums)
            desc = [(None, struct.calcsize(fmt))]
        else:
            k = len(fields)
            assert len(nums) % k == 0, name
            n = len(nums) // k
            columns = [[bits_of(fmt, nums[i * k + j]) for i in range(n)] for j, (_, fmt) in enumerate(fields)]
            desc = [(fname, struct.calcsize(fmt)) for fname, fmt in fields]
        total = 1
        for d in dims:
            total *= d
        assert total == (n if fields is not None else len(nums)), (name, dims, n)
        encode(e, columns)
        # the table in RAM, to be filled
        decl = f"{ctype} {name}{m.group(1)};   /* (unpacked from sh_packed: sh_tables_unpack()) */\n"
        src[f] = src[f][:m.start()] + decl + src[f][m.end():]
        rows.append((ctype, name, n, desc, fields is None, f, m.group(1)))
    blob = e.flush()
    out = ["", "/* the tables above, packed (tools/pack.py: do not edit) */",
           f"const uint8_t sh_packed[{len(blob)}] = {{"]
    for i in range(0, len(blob), 40):
        out.append(",".join(str(b) for b in blob[i:i + 40]) + ",")
    out.append("};")
    fields_c = []
    tables_c = []
    for ctype, name, n, desc, plain, f, dims in rows:
        if f != "levels.c":
            out.insert(1, f"extern {ctype} {name}{dims};")
        first = len(fields_c)
        for fname, width in desc:
            fields_c.append(f"{{0, {width}}}" if plain else f"{{offsetof({ctype}, {fname}), {width}}}")
        tables_c.append(f"{{(uint8_t *){name}, {n}, sizeof({ctype}), {first}, {len(desc)}}}")
    out.append(f"const sh_packed_field sh_packed_fields[{len(fields_c)}] = {{" + ", ".join(fields_c) + "};")
    out.append(f"const sh_packed_table sh_packed_tables[{len(tables_c)}] = {{\n  " + ",\n  ".join(tables_c) + "};")
    out.append(f"const uint8_t sh_packed_ntables = {len(tables_c)};")
    lev = src["levels.c"].replace('#include "game.h"\n', '#include <stddef.h>\n#include "art.h"\n#include "game.h"\n', 1)
    lev = lev.replace("(tools/data.py: do not edit)", "(tools/data.py, then tools/pack.py: do not edit)")
    open(os.path.join(ROOT, "src", "levels.c"), "w").write(lev + "\n".join(out) + "\n")
    art = src["art.c"].replace("then tools/shrink.py: do not edit)", "then tools/shrink.py and tools/pack.py: do not edit)")
    open(os.path.join(ROOT, "src", "art.c"), "w").write(art)
    hpath = os.path.join(ROOT, "src", "art.h")
    hdr = open(hpath).read()
    hdr = hdr.replace("extern const sh_sprite sh_sprites[];", "extern sh_sprite sh_sprites[];   /* (in RAM: tools/pack.py) */")
    hdr = hdr.replace("extern const uint16_t sh_gradients[2][240];", "extern uint16_t sh_gradients[2][240];")
    open(hpath, "w").write(hdr)
    raw = sum(r[2] * sum(w for _, w in r[3]) for r in rows)
    print(f"levels.c: {len(rows)} tables packed, {raw} bytes of numbers in {len(blob)}")


if __name__ == "__main__":
    main()
