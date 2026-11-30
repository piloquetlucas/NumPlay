#!/usr/bin/env python3
"""PolyTrack's data made small for the calculator: python3 tools/shrink.py FULL [TRACK...]

FULL: a folder with the data tools/pack.py writes (data.bin, data.c, data.h: every official track, each part with two
details of its picture). Writes src/data.bin, src/data.c and src/data.h with only the tracks named (by default
Summer 1, Winter 1 and Desert 3) and the parts they use, packed into bit fields:

  * each part's vertices (exactly as before: 1/256 m) at the bits its extent needs;
  * its physics triangles exactly as before and in the same order (so the car drives the same, to the same hashes):
    three vertex numbers each; their 5 m grid is worked out again on the calculator from the vertices;
  * its picture: the simplified detail only (pack.py's second), 20 m pieces of it with their vertex numbers and
    triangles (three numbers and a material; the normals are worked out on the calculator);
  * each track's parts at the bits they need (the part, its turn, colour and hidden faces from small lists, its
    place from its 40 m cell's corner).

Everything in data.bin is read a bit field at a time from bytes, so it is the same on every computer. Also writes
tests/routes.h: the runs of tests/routes_all.h (every official track's) of the tracks kept."""
import math
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, '..', 'src')
DEFAULT = ['Summer 1', 'Winter 1', 'Desert 3']
KCOL, KREN = 3, 2               # the vertex numbers' codes (Bits.vertex)
BLK = 32                         # physics triangles in a block


def bits_for(n):
    """bits for the numbers 0..n-1"""
    return max(1, (n - 1).bit_length()) if n > 1 else 0


