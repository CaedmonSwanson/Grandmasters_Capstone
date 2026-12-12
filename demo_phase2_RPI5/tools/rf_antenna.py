#!/usr/bin/env python3
"""rf_antenna.py - the RFID board's antenna coil computed from its copper (rf.md 2.3).

The Smith and Bode pages chart the antenna values the team's design files state (1.616 uH,
1.21 ohm), and name what the coil's own copper gives beside them. This tool reads the copper of
channel A1 from the board file visual_lab/assets/boards/rfid.pcbviz (the resistor pad of R305,
the feed, the four-turn spiral, the underpass on inner layer 2, the pad of R301), and works out:
  - the inductance, as a partial-inductance sum over the straight pieces (Greenhouse 1974, after
    Grover): each piece is filaments across its width, every pair a Neumann mutual inductance,
    closed form for parallel pairs, a Gauss quadrature of the closed-form inner integral for
    oblique ones, each filament's own term from the geometric mean distance of its strip;
  - the resistance: at DC piece by piece, and at 13.56 MHz from a cross-section solve of one side's
    four traces (the PEEC idea, Ruehli 1972): skin effect, edge crowding and the neighbours'
    proximity, which also lowers the inductance a little;
  - the pours beside the coil as one perfectly conducting sheet (an upper bound on their effect).
It writes visual_lab/rf/antenna_copper.conf (copper_l_uh, copper_r_ohm, copper_r_dc_ohm,
copper_r_exponent and the spiral's centre line for drawing), which tools/rf_data.c reads.

  tools/rf_antenna.py [--out FILE]   everything (about two minutes) and the file
  tools/rf_antenna.py --check        the checks of rf.md 2.3: the spiral 1513 nH and pad to pad
                                     1539 nH within 2; a closed square loop against its closed
                                     form; two concentric turns against a brute-force Neumann sum;
                                     1.032, 1.103 and 1.574 ohm within 0.005 (about ten seconds)
Python 3, standard library only. Lengths in mm and inductances in nH unless a name says otherwise.
"""
import argparse
import math
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BOARD = ROOT / "visual_lab" / "assets" / "boards" / "rfid.pcbviz"
OUT = ROOT / "visual_lab" / "rf" / "antenna_copper.conf"
MIL = 0.0254
COPPER_T = {1: 1.378 * MIL, 2: 0.5984 * MIL, 3: 0.5984 * MIL, 32: 1.378 * MIL}   # the PcbDoc's layer stack
K = 0.1                     # mu0 / 4 pi in nH per mm
RHO = 1.724e-8              # ohm metre, annealed copper at 20 C
MU0 = 4e-7 * math.pi
F0 = 13.56e6
COIL = range(6, 29)         # the spiral's pieces in A1's path: footprint pad 1 (outer end) to pad 2 (inner end)


# ---- the copper: rfid.pcbviz (format: visual_lab/pcb/data.c) ----

def load_board(path):
    board = dict(layers={}, nets={}, seg=[], pad=[], via=[])
    for line in open(path, encoding="utf-8", errors="replace"):
        kind, _, rest = line.partition(" ")
        a = rest.split()
        if kind == "LAYER":
            board["layers"][int(a[0])] = (float(a[1]), " ".join(a[2:]))
        elif kind == "NET":
            board["nets"][int(a[0])] = " ".join(a[1:])
        elif kind == "SEG":       # layer net x y x2 y2 width
            board["seg"].append((int(a[0]), int(a[1])) + tuple(map(float, a[2:7])))
        elif kind == "PAD":       # layer net x y w h ...
            board["pad"].append((int(a[0]), int(a[1])) + tuple(map(float, a[2:6])))
        elif kind == "VIA":       # net x y diameter hole layer end_layer
            board["via"].append((int(a[0]),) + tuple(map(float, a[1:5])) + (int(a[5]), int(a[6])))
    return board


