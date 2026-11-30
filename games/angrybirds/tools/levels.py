"""A level's numbers to its stream and back (tools/rc.py codes them; src/lvl.c reads them the same way).

    counts: objects, birds (the last ones), joints
    the views: the slingshot's left, top, width, height, then the castle's less the slingshot's (centimetres)
    each object: its type (its place in a move-to-front list), x and y less the last object's (in units of Q mm),
                 then (not for a bird) its angle: the nearest quarter turn and hundredths of a degree from it
    each joint: kind, flags, its two objects, its anchors (mm), which of the other four numbers it has (then their
                float bits), its timer (ms)
"""
import os
import struct
from rc import (Encoder, Decoder, K_COUNT, K_CAM, K_TYPE0, K_TYPE1, K_DX0, K_DX1, K_DY0, K_DY1, K_DA, K_JOINT, K_JXY,
                K_JIDX)

Q = int(os.environ.get("LEVEL_Q", "2"))   # mm a unit of x and y (1 mm: as tools/pack.py has them)


def f32bits(x):
    return struct.unpack("<I", struct.pack("<f", x))[0]


def bitsf32(v):
    return struct.unpack("<f", struct.pack("<I", v))[0]


def centi(a_milli):
    """an angle (thousandths of a degree) to (quarter, hundredths of a degree from it)"""
    c = int(round(a_milli / 10)) % 36000
    q = ((c + 4500) // 9000) % 4
    off = c - q * 9000
    if off > 4500:
        off -= 36000
    return q, off


def encode(level, order):
    """level: objs [(type, x mm, y mm, angle millideg)], birds, joints [(kind, flags, a, b, 8 floats, timer)],
    cam (8 floats, m). order: the types' move-to-front list to start with."""
    e = Encoder()
    objs, joints = level["objs"], level["joints"]
    n, nb = len(objs), level["birds"]
    e.u(K_COUNT, n)
    e.u(K_COUNT, nb)
    e.u(K_COUNT, len(joints))
    cam = [int(round(c * 100)) for c in level["cam"]]
    box = [cam[0], cam[1], cam[2] - cam[0], cam[3] - cam[1], cam[4], cam[5], cam[6] - cam[4], cam[7] - cam[5]]
    for k in range(4):
        e.s(K_CAM, box[k])
    for k in range(4):
        e.s(K_CAM, box[4 + k] - box[k])
    mtf = list(order)
    px = py = 0
    last_rank, last_q = 1, 0
    for i, (t, x, y, a) in enumerate(objs):
        r = mtf.index(t)
        e.u(K_TYPE0 if last_rank == 0 else K_TYPE1, r)
        mtf.insert(0, mtf.pop(r))
        X, Y = int(round(x / Q)), int(round(y / Q))
        e.s(K_DX0 if r == 0 else K_DX1, X - px)
        e.s(K_DY0 if r == 0 else K_DY1, Y - py)
        px, py = X, Y
        if i < n - nb:
            q, off = centi(a)
            e.quarter(last_q, q)
            e.s(K_DA, off)
            last_q = q
        last_rank = r
    for kind, flags, ia, ib, fl, timer in joints:
        e.u(K_JOINT, kind)
        e.u(K_JOINT, flags)
        e.u(K_JIDX, ia)
        e.u(K_JIDX, ib)
        for k in range(4):
            e.s(K_JXY, int(round(fl[k] * 1000)))
        mask = sum(1 << k for k in range(4) if fl[4 + k] != 0)
        e.u(K_JOINT, mask)
        for k in range(4):
            if mask >> k & 1:
                e.direct(f32bits(fl[4 + k]), 32)
        e.u(K_JOINT, timer)
    return e.finish()


def decode(data, order):
    """the level as the game reads it: objs [(type, x m, y m, angle degrees or None)], birds, joints, cam"""
    d = Decoder(data)
    n, nb, nj = d.u(K_COUNT), d.u(K_COUNT), d.u(K_COUNT)
    box = [d.s(K_CAM) for _ in range(4)]
    box += [box[k] + d.s(K_CAM) for k in range(4)]
    cam = [box[0], box[1], box[0] + box[2], box[1] + box[3], box[4], box[5], box[4] + box[6], box[5] + box[7]]
    cam = [c / 100 for c in cam]
    mtf = list(order)
    px = py = 0
    last_rank, last_q = 1, 0
    objs = []
    for i in range(n):
        r = d.u(K_TYPE0 if last_rank == 0 else K_TYPE1)
        t = mtf.pop(r)
        mtf.insert(0, t)
        px += d.s(K_DX0 if r == 0 else K_DX1)
        py += d.s(K_DY0 if r == 0 else K_DY1)
        a = None
        if i < n - nb:
            q = d.quarter(last_q)
            off = d.s(K_DA)
            a = ((q * 9000 + off) % 36000) / 100
            last_q = q
        objs.append((t, px * Q, py * Q, a))
        last_rank = r
    joints = []
    for _ in range(nj):
        kind, flags, ia, ib = d.u(K_JOINT), d.u(K_JOINT), d.u(K_JIDX), d.u(K_JIDX)
        fl = [d.s(K_JXY) / 1000 for _ in range(4)]
        mask = d.u(K_JOINT)
        fl += [bitsf32(d.direct(32)) if mask >> k & 1 else 0.0 for k in range(4)]
        joints.append((kind, flags, ia, ib, fl, d.u(K_JOINT)))
    return dict(objs=objs, birds=nb, joints=joints, cam=cam)
