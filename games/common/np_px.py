"""The packer for np_px.h: pictures of colour indices (and a few plain bytes) coded with a binary range coder (LZMA's)
and a model of each pixel from its neighbours. games/common/np_px.h unpacks them on the calculator.

Each pixel, from its neighbours on the left (L, LL) and above (U, UL, UR, UU), outside the picture 0:
  * up to 4 candidates, the neighbours' distinct colours in the order L, U, UL, UR, LL, UU: a bit each, "it's this one"
    (its context: which candidate, which neighbours have that colour, and how the pixel on its left was coded);
  * none of them: its colour, a bit at a time from the highest (its context: the bits so far, and with `litbits` the
    top bits of L's colour).
Probabilities are 12 bits, each with a count of its first updates (it moves faster while it's new); a picture can
start from trained ones (`train`, 8 bits each) instead of a half each.

    img = pack_image(idx, bits)                    the bytes of one picture (idx: a 2-D array of ints)
    blob = pack(segments)                          a stream of plain bytes and pictures (np_px_unpack())
    segments = unpack(blob)                        pack()'s segments again (for tools that change what's packed)
"""
import numpy as np

FLAGS = 4 * 64 * 6


class _Enc:
    def __init__(self):
        self.low, self.rng, self.cache, self.csize, self.out = 0, 0xFFFFFFFF, 0, 1, bytearray()

    def bit(self, probs, i, b):
        v = probs[i]
        p, c = v >> 4, v & 15
        sh = c + 1
        bound = (self.rng >> 12) * p
        if not b:
            self.rng = bound
            p += (4096 - p) >> sh
        else:
            self.low += bound
            self.rng -= bound
            p -= p >> sh
        probs[i] = p << 4 | (c + 1 if c < 3 else 3)
        while self.rng < (1 << 24):
            self.rng = (self.rng << 8) & 0xFFFFFFFF
            self._shift()

    def _shift(self):
        if self.low < 0xFF000000 or self.low >= (1 << 32):
            carry = self.low >> 32
            t = self.cache
            while True:
                self.out.append((t + carry) & 0xFF)
                t = 0xFF
                self.csize -= 1
                if not self.csize:
                    break
            self.cache = (self.low >> 24) & 0xFF
        self.csize += 1
        self.low = (self.low & 0x00FFFFFF) << 8

    def finish(self):
        for _ in range(5):
            self._shift()
        out = bytes(self.out[1:])        # (the first byte is always 0)
        return out.rstrip(b"\0")         # (np_px.h reads zeros past the end)


class Model:
    """the probabilities of one stream: FLAGS for the candidates, (1 << litbits) << maxbits for the colours, 256 for
    plain bytes"""

    def __init__(self, maxbits=8, litbits=0, init=None, warm=2):
        self.maxbits, self.litbits = maxbits, litbits
        n = FLAGS + (1 << litbits << maxbits)
        if init is None:
            self.p = [2048 << 4] * n
        else:
            assert len(init) == n
            self.p = [(int(q) * 16 + 8) << 4 | warm for q in init]
        self.byte = [2048 << 4] * 256


def _decisions(idx, bits, litbits, maxbits):
    """every binary decision of a picture: (context, bit)"""
    H, W = idx.shape
    P = np.zeros((H + 2, W + 3), np.int64)
    P[2:, 2:W + 2] = idx
    P = P.tolist()
    lsh = max(bits - litbits, 0)
    out = []
    ap = out.append
    for y in range(H):
        r, ru, ruu = P[y + 2], P[y + 1], P[y]
        prev = 0
        for x in range(W):
            X = x + 2
            v = r[X]
            nb = (r[X - 1], ru[X], ru[X - 1], ru[X + 1], r[X - 2], ruu[X])
            seen = []
            hit = -1
            for c in nb:
                if c in seen:
                    continue
                k = len(seen)
                pat = (nb[0] == c) | (nb[1] == c) << 1 | (nb[2] == c) << 2 | (nb[3] == c) << 3 | (nb[4] == c) << 4 | \
                    (nb[5] == c) << 5
                if v == c:
                    ap(((k * 64 + pat) * 6 + prev, 0))
                    hit = k
                    break
                ap(((k * 64 + pat) * 6 + prev, 1))
                seen.append(c)
                if len(seen) == 4:
                    break
            prev = hit + 1 if hit >= 0 else 5
            if hit >= 0:
                continue
            base = FLAGS + ((nb[0] >> lsh) << maxbits)
            node = 1
            for i in range(bits - 1, -1, -1):
                b = (v >> i) & 1
                ap((base + node, b))
                node = node * 2 + b
    return out


def train(pictures, maxbits=8, litbits=0):
    """the starting probabilities (8 bits each) that suit these pictures [(idx, bits)] best"""
    n = FLAGS + (1 << litbits << maxbits)
    c0, c1 = np.ones(n), np.ones(n)
    for idx, bits in pictures:
        a = np.array(_decisions(np.asarray(idx), bits, litbits, maxbits), np.int64).reshape(-1, 2)
        c0 += np.bincount(a[a[:, 1] == 0, 0], minlength=n)
        c1 += np.bincount(a[a[:, 1] == 1, 0], minlength=n)
    return [int(v) for v in np.clip(np.floor(c0 / (c0 + c1) * 256), 0, 255)]


def _image(e, m, idx, bits):
    for ctx, b in _decisions(np.asarray(idx), bits, m.litbits, m.maxbits):
        e.bit(m.p, ctx, b)


def _byte(e, m, v):
    node = 1
    for i in range(7, -1, -1):
        b = (v >> i) & 1
        e.bit(m.byte, node, b)
        node = node * 2 + b