def antenna_path(board, chan):
    """The conductor of one channel as straight pieces, from R305's pad (ANT-) to R301's (ANT+):
    (x1, y1, z1, x2, y2, z2, width, thickness, layer); a via is a vertical piece on layer 0."""
    nets = {name: number for number, name in board["nets"].items()}
    plus, minus = nets["ANT+_" + chan], nets["ANT-_" + chan]
    z = {k: v[0] for k, v in board["layers"].items()}
    edges = [((x, y, layer), (x2, y2, layer), layer, w) for (layer, net, x, y, x2, y2, w) in board["seg"] if net in (plus, minus)]

    def node(p):
        return (round(p[0], 3), round(p[1], 3), p[2])

    links = {}
    for i, (p, q, layer, w) in enumerate(edges):
        links.setdefault(node(p), []).append((node(q), i))
        links.setdefault(node(q), []).append((node(p), i))
    vias = []
    for (net, x, y, dia, hole, l0, l1) in board["via"]:
        a, b = (round(x, 3), round(y, 3), 1), (round(x, 3), round(y, 3), 2)
        if net in (plus, minus) and a in links and b in links:
            index = len(edges) + len(vias)
            vias.append((a, b, dia))
            links[a].append((b, index))
            links[b].append((a, index))
    big = [p for p in board["pad"] if p[1] in (plus, minus) and p[4] > 0.5]      # the resistor pads
    start = [p for p in big if p[1] == minus][0]
    end = [p for p in big if p[1] == plus][0]
    here, last = (round(start[2], 3), round(start[3], 3), 1), (round(end[2], 3), round(end[3], 3), 1)
    path, used = [], set()
    while here != last:
        step = [(n, i) for (n, i) in links.get(here, []) if i not in used]
        if len(step) != 1:
            raise SystemExit("rf_antenna: the conductor branches or breaks at %s" % (here,))
        nxt, i = step[0]
        used.add(i)
        if i < len(edges):
            layer, w = edges[i][2], edges[i][3]
            path.append((here[0], here[1], z[layer], nxt[0], nxt[1], z[layer], w, COPPER_T[layer], layer))
        else:
            path.append((here[0], here[1], z[here[2]], nxt[0], nxt[1], z[nxt[2]], vias[i - len(edges)][2], 0.0, 0))
        here = nxt
    return path


# ---- inductance: partial-inductance sum ----

def G(u, d):
    return u * math.asinh(u / d) - math.hypot(u, d)


def gauss(n):
    """Gauss-Legendre nodes and weights on [-1, 1]."""
    xs, ws = [], []
    for i in range(1, n + 1):
        x = math.cos(math.pi * (i - 0.25) / (n + 0.5))
        for _ in range(100):
            p0, p1 = 1.0, x
            for k in range(2, n + 1):
                p0, p1 = p1, ((2 * k - 1) * x * p1 - (k - 1) * p0) / k
            dp = n * (x * p1 - p0) / (x * x - 1)
            dx = p1 / dp
            x -= dx
            if abs(dx) < 1e-15:
                break
        xs.append(x)
        ws.append(2 / ((1 - x * x) * dp * dp))
    return xs, ws


GX, GW = gauss(10)


def panels(length, m=7, r=0.35):
    """[0, length] cut into panels graded toward both ends (the integrand peaks there)."""
    half = [0.5 * length * r ** k for k in range(m)]
    pts = sorted(set([0.0, length] + half + [length - h for h in half]))
    return [(pts[i], pts[i + 1]) for i in range(len(pts) - 1) if pts[i + 1] > pts[i]]


def sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def norm(a):
    return math.sqrt(dot(a, a))


