"""Pure-stdlib Bjontegaard BD-PSNR / BD-RATE (PCHIP piecewise cubic or cubic poly3 fit).

Conventions match the classic Bjontegaard metric and the original bdrate.py:
- R1, PSNR1: anchor / reference encoder rates & PSNRs (rates in kbps, PSNR in dB)
- R2, PSNR2: candidate encoder rates & PSNRs
- BD-PSNR > 0 means the candidate has higher PSNR at equal rate (better).
- BD-RATE (in percent) < 0 means the candidate uses less bitrate at equal PSNR (better).
"""

import math
from typing import List, Sequence, Tuple


class BDError(ValueError):
    pass


def _check_inputs(r: Sequence[float], p: Sequence[float], name: str) -> Tuple[List[float], List[float]]:
    if len(r) != len(p):
        raise BDError(f"{name}: len(R)={len(r)} != len(PSNR)={len(p)}")
    if len(r) < 2:
        raise BDError(f"{name}: need at least 2 points, got {len(r)}")
    rr: List[float] = []
    pp: List[float] = []
    for ri, pi in zip(r, p):
        if not math.isfinite(ri) or ri <= 0:
            raise BDError(f"{name}: rates must be finite and > 0, got {ri}")
        if not math.isfinite(pi):
            raise BDError(f"{name}: PSNR must be finite (inf not supported by poly fit), got {pi}")
        rr.append(float(ri))
        pp.append(float(pi))
    return rr, pp


def _pchip_slopes(x: List[float], y: List[float]) -> List[float]:
    n = len(x)
    if n == 2:
        m = (y[1] - y[0]) / (x[1] - x[0])
        return [m, m]
    h = [x[i + 1] - x[i] for i in range(n - 1)]
    delta = [(y[i + 1] - y[i]) / h[i] for i in range(n - 1)]
    d = [0.0] * n
    for i in range(1, n - 1):
        if delta[i - 1] * delta[i] <= 0.0:
            d[i] = 0.0
        else:
            w1 = 2.0 * h[i] + h[i - 1]
            w2 = h[i] + 2.0 * h[i - 1]
            d[i] = (w1 + w2) / (w1 / delta[i - 1] + w2 / delta[i])

    def edge(h0: float, h1: float, m0: float, m1: float) -> float:
        val = ((2.0 * h0 + h1) * m0 - h0 * m1) / (h0 + h1)
        if (val < 0.0 and m0 >= 0.0) or (val > 0.0 and m0 <= 0.0):
            return 0.0
        if ((m0 < 0.0 < m1) or (m1 < 0.0 < m0)) and abs(val) > abs(3.0 * m0):
            return 3.0 * m0
        return val

    d[0] = edge(h[0], h[1], delta[0], delta[1])
    d[-1] = edge(h[-1], h[-2], delta[-1], delta[-2])
    return d


def _pchip_integrate_interval(
    x: List[float], y: List[float], slopes: List[float], lo: float, hi: float
) -> float:
    total = 0.0
    for i in range(len(x) - 1):
        a = max(x[i], lo)
        b = min(x[i + 1], hi)
        if b <= a:
            continue
        h = x[i + 1] - x[i]
        y0, y1 = y[i], y[i + 1]
        m0, m1 = slopes[i], slopes[i + 1]
        c0 = y0
        c1 = h * m0
        c2 = 3.0 * (y1 - y0) - 2.0 * h * m0 - h * m1
        c3 = 2.0 * (y0 - y1) + h * m0 + h * m1

        def F(u: float) -> float:
            return u * (c0 + u * (c1 / 2.0 + u * (c2 / 3.0 + u * (c3 / 4.0))))

        ua = (a - x[i]) / h
        ub = (b - x[i]) / h
        total += (F(ub) - F(ua)) * h
    return total


def _solve_linear(matrix: List[List[float]], rhs: List[float]) -> List[float]:
    n = len(rhs)
    a = [list(row) + [rhs[i]] for i, row in enumerate(matrix)]
    for col in range(n):
        pivot = max(range(col, n), key=lambda r: abs(a[r][col]))
        if abs(a[pivot][col]) < 1e-15:
            raise BDError("singular matrix in polynomial least-squares fit")
        a[col], a[pivot] = a[pivot], a[col]
        div = a[col][col]
        for j in range(col, n + 1):
            a[col][j] /= div
        for r in range(n):
            if r != col:
                factor = a[r][col]
                for j in range(col, n + 1):
                    a[r][j] -= factor * a[col][j]
    return [a[i][n] for i in range(n)]


