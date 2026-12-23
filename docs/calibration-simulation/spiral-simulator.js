'use strict';
// Spiral Find Anchors design study (quasi-static, 2-D, XY-plane anchor distances), in plain Node.
//
// It compares a continuous outward spiral (belts kept tight the whole time, anchors re-solved every few seconds)
// with the stop-and-measure grid, under the arm behaviour measured in docs/arm-behavior.md and BeltPull.h:
//  - belt stretch: EA = 69,850 N, measured (BeltGeometry.h), so compliance = beltLength * g / EA
//  - current -> tension only holds while a belt is reeling in; arms differ by ~+-1.5 kg; stick-slip sawtooth
//  - trailing (paying-out) belts cannot be tension-controlled: they are position-controlled, and their
//    tension is whatever statics (the pulling belts + sled friction) makes it
// Not modelled (same for both methods): z / arm-length / belt-end-extension model errors, frame flex, dynamics
// beyond the quasi-static force balance, sag.
//
// This is the study the firmware's design came from, not a port of it: the machine runs SpiralSweep, SpiralSolver,
// MovingPull and SpiralFindAnchors (firmware/FluidNC/src/Maslow), which add role hysteresis, bumpless handovers and
// planning from the fitted sled position, and are tested natively against a virtual machine
// (firmware/FluidNC/tests/test_unit/Spiral*). Runs:
//   node spiral-simulator-compare.js m4 16 base,pessimistic    spiral variants vs the balanced grid
//   node spiral-simulator-ablation.js m4 12                    which error sources limit each method

const G = 9.81;

// ---------------- RNG ----------------
function makeRng(seed) {
    let a = seed >>> 0;
    const u = () => {
        a = (a + 0x6d2b79f5) >>> 0;
        let t = a;
        t = Math.imul(t ^ (t >>> 15), t | 1);
        t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
        return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
    };
    let spare = null;
    const g = () => {
        if (spare !== null) {
            const s = spare;
            spare = null;
            return s;
        }
        let x, y, s;
        do {
            x = 2 * u() - 1;
            y = 2 * u() - 1;
            s = x * x + y * y;
        } while (s >= 1 || s === 0);
        const m = Math.sqrt((-2 * Math.log(s)) / s);
        spare = y * m;
        return x * m;
    };
    return { u, g };
}

// ---------------- geometry ----------------
// Params as in the firmware: [tlX, tlY, trX, trY, brX]; BL = (0,0), BR = (brX, 0). Arm order TL, TR, BL, BR.
const anchorsOf = (P) => [{ x: P[0], y: P[1] }, { x: P[2], y: P[3] }, { x: 0, y: 0 }, { x: P[4], y: 0 }];
const dist = (p, a) => Math.hypot(p.x - a.x, p.y - a.y);
function centerOf(P) {
    const A = anchorsOf(P);
    return { x: (A[0].x + A[1].x + A[2].x + A[3].x) / 4, y: (A[0].y + A[1].y + A[2].y + A[3].y) / 4 };
}
function frameSize(P) {
    const A = anchorsOf(P);
    return { w: (A[1].x - A[0].x + A[3].x - A[2].x) / 2, h: (A[0].y - A[2].y + A[1].y - A[3].y) / 2 };
}
function unitToward(p, A) {
    return A.map((a) => {
        const dx = a.x - p.x, dy = a.y - p.y, d = Math.hypot(dx, dy);
        return { x: dx / d, y: dy / d };
    });
}

// Least-squares sled position from four anchor distances (Gauss-Newton, like estimateSledPosition())
function solvePosition(m, A, init) {
    let x = init ? init.x : (A[0].x + A[1].x) / 2;
    let y = init ? init.y : (A[0].y + A[1].y) / 4;
    for (let it = 0; it < 30; it++) {
        let hxx = 0, hxy = 0, hyy = 0, gx = 0, gy = 0;
        for (let j = 0; j < 4; j++) {
            const dx = x - A[j].x, dy = y - A[j].y;
            const d = Math.sqrt(dx * dx + dy * dy) + 1e-12;
            const r = d - m[j], jx = dx / d, jy = dy / d;
            hxx += jx * jx;
            hxy += jx * jy;
            hyy += jy * jy;
            gx += jx * r;
            gy += jy * r;
        }
        const det = hxx * hyy - hxy * hxy;
        const sx = (hyy * gx - hxy * gy) / det, sy = (hxx * gy - hxy * gx) / det;
        x -= sx;
        y -= sy;
        if (Math.abs(sx) + Math.abs(sy) < 1e-8) break;
    }
    return { x, y };
}