def mutual(p1, q1, p2, q2):
    """Neumann mutual inductance (nH) of straight filaments p1->q1 and p2->q2 (mm)."""
    d1, d2 = sub(q1, p1), sub(q2, p2)
    l1, l2 = norm(d1), norm(d2)
    if l1 < 1e-12 or l2 < 1e-12:
        return 0.0
    u1 = (d1[0] / l1, d1[1] / l1, d1[2] / l1)
    u2 = (d2[0] / l2, d2[1] / l2, d2[2] / l2)
    c = dot(u1, u2)
    if abs(c) < 1e-9:
        return 0.0
    if abs(abs(c) - 1) < 1e-9:                     # parallel: closed form
        w = sub(p2, p1)
        a = dot(w, u1)
        d = max(norm((w[0] - a * u1[0], w[1] - a * u1[1], w[2] - a * u1[2])), 1e-9)
        b = a + (l2 if c > 0 else -l2)
        lo, hi = min(a, b), max(a, b)
        return K * (1 if c > 0 else -1) * (G(hi, d) - G(hi - l1, d) - G(lo, d) + G(lo - l1, d))
    total = 0.0                                    # oblique: the inner integral in closed form
    for (s0, s1) in panels(l1):
        h, m = 0.5 * (s1 - s0), 0.5 * (s1 + s0)
        for x, weight in zip(GX, GW):
            s = m + h * x
            w = sub((p1[0] + u1[0] * s, p1[1] + u1[1] * s, p1[2] + u1[2] * s), p2)
            t = dot(w, u2)
            d = max(norm((w[0] - t * u2[0], w[1] - t * u2[1], w[2] - t * u2[2])), 1e-9)
            total += weight * h * (math.asinh((l2 - t) / d) + math.asinh(t / d))
    return K * c * total


def self_filament(length, gmd):
    return K * 2 * (length * math.asinh(length / gmd) - math.hypot(length, gmd) + gmd)


def filaments(piece, n):
    """n filaments across a piece's width (in the board's plane); a via is one."""
    x1, y1, z1, x2, y2, z2, w, t, layer = piece
    if layer == 0 or n == 1:
        return [((x1, y1, z1), (x2, y2, z2))], (w, t)
    length = math.hypot(x2 - x1, y2 - y1)
    nx, ny = -(y2 - y1) / length, (x2 - x1) / length
    out = []
    for k in range(n):
        o = ((k + 0.5) / n - 0.5) * w
        out.append(((x1 + nx * o, y1 + ny * o, z1), (x2 + nx * o, y2 + ny * o, z2)))
    return out, (w / n, t)


def partial_matrix(pieces, n):
    """Partial inductances (nH) between the pieces, each the mean over its filaments' pairs."""
    fil = [filaments(p, n) for p in pieces]
    size = len(pieces)
    lp = [[0.0] * size for _ in range(size)]
    for i in range(size):
        fi, (wi, ti) = fil[i]
        li = norm(sub(fi[0][1], fi[0][0]))
        gmd = pieces[i][6] / 2 if pieces[i][8] == 0 else 0.2235 * (wi + ti)    # a via: a thin tube
        acc = sum(self_filament(li, gmd) if a == b else mutual(fi[a][0], fi[a][1], fi[b][0], fi[b][1])
                  for a in range(len(fi)) for b in range(len(fi)))
        lp[i][i] = acc / len(fi) ** 2
        for j in range(i + 1, size):
            fj = fil[j][0]
            acc = sum(mutual(a[0], a[1], b[0], b[1]) for a in fi for b in fj)
            lp[i][j] = lp[j][i] = acc / (len(fi) * len(fj))
    return lp


def total(lp, idx=None):
    idx = range(len(lp)) if idx is None else list(idx)
    return sum(lp[i][j] for i in idx for j in idx)


def closed_forms(n, dout, din, w, pitch):
    """The published expressions for a square spiral (Mohan et al., IEEE JSSC 34(10), 1999), uH."""
    davg, rho = (dout + din) / 2, (dout - din) / (dout + din)
    wheeler = 2.34 * MU0 * n * n * davg * 1e-3 / (1 + 2.75 * rho) * 1e6
    sheet = MU0 * n * n * davg * 1e-3 * 1.27 / 2 * (math.log(2.07 / rho) + 0.18 * rho + 0.13 * rho * rho) * 1e6
    monomial = 1.62e-3 * (dout * 1e3) ** -1.21 * (w * 1e3) ** -0.147 * (davg * 1e3) ** 2.40 * n ** 1.78 * ((pitch - w) * 1e3) ** -0.030 / 1e3
    return wheeler, sheet, monomial, rho