class Bits:
    def __init__(self):
        self.v, self.n = 0, 0

    def put(self, x, w):
        assert 0 <= x < (1 << w) or (w == 0 and x == 0), (x, w)
        self.v |= x << self.n
        self.n += w

    def eg(self, z, k):
        """z >= 0: n zeros, a one, the n low bits of m = (z >> k) + 1 (n = its bits - 1), the k low bits of z"""
        m = (z >> k) + 1
        n = m.bit_length() - 1
        self.put(1 << n, n + 1)
        self.put(m & ((1 << n) - 1), n)
        self.put(z & ((1 << k) - 1), k)

    def vertex(self, o, nxt, k):
        """a vertex number: 1 for the next new one, else 0 and how far back from the last new one"""
        if o == nxt:
            self.put(1, 1)
            return nxt + 1
        assert o < nxt
        self.put(0, 1)
        self.eg(nxt - 1 - o, k)
        return nxt

    def bytes(self):
        return self.v.to_bytes((self.n + 7) // 8, 'little')


# ------------------------------------------------------------------ the full data, as pack.py wrote it
def ints(s):
    return [float(x) if ('.' in x or 'e' in x) else int(x) for x in re.findall(r'-?\d+(?:\.\d*)?(?:e-?\d+)?', s)]


def table(c, name):
    i = c.find(name)
    assert i >= 0, name
    body = c[c.find('{', i) + 1:]
    depth, k = 1, 0
    while depth:
        ch = body[k]
        depth += ch == '{'
        depth -= ch == '}'
        k += 1
    return body[:k - 1]


def array_text(c, decl):
    """the whole definition 'decl[...] = {...};' as it is in data.c"""
    i = c.find(decl)
    assert i >= 0, decl
    j = c.find('};', i)
    return c[i:j + 2]


def load_full(d):
    blob = open(os.path.join(d, 'data.bin'), 'rb').read()
    h = open(os.path.join(d, 'data.h')).read()
    c = open(os.path.join(d, 'data.c')).read()
    off = {}
    for m in re.finditer(r'#define (\w+) \(\(const (\w+) \*\)\(pt_blob \+ (\d+)\)\)\s+/\* (\d+) \*/', h):
        off[m.group(1)] = (m.group(2), int(m.group(3)), int(m.group(4)))
    fmt = {'int16_t': 'h', 'uint16_t': 'H', 'uint8_t': 'B', 'uint32_t': 'I'}

    def arr(n):
        t, o, cnt = off[n]
        return list(struct.unpack_from('<%d%s' % (cnt, fmt[t]), blob, o))
    F = dict(pool=arr('pt_pool'), cvidx=arr('pt_cvidx'), rtri=arr('pt_rtri'), ctri=arr('pt_ctri'),
             masks=arr('pt_masks'), tcells=arr('pt_tcells'), thumbs=arr('pt_thumbs'))
    t, o, cnt = off['pt_insts']
    F['insts'] = [struct.unpack_from('<hhBBBBBB', blob, o + 10 * i) for i in range(cnt)]
    t, o, cnt = off['pt_specs']
    F['specs'] = [struct.unpack_from('<HH', blob, o + 4 * i) for i in range(cnt)]
    F['chunks'] = [ints(line) for line in table(c, 'pt_chunks[').strip().split('\n')]
    F['parts'], F['pnames'] = [], []
    for line in table(c, 'pt_parts[PT_NPARTS]').strip().split('\n'):
        F['pnames'].append(line.split('/*')[1].split('*/')[0].strip())
        F['parts'].append(ints(line.split('/*')[0]))
    F['tracks'] = []
    for line in table(c, 'pt_tracks[PT_NTRACKS]').strip().split('\n'):
        F['tracks'].append((line.split('"')[1], ints(line.split('"')[2])))
    F['part_id'] = ints(table(c, 'pt_part_id['))
    F['c'], F['h'] = c, h
    return F


# ------------------------------------------------------------------ packing
def main():
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    F = load_full(sys.argv[1])
    want = sys.argv[2:] or DEFAULT
    names = [n for n, _ in F['tracks']]
    keep = sorted(names.index(w) for w in want)
    parts, chunks, pool, ctri, cvidx, rtri = F['parts'], F['chunks'], F['pool'], F['ctri'], F['cvidx'], F['rtri']
    insts = F['insts']
    # pt_part: vbase nv chunk nchunk col ncol grid gx gz lo3 hi3 simple det custom dc3 ds3 start3
    # pt_track: env sun inst ninst mask cell gx0 gz0 gw gh reach spec ncp nfin norders start bx0 bx1 bz0 bz1 thumb tw th
    used = sorted({insts[T[1][2] + i][2] for T in [F['tracks'][k] for k in keep] for i in range(T[1][3])})
    pidx = {p: i for i, p in enumerate(used)}

    blob = bytearray()

    def put(b):
        off = len(blob)
        blob.extend(b)
        return off

    prec, crec, extras, maxcol, pt_vpal = [], [], [], 0, []
    for old in used:
        P = parts[old]
        vbase, nv, ch0, nch, col, ncol = P[0:6]
        gx, gz = P[7], P[8]
        lo, hi = P[9:12], P[12:15]
        simple, det, custom = P[15], P[16], P[17]
        dc, ds, start = P[18:21], P[21:24], P[24:27]
        V = [tuple(pool[(vbase + k) * 3:(vbase + k) * 3 + 3]) for k in range(nv)]
        tris = [ctri[(col + i) * 3:(col + i) * 3 + 3] for i in range(ncol)]
        # the picture: the simplified detail of each piece (pieces with none are the full detail's overflow)
        pieces = []
        for k in range(nch):
            c = chunks[ch0 + k]
            vf, cnv, _, nt, tf = c[5:10]
            if nt:
                pieces.append(([cvidx[vf + i] for i in range(cnv)], [rtri[(tf + i) * 7:(tf + i) * 7 + 4] for i in range(nt)]))
        # the vertices kept: the physics' first, in the order they come, then the picture's
        order = {}
        for t in tris:
            for v in t:
                order.setdefault(v, len(order))
        for vl, _ in pieces:
            for v in vl:
                order.setdefault(v, len(order))
        verts = [None] * len(order)
        for v, i in order.items():
            verts[i] = V[v]
        n = len(verts)
        # each coordinate: from the smallest at the bits its range needs, or a number in a list of the values it takes
        org, vbits, vpal = [], [], []
        for a in range(3):
            vals = sorted({v[a] for v in verts}) or [0]
            direct = n * bits_for(vals[-1] - vals[0] + 1)
            listed = n * bits_for(len(vals)) + 16 * len(vals)
            if listed < direct:
                org.append(0), vbits.append(bits_for(len(vals))), vpal.append(len(pt_vpal))
                pt_vpal.extend(vals)
            else:
                org.append(vals[0]), vbits.append(bits_for(vals[-1] - vals[0] + 1)), vpal.append(0xFFFF)
        ib = bits_for(n)
        b = Bits()
        for v in verts:
            for a in range(3):
                b.put(v[a] - org[a] if vpal[a] == 0xFFFF else pt_vpal[vpal[a]:].index(v[a]), vbits[a])
        poff = put(b.bytes())
        # the physics triangles: each vertex number new (the next one not seen yet) or one seen before
        # in blocks of BLK, each with where it starts in the bits, the next new vertex there and the cells its
        # triangles meet (the part's 5 m grid: gather_inst skips the others)
        b = Bits()
        nxt, heads = 0, []

        def cell(v, lo_, n_, d):
            c = (5 * (v - lo_) + d) // 6400
            return min(n_ - 1, max(0, c))
        for i, t in enumerate(tris):
            if i % BLK == 0:
                heads.append([b.n, nxt, 99, -1, 99, -1])
            hd = heads[-1]
            for v in t:
                x, z = V[v][0], V[v][2]
                hd[2:6] = [min(hd[2], cell(x, lo[0], gx, -64)), max(hd[3], cell(x, lo[0], gx, 64)),
                           min(hd[4], cell(z, lo[2], gz, -64)), max(hd[5], cell(z, lo[2], gz, 64))]
                nxt = b.vertex(order[v], nxt, KCOL)
        h = Bits()
        for off_, nx, x0, x1, z0, z1 in heads:
            h.put(off_, 16), h.put(nx, 12), h.put(x0, 5), h.put(x1, 5), h.put(z0, 5), h.put(z1, 5)
        assert b.n < 65536 and nxt < 4096
        coff = put(h.bytes() + b.bytes())
        maxcol = max(maxcol, ncol)
        first = len(crec)
        for vl, tl in pieces:
            # (the piece's vertices in the order its triangles first use them)
            loc = {}
            for t in tl:
                for v in t[:3]:
                    loc.setdefault(v, len(loc))
            vl = [vl[v] for v, _ in sorted(loc.items(), key=lambda x: x[1])]
            b = Bits()
            for v in vl:
                b.put(order[v], ib)
            nxt, mat = 0, -1
            for t in tl:
                for v in t[:3]:
                    nxt = b.vertex(loc[v], nxt, KREN)
                if t[3] == mat:
                    b.put(1, 1)
                else:
                    b.put(0, 1), b.put(t[3], 5)
                mat = t[3]
            pts = [V[v] for v in vl]
            box = [min(p[a] for p in pts) for a in range(3)] + [max(p[a] for p in pts) for a in range(3)]
            crec.append((put(b.bytes()), len(tl), len(vl), box))
        ex = 255
        if det or any(start):
            ex = len(extras)
            extras.append((dc, ds, start))
        prec.append(dict(pool=poff, col=coff, nv=n, ncol=ncol, org=org, vpal=vpal, lo=lo, hi=hi, bx=vbits[0],
                         by=vbits[1], bz=vbits[2], ib=ib,
                         chunk=first, nchunk=len(crec) - first, gx=gx, gz=gz, simple=simple, det=det, custom=custom,
                         extra=ex, name=F['pnames'][old], id=F['part_id'][old]))
        assert n < 65536 and len(pieces) < 256 and gx <= 32 and gz <= 32 and gx * gz < 255 and ib <= 16 and max(vbits) <= 16

    # ---------------------------------------------------------------- tracks
    trec, tcells, tmasks, tspecs, tpal = [], [], [], [], []
    for k in keep:
        name, T = F['tracks'][k]
        env, sun, i0, ni, m0, c0, gx0, gz0, gw, gh, reach, s0, ncp, nfin, nord, start, bx0, bx1, bz0, bz1, th0, tw, th = T
        cells = F['tcells'][c0:c0 + gw * gh + 1]
        recs = []
        for c in range(gw * gh):
            cx, cz = gx0 + c % gw, gz0 + c // gw
            for i in range(cells[c], cells[c + 1]):
                x, z, part, ori, color, y, mask, _ = insts[i0 + i]
                recs.append((x - cx * 8, z - cz * 8, y, pidx[part], ori, color, mask))
        assert len(recs) == ni
        pal_p = sorted({r[3] for r in recs})
        pal_o = sorted({r[4] for r in recs})
        pal_c = sorted({r[5] for r in recs})
        dx0, dz0 = min(r[0] for r in recs), min(r[1] for r in recs)
        w = [bits_for(max(r[0] for r in recs) - dx0 + 1), bits_for(max(r[1] for r in recs) - dz0 + 1),
             bits_for(max(r[2] for r in recs) + 1), bits_for(len(pal_p)), bits_for(len(pal_o)), bits_for(len(pal_c)),
             bits_for(max(r[6] for r in recs) + 1)]
        assert sum(w) <= 32
        b = Bits()
        for r in recs:
            vals = (r[0] - dx0, r[1] - dz0, r[2], pal_p.index(r[3]), pal_o.index(r[4]), pal_c.index(r[5]), r[6])
            for v, n in zip(vals, w):
                b.put(v, n)
        ioff = put(b.bytes())
        nmask = max(r[6] for r in recs) + 1
        moff = len(tmasks)
        tmasks.extend(F['masks'][m0:m0 + nmask])
        coff = len(tcells)
        tcells.extend(cells)
        soff = len(tspecs)
        tspecs.extend(F['specs'][s0:s0 + ncp + nfin])
        poff = len(tpal)
        tpal.extend(pal_p + pal_o + pal_c)
        thumb = put(bytes(F['thumbs'][th0:th0 + (tw * th + 1) // 2]))
        trec.append(dict(name=name, id=k, env=env, sun=sun, inst=ioff, ninst=ni, mask=moff, cell=coff, gx0=gx0, gz0=gz0,
                         gw=gw, gh=gh, reach=reach, spec=soff, ncp=ncp, nfin=nfin, norders=nord, start=start, bx0=bx0,
                         bx1=bx1, bz0=bz0, bz1=bz1, thumb=thumb, tw=tw, th=th, pal=poff, npp=len(pal_p),
                         npo=len(pal_o), dx0=dx0, dz0=dz0, w=w))
        print('%-9s %4d parts placed, %2d bits each: %5d bytes' % (name, ni, sum(w), (ni * sum(w) + 7) // 8),
              file=sys.stderr)
    blob.extend(b'\0' * 5)            # (a bit field is read 4 or 5 bytes at a time)
    assert len(tpal) < 65536 and len(tcells) < 65536

    # ---------------------------------------------------------------- write
    H = ['/* PolyTrack\'s data, made by tools/shrink.py from what tools/pack.py makes of Kodub\'s web build of',
         ' * PolyTrack 0.6.3: %d of the official tracks, the parts they use (their physics exactly as the game\'s,' % len(keep),
         ' * their picture simplified), the car, the materials. Do not edit. */',
         '#ifndef PT_DATA_H', '#define PT_DATA_H', '#include <stdint.h>', '',
         '#define PT_FIX 256   /* vertex units a metre */',
         '/* a 20 m piece of a part\'s picture: at pt_blob + off, nv vertex numbers (ib bits, the part\'s), then ntri',
         '   triangles: three numbers into those (world.h: pt_vnum), then 1 for the material before or 0 and the',
         '   material (5 bits) */',
         'typedef struct { uint32_t off; uint16_t ntri; uint8_t nv, pad; int16_t box[6]; } pt_chunk;',
         'typedef struct {',
         '  uint32_t pool;               /* its nv vertices at pt_blob + pool: x, y, z of bx, by, bz bits, from org, */',
         '  uint32_t col;                /* or numbers in pt_vpal + vpal (vpal not 0xFFFF); its ncol physics */',
         '  uint16_t nv, ncol;           /* triangles at pt_blob + col, after their blocks (PT_BLK): 3 vertex',
         '                               numbers each (world.h: pt_vnum) */',
         '  int16_t org[3];',
         '  uint16_t vpal[3];',
         '  int16_t lo[3], hi[3];        /* its box; its physics\' 5 m grid (gx by gz) starts at lo */',
         '  uint8_t bx, by, bz, ib;',
         '  uint16_t chunk;',
         '  uint8_t nchunk, gx, gz;',
         '  uint8_t simple;              /* one mesh for all: faces can be hidden per instance (pt_masks) */',
         '  uint8_t det;                 /* 1 checkpoint, 2 finish */',
         '  uint8_t custom;              /* takes the custom block colours */',
         '  uint8_t extra;               /* its detector and start in pt_extras, or 255 */',
         '} pt_part;',
         'typedef struct {',
         '  float dc[3], ds[3];          /* its detector box */',
         '  float start[3];              /* a start: where the car goes */',
         '} pt_extra;',
         'typedef struct { int16_t x, z; uint8_t part, orient, color, y, mask, pad; } pt_inst;',
         'extern const uint8_t pt_blob[];   /* data.bin (data.S) */',
         'typedef struct { uint16_t inst, order; } pt_spec;',
         'typedef struct {',
         '  const char *name;',
         '  uint8_t id;                  /* the track\'s number among the 17 official ones (the saves\' slots) */',
         '  uint8_t env, sun;',
         '  uint32_t inst;               /* ninst parts placed at pt_blob + inst, cell by cell (pt_tcells): */',
         '  uint16_t ninst, mask, cell, pal;   /* x, z (from the cell\'s corner, + dx0, dz0), y, the part, turn and */',
         '  uint8_t w[7];                /* colour (pt_tpal + pal: npp parts, npo turns, the colours), the hidden */',
         '  uint8_t npp, npo;            /* faces (pt_masks + mask): w[] bits each */',
         '  int8_t dx0, dz0;',
         '  int16_t gx0, gz0; uint8_t gw, gh, reach;',
         '  uint16_t spec; uint8_t ncp, nfin, norders;',
         '  uint16_t start;',
         '  int16_t bx0, bx1, bz0, bz1;',
         '  uint32_t thumb; uint8_t tw, th;',
         '} pt_track;', '',
         '#define PT_NPARTS %d' % len(prec),
         '#define PT_NTRACKS %d' % len(trec),
         '#define PT_NOFFICIAL 17       /* the official tracks (the saves keep a place for each) */',
         '#define PT_MAX_NCOL %d        /* physics triangles in a part, at most */' % maxcol,
         '#define PT_MAX_NV %d          /* vertices in a part, at most */' % max(p['nv'] for p in prec),
         '#define PT_KCOL %d             /* the vertex numbers\' codes (world.h: pt_vnum) */' % KCOL,
         '#define PT_KREN %d' % KREN,
         '#define PT_BLK %d             /* physics triangles in a block: its 48 bits at pt_part.col: where it starts' % BLK,
         '                              (16), the next new vertex there (12), its cells x0, x1, z0, z1 (5 each) */',
         '#define PT_BLOB_SIZE %d       /* data.bin: its bit fields, then 5 bytes (each is read 4 or 5 bytes at a time) */' % len(blob)]
    hdr = F['h']
    for line in hdr.split('\n'):
        if re.match(r'#define PT_(NMAT|M_|CM_|BODY|WHEEL|EXTRA|HULL|MOUNTAIN)', line):
            H.append(line)
    C = ['/* Made by tools/shrink.py from what tools/pack.py makes of Kodub\'s web build of PolyTrack 0.6.3. Do not edit. */',
         '#include "data.h"', '']
    C.append('const pt_chunk pt_chunks[%d] = {' % len(crec))
    for off, nt, nv, box in crec:
        C.append('  {%d, %d, %d, 0, {%s}},' % (off, nt, nv, ','.join(str(x) for x in box)))
    C.append('};')
    H.append('extern const pt_chunk pt_chunks[%d];' % len(crec))
    C.append('const pt_part pt_parts[PT_NPARTS] = {')
    for p in prec:
        C.append('  {%d, %d, %d, %d, {%s}, {%s}, {%s}, {%s}, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d}, /* %s */' % (
            p['pool'], p['col'], p['nv'], p['ncol'], ', '.join(map(str, p['org'])), ', '.join(map(str, p['vpal'])),
            ', '.join(map(str, p['lo'])),
            ', '.join(map(str, p['hi'])), p['bx'], p['by'], p['bz'], p['ib'], p['chunk'], p['nchunk'], p['gx'], p['gz'],
            p['simple'], p['det'], p['custom'], p['extra'], p['name']))
    C.append('};')
    H.append('extern const pt_part pt_parts[PT_NPARTS];')

    def fl(v):
        s = repr(float(v))
        return s + 'f' if ('.' in s or 'e' in s) else s + '.0f'
    C.append('const pt_extra pt_extras[%d] = {' % len(extras))
    for dc, ds, st in extras:
        C.append('  {{%s}, {%s}, {%s}},' % (', '.join(fl(v) for v in dc), ', '.join(fl(v) for v in ds),
                                            ', '.join(fl(v) for v in st)))
    C.append('};')
    H.append('extern const pt_extra pt_extras[%d];' % len(extras))

    def arr(ctype, name, vals, per=16):
        C.append('const %s %s[%d] = {' % (ctype, name, len(vals)))
        for i in range(0, len(vals), per):
            C.append('  ' + ', '.join(str(v) for v in vals[i:i + per]) + ',')
        C.append('};')
        H.append('extern const %s %s[%d];' % (ctype, name, len(vals)))
    arr('uint8_t', 'pt_part_id', [p['id'] for p in prec])
    arr('int16_t', 'pt_vpal', pt_vpal or [0])
    arr('uint32_t', 'pt_masks', ['0x%08Xu' % m for m in tmasks], 8)
    arr('uint16_t', 'pt_tcells', tcells)
    arr('uint8_t', 'pt_tpal', tpal)
    C.append('const pt_spec pt_specs[%d] = {' % len(tspecs))
    for s in tspecs:
        C.append('  {%d, %d},' % s)
    C.append('};')
    H.append('extern const pt_spec pt_specs[%d];' % len(tspecs))
    C.append('const pt_track pt_tracks[PT_NTRACKS] = {')
    for t in trec:
        C.append('  {"%s", %d, %d, %d, %d, %d, %d, %d, %d, {%s}, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, '
                 '%d, %d, %d, %d, %d, %d, %d},' % (
                     t['name'], t['id'], t['env'], t['sun'], t['inst'], t['ninst'], t['mask'], t['cell'], t['pal'],
                     ', '.join(map(str, t['w'])), t['npp'], t['npo'], t['dx0'], t['dz0'], t['gx0'], t['gz0'], t['gw'],
                     t['gh'], t['reach'], t['spec'], t['ncp'], t['nfin'], t['norders'], t['start'], t['bx0'], t['bx1'],
                     t['bz0'], t['bz1'], t['thumb'], t['tw'], t['th']))
    C.append('};')
    H.append('extern const pt_track pt_tracks[PT_NTRACKS];')
    # the rest as pack.py wrote it: the turns, the materials, the car, the mountains
    c = F['c']
    for decl in ('const int8_t pt_orient[', 'const uint16_t pt_envmat[', 'const uint16_t pt_custom[',
                 'const uint16_t pt_carmat[', 'const int16_t pt_body_v[', 'const uint8_t pt_body_t[',
                 'const int16_t pt_wheel_v[', 'const uint8_t pt_wheel_t[', 'const int16_t pt_extra_v[',
                 'const uint8_t pt_extra_t[', 'const float pt_hull[', 'const float pt_mountain['):
        C.append(array_text(c, decl))
    for line in hdr.split('\n'):
        if re.match(r'extern const (int8_t pt_orient|uint16_t pt_(envmat|custom|carmat)|int16_t pt_\w+_v|'
                    r'uint8_t pt_\w+_t|float pt_(hull|mountain))', line):
            H.append(line)
    H.append('#endif')
    write_routes(open(os.path.join(HERE, '..', 'tests', 'routes_all.h')).read(), keep)
    open(os.path.join(SRC, 'data.bin'), 'wb').write(bytes(blob))
    open(os.path.join(SRC, 'data.c'), 'w').write('\n'.join(C) + '\n')
    open(os.path.join(SRC, 'data.h'), 'w').write('\n'.join(H) + '\n')
    print('%d tracks, %d parts, %d pieces: data.bin %d bytes' % (len(trec), len(prec), len(crec), len(blob)),
          file=sys.stderr)


def write_routes(src, keep):
    """tests/routes.h with the runs of the tracks kept (FULL/routes.h: the official tracks' runs)"""
    head = src[src.index('/* A run'):src.index('static const char *const pt_routes[17]')]
    body = table(src, 'pt_routes[17]')
    runs = [r.rstrip(',\n') for r in re.split(r'(?=  /\* )', body) if r.strip()]
    assert len(runs) == 17, len(runs)
    ms = ints(table(src, 'pt_route_ms[17]'))
    hs = re.findall(r'0x[0-9a-f]+', table(src, 'pt_route_hash[17]'))
    out = head.replace('each official track', 'each track kept') + 'static const char *const pt_routes[%d] = {\n' % len(keep)
    out += ''.join(runs[k].rstrip().rstrip(',') + ',\n' for k in keep) + '};\n'
    out += 'static const uint32_t pt_route_ms[%d] = {%s};\n' % (len(keep), ', '.join(str(ms[k]) for k in keep))
    out += 'static const uint32_t pt_route_hash[%d] = {%s};\n#endif\n' % (len(keep), ', '.join(hs[k] for k in keep))
    open(os.path.join(HERE, '..', 'tests', 'routes.h'), 'w').write(out)


if __name__ == '__main__':
    main()