// ---------------- small linear algebra ----------------
function solveN(Ain, bin) {
    const n = bin.length, A = Ain.map((r) => r.slice()), b = bin.slice();
    for (let c = 0; c < n; c++) {
        let p = c;
        for (let r = c + 1; r < n; r++) if (Math.abs(A[r][c]) > Math.abs(A[p][c])) p = r;
        if (Math.abs(A[p][c]) < 1e-14) return null;
        [A[c], A[p]] = [A[p], A[c]];
        [b[c], b[p]] = [b[p], b[c]];
        for (let r = c + 1; r < n; r++) {
            const f = A[r][c] / A[c][c];
            for (let k = c; k < n; k++) A[r][k] -= f * A[c][k];
            b[r] -= f * b[c];
        }
    }
    const x = new Array(n).fill(0);
    for (let r = n - 1; r >= 0; r--) {
        let s = b[r];
        for (let k = r + 1; k < n; k++) s -= A[r][k] * x[k];
        x[r] = s / A[r][r];
    }
    return x;
}
function invertN(A) {
    const n = A.length, cols = [];
    for (let i = 0; i < n; i++) {
        const e = new Array(n).fill(0);
        e[i] = 1;
        const c = solveN(A, e);
        if (!c) return null;
        cols.push(c);
    }
    return A.map((_, r) => cols.map((c) => c[r]));
}
const zeros55 = () => [0, 1, 2, 3, 4].map(() => [0, 0, 0, 0, 0]);

// ---------------- anchor solver ----------------
// Variable projection: every sample's sled position is re-fitted to the current anchors, so only the five
// anchor parameters are iterated, through the same Schur-complement (reduced) normal equations the firmware's
// recomputeAnchorsWithLevenbergMarquardt() builds. No per-sample parameters are stored except a warm start.
// Which anchor parameters each belt's residual depends on: TL -> 0,1; TR -> 2,3; BL -> none; BR -> 4 (x only)
const PCOL = [[0, 1], [2, 3], [], [4]];
// Optional tension-error parameters after the five anchor ones (nb = 4 or 8): b_k, a constant error in arm k's
// current -> tension relation, and d_k, its drift per 1000 s. A sample carries K (4x4, row-major): how each belt's
// tension responds to each arm's error. A belt pulling at a set current gets its own error; a position-controlled
// belt gets the others' errors through the force balance. Its measured length is then short by c_j * (K e)_j.
function reducedSystem(samples, P, positions, nb, prior) {
    const np = 5 + nb, A = anchorsOf(P);
    const S = Array.from({ length: np }, () => new Array(np).fill(0)), g = new Array(np).fill(0);
    const ja = new Float64Array(4 * np), W = new Float64Array(2 * np), ga = new Float64Array(np), meff = [0, 0, 0, 0];
    let ssr = 0;
    for (let k = 0; k < samples.length; k++) {
        const smp = samples[k];
        for (let j = 0; j < 4; j++) {
            let corr = 0;
            if (nb > 0) for (let q = 0; q < 4; q++) corr += smp.K[j * 4 + q] * (P[5 + q] + (nb > 4 ? smp.tau * P[9 + q] : 0));
            meff[j] = smp.m[j] + (nb > 0 ? smp.c[j] * corr : 0);
        }
        const s = solvePosition(meff, A, positions[k]);
        positions[k] = s;
        ja.fill(0);
        W.fill(0);
        ga.fill(0);
        let v00 = 0, v01 = 0, v11 = 0, gs0 = 0, gs1 = 0;
        for (let j = 0; j < 4; j++) {
            const dx = s.x - A[j].x, dy = s.y - A[j].y, d = Math.sqrt(dx * dx + dy * dy) + 1e-12;
            const ux = dx / d, uy = dy / d, r = d - meff[j], row = j * np;
            v00 += ux * ux;
            v01 += ux * uy;
            v11 += uy * uy;
            gs0 += ux * r;
            gs1 += uy * r;
            ssr += r * r;
            const cols = PCOL[j];
            for (let c = 0; c < cols.length; c++) ja[row + cols[c]] = c === 0 ? -ux : -uy;
            if (nb > 0)
                for (let q = 0; q < 4; q++) {
                    const v = -smp.c[j] * smp.K[j * 4 + q];
                    ja[row + 5 + q] = v;
                    if (nb > 4) ja[row + 9 + q] = v * smp.tau;
                }
            for (let a = 0; a < np; a++) {
                const jv = ja[row + a];
                if (jv === 0) continue;
                W[a * 2] += jv * ux;
                W[a * 2 + 1] += jv * uy;
                ga[a] += jv * r;
                for (let b = 0; b < np; b++) S[a][b] += jv * ja[row + b];
            }
        }
        const det = v00 * v11 - v01 * v01, i00 = v11 / det, i01 = -v01 / det, i11 = v00 / det;
        for (let a = 0; a < np; a++) {
            const w0 = W[a * 2] * i00 + W[a * 2 + 1] * i01, w1 = W[a * 2] * i01 + W[a * 2 + 1] * i11;
            g[a] += ga[a] - (w0 * gs0 + w1 * gs1);
            for (let b = 0; b < np; b++) S[a][b] -= w0 * W[b * 2] + w1 * W[b * 2 + 1];
        }
    }
    const dataSsr = ssr;
    // the tension errors are small and only weakly observable: a prior keeps them near zero unless the data disagree
    for (let a = 5; a < np; a++) {
        const w = a < 9 ? prior.wb : prior.wd;
        S[a][a] += w * w;
        g[a] += w * w * P[a];
        ssr += w * w * P[a] * P[a];
    }
    return { S, g, ssr, dataSsr };
}