# ---- resistance: DC along the path; 13.56 MHz from a cross-section solve ----

def skin_depth(f):
    return math.sqrt(RHO / (math.pi * f * MU0))


def graded(n, width, ratio):
    """n cell widths across width, finer toward both edges (centre / edge = ratio)."""
    half = n // 2
    g = [ratio ** (k / max(half - 1, 1)) for k in range(half)]
    cells = g + ([g[-1]] if n % 2 else []) + g[::-1]
    s = sum(cells)
    return [c * width / s for c in cells]


def solve(a, b):
    """Gaussian elimination with partial pivoting (complex), in place."""
    n = len(a)
    for c in range(n):
        p = max(range(c, n), key=lambda r: abs(a[r][c]))
        if p != c:
            a[c], a[p] = a[p], a[c]
            b[c], b[p] = b[p], b[c]
        pivot, row_c = a[c][c], a[c]
        for r in range(c + 1, n):
            f = a[r][c] / pivot
            if f != 0:
                row_r = a[r]
                for k in range(c + 1, n):
                    row_r[k] -= f * row_c[k]
                b[r] -= f * b[c]
    x = [0j] * n
    for r in range(n - 1, -1, -1):
        x[r] = (b[r] - sum(a[r][k] * x[k] for k in range(r + 1, n))) / a[r][r]
    return x


def cells_of(w, t, pitch, turns, nw, nt):
    cells = []
    for k in range(turns):
        x = k * pitch - w / 2
        for a in graded(nw, w, 6.0):
            y = -t / 2
            for b in graded(nt, t, 2.0 if nt > 2 else 1.0):
                cells.append((x + a / 2, y + b / 2, a, b, k))
                y += b
            x += a
    return cells


def cross_section(f, w=0.254e-3, t=0.035e-3, pitch=0.55e-3, turns=4, nw=40, nt=4):
    """Resistance (ohm/m) and inductance (H/m, up to a constant) of each trace of a side of the
    spiral at frequency f, every trace carrying the same current (the turns are in series)."""
    cells = cells_of(w, t, pitch, turns, nw, nt)
    n, om = len(cells), 2 * math.pi * f
    a = [[0j] * (n + turns) for _ in range(n + turns)]
    rhs = [0j] * (n + turns)
    for i, (xi, yi, ai, bi, ki) in enumerate(cells):
        row = a[i]
        for j, (xj, yj, aj, bj, kj) in enumerate(cells):
            g = 0.2235 * (ai + bi) if i == j else math.hypot(xi - xj, yi - yj)
            row[j] = 1j * om * (-MU0 / (2 * math.pi)) * math.log(g)
        row[i] += RHO / (ai * bi)
        row[n + ki] = -1.0
        a[n + ki][i] = 1.0
    for k in range(turns):
        rhs[n + k] = 1.0
    v = solve(a, rhs)[n:]
    return [x.real for x in v], [x.imag / om for x in v]


def uniform_l(w=0.254e-3, t=0.035e-3, pitch=0.55e-3, turns=4, nw=40, nt=4):
    """The same inductance per metre with the current spread evenly (the DC distribution)."""
    cells = cells_of(w, t, pitch, turns, nw, nt)
    area, out = w * t, [0.0] * turns
    for i, (xi, yi, ai, bi, ki) in enumerate(cells):
        for j, (xj, yj, aj, bj, kj) in enumerate(cells):
            g = 0.2235 * (ai + bi) if i == j else math.hypot(xi - xj, yi - yj)
            out[ki] += (ai * bi / area) * (aj * bj / area) * (-MU0 / (2 * math.pi)) * math.log(g)
    return out


def length_m(piece):
    return math.dist(piece[:3], piece[3:6]) * 1e-3


