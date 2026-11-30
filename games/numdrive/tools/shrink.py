#!/usr/bin/env python3
"""Shrink NumDrive's data pack for NumPlay: keep the first levels, drop what only the others use, and store
the records LZMA-compressed in a few solid chunks (src/lzma.c) instead of one DEFLATE stream each.

    python3 tools/shrink.py [--levels N] [--chunk BYTES] [in.bin] [out.bin]     (default: src/pack.bin in place)

NumPlay's NumDrive: python3 tools/shrink.py --levels 37 (the module's flash budget: 120 KB in all).

Reads a pack made by tools/pack.py ("NDMP": records DEFLATE-compressed one by one) or one this tool made
("NDM2"), so it can be run again on its own output with fewer levels.

NDM2 layout (little-endian):
  "NDM2", u16 records, u16 chunks,
  chunks + 1 x u32: chunk offsets in the pack (the last one is the end),
  records x 5 bytes: u8 chunk (0xFF: stored as is, read in place), u16 offset (in the chunk's
                     decoded bytes, or in the pack), u16 size,
  the chunks (each a raw LZMA stream, lc=0 lp=0 pb=0, starting 4-byte aligned) and the records stored as is.

Record 0 (the directory) stays uncompressed, read in place. Records keep
their meaning; they are renumbered (the directory's level and block references, a level's program, a
program's custom blocks) and blocks no kept level needs become 10-byte stubs.
"""
import lzma
import os
import re
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, '..', 'src')

LZMA_FILTERS = [{'id': lzma.FILTER_LZMA1, 'preset': 9 | lzma.PRESET_EXTREME, 'lc': 0, 'lp': 0, 'pb': 0,
                 'dict_size': 1 << 20}]


def lz(data):
    return lzma.compress(bytes(data), format=lzma.FORMAT_RAW, filters=LZMA_FILTERS)


def unlz(data, size):
    d = lzma.LZMADecompressor(format=lzma.FORMAT_RAW, filters=LZMA_FILTERS)
    return d.decompress(data, max_length=size)[:size]


def rd16(b, o):
    return b[o] | b[o + 1] << 8


# ------------------------------------------------------------------ reading
def read_pack(data):
    """-> (records, set of records stored as is)"""
    magic = data[:4]
    n = rd16(data, 4)
    recs, raw = [], set()
    if magic == b'NDMP':
        offs = struct.unpack_from('<%dI' % (n + 1), data, 6)
        lens = struct.unpack_from('<%dI' % n, data, 6 + 4 * (n + 1))
        for i in range(n):
            c = data[offs[i]:offs[i + 1]]
            size = lens[i] & 0x7FFFFFFF
            if lens[i] >> 31:
                recs.append(bytes(c[:size]))
                raw.add(i)
            else:
                recs.append(zlib.decompress(c, -15))
                assert len(recs[-1]) == size
        return recs, raw
    assert magic == b'NDM2', 'not a NumDrive pack'
    nch = rd16(data, 6)
    coff = struct.unpack_from('<%dI' % (nch + 1), data, 8)
    tab = 8 + 4 * (nch + 1)
    sizes = [0] * nch
    ents = []
    for i in range(n):
        e = tab + 5 * i
        ch, off, size = data[e], rd16(data, e + 1), rd16(data, e + 3)
        ents.append((ch, off, size))
        if ch != 0xFF:
            sizes[ch] = max(sizes[ch], off + size)
    dec = [unlz(data[coff[c]:coff[c + 1]], sizes[c]) for c in range(nch)]
    for i, (ch, off, size) in enumerate(ents):
        if ch == 0xFF:
            recs.append(bytes(data[off:off + size]))
            raw.add(i)
        else:
            recs.append(bytes(dec[ch][off:off + size]))
    return recs, raw


# ------------------------------------------------------------------ ops (src/ops.h)
def load_ops():
    text = open(os.path.join(SRC, 'ops.h')).read()
    names = re.findall(r'^  (OP_\w+),', text.split('enum {', 1)[1].split('};', 1)[0], re.M)
    shape = [tuple(map(int, m)) for m in re.findall(r'\{(\d+), (\d+), (\d+), (\d+)\},', text.split('op_shape', 1)[1])]
    return names, shape


OP_NAMES, OP_SHAPE = load_ops()
OP = {n: i for i, n in enumerate(OP_NAMES)}
OP_CUSTOM = OP['OP_CUSTOM']