function solveAnchors(samples, P0, opts = {}) {
    const maxIt = opts.maxIt ?? 60, nb = opts.nb ?? 0;
    const prior = opts.prior ?? { wb: 0.15 / 2, wd: 0.15 / 2 }; // 0.15 mm of residual per 2 kg
    let P = P0.slice(0, 5 + nb);
    while (P.length < 5 + nb) P.push(0);
    let positions = samples.map((s) => s.warm || null);
    let sys = reducedSystem(samples, P, positions, nb, prior);
    let lambda = 1e-3, it = 0, converged = false;
    for (; it < maxIt; it++) {
        const M = sys.S.map((row, a) => row.map((v, b) => v + (a === b ? lambda * Math.max(sys.S[a][a], 1e-9) : 0)));
        const step = solveN(
            M,
            sys.g.map((v) => -v)
        );
        if (!step) {
            lambda *= 10;
            continue;
        }
        const Pn = P.map((v, i) => v + step[i]);
        const posN = positions.map((p) => (p ? { x: p.x, y: p.y } : null));
        const sysN = reducedSystem(samples, Pn, posN, nb, prior);
        if (sysN.ssr < sys.ssr) {
            P = Pn;
            positions = posN;
            sys = sysN;
            lambda = Math.max(lambda * 0.1, 1e-12);
            if (Math.hypot(...step) < 1e-4) {
                converged = true;
                break;
            }
        } else {
            lambda *= 10;
            if (lambda > 1e12) {
                converged = true; // no further decrease possible: at the minimum to numerical precision
                break;
            }
        }
    }
    samples.forEach((s, k) => (s.warm = positions[k]));
    const n = samples.length, dof = Math.max(2 * n - 5 - nb, 1), sigma2 = sys.dataSsr / dof;
    const Sinv = invertN(sys.S);
    return {
        P: P.slice(0, 5),
        extra: P.slice(5),
        rms: Math.sqrt(sys.dataSsr / (4 * n)),
        cov: Sinv ? Sinv.slice(0, 5).map((r) => r.slice(0, 5).map((v) => v * sigma2)) : null,
        converged,
        iterations: it,
    };
}

// ---------------- error metrics ----------------
// "Move to q" error when the machine uses anchors estP but the real anchors are trueP, over a work area,
// after removing the best-fit rigid motion (a shift/rotation of the whole work is not a part error).
function distortion(trueP, estP, area) {
    const A = anchorsOf(trueP), Ah = anchorsOf(estP), c = centerOf(estP);
    const pts = [], errs = [], nx = 13, ny = 9;
    for (let i = 0; i < nx; i++)
        for (let j = 0; j < ny; j++) {
            const q = { x: c.x + (i / (nx - 1) - 0.5) * area.w, y: c.y + (j / (ny - 1) - 0.5) * area.h };
            const p = solvePosition(
                Ah.map((a) => dist(q, a)),
                A,
                q
            );
            pts.push(q);
            errs.push({ x: p.x - q.x, y: p.y - q.y });
        }
    const n = pts.length;
    const qb = { x: pts.reduce((s, q) => s + q.x, 0) / n, y: pts.reduce((s, q) => s + q.y, 0) / n };
    const eb = { x: errs.reduce((s, e) => s + e.x, 0) / n, y: errs.reduce((s, e) => s + e.y, 0) / n };
    let num = 0, den = 0;
    pts.forEach((q, k) => {
        const dx = q.x - qb.x, dy = q.y - qb.y;
        num += -dy * (errs[k].x - eb.x) + dx * (errs[k].y - eb.y);
        den += dx * dx + dy * dy;
    });
    const w = num / den;
    let ss = 0, mx = 0;
    pts.forEach((q, k) => {
        const dx = q.x - qb.x, dy = q.y - qb.y;
        const e = Math.hypot(errs[k].x - eb.x + w * dy, errs[k].y - eb.y - w * dx);
        ss += e * e;
        mx = Math.max(mx, e);
    });
    return { rms: Math.sqrt(ss / n), max: mx };
}
const anchorErr = (trueP, estP) => Math.hypot(...trueP.map((v, i) => v - estP[i]));

