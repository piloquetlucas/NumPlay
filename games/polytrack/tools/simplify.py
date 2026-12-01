"""Simplifying triangle meshes (quadric edge collapse), for tools/pack.py and tools/shrink.py."""
import collections
import heapq

import numpy as np

QW = 1e-4


def weld(tris, matmap=None):
    idx, verts, faces = {}, [], []
    for mat, *vs in tris:
        if matmap:
            mat = matmap.get(mat, mat)
        ids = []
        for v in vs:
            k = (round(v[0] / QW), round(v[1] / QW), round(v[2] / QW))
            if k not in idx:
                idx[k] = len(verts)
                verts.append(np.array(v, float))
            ids.append(idx[k])
        if len(set(ids)) == 3:
            faces.append([mat, ids[0], ids[1], ids[2]])
    return np.array(verts), faces


def plane(V, f):
    a, b, c = V[f[1]], V[f[2]], V[f[3]]
    n = np.cross(b - a, c - a)
    l = np.linalg.norm(n)
    if l < 1e-12:
        return None, 0.0
    n = n / l
    return np.append(n, -np.dot(n, a)), l / 2


def simplify(tris, tol, matmap=None, keep_materials=True, boundary_weight=100.0):
    """Garland-Heckbert edge collapse onto existing vertices (so planar surfaces stay exact), keeping open and
    material boundaries. tol: the error allowed (metres)."""
    V, F = weld(tris, matmap)
    if not keep_materials:
        for f in F:
            f[0] = 'x'
    nv = len(V)
    Qv = [np.zeros((4, 4)) for _ in range(nv)]
    vf = [set() for _ in range(nv)]
    alive = [True] * len(F)
    for i, f in enumerate(F):
        p, _ = plane(V, f)
        for k in (1, 2, 3):
            vf[f[k]].add(i)
        if p is not None:
            K = np.outer(p, p)
            for k in (1, 2, 3):
                Qv[f[k]] += K
    emap = collections.defaultdict(list)
    for i, f in enumerate(F):
        for a, b in ((f[1], f[2]), (f[2], f[3]), (f[3], f[1])):
            emap[(min(a, b), max(a, b))].append(i)
    for (a, b), fs in emap.items():
        if len(fs) == 1 or len({F[i][0] for i in fs}) > 1:
            for i in fs:
                p, _ = plane(V, F[i])
                if p is None:
                    continue
                n2 = np.cross(V[b] - V[a], p[:3])
                l = np.linalg.norm(n2)
                if l < 1e-12:
                    continue
                n2 /= l
                p2 = np.append(n2, -np.dot(n2, V[a]))
                K = np.outer(p2, p2) * boundary_weight
                Qv[a] += K
                Qv[b] += K
    ver = [0] * nv
    gone = [False] * nv

    def cost(u, v):
        Qs = Qv[u] + Qv[v]
        best = None
        for t, w in ((v, u), (u, v)):
            x = np.append(V[t], 1.0)
            c = float(x @ Qs @ x)
            if best is None or c < best[0] - 1e-15:
                best = (c, w, t)
        return best

    heap = []
    for (a, b) in sorted(emap):
        heap.append((cost(a, b)[0], a, b, 0, 0))
    heapq.heapify(heap)
    lim = tol * tol

    def neighbors(x):
        s = set()
        for i in vf[x]:
            if alive[i]:
                s.update(F[i][1:])
        s.discard(x)
        return s

    while heap:
        c, a, b, va, vb = heapq.heappop(heap)
        if c > lim:
            break
        if gone[a] or gone[b] or ver[a] != va or ver[b] != vb:
            continue
        c2, w, t = cost(a, b)
        if c2 > lim:
            continue
        shared = [i for i in vf[w] if alive[i] and t in F[i][1:]]
        if not shared or len(neighbors(w) & neighbors(t)) != len(shared):
            continue
        ok = True
        for i in vf[w]:
            if not alive[i] or t in F[i][1:]:
                continue
            f = F[i]
            old, _ = plane(V, f)
            if old is None:
                continue          # a sliver already: it may stay one, or go
            new, a1 = plane(V, [f[0]] + [t if k == w else k for k in f[1:]])
            if new is None or a1 < 1e-7 or np.dot(new[:3], old[:3]) < 0.5:
                ok = False
                break
        if not ok:
            continue
        for i in shared:
            alive[i] = False
        for i in list(vf[w]):
            if alive[i]:
                f = F[i]
                for k in (1, 2, 3):
                    if f[k] == w:
                        f[k] = t
                vf[t].add(i)
        vf[w] = set()
        gone[w] = True
        Qv[t] = Qv[t] + Qv[w]
        ver[t] += 1
        for x in sorted(neighbors(t)):
            a2, b2 = min(t, x), max(t, x)
            heapq.heappush(heap, (cost(a2, b2)[0], a2, b2, ver[a2], ver[b2]))
    return [(f[0], V[f[1]], V[f[2]], V[f[3]]) for i, f in enumerate(F) if alive[i] and plane(V, f)[1] > 1e-7]