def op_data_size(op):
    n = OP_NAMES[op] if op < len(OP_NAMES) else ''
    if n == 'OP_NUMBER':
        return 4
    if n in ('OP_VECTOR', 'OP_ROTATION'):
        return 12
    if n.startswith('OP_GET_VAR_') or n.startswith('OP_SET_VAR_'):
        return 2
    if n in ('OP_WIN', 'OP_LOSE', 'OP_BUTTON', 'OP_SET_CAMERA', 'OP_JOYSTICK', 'OP_PLAY_SOUND'):
        return 1
    return 0


def rdvar(b, p):
    v, sh = 0, 0
    while b[p] & 0x80:
        v |= (b[p] & 0x7F) << sh
        sh += 7
        p += 1
    v |= b[p] << sh
    return v, p + 1


def scan_objects(b, p, blocks):
    """world.c's scan_objects: the blocks a grid uses; -> end"""
    n = rd16(b, p)
    p += 2
    total = 0
    for _ in range(n):
        v, p = rdvar(b, p)
        total += v
    for _ in range(total):
        blocks.add(b[p])
        p += 1
    for _ in range(total):
        _, p = rdvar(b, p)
    return p


def prog_layout(b):
    """-> (positions of the custom block references (u16) in the record, blocks used)"""
    blocks = set()
    tables = b[0] & 0x80
    nnodes, nentries = rd16(b, 1), rd16(b, 3)
    q = 5 + 2 * nentries
    nlocals = rd16(b, q)
    q += 2 + nlocals
    ninputs, noutputs = b[q], b[q + 1]
    q += 2 + 2 * noutputs
    nself = b[q]
    q += 1 + 3 * nself
    q = scan_objects(b, q, blocks)
    refs = []
    if tables:
        q += 2 + ((q + 2) & 1)
        offs = [rd16(b, q + 2 * i) for i in range(nnodes)]
        data = q + 4 * nnodes
        for o in offs:
            if b[data + o] == OP_CUSTOM:
                refs.append(data + o + 1)
        return refs, blocks
    n = q
    for _ in range(nnodes):
        op = b[n]
        if op == OP_CUSTOM:
            refs.append(n + 1)
            n += 10 + 2 * b[n + 9]
            n += 3 + 2 * b[n + 2]
            continue
        sh = OP_SHAPE[op]
        n += 1 + 2 * sh[0]
        for _ in range(sh[2]):
            n += 1 + 2 * b[n]
        n += 1 + 2 * b[n]
        n += op_data_size(op)
    assert n == len(b), 'program record not parsed to its end'
    return refs, blocks


# ------------------------------------------------------------------ directory
class Directory:
    def __init__(self, b):
        self.nblocks, self.group, self.block_rec0 = rd16(b, 0), b[2], rd16(b, 3)
        p = 5
        ng = rd16(b, p)
        self.globals = b[p:p + 2 + ng]
        p += 2 + ng
        nl = rd16(b, p)
        p += 2
        self.levels = []
        for _ in range(nl):
            rec, ln = rd16(b, p), b[p + 2]
            self.levels.append((rec, b[p + 3:p + 3 + ln]))
            p += 3 + ln
        self.tail = b[p:]

    def bytes(self, levels, block_rec0):
        out = bytearray(struct.pack('<HBH', self.nblocks, self.group, block_rec0))
        out += self.globals
        out += struct.pack('<H', len(levels))
        for rec, name in levels:
            out += struct.pack('<HB', rec, len(name)) + name
        return bytes(out + self.tail)


def level_prog_pos(b):
    return 1 + b[0] + 7      # name, sizes (3 x u16), background


def level_blocks(b):
    blocks = set()
    scan_objects(b, level_prog_pos(b) + 2 + 6, blocks)
    return blocks


def block_entries(b):
    """a block group record -> its entries' bytes"""
    out, p = [], 0
    while p < len(b):
        ncomp = b[p + 1]
        t = p + 2 + 6 * ncomp
        q = t + 1 + 3 * b[t] + 1
        for _ in range(6):
            q += 1 + 3 * b[q]
        out.append(b[p:q])
        p = q
    return out


STUB = bytes(10)   # flags, no components, no boxes, no full faces, six empty faces