// Linearised "move to q" error from an anchor error dP: dp = M dP (used to gate how far the spiral may grow)
function predictedMoveSigma(P, cov, q) {
    const A = anchorsOf(P);
    const n = A.map((a) => {
        const dx = q.x - a.x, dy = q.y - a.y, d = Math.hypot(dx, dy);
        return { x: dx / d, y: dy / d };
    });
    let hxx = 0, hxy = 0, hyy = 0;
    n.forEach((v) => ((hxx += v.x * v.x), (hxy += v.x * v.y), (hyy += v.y * v.y)));
    const det = hxx * hyy - hxy * hxy, H = [[hyy / det, -hxy / det], [-hxy / det, hxx / det]];
    const N = [[0, 0, 0, 0, 0], [0, 0, 0, 0, 0]];
    const add = (i, cx, cy) => {
        const v = n[i];
        if (cx !== null) (N[0][cx] += v.x * v.x), (N[1][cx] += v.y * v.x);
        if (cy !== null) (N[0][cy] += v.x * v.y), (N[1][cy] += v.y * v.y);
    };
    add(0, 0, 1);
    add(1, 2, 3);
    add(3, 4, null);
    const M = [0, 1].map((r) => [0, 1, 2, 3, 4].map((c) => -(H[r][0] * N[0][c] + H[r][1] * N[1][c])));
    let tr = 0;
    for (let r = 0; r < 2; r++) for (let a = 0; a < 5; a++) for (let b = 0; b < 5; b++) tr += M[r][a] * cov[a][b] * M[r][b];
    return Math.sqrt(Math.max(tr, 0));
}

// ---------------- belts ----------------
const compliance = (D, cfg, EA) => (Math.max(D - cfg.armExt, 0) * G) / EA; // mm of stretch per kg
// T_i u_i + T_j u_j = (fx, fy)
function solve2(ui, uj, fx, fy) {
    const det = ui.x * uj.y - ui.y * uj.x;
    return [(fx * uj.y - fy * uj.x) / det, (ui.x * fy - ui.y * fx) / det];
}
const clampT = (t, cfg) => Math.min(Math.max(t, 0.5 * cfg.T0), 1.6 * cfg.T0);
// planBalancedPull() for a horizontal machine: all four belts, zero net force, tensions nearest T0
function planBalanced(u, t0) {
    let a = 0, b = 0, c = 0, sx = 0, sy = 0;
    u.forEach((v) => ((a += v.x * v.x), (b += v.x * v.y), (c += v.y * v.y), (sx += v.x), (sy += v.y)));
    const det = a * c - b * b, vx = (c * sx - b * sy) / det, vy = (a * sy - b * sx) / det;
    return u.map((v) => Math.min(Math.max(t0 * (1 - (v.x * vx + v.y * vy)), 0.5 * t0), 1.6 * t0));
}
// Encoder reading: the distance less the stretch relative to T0 (the tension at which "true" is defined)
function readBelts(p, A, T, cfg, rate) {
    return A.map((a, i) => {
        const D = dist(p, a);
        let v = D - compliance(D, cfg, cfg.EA) * (T[i] - cfg.T0);
        if (rate) v += (rate[i] * cfg.skewMs[i]) / 1000; // encoders are read one after another
        return Math.round(v / cfg.quantum) * cfg.quantum;
    });
}
// Stretch compensation with the tensions the machine planned (it never knows the real ones)
const compensate = (m, Tplan, cfg, EAest) => m.map((v, i) => v + compliance(v, cfg, EAest) * (Tplan[i] - cfg.T0));