def dc_resistance(path, idx):
    r = 0.0
    for i in idx:
        p = path[i]
        if p[8] == 0:      # a via barrel: 0.35 mm hole, 25 um plating assumed (IPC class 2 is 20 um or more)
            r += RHO * length_m(p) / (math.pi * 0.35e-3 * 25e-6)
        else:
            r += RHO * length_m(p) / (p[6] * 1e-3 * p[7] * 1e-3)
    return r


def turn_lengths(path):
    """The spiral's length per turn (m), outer turn first."""
    lens = [0.0] * 4
    for i in COIL:
        lens[0 if i <= 10 else 1 if i <= 16 else 2 if i <= 22 else 3] += length_m(path[i])
    return lens


def ac_resistance(path, f=F0, nw=40, rp4=None):
    """The coil's resistance at f, and (at 13.56 MHz) the feed's: the pieces outside the spiral
    run alone. rp4: the four traces' resistance per metre when already solved."""
    if rp4 is None:
        rp4, _ = cross_section(f, nw=nw)
    lens = turn_lengths(path)
    coil = sum(rp4[k] * lens[k] for k in range(4))
    if f != F0:
        return coil, 0.0
    alone, _ = cross_section(f, turns=1)
    layer2, _ = cross_section(f, t=0.0152e-3, turns=1, nt=2)      # the underpass: 15.2 um copper
    feed = 0.0
    for i, p in enumerate(path):
        if i in COIL:
            continue
        if p[8] == 0:
            feed += RHO * length_m(p) / (math.pi * 0.35e-3 * min(25e-6, skin_depth(f)))
        else:
            feed += (layer2[0] if p[8] == 2 else alone[0]) * length_m(p)
    return coil, feed


# ---- the pours beside the coil: one perfectly conducting sheet (an upper bound) ----

def pour_effect(coil, h=1.0):
    """delta L (nH) of the spiral from the pour cross beside channel A1, meshed in h mm cells:
    zero net flux through every cell, delta L = - M^T A^-1 M."""
    def in_cross(x, y):
        v = 43.0 <= x <= 57.0 and 1.0 <= y <= 99.0
        hz = 43.0 <= y <= 57.0 and 1.0 <= x <= 99.0
        return (v and y <= 57.0) or (hz and x >= 43.0)
    cells = [(i, j) for j in range(int(round(98 / h))) for i in range(int(round(98 / h)))
             if in_cross(1.0 + (i + 0.5) * h, 1.0 + (j + 0.5) * h)]
    gmd = 0.2235 * h
    self_l = self_filament(h, gmd)
    cache = {}

    def edge(di, dj):
        key = (abs(di), abs(dj))
        if key not in cache:
            if key == (0, 0):
                cache[key] = self_l
            else:
                d = key[1] * h if key[1] else gmd
                lo, hi = key[0] * h, key[0] * h + h
                cache[key] = K * (G(hi, d) - G(hi - h, d) - G(lo, d) + G(lo - h, d))
        return cache[key]

    def loop_mutual(a, b):
        (i, j), (p, q) = a, b
        s = 0.0
        for (ja, sa) in ((j, 1), (j + 1, -1)):
            for (jb, sb) in ((q, 1), (q + 1, -1)):
                s += sa * sb * edge(p - i, jb - ja)
        for (ia, sa) in ((i + 1, 1), (i, -1)):
            for (ib, sb) in ((p + 1, 1), (p, -1)):
                s += sa * sb * edge(q - j, ib - ia)
        return s

    n = len(cells)
    a = [[0.0] * n for _ in range(n)]
    for x in range(n):
        for y in range(x, n):
            a[x][y] = a[y][x] = loop_mutual(cells[x], cells[y])
    flux = {}

    def edge_coil(kind, i, j):
        key = (kind, i, j)
        if key not in flux:
            p = (1.0 + i * h, 1.0 + j * h, 0.0)
            q = (1.0 + (i + 1) * h, 1.0 + j * h, 0.0) if kind == "h" else (1.0 + i * h, 1.0 + (j + 1) * h, 0.0)
            flux[key] = sum(mutual(p, q, (c[0], c[1], 0.0), (c[3], c[4], 0.0)) for c in coil)
        return flux[key]

    m = [edge_coil("h", i, j) + edge_coil("v", i + 1, j) - edge_coil("h", i, j + 1) - edge_coil("v", i, j) for (i, j) in cells]
    b = [-v for v in m]
    for c in range(n):
        pivot, row_c = a[c][c], a[c]
        for r in range(c + 1, n):
            f = a[r][c] / pivot
            if f != 0.0:
                row_r = a[r]
                for k in range(c + 1, n):
                    row_r[k] -= f * row_c[k]
                b[r] -= f * b[c]
    psi = [0.0] * n
    for r in range(n - 1, -1, -1):
        psi[r] = (b[r] - sum(a[r][k] * psi[k] for k in range(r + 1, n))) / a[r][r]
    return n, sum(m[x] * psi[x] for x in range(n))


