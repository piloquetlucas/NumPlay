"""data.bin for a big-endian calculator (the Casio fx-CG50's SuperH): python3 bigendian.py data.bin data.h out.bin

The game reads some numbers of its pictures and fonts in place (src/res.h): a picture's head and colours, a glyph's
offset, the ship's head and colours. tools/shrink.py writes them little-endian; here they are turned around, in the
packed blobs too (unpacked, turned, packed again as shrink.py's zpack does, the offsets moved with them). What the
game reads a byte at a time (data.bin's tables, a packed blob's size, the ship's block offsets, the pixels, the
glyphs' bits, the masks, the mix tables) stays as it is."""
import re
import struct
import sys
import zlib

P_MIX = 4


class Turner:
    def __init__(self, b):
        self.b, self.done = bytearray(b), bytearray(len(b))   # (each number turned once: twice would be a bug)

    def __call__(self, fmt, pos, n=1):
        s = struct.Struct("<" + fmt)
        end = pos + n * s.size
        assert end <= len(self.b) and not any(self.done[pos:end]), (fmt, pos)
        self.done[pos:end] = b"\1" * (end - pos)
        for i in range(n):
            struct.pack_into(">" + fmt, self.b, pos + i * s.size, *s.unpack_from(self.b, pos + i * s.size))


def font(t, at):
    first, count = t.b[at], t.b[at + 1]
    for k in range(count):
        t("H", at + 4 + 8 * k + 6)


def pic_at(t, at):
    n, flags = t.b[at + 8] or 256, t.b[at + 9]
    t("HHhh", at)
    if not flags & P_MIX:
        t("H", at + 12, n)


def unzip(z):
    size = struct.unpack_from("<I", z)[0]
    d = zlib.decompressobj(-15)
    raw = d.decompress(z[4:])
    assert len(raw) == size and d.eof and not any(d.unused_data), "not a packed blob"
    return raw


def zpack(raw):   # (shrink.py's)
    c = zlib.compressobj(9, zlib.DEFLATED, -15, 9)
    return c.compress(raw) + c.flush()


def convert(b, h):
    assert b[:4] == b"AUS2", "not an Among Us data.bin"
    n, npics = struct.unpack_from("<II", b, 4)
    assert npics == h["N_PICS"]
    offs = list(struct.unpack_from(f"<{n + 1}I", b, 16))
    packed = [o >> 31 for o in offs[:n]]
    starts = [o & 0x7FFFFFFF for o in offs]
    dir_at = 16 + 4 * (n + 1)
    picdir = struct.unpack_from(f"<{npics}I", b, dir_at)
    pics_in = {}
    for e in picdir:
        if e != 0xFFFFFFFF:
            pics_in.setdefault(e >> 20, set()).add(e & 0xFFFFF)
    out = []
    for i in range(n):
        blob = b[starts[i]:starts[i + 1]]
        raw = unzip(blob) if packed[i] else blob
        t = Turner(raw)
        for at in sorted(pics_in.get(i, ())):
            pic_at(t, at)
        if i == h["CORE_BLOB"]:
            for at in h["CORE_FONT"]:
                font(t, at)
        if i == h["BLOB_SHIP"]:
            t("H", 0, 4 + h["SHIP_COLORS"])
        raw = bytes(t.b)
        if packed[i]:
            z = struct.pack("<I", len(raw)) + zpack(raw)
            out.append(z + b"\0" * (-len(z) % 4))
        else:
            out.append(raw)
    pos = dir_at + 4 * npics
    body, new = bytearray(), []
    for k, blob in enumerate(out):
        body += b"\0" * (-(pos + len(body)) % 4)
        new.append((pos + len(body)) | (0x80000000 if packed[k] else 0))
        body += blob
    body += b"\0" * (-(pos + len(body)) % 4)
    new.append(pos + len(body))
    return bytes(b[:16] + struct.pack(f"<{n + 1}I", *new) + b[dir_at:pos] + body)


def numbers(path):
    h = {}
    for line in open(path):
        m = re.match(r"#define (\w+) (-?\d+(, -?\d+)*)(\s|$)", line.strip())
        if m:
            v = [int(x) for x in m.group(2).split(",")]
            h[m.group(1)] = v if len(v) > 1 else v[0]
    return h


if __name__ == "__main__":
    with open(sys.argv[1], "rb") as f:
        out = convert(f.read(), numbers(sys.argv[2]))
    with open(sys.argv[3], "wb") as f:
        f.write(out)