// ---------------- spiral method ----------------
function runSpiral(trueP, initP, cfg, rng, trace) {
    const A = anchorsOf(trueP);
    let estP = initP.slice(), kinP = initP.slice(), cov = null, estX = [];
    const nb = cfg.estimateBias || 0;
    const c0 = centerOf(initP), f0 = frameSize(initP);
    const ax = (cfg.extent / 2) * f0.w, ay = (cfg.extent / 2) * f0.h;
    const rho0 = Math.min(cfg.r0 / Math.min(ax, ay), 0.6);
    const outRevs = cfg.outBack ? cfg.revs / 2 : cfg.revs;
    const pitch = (1 - rho0) / outRevs; // rho per revolution
    const EAest = cfg.EA * (1 + cfg.eaErr * rng.g());
    const frictionEst = cfg.frictionEst === 'unknown' ? 0 : cfg.friction * (1 + cfg.frictionErr * rng.g());
    const bias = [0, 1, 2, 3].map(() => cfg.biasKg * rng.g());
    const drift = [0, 0, 0, 0];
    const ssPhase = [0, 1, 2, 3].map(() => rng.u());

    const pathPoint = (th, rho) => ({ x: c0.x + rho * ax * Math.cos(th), y: c0.y + rho * ay * Math.sin(th) });
    let theta = -Math.PI / 2, rho = rho0, phase = 'out', ringLeft = 2 * Math.PI, dirSign = 1;
    let rhoAllowed = cfg.gate ? Math.min(rho0 + 0.1, 1) : 1;
    let p = solvePosition(
        anchorsOf(kinP).map((a) => dist(pathPoint(theta, rho), a)),
        A,
        null
    );
    const samples = [];
    let win = null, t = 0, nextSolve = cfg.resolveEvery, nextTrace = 0;
    const roles = [null, null, null, null], roleStart = [0, 0, 0, 0];
    let heldLap = 0, forcedGrowth = 0, heldErrSq = 0, heldErrN = 0;
    let steps = 0, accepted = 0, bad13 = 0, slack = 0, takeUp = 0, heldAtGate = 0, pathLen = 0;
    const Tmax = [0, 0, 0, 0], Tmin = [1e9, 1e9, 1e9, 1e9];

    const flush = () => {
        if (win && win.n >= cfg.minWinSamples) {
            const m = win.m.map((v) => v / win.n), Tp = win.T.map((v) => v / win.n);
            const mc = cfg.compensate ? compensate(m, Tp, cfg, EAest) : m;
            samples.push({ m: mc, K: win.K.map((v) => v / win.n), tau: win.tau / win.n, c: mc.map((v) => compliance(v, cfg, EAest)) });
        }
        win = null;
    };

    while (true) {
        // advance along the path by speed * dt (arc length)
        const ds = cfg.speed * cfg.dt;
        const dpdth = Math.hypot(rho * ax * Math.sin(theta), rho * ay * Math.cos(theta)) + 1e-9;
        const dth = ds / dpdth;
        theta += dirSign * dth;
        if (phase === 'out') {
            const want = rho + (pitch * dth) / (2 * Math.PI);
            if (want > rhoAllowed) {
                heldAtGate += cfg.dt;
                heldLap += dth;
                // circling one ring adds little (it is the spread of positions that pins the anchors down) and lets
                // slow tension drift accumulate, so the gate may hold the spiral for one lap at most
                if (heldLap > 2 * Math.PI) (rhoAllowed = Math.min(rhoAllowed + 0.05, 1)), (heldLap = 0), forcedGrowth++;
            } else heldLap = 0;
            rho = Math.min(want, rhoAllowed, 1);
            if (rho >= 1) phase = 'ring';
        } else if (phase === 'ring') {
            ringLeft -= dth;
            if (ringLeft <= 0) {
                if (!cfg.outBack) break;
                phase = 'back';
                dirSign = -1;
                rho = 1 - pitch / 2; // interleave with the way out
            }
        } else {
            rho -= (pitch * dth) / (2 * Math.PI);
            if (rho <= rho0) break;
        }
        t += cfg.dt;
        steps++;
        pathLen += ds;
        if (t > cfg.maxTimeS) break; // the gate never let the spiral finish

        // where the sled goes: the machine commands lengths from its current anchors
        const xd = pathPoint(theta, rho);
        const Ak = anchorsOf(kinP);
        const pNew = solvePosition(
            Ak.map((a) => dist(xd, a)),
            A,
            p
        );
        const vel = { x: (pNew.x - p.x) / cfg.dt, y: (pNew.y - p.y) / cfg.dt };
        const spd = Math.hypot(vel.x, vel.y) || 1e-9;
        const vh = { x: vel.x / spd, y: vel.y / spd };
        const D0 = A.map((a) => dist(p, a));
        p = pNew;
        const D1 = A.map((a) => dist(p, a));
        const rate = D1.map((d, i) => (d - D0[i]) / cfg.dt);

        // roles: the two belts getting longer fastest are position-controlled (paid out), the other two are
        // reeled in at a set current (rate < 0 = getting shorter)
        const order = [0, 1, 2, 3].sort((i, j) => rate[i] - rate[j]);
        const cur = [order[0], order[1]], pos = [order[2], order[3]];
        const config13 = rate[order[1]] > 0.02 * cfg.speed; // a pulling belt would have to pay out
        for (const i of [0, 1, 2, 3]) {
            const r = cur.includes(i) ? 'cur' : 'pos';
            if (roles[i] !== r) (roles[i] = r), (roleStart[i] = D1[i]);
        }

        // the machine's plan, from its own anchors at its own idea of the position
        const uh = unitToward(xd, Ak);
        const F = cfg.friction, Fh = frictionEst;
        let [tc0, tc1] = solve2(
            uh[cur[0]],
            uh[cur[1]],
            Fh * vh.x - cfg.T0 * (uh[pos[0]].x + uh[pos[1]].x),
            Fh * vh.y - cfg.T0 * (uh[pos[0]].y + uh[pos[1]].y)
        );
        tc0 = clampT(tc0, cfg);
        tc1 = clampT(tc1, cfg);
        const [tp0, tp1] = solve2(
            uh[pos[0]],
            uh[pos[1]],
            Fh * vh.x - tc0 * uh[cur[0]].x - tc1 * uh[cur[1]].x,
            Fh * vh.y - tc0 * uh[cur[0]].y - tc1 * uh[cur[1]].y
        );
        const Tplan = [0, 0, 0, 0];
        Tplan[cur[0]] = tc0;
        Tplan[cur[1]] = tc1;
        Tplan[pos[0]] = tp0;
        Tplan[pos[1]] = tp1;

        // what really happens: pulling belts at their current's tension (+ arm bias, drift, stick-slip),
        // position-controlled belts at whatever the true statics and the true friction give
        const T = [0, 0, 0, 0];
        for (let i = 0; i < 4; i++) drift[i] += cfg.driftKg * Math.sqrt(cfg.dt / 60) * rng.g();
        for (const i of cur) {
            ssPhase[i] += Math.max(0, -rate[i] * cfg.dt) / cfg.ssLength;
            const saw = cfg.ssAmp * (2 * (ssPhase[i] % 1) - 1);
            T[i] = Tplan[i] + bias[i] + drift[i] + saw + cfg.whiteKg * rng.g();
        }
        const u = unitToward(p, A);
        const [ta, tb] = solve2(
            u[pos[0]],
            u[pos[1]],
            F * vh.x - T[cur[0]] * u[cur[0]].x - T[cur[1]] * u[cur[1]].x,
            F * vh.y - T[cur[0]] * u[cur[0]].y - T[cur[1]] * u[cur[1]].y
        );
        T[pos[0]] = ta;
        T[pos[1]] = tb;
        const m = readBelts(p, A, T, cfg, rate);

        // data-quality gate
        let ok = true;
        if (config13) (ok = false), bad13++;
        if (T.some((x) => x < cfg.minTension)) (ok = false), slack++;
        let takingUp = false;
        for (const i of cur) if (roleStart[i] - D1[i] < cfg.gateLeadMm) takingUp = true; // pulling belt still taking up
        if (takingUp) (ok = false), takeUp++;
        if (phase === 'back' && cfg.outBack === 'outOnlyData') ok = false;
        if (ok) {
            accepted++;
            for (const i of pos) (heldErrSq += (T[i] - Tplan[i]) ** 2), heldErrN++;
            for (let i = 0; i < 4; i++) (Tmax[i] = Math.max(Tmax[i], T[i])), (Tmin[i] = Math.min(Tmin[i], T[i]));
            if (!win) win = { m: [0, 0, 0, 0], T: [0, 0, 0, 0], K: new Array(16).fill(0), tau: 0, n: 0, len: 0 };
            for (let i = 0; i < 4; i++) (win.m[i] += m[i]), (win.T[i] += Tplan[i]);
            // how each belt's tension responds to an error in each arm's current -> tension relation (machine's geometry)
            for (const i of cur) win.K[i * 4 + i] += 1;
            for (const c of cur) {
                const [k0, k1] = solve2(uh[pos[0]], uh[pos[1]], uh[c].x, uh[c].y);
                win.K[pos[0] * 4 + c] -= k0;
                win.K[pos[1] * 4 + c] -= k1;
            }
            win.tau += t / 1000;
            win.n++;
            win.len += ds;
            if (win.len >= cfg.windowMm) flush();
        } else flush();

        // re-solve the anchors every few seconds from everything kept so far
        if (t >= nextSolve) {
            nextSolve += cfg.resolveEvery;
            if (samples.length >= 12) {
                const r = solveAnchors(samples, estP.concat(estX), { maxIt: cfg.onlineIt, nb });
                if (r.rms < 5) {
                    estP = r.P;
                    estX = r.extra;
                    cov = r.cov;
                }
                if (cfg.gate && cov) {
                    // grow the spiral only while the predicted move error on the next ring stays small
                    const cE = centerOf(estP);
                    while (rhoAllowed < 1) {
                        const rTest = Math.min(rhoAllowed + 0.05, 1);
                        let worst = 0;
                        for (let k = 0; k < 16; k++) {
                            const th = (k / 16) * 2 * Math.PI;
                            const q = { x: cE.x + rTest * ax * Math.cos(th), y: cE.y + rTest * ay * Math.sin(th) };
                            worst = Math.max(worst, predictedMoveSigma(estP, cov, q));
                        }
                        if (2 * cfg.covInflate * worst < cfg.gateMm) rhoAllowed = rTest;
                        else break;
                    }
                }
            }
        }
        for (let i = 0; i < 5; i++) kinP[i] += (estP[i] - kinP[i]) * Math.min(1, cfg.dt / cfg.blendS);

        if (trace && t >= nextTrace) {
            nextTrace += cfg.traceEvery;
            trace.push({
                t,
                rho,
                n: samples.length,
                anchorErr: anchorErr(trueP, estP),
                distortion: distortion(trueP, estP, cfg.area).rms,
                predicted: cov ? 2 * cfg.covInflate * predictedMoveSigma(estP, cov, pathPoint(0, 1)) : null,
            });
        }
    }
    flush();
    const r = solveAnchors(samples, estP.concat(estX), { maxIt: 100, nb });
    return {
        P: r.P,
        extra: r.extra,
        bias,
        rms: r.rms,
        timeS: t + cfg.centerS,
        pathM: pathLen / 1000,
        samples: samples.length,
        acceptedFrac: accepted / steps,
        bad13Frac: bad13 / steps,
        slackFrac: slack / steps,
        takeUpFrac: takeUp / steps,
        heldAtGateS: heldAtGate,
        forcedGrowth,
        heldTensionErrKg: Math.sqrt(heldErrSq / Math.max(heldErrN, 1)),
        Tmin,
        Tmax,
    };
}

