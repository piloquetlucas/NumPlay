"""Reads src/data.c (as tools/apk.py writes it) back: each top-level definition, its C type, name, dimensions
and values (numbers, or the raw text of a struct). For tools/shrink.py."""
import re

DEF = re.compile(r"^(static )?const (\w+)( \*const)? (\w+)((?:\[\d*\])*) = (.*?);\n", re.S | re.M)
NUM = re.compile(r"-?\d+(?:\.\d*)?(?:e[-+]?\d+)?f?|&?\w+")


class Def:
    def __init__(self, static, ctype, ptr, name, dims, body, start, end):
        self.static, self.ctype, self.ptr, self.name, self.body = bool(static), ctype, bool(ptr), name, body
        self.dims = [int(d) if d else None for d in re.findall(r"\[(\d*)\]", dims)]
        self.span = (start, end)

    def values(self):
        """the numbers (or names) in the body, flat, in order"""
        out = []
        for t in NUM.findall(self.body):
            if t.endswith("f") and re.match(r"-?\d", t):
                out.append(float(t[:-1]))
            elif re.match(r"-?\d+$", t):
                out.append(int(t))
            elif re.match(r"-?\d", t):
                out.append(float(t))
            else:
                out.append(t)
        return out


def parse(text):
    defs = {}
    order = []
    for m in DEF.finditer(text):
        d = Def(m.group(1), m.group(2), m.group(3), m.group(4), m.group(5), m.group(6), m.start(), m.end())
        defs[d.name] = d
        order.append(d.name)
    return defs, order