# ---- the checks of rf.md 2.3 ----

def square_loop_check():
    a, w, t = 35.0, 0.254, 0.035
    sq = [(0, 0, 0, a, 0, 0, w, t, 1), (a, 0, 0, a, a, 0, w, t, 1), (a, a, 0, 0, a, 0, w, t, 1), (0, a, 0, 0, 0, 0, w, t, 1)]
    code = total(partial_matrix(sq, 1))
    r = 0.2235 * (w + t) / 0.7788
    exact = 2 * MU0 * a * 1e-3 / math.pi * (math.log(a / r) - 0.774 + 0.25) * 1e9
    return code, exact


def two_turn_check(n=1200):
    w, t = 0.254, 0.035

    def loop(side, c=17.5):
        h = side / 2
        p = [(c - h, c - h), (c + h, c - h), (c + h, c + h), (c - h, c + h)]
        return [(p[i][0], p[i][1], 0.0, p[(i + 1) % 4][0], p[(i + 1) % 4][1], 0.0, w, t, 1) for i in range(4)]

    a, b = loop(35.0), loop(33.9)
    code = sum(mutual(x[:3], x[3:6], y[:3], y[3:6]) for x in a for y in b)
    s = 0.0                                        # the same sum, brute force
    for x in a:
        for y in b:
            dx = ((x[3] - x[0]) / n, (x[4] - x[1]) / n)
            dy = ((y[3] - y[0]) / n, (y[4] - y[1]) / n)
            d = dx[0] * dy[0] + dx[1] * dy[1]
            if abs(d) < 1e-18:
                continue
            for i in range(n):
                px, py = x[0] + dx[0] * (i + 0.5), x[1] + dx[1] * (i + 0.5)
                for j in range(0, n, 8):
                    s += 8 * d / math.hypot(px - (y[0] + dy[0] * (j + 4)), py - (y[1] + dy[1] * (j + 4)))
    return code, 0.1 * s


def check(path):
    failures = 0

    def near(what, got, want, tolerance):
        nonlocal failures
        ok = abs(got - want) <= tolerance
        failures += not ok
        print("%s %-44s got %.4f want %.4f (+-%g)" % ("ok  " if ok else "FAIL", what, got, want, tolerance))

    lp = partial_matrix(path, 5)
    near("spiral alone, 5 filaments (nH)", total(lp, COIL), 1513, 2)
    near("resistor pad to resistor pad (nH)", total(lp), 1539, 2)
    code, exact = square_loop_check()
    near("closed square loop 35 mm, by this code (nH)", code, 154.640, 0.01)
    near("  against its closed form (nH)", code, exact, 0.1)
    code, brute = two_turn_check()
    near("two concentric turns, by this code (nH)", code, 92.930, 0.01)
    near("  against a brute-force Neumann sum (nH)", code, brute, 0.01)
    near("DC, spiral alone (ohm)", dc_resistance(path, COIL), 1.032, 0.005)
    near("DC, pad to pad (ohm)", dc_resistance(path, range(len(path))), 1.103, 0.005)
    coil, _ = ac_resistance(path)
    near("13.56 MHz, spiral alone (ohm)", coil, 1.574, 0.005)
    print("\n%s" % ("%d checks FAILED" % failures if failures else "all checks passed"))
    return 1 if failures else 0