// ---------------- stop-and-measure grid (the current Find Anchors) ----------------
// Port of generate_calibration_grid() in centred coordinates (auto-sized: 40 % of the frame, <= maxSpacing)
function gridPlan(estP, cfg) {
    const f = frameSize(estP);
    const gw = f.w * 0.4, gh = f.h * 0.4;
    let n = 9;
    for (const s of [3, 5, 7, 9])
        if (Math.max(gw / (s - 1), gh / (s - 1)) <= cfg.maxSpacing) {
            n = s;
            break;
        }
    const xs = gw / (n - 1), ys = gh / (n - 1), cycles = (n - 1) / 2;
    const pts = [[0, 0]], recompute = [];
    let maxX = 1, maxY = 1, cx = 0, cy = -1;
    while (maxX <= cycles) {
        while (cx > -maxX) pts.push([cx * xs, cy * ys]), cx--;
        while (cy < maxY) pts.push([cx * xs, cy * ys]), cy++;
        while (cx < maxX) pts.push([cx * xs, cy * ys]), cx++;
        while (cy > -maxY) pts.push([cx * xs, cy * ys]), cy--;
        pts.push([cx * xs, cy * ys]);
        recompute.push(6 + pts.length - 1);
        maxX++;
        maxY++;
        cy--;
    }
    pts.push([0, (cy + 1) * ys]);
    pts.push([0, 0]);
    recompute.push(6 + pts.length - 1);
    return { pts, recompute, n };
}

