"""The levels' coder (src/lvl.c decodes it): LZMA's adaptive binary range coder over the levels' numbers.

Each number goes with its context (K_*): its bit length in a 5-bit tree, the two bits under its top one modelled,
the rest as they are; a sign after a number that isn't 0. The C side (src/lvl.c) mirrors every line of this."""

BITS, MOVE = 11, 4   # (4: the probabilities follow quicker, the levels and pictures being small)
ONE = 1 << BITS
# contexts: one set of probabilities each (CTX of them), then the angles' quarters (4 trees of 4, by the last one)
K_COUNT, K_CAM, K_TYPE0, K_TYPE1, K_DX0, K_DX1, K_DY0, K_DY1, K_DA, K_JOINT, K_JXY, K_JIDX = range(12)
CONTEXTS = 12
CTX = 32 + 25 * 4 + 1     # the length's tree, the two bits under the top one (by length), the sign
QUARTERS = CONTEXTS * CTX
PROBS = QUARTERS + 16


class Encoder:
    def __init__(self):
        self.low, self.range, self.cache, self.pending = 0, 0xFFFFFFFF, 0, 1
        self.out = bytearray()
        self.p = [ONE // 2] * PROBS

    def _shift(self):
        if self.low < 0xFF000000 or self.low >= 1 << 32:
            carry = self.low >> 32
            t = self.cache
            while True:
                self.out.append((t + carry) & 0xFF)
                t = 0xFF
                self.pending -= 1
                if not self.pending:
                    break
            self.cache = (self.low >> 24) & 0xFF
        self.pending += 1
        self.low = (self.low & 0x00FFFFFF) << 8

    def bit(self, i, b):
        p = self.p[i]
        bound = (self.range >> BITS) * p
        if b:
            self.low += bound
            self.range -= bound
            self.p[i] = p - (p >> MOVE)
        else:
            self.range = bound
            self.p[i] = p + ((ONE - p) >> MOVE)
        while self.range < 1 << 24:
            self.range = (self.range << 8) & 0xFFFFFFFF
            self._shift()

    def direct(self, v, n):
        for k in reversed(range(n)):
            self.range >>= 1
            if (v >> k) & 1:
                self.low += self.range
            while self.range < 1 << 24:
                self.range = (self.range << 8) & 0xFFFFFFFF
                self._shift()

    def tree(self, base, v, n):
        node = 1
        for k in reversed(range(n)):
            b = (v >> k) & 1
            self.bit(base + node, b)
            node = node * 2 + b

    def u(self, ctx, v):
        assert 0 <= v < 1 << 24, v
        base = ctx * CTX
        n = v.bit_length()
        self.tree(base, n, 5)
        if n >= 2:
            m = n - 1
            node = 1
            for j in range(min(2, m)):
                b = (v >> (m - 1 - j)) & 1
                self.bit(base + 32 + n * 4 + node, b)
                node = node * 2 + b
            if m > 2:
                self.direct(v & ((1 << (m - 2)) - 1), m - 2)

    def s(self, ctx, v):
        self.u(ctx, abs(v))
        if v:
            self.bit(ctx * CTX + 32 + 100, 1 if v < 0 else 0)

    def quarter(self, last, q):
        self.tree(QUARTERS + 4 * last, q, 2)

    def finish(self):
        for _ in range(5):
            self._shift()
        out = bytes(self.out)
        assert out[0] == 0
        out = out[1:]              # (the coder's first byte is always 0)
        return out.rstrip(b"\0")   # (the decoder reads zeros past the end)


class Decoder:
    def __init__(self, data):
        self.d, self.i = data, 0
        self.range, self.code = 0xFFFFFFFF, 0
        for _ in range(4):
            self.code = (self.code << 8) | self._byte()
        self.p = [ONE // 2] * PROBS

    def _byte(self):
        b = self.d[self.i] if self.i < len(self.d) else 0
        self.i += 1
        return b

    def _norm(self):
        if self.range < 1 << 24:
            self.range = (self.range << 8) & 0xFFFFFFFF
            self.code = ((self.code << 8) | self._byte()) & 0xFFFFFFFF

    def bit(self, i):
        p = self.p[i]
        bound = (self.range >> BITS) * p
        if self.code < bound:
            self.range = bound
            self.p[i] = p + ((ONE - p) >> MOVE)
            b = 0
        else:
            self.code -= bound
            self.range -= bound
            self.p[i] = p - (p >> MOVE)
            b = 1
        self._norm()
        return b

    def direct(self, n):
        v = 0
        for _ in range(n):
            self.range >>= 1
            b = 1 if self.code >= self.range else 0
            if b:
                self.code -= self.range
            v = v * 2 + b
            self._norm()
        return v

    def tree(self, base, n):
        node = 1
        for _ in range(n):
            node = node * 2 + self.bit(base + node)
        return node - (1 << n)

    def u(self, ctx):
        base = ctx * CTX
        n = self.tree(base, 5)
        if n < 2:
            return n
        m = n - 1
        v, node = 1, 1
        for _ in range(min(2, m)):
            b = self.bit(base + 32 + n * 4 + node)
            node = node * 2 + b
            v = v * 2 + b
        if m > 2:
            v = (v << (m - 2)) | self.direct(m - 2)
        return v

    def s(self, ctx):
        v = self.u(ctx)
        if v and self.bit(ctx * CTX + 32 + 100):
            v = -v
        return v

    def quarter(self, last):
        return self.tree(QUARTERS + 4 * last, 2)