# ---- everything, and the file ----

def write(path, out):
    lp = partial_matrix(path, 5)
    spiral, pads = total(lp, COIL), total(lp)
    print("inductance: spiral alone %.2f nH, resistor pad to resistor pad %.2f nH (5 filaments a piece)" % (spiral, pads))
    rp4, lp4 = cross_section(F0)
    lens = turn_lengths(path)
    crowding = (sum(lp4) - sum(uniform_l())) * sum(lens) / 4 * 1e9
    print("current crowding at 13.56 MHz: %+.2f nH" % crowding)
    cells, pours = pour_effect([path[i] for i in COIL])
    print("pours beside A1 as one sheet: %+.2f nH (%d cells of 1 mm; an upper bound)" % (pours, cells))
    best = pads + crowding + pours
    dc = dc_resistance(path, range(len(path)))
    coil, feed = ac_resistance(path, rp4=rp4)
    ac = coil + feed
    ten, _ = ac_resistance(path, 10e6, nw=28)          # the frequency scan on the draft's coarser grid
    seventeen, _ = ac_resistance(path, 17e6, nw=28)
    exponent = math.log(seventeen / ten) / math.log(17 / 10)
    print("resistance: DC %.4f ohm pad to pad; 13.56 MHz %.4f ohm (spiral %.4f, feed %.4f); grows as f^%.2f" % (dc, ac, coil, feed, exponent))
    wheeler, sheet, monomial, fill = closed_forms(4, 35.0 + 0.254, 31.7 - 0.254, 0.254, 0.55)
    print("closed forms for the spiral: modified Wheeler %.4f uH, current sheet %.4f uH, monomial fit %.4f uH (fill ratio %.3f)"
          % (wheeler, sheet, monomial, fill))
    x0 = min(min(path[i][0], path[i][3]) for i in COIL)
    y0 = min(min(path[i][1], path[i][4]) for i in COIL)
    points = [(path[i][0] - x0, path[i][1] - y0) for i in COIL] + [(path[COIL[-1]][3] - x0, path[COIL[-1]][4] - y0)]
    lines = ["# antenna_copper.conf - the antenna coil computed from its copper (rf.md 2.3), channel A1.",
             "#",
             "# Written by tools/rf_antenna.py from visual_lab/assets/boards/rfid.pcbviz; do not edit by hand.",
             "# A partial-inductance sum (Greenhouse 1974), a cross-section solve at 13.56 MHz for the current",
             "# crowding, and the pours beside the coil as one sheet. tools/rf_data.c reads it.",
             "copper_l_uh       %.3f   # %.0f pad to pad %+.0f current crowding at 13.56 MHz %+.0f nearby pours (nH)" % (best / 1000, pads, crowding, pours),
             "copper_r_ohm      %.2f    # at 13.56 MHz, resistor pad to resistor pad" % ac,
             "copper_r_dc_ohm   %.2f" % dc,
             "copper_r_exponent %.2f    # the resistance grows as f^%.2f from 10 to 17 MHz" % (exponent, exponent),
             "# centre line of the spiral (channel A1), mm from the coil's corner at board (%g, %g), outer end first" % (x0, y0)]
    lines += ["coil %.3f %.3f" % p for p in points]
    Path(out).write_text("\n".join(lines) + "\n")
    print("rf_antenna: wrote %s" % out)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--out", default=str(OUT))
    ap.add_argument("--board", default=str(BOARD))
    args = ap.parse_args()
    path = antenna_path(load_board(args.board), "A1")
    if len(path) != 38:
        raise SystemExit("rf_antenna: expected 38 pieces from R305's pad to R301's, found %d" % len(path))
    if args.check:
        return check(path)
    write(path, args.out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