function runGrid(trueP, initP, cfg, rng, mode) {
    const A = anchorsOf(trueP);
    let estP = initP.slice(), estX = [];
    const nb = cfg.estimateBias || 0;
    const EAest = cfg.EA * (1 + cfg.eaErr * rng.g());
    const bias = [0, 1, 2, 3].map(() => cfg.biasKg * rng.g());
    const drift = [0, 0, 0, 0];
    const r = cfg.r0;
    let plan = { pts: [[0, 0], [r, 0], [r, r], [0, r], [-r, r], [-r, 0]], recompute: [5] };
    let t = 0, last = [0, 0];
    const samples = [];
    for (let k = 0; ; k++) {
        if (k >= plan.pts.length) break;
        const gp = plan.pts[k];
        const c = centerOf(estP);
        const xd = { x: c.x + gp[0], y: c.y + gp[1] };
        const Ah = anchorsOf(estP);
        const p = solvePosition(
            Ah.map((a) => dist(xd, a)),
            A,
            xd
        );
        const dtPoint = k <= 5 ? cfg.firstPointsS : cfg.pointS;
        t += dtPoint;
        for (let i = 0; i < 4; i++) drift[i] += cfg.driftKg * Math.sqrt(dtPoint / 60) * rng.g();
        const u = unitToward(p, A);
        let m, Tplan;
        if (mode === 'balanced') {
            // all four pulled together to force-balanced targets; three independent runs averaged
            Tplan = planBalanced(unitToward(xd, Ah), cfg.T0);
            m = [0, 0, 0, 0];
            for (let run = 0; run < cfg.balancedRuns; run++) {
                const T = Tplan.map((tp, i) => tp + bias[i] + drift[i] + cfg.staticRunKg * rng.g());
                readBelts(p, A, T, cfg, null).forEach((v, i) => (m[i] += v / cfg.balancedRuns));
            }
        } else {
            // classic: hold two belts, pull two to the current threshold; static friction left over is unknown
            const dx = gp[0] - last[0], dy = gp[1] - last[1];
            let hold, pull;
            if (k <= 5 || Math.abs(dy) >= Math.abs(dx)) [hold, pull] = dy >= 0 || k <= 5 ? [[0, 1], [2, 3]] : [[2, 3], [0, 1]];
            else [hold, pull] = dx < 0 ? [[0, 2], [1, 3]] : [[1, 3], [0, 2]];
            const T = [0, 0, 0, 0];
            for (const i of pull) T[i] = cfg.classicPullLo + (cfg.classicPullHi - cfg.classicPullLo) * rng.u() + bias[i] + drift[i];
            const ang = 2 * Math.PI * rng.u(), fs = cfg.staticFriction * rng.u();
            const [h0, h1] = solve2(
                u[hold[0]],
                u[hold[1]],
                -fs * Math.cos(ang) - T[pull[0]] * u[pull[0]].x - T[pull[1]] * u[pull[1]].x,
                -fs * Math.sin(ang) - T[pull[0]] * u[pull[0]].y - T[pull[1]] * u[pull[1]].y
            );
            T[hold[0]] = Math.max(h0, 0.5);
            T[hold[1]] = Math.max(h1, 0.5);
            m = readBelts(p, A, T, cfg, null);
            Tplan = [cfg.T0, cfg.T0, cfg.T0, cfg.T0]; // nothing to compensate with
        }
        const mc = cfg.compensate && mode === 'balanced' ? compensate(m, Tplan, cfg, EAest) : m;
        samples.push({ m: mc, K: [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1], tau: t / 1000, c: mc.map((v) => compliance(v, cfg, EAest)) });
        last = gp;
        if (plan.recompute.includes(k)) {
            const res = solveAnchors(samples, estP.concat(estX), { maxIt: 100, nb });
            if (res.rms < 5) (estP = res.P), (estX = res.extra);
            if (k === 5) {
                const g = gridPlan(estP, cfg);
                plan = { pts: plan.pts.concat(g.pts), recompute: [5].concat(g.recompute), n: g.n };
            }
        }
    }
    const res = solveAnchors(samples, estP.concat(estX), { maxIt: 100, nb });
    return { P: res.P, extra: res.extra, bias, rms: res.rms, timeS: t, samples: samples.length, grid: plan.n };
}