def pack_image(idx, bits, maxbits=None, litbits=0, init=None, warm=2):
    """one picture's bytes (np_px_image())"""
    e = _Enc()
    _image(e, Model(maxbits or bits, litbits, init, warm), idx, bits)
    return e.finish()


# (np_px_unpack()'s segments: 0 the end, 1 plain bytes, 2 a picture; a picture's layout: its bits a pixel packed in
# 1, 2, 4 or 8 bits (`bpp`), the first pixel in a byte's high bits (`msb`) or low ones, each row from a whole byte
# (`rows`) or all of them one after the other)
def pack(segments, maxbits=8, litbits=0, init=None, warm=2):
    """segments: ("raw", bytes) or ("img", idx, bits, bpp, msb, rows); returns the stream np_px_unpack() reads and
    what it writes"""
    e = _Enc()
    m = Model(maxbits, litbits, init, warm)
    out = bytearray()
    for s in segments:
        if s[0] == "raw":
            data = bytes(s[1])
            for k in range(0, len(data), 65535):
                part = data[k:k + 65535]
                for v in (1, len(part) & 255, len(part) >> 8):
                    _byte(e, m, v)
                for v in part:
                    _byte(e, m, v)
            out += data
        else:
            _, idx, bits, bpp, msb, rows = s
            idx = np.asarray(idx)
            h, w = idx.shape
            assert 1 <= bits <= maxbits and bits <= bpp and bpp in (1, 2, 4, 8) and w < 65536 and h < 65536
            for v in (2, w & 255, w >> 8, h & 255, h >> 8, bits | (bpp.bit_length() - 1) << 4 | msb << 6 | rows << 7):
                _byte(e, m, v)
            _image(e, m, idx, bits)
            out += layout(idx, bpp, msb, rows)
    _byte(e, m, 0)
    return e.finish(), bytes(out)


def layout(idx, bpp, msb, rows):
    """the pixels packed as np_px_unpack() writes them"""
    idx = np.asarray(idx).astype(np.int64)
    per = 8 // bpp
    seq = [list(r) for r in idx] if rows else [list(idx.reshape(-1))]
    out = bytearray()
    for r in seq:
        r = r + [0] * (-len(r) % per)
        for i in range(0, len(r), per):
            v = 0
            for k in range(per):
                sh = 8 - bpp * (k + 1) if msb else bpp * k
                v |= r[i + k] << sh
            out.append(v)
    return bytes(out)


# ---- unpacking (as np_px.h does, for the tools that change what's packed) ----

class _Dec:
    def __init__(self, data):
        self.d, self.p, self.rng, self.code = data, 0, 0xFFFFFFFF, 0
        for _ in range(4):
            self.code = (self.code << 8) | self._in()

    def _in(self):
        v = self.d[self.p] if self.p < len(self.d) else 0
        self.p += 1
        return v

    def bit(self, probs, i):
        v = probs[i]
        p, c = v >> 4, v & 15
        bound = (self.rng >> 12) * p
        if self.code < bound:
            self.rng = bound
            p += (4096 - p) >> (c + 1)
            b = 0
        else:
            self.code -= bound
            self.rng -= bound
            p -= p >> (c + 1)
            b = 1
        probs[i] = p << 4 | (c + 1 if c < 3 else 3)
        while self.rng < (1 << 24):
            self.rng = (self.rng << 8) & 0xFFFFFFFF
            self.code = ((self.code << 8) | self._in()) & 0xFFFFFFFF
        return b


def _unimage(d, m, w, h, bits):
    lsh = max(bits - m.litbits, 0)
    P = [[0] * (w + 3) for _ in range(h + 2)]
    for y in range(h):
        r, ru, ruu = P[y + 2], P[y + 1], P[y]
        prev = 0
        for x in range(w):
            X = x + 2
            nb = (r[X - 1], ru[X], ru[X - 1], ru[X + 1], r[X - 2], ruu[X])
            seen, hit, v = [], -1, 0
            for c in nb:
                if c in seen:
                    continue
                k = len(seen)
                pat = (nb[0] == c) | (nb[1] == c) << 1 | (nb[2] == c) << 2 | (nb[3] == c) << 3 | (nb[4] == c) << 4 | \
                    (nb[5] == c) << 5
                if not d.bit(m.p, (k * 64 + pat) * 6 + prev):
                    v, hit = c, k
                    break
                seen.append(c)
                if len(seen) == 4:
                    break
            if hit < 0:
                base = FLAGS + ((nb[0] >> lsh) << m.maxbits)
                node = 1
                for _ in range(bits):
                    node = node * 2 + d.bit(m.p, base + node)
                v = node - (1 << bits)
                prev = 5
            else:
                prev = hit + 1
            r[X] = v
    return np.array([row[2:w + 2] for row in P[2:]], np.int64).reshape(h, w)


def unpack(data, maxbits=8, litbits=0, init=None, warm=2):
    """pack()'s segments again, from its stream"""
    d = _Dec(data)
    m = Model(maxbits, litbits, init, warm)

    def byte():
        node = 1
        while node < 256:
            node = node * 2 + d.bit(m.byte, node)
        return node - 256
    segs = []
    while True:
        kind = byte()
        if kind == 1:
            n = byte()
            n |= byte() << 8
            segs.append(("raw", bytes(byte() for _ in range(n))))
        elif kind == 2:
            w = byte()
            w |= byte() << 8
            h = byte()
            h |= byte() << 8
            f = byte()
            segs.append(("img", _unimage(d, m, w, h, f & 15), f & 15, 1 << (f >> 4 & 3), bool(f >> 6 & 1),
                         bool(f >> 7)))
        else:
            return segs