def _polyfit_integrate_interval(
    x: List[float], y: List[float], degree: int, lo: float, hi: float
) -> float:
    mean = sum(x) / len(x)
    span = max(x) - min(x)
    scale = span / 2.0 if span > 0 else 1.0
    u = [(xi - mean) / scale for xi in x]
    ncoef = degree + 1
    normal = [[0.0] * ncoef for _ in range(ncoef)]
    rhs = [0.0] * ncoef
    for ui, yi in zip(u, y):
        powers = [ui ** k for k in range(2 * degree + 1)]
        for i in range(ncoef):
            rhs[i] += powers[i] * yi
            for j in range(ncoef):
                normal[i][j] += powers[i + j]
    coeffs = _solve_linear(normal, rhs)

    def F(u_val: float) -> float:
        return sum(coeffs[k] * (u_val ** (k + 1)) / (k + 1) for k in range(ncoef))

    ua = (lo - mean) / scale
    ub = (hi - mean) / scale
    return (F(ub) - F(ua)) * scale


def _prepare_series(r: Sequence[float], y: Sequence[float], x_label: str, y_label: str):
    rr, yy = _check_inputs(r, y, x_label)
    pairs = sorted(zip(rr, yy), key=lambda t: t[0])
    xs = [p[0] for p in pairs]
    ys = [p[1] for p in pairs]
    for i in range(len(xs) - 1):
        if xs[i + 1] - xs[i] <= 1e-12 * max(1.0, abs(xs[i])):
            raise BDError(f"{x_label}: duplicate x values ({xs[i]}) are not supported")
    return xs, ys


def _integral_over_overlap(
    r1: Sequence[float],
    y1: Sequence[float],
    r2: Sequence[float],
    y2: Sequence[float],
    method: str,
    degree: int,
) -> Tuple[float, float, float]:
    xs1, ys1 = _prepare_series(r1, y1, "r1", "y1")
    xs2, ys2 = _prepare_series(r2, y2, "r2", "y2")

    if method == "poly3":
        d = degree
        if len(xs1) < d + 1 or len(xs2) < d + 1:
            raise BDError(f"poly3 requires >= {d + 1} points, got {len(xs1)} and {len(xs2)}")
    elif method != "pchip":
        raise BDError(f"unknown method '{method}' (expected 'pchip' or 'poly3')")

    lo = max(min(xs1), min(xs2))
    hi = min(max(xs1), max(xs2))
    if hi - lo <= 1e-6:
        raise BDError(
            f"no overlap in integration domain: [{min(xs1):.4f},{max(xs1):.4f}] vs "
            f"[{min(xs2):.4f},{max(xs2):.4f}]"
        )

    if method == "pchip":
        int1 = _pchip_integrate_interval(xs1, ys1, _pchip_slopes(xs1, ys1), lo, hi)
        int2 = _pchip_integrate_interval(xs2, ys2, _pchip_slopes(xs2, ys2), lo, hi)
    else:
        int1 = _polyfit_integrate_interval(xs1, ys1, d, lo, hi)
        int2 = _polyfit_integrate_interval(xs2, ys2, d, lo, hi)
    return int1, int2, hi - lo


def bd_psnr(
    r1: Sequence[float],
    psnr1: Sequence[float],
    r2: Sequence[float],
    psnr2: Sequence[float],
    method: str = "pchip",
    min_psnr_overlap: float = 0.5,
) -> float:
    _check_inputs(r1, psnr1, "curve1")
    _check_inputs(r2, psnr2, "curve2")
    _check_psnr_overlap(psnr1, psnr2, min_psnr_overlap)
    lr1 = [math.log(v) for v in r1]
    lr2 = [math.log(v) for v in r2]
    int1, int2, width = _integral_over_overlap(lr1, psnr1, lr2, psnr2, method, 3)
    return (int2 - int1) / width


def _check_psnr_overlap(psnr1: Sequence[float], psnr2: Sequence[float], min_width: float = 0.5) -> None:
    lo = max(min(psnr1), min(psnr2))
    hi = min(max(psnr1), max(psnr2))
    if hi - lo < min_width:
        raise BDError(
            f"PSNR overlap width {hi - lo:.4f} dB < {min_width} dB; adjust QP points "
            f"(overlap [{lo:.3f}, {hi:.3f}])"
        )


def bd_rate(
    r1: Sequence[float],
    psnr1: Sequence[float],
    r2: Sequence[float],
    psnr2: Sequence[float],
    method: str = "pchip",
    min_psnr_overlap: float = 0.5,
) -> float:
    _check_inputs(r1, psnr1, "curve1")
    _check_inputs(r2, psnr2, "curve2")
    _check_psnr_overlap(psnr1, psnr2, min_psnr_overlap)
    lr1 = [math.log(v) for v in r1]
    lr2 = [math.log(v) for v in r2]
    int1, int2, width = _integral_over_overlap(psnr1, lr1, psnr2, lr2, method, 3)
    avg_exp_diff = (int2 - int1) / width
    return (math.exp(avg_exp_diff) - 1.0) * 100.0


BD_PSNR = bd_psnr
BD_RATE = bd_rate