// ---------------- configuration ----------------
const MACHINES = {
    m4: {
        name: 'Maslow 4 default frame 4340 x 3230',
        W: 4340,
        H: 3230,
        armExt: 153.4,
        r0: 150, // the first ring of the current Find Anchors
        quantum: (22 * 1.9988) / 4096,
        area: { w: 2440, h: 1220 }, // a 4 x 8 sheet in the middle
    },
    mini: {
        name: 'Maslow Mini 705 x 1203',
        W: 705,
        H: 1203,
        armExt: 151,
        r0: 50,
        quantum: (35 * 2) / 4096,
        area: { w: 0.6 * 705, h: 0.6 * 1203 },
    },
};

const BASE = {
    T0: 9, // kg, the measuring tension tested with Maslow_Measure_Tension
    EA: 69850, // N, measured: 1860.6 mm of belt stretched 6.06 mm between 6.8 and 30.0 kg
    eaErr: 0.2, // how well we know EA (fraction, 1 sigma)
    biasKg: 1.5, // current -> tension table error per arm (docs/arm-behavior.md: arms agree within +-1-2 kg)
    driftKg: 0.3, // slow drift of the current->tension relation, kg per sqrt(minute) (gearbox warming)
    whiteKg: 0.3,
    ssAmp: 1.75, // stick-slip sawtooth half-amplitude on a reeling-in belt (breakaway 3-6 kg vs sliding)
    ssLength: 0.3, // mm of belt per stick-slip cycle
    staticRunKg: 1.0, // repeatability of one static balanced pull (arm-behavior.md: +-1 kg)
    balancedRuns: 3,
    classicPullLo: 10,
    classicPullHi: 16,
    staticFriction: 2.5, // kgf
    friction: 2.0, // kgf, sliding friction of an ~8 kg sled
    frictionErr: 0.35, // how well the machine knows it (fraction, 1 sigma)
    frictionEst: 'known',
    compensate: true, // correct stretch using the planned tensions
    minTension: 2,
    skewMs: [0, 1, 2, 3], // one encoder read per update() call
    speed: 15, // mm/s
    dt: 0.02,
    windowMm: 10,
    minWinSamples: 5,
    gateLeadMm: 1.0,
    resolveEvery: 4,
    onlineIt: 5,
    blendS: 2,
    estimateBias: 0, // 4: fit each arm's current -> tension error too; 8: and its drift per 1000 s
    extent: 0.4, // same 40 % of the frame as the grid
    revs: 4,
    outBack: false,
    gate: true,
    gateMm: 15, // predicted move error on the next ring (path accuracy, not calibration accuracy)
    covInflate: 2, // samples along a path are correlated: don't trust the formal covariance
    centerS: 40, // the first, static measurement at the centre
    traceEvery: 5,
    maxTimeS: 3600,
    maxSpacing: 260,
    firstPointsS: 40, // memory/calibration study: ~40 s per point for points 0-5, ~18 s after
    pointS: 18,
    initErr: 40, // mm, 1 sigma per anchor coordinate, left after the first centre measurement
    imperfection: 15, // mm, how far the real frame is from a rectangle
};

function trial(machineKey, overrides, seed, methods) {
    const mc = MACHINES[machineKey];
    const cfg = Object.assign({}, BASE, mc, overrides);
    const rg = makeRng(seed * 7919 + 1);
    const e = cfg.imperfection;
    const trueP = [e * rg.g(), mc.H + e * rg.g(), mc.W + e * rg.g(), mc.H + e * rg.g(), mc.W + e * rg.g()];
    const initP = trueP.map((v) => v + cfg.initErr * rg.g());
    const out = {};
    for (const [name, fn] of Object.entries(methods)) {
        const res = fn(trueP, initP, cfg, makeRng(seed * 104729 + 17));
        const d = distortion(trueP, res.P, cfg.area);
        out[name] = Object.assign(res, { distRms: d.rms, distMax: d.max, anchorErr: anchorErr(trueP, res.P) });
    }
    return out;
}

module.exports = {
    makeRng,
    anchorsOf,
    solvePosition,
    solveAnchors,
    distortion,
    runSpiral,
    runGrid,
    gridPlan,
    trial,
    MACHINES,
    BASE,
    readBelts,
    compliance,
    planBalanced,
};