# ------------------------------------------------------------------ building
def shrink(recs, raw, nlevels, chunk):
    d = Directory(recs[0])
    levels = d.levels[:nlevels]
    nb_groups = (d.nblocks + d.group - 1) // d.group
    block_recs = list(range(d.block_rec0, d.block_rec0 + nb_groups))
    # reachable records (programs through custom blocks) and the blocks they use
    order, seen, blocks = [], set(), set()

    def visit(r):
        if r in seen:
            return
        seen.add(r)
        refs, bl = prog_layout(recs[r])
        blocks.update(bl)
        for pos in refs:
            visit(rd16(recs[r], pos))
        order.append(r)

    for rec, _ in levels:
        lb = recs[rec]
        blocks.update(level_blocks(lb))
        visit(rd16(lb, level_prog_pos(lb)))
        order.append(rec)
    # new numbering: the directory, then the others in first-use order
    keep = [0] + order
    new = {r: i for i, r in enumerate(keep)}
    block0 = len(keep)
    for i, br in enumerate(block_recs):
        new[br] = block0 + i
    out = [None] * (block0 + len(block_recs))
    for r in keep[1:]:
        b = bytearray(recs[r])
        if r in [lr for lr, _ in levels]:
            pp = level_prog_pos(b)
            struct.pack_into('<H', b, pp, new[rd16(b, pp)])
        else:
            for pos in prog_layout(recs[r])[0]:
                struct.pack_into('<H', b, pos, new[rd16(b, pos)])
        out[new[r]] = bytes(b)
    for g, br in enumerate(block_recs):
        ents = block_entries(recs[br])
        out[new[br]] = b''.join(e if g * d.group + k in blocks else STUB for k, e in enumerate(ents))
    out[0] = d.bytes([(new[r], name) for r, name in levels], block0)
    inplace = {0}
    return out, inplace


def serialize(recs, inplace, chunk):
    # solid chunks of consecutive records (a record never straddles two chunks)
    chunks, cur = [], []
    for i in range(len(recs)):
        if i in inplace:
            continue
        if cur and sum(len(recs[j]) for j in cur) + len(recs[i]) > chunk:
            chunks.append(cur)
            cur = []
        cur.append(i)
    if cur:
        chunks.append(cur)
    ent = {}
    comp = []
    for c, ids in enumerate(chunks):
        off = 0
        for i in ids:
            ent[i] = (c, off, len(recs[i]))
            off += len(recs[i])
        comp.append(lz(b''.join(recs[i] for i in ids)))
    hdr = 8 + 4 * (len(chunks) + 1) + 5 * len(recs)
    pos = (hdr + 3) & ~3
    body = bytearray()
    coffs = []
    for c in comp:
        coffs.append(pos + len(body))
        body += c + bytes(-len(c) & 3)
    coffs.append(pos + len(body))
    for i in sorted(inplace):
        ent[i] = (0xFF, pos + len(body), len(recs[i]))
        body += recs[i] + bytes(-len(recs[i]) & 3)
    out = bytearray(b'NDM2' + struct.pack('<HH', len(recs), len(chunks)))
    out += struct.pack('<%dI' % len(coffs), *coffs)
    for i in range(len(recs)):
        c, off, size = ent[i]
        assert off < 1 << 16 and size < 1 << 16, 'pack or chunk over 64 KB'
        out += struct.pack('<BHH', c, off, size)
    out += bytes(pos - len(out))
    out += body
    return bytes(out)


def main():
    args = sys.argv[1:]
    nlevels, chunk = 1 << 30, 32768
    files = []
    while args:
        a = args.pop(0)
        if a == '--levels':
            nlevels = int(args.pop(0))
        elif a == '--chunk':
            chunk = int(args.pop(0))
        else:
            files.append(a)
    src = files[0] if files else os.path.join(SRC, 'pack.bin')
    dst = files[1] if len(files) > 1 else src
    data = open(src, 'rb').read()
    recs, raw = read_pack(data)
    out, inplace = shrink(recs, raw, nlevels, chunk)
    packed = serialize(out, inplace, chunk)
    # check: the new pack reads back to the same records
    back, braw = read_pack(packed)
    assert back == out and braw == inplace
    nl = rd16(out[0], 5 + 2 + rd16(out[0], 5))
    print('%d levels, %d records (%d bytes) -> %d bytes (was %d)' % (nl, len(out), sum(map(len, out)), len(packed), len(data)))
    open(dst, 'wb').write(packed)


if __name__ == '__main__':
    main()
