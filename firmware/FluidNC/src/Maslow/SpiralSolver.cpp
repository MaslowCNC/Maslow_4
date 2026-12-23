// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#include "SpiralSolver.h"

#include <algorithm>
#include <cmath>

namespace {
    constexpr double LAMBDA_START   = 1e-3;
    constexpr double LAMBDA_UP      = 10;
    constexpr double LAMBDA_DOWN    = 0.1;
    constexpr double LAMBDA_MAX     = 1e12;
    constexpr double LAMBDA_MIN     = 1e-12;
    constexpr double STEP_DONE_MM   = 1e-3;  // an anchor step this small: converged
    constexpr int    FIT_ITERATIONS = 10;
    constexpr float  FIT_DONE_MM    = 1e-3f;
    // Weighing the readings again converges more slowly than the plain fit it starts from
    constexpr int   ROBUST_ITERATIONS = 20;
    constexpr float ROBUST_DONE_MM    = 5e-3f;

    // Gaussian elimination with partial pivoting. A (n x n, row-major) and b are overwritten; the solution is left in b.
    bool solveInPlace(double* A, double* b, int n) {
        for (int c = 0; c < n; c++) {
            int p = c;
            for (int r = c + 1; r < n; r++) {
                if (std::fabs(A[r * n + c]) > std::fabs(A[p * n + c])) {
                    p = r;
                }
            }
            if (std::fabs(A[p * n + c]) < 1e-14) {
                return false;
            }
            if (p != c) {
                for (int k = 0; k < n; k++) {
                    std::swap(A[c * n + k], A[p * n + k]);
                }
                std::swap(b[c], b[p]);
            }
            for (int r = c + 1; r < n; r++) {
                const double f = A[r * n + c] / A[c * n + c];
                if (f == 0) {
                    continue;
                }
                for (int k = c; k < n; k++) {
                    A[r * n + k] -= f * A[c * n + k];
                }
                b[r] -= f * b[c];
            }
        }
        for (int r = n - 1; r >= 0; r--) {
            double s = b[r];
            for (int k = r + 1; k < n; k++) {
                s -= A[r * n + k] * b[k];
            }
            b[r] = s / A[r * n + r];
        }
        return true;
    }

    template <typename T>
    void anchorsOf(const T* p, T ax[4], T ay[4]) {
        ax[0] = p[0];
        ay[0] = p[1];
        ax[1] = p[2];
        ay[1] = p[3];
        ax[2] = 0;
        ay[2] = 0;
        ax[3] = p[4];
        ay[3] = 0;
    }

    // How much a reading counts that is `excess` mm longer than the sled is from the anchor (Geman-McClure)
    float weightOf(float excess, float longMm, float shortMm) {
        const float scale = excess > 0 ? longMm : shortMm;
        if (scale <= 0) {
            return 1;
        }
        const float u = excess / scale, v = 1 / (1 + u * u);
        return v * v;
    }

    // K[j][q]: d tension(belt j) / d error(arm q) for one sample
    void tensionMatrix(const SpiralSample& s, float K[4][4]) {
        int pull[4], held[4], np = 0, nh = 0;
        for (int i = 0; i < 4; i++) {
            for (int q = 0; q < 4; q++) {
                K[i][q] = 0;
            }
            if (s.pulling & (1 << i)) {
                pull[np++] = i;
            } else {
                held[nh++] = i;
            }
        }
        for (int k = 0; k < np; k++) {
            K[pull[k]][pull[k]] = 1;
        }
        if (np == 2 && nh == 2) {
            for (int j = 0; j < 2; j++) {
                for (int k = 0; k < 2; k++) {
                    K[held[j]][pull[k]] = s.coef[2 * j + k];
                }
            }
        }
    }
}

void SpiralSolver::configure(const SpiralSolverConfig& config) {
    _cfg   = config;
    int nt = config.tensionTerms >= 8 ? 8 : (config.tensionTerms >= 4 ? 4 : 0);
    _np    = ANCHOR_PARAMS + nt;
    _phase = Phase::Idle;
}

bool SpiralSolver::start(SpiralSample* samples, int n, const double* params, int maxIterations) {
    _haveCov = false;
    if (!samples || n < MIN_SAMPLES || !params) {
        _phase = Phase::Idle;
        return false;
    }
    _s          = samples;
    _n          = n;
    _maxIt      = std::max(1, maxIterations);
    _converged  = false;
    for (int i = 0; i < _np; i++) {
        _p[i] = params[i];
    }
    beginFit(false);
    return true;
}

// Readings are set aside only from where the plain fit gets to: with the anchors a few cm off every reading would be, and
// then nothing pulls the anchors any more
void SpiralSolver::beginFit(bool weighing) {
    _weighing   = weighing;
    _iterations = 0;
    _lambda     = LAMBDA_START;
    beginPass(false);
}

void SpiralSolver::beginPass(bool trial) {
    _trial = trial;
    _next  = 0;
    for (int i = 0; i < _np * _np; i++) {
        _aS[i] = 0;
        _cS[i] = 0;
    }
    for (int i = 0; i < _np; i++) {
        _ag[i] = 0;
        _cg[i] = 0;
    }
    for (int i = 0; i < SUMS; i++) {
        _aSum[i] = 0;
        _cSum[i] = 0;
    }
    for (int i = 0; i < 4; i++) {
        _aLong[i]   = 0;
        _aRecent[i] = 0;
    }
    _aShort = 0;
    _aMax   = 0;
    _cCount = 0;
    _phase  = Phase::Pass;
}

bool SpiralSolver::run(int budget) {
    while (_phase == Phase::Pass && budget > 0) {
        const double* P = _trial ? _pt : _p;
        float         pf[MAX_PARAMS];
        for (int i = 0; i < _np; i++) {
            pf[i] = float(P[i]);
        }
        const int end = std::min(_n, _next + budget);
        budget -= end - _next;
        for (; _next < end; _next++) {
            accumulate(_s[_next], pf);
            if (++_cCount == CHUNK) {
                flushChunk();
            }
        }
        if (_next >= _n) {
            flushChunk();
            passDone();
        }
    }
    return _phase == Phase::Done;
}

void SpiralSolver::beltTensionErrors(const SpiralSample& s, const float e[4], float out[4]) {
    float K[4][4];
    tensionMatrix(s, K);
    for (int j = 0; j < 4; j++) {
        out[j] = K[j][0] * e[0] + K[j][1] * e[1] + K[j][2] * e[2] + K[j][3] * e[3];
    }
}

void SpiralSolver::fitPosition(const float d[4], const float ax[4], const float ay[4], float& x, float& y) {
    for (int it = 0; it < FIT_ITERATIONS; it++) {
        float hxx = 0, hxy = 0, hyy = 0, gx = 0, gy = 0;
        for (int j = 0; j < 4; j++) {
            const float dx = x - ax[j], dy = y - ay[j];
            const float dist = std::sqrt(dx * dx + dy * dy) + 1e-6f;
            const float r = dist - d[j], jx = dx / dist, jy = dy / dist;
            hxx += jx * jx;
            hxy += jx * jy;
            hyy += jy * jy;
            gx += jx * r;
            gy += jy * r;
        }
        const float det = hxx * hyy - hxy * hxy;
        if (std::fabs(det) < 1e-9f) {
            return;
        }
        const float sx = (hyy * gx - hxy * gy) / det, sy = (hxx * gy - hxy * gx) / det;
        x -= sx;
        y -= sy;
        if (std::fabs(sx) + std::fabs(sy) < FIT_DONE_MM) {
            return;
        }
    }
}

// The sled's place for one sample, and how much each of its four readings counts there
void SpiralSolver::placeSled(const float d[4], const float ax[4], const float ay[4], float& x, float& y, float weight[4]) const {
    fitPosition(d, ax, ay, x, y);
    for (int j = 0; j < 4; j++) {
        weight[j] = 1;
    }
    if (!_weighing) {
        return;
    }
    float tooLong[4], tooShort[4];
    for (int j = 0; j < 4; j++) {
        const float stretch = std::max(d[j] - _cfg.armExtMm, 0.0f) * _cfg.stretchPerKgPerMm * _cfg.limitKg;
        tooLong[j]          = std::hypot(_cfg.longMm, stretch);
        tooShort[j]         = std::hypot(_cfg.shortMm, stretch);
    }
    for (int it = 0; it < ROBUST_ITERATIONS; it++) {
        float hxx = 0, hxy = 0, hyy = 0, gx = 0, gy = 0;
        for (int j = 0; j < 4; j++) {
            const float dx = x - ax[j], dy = y - ay[j];
            const float dist = std::sqrt(dx * dx + dy * dy) + 1e-6f;
            const float r = dist - d[j], jx = dx / dist, jy = dy / dist, w = weightOf(-r, tooLong[j], tooShort[j]);
            weight[j] = w;
            hxx += w * jx * jx;
            hxy += w * jx * jy;
            hyy += w * jy * jy;
            gx += w * jx * r;
            gy += w * jy * r;
        }
        const float det = hxx * hyy - hxy * hxy;
        if (std::fabs(det) < 1e-9f) {
            return;
        }
        const float sx = (hyy * gx - hxy * gy) / det, sy = (hxx * gy - hxy * gx) / det;
        x -= sx;
        y -= sy;
        if (std::fabs(sx) + std::fabs(sy) < ROBUST_DONE_MM) {
            break;
        }
    }
    for (int j = 0; j < 4; j++) {
        weight[j] = weightOf(d[j] - std::hypot(x - ax[j], y - ay[j]), tooLong[j], tooShort[j]);
    }
}

// Adds one sample's share of the reduced normal equations to the float chunk
void SpiralSolver::accumulate(SpiralSample& s, const float* p) {
    const int np = _np;
    float     ax[4], ay[4];
    anchorsOf(p, ax, ay);

    // Distances corrected for the tension errors the current parameters imply
    float       c[4], meff[4], K[4][4] = {};
    const float tau = s.t / 1000.0f;
    for (int j = 0; j < 4; j++) {
        c[j]    = std::max(s.d[j] - _cfg.armExtMm, 0.0f) * _cfg.stretchPerKgPerMm;
        meff[j] = s.d[j];
    }
    if (np > ANCHOR_PARAMS) {
        tensionMatrix(s, K);
        float e[4];
        for (int q = 0; q < 4; q++) {
            e[q] = p[5 + q] + (np > 9 ? tau * p[9 + q] : 0.0f);
        }
        for (int j = 0; j < 4; j++) {
            meff[j] += c[j] * (K[j][0] * e[0] + K[j][1] * e[1] + K[j][2] * e[2] + K[j][3] * e[3]);
        }
    }

    float x = s.warmX, y = s.warmY;
    if (!std::isfinite(x) || !std::isfinite(y)) {
        x = (ax[0] + ax[1]) / 2;
        y = (ay[0] + ay[1]) / 4;
    }
    float weight[4];
    placeSled(meff, ax, ay, x, y, weight);
    s.warmX = x;
    s.warmY = y;

    // Residual r_j = |sled - anchor_j| - meff_j. Its Jacobian row is sparse: the belt's own anchor coordinates
    // (-u), then the tension terms (-c_j K_jq, and -c_j K_jq tau for the drift).
    float v00 = 0, v01 = 0, v11 = 0, gs0 = 0, gs1 = 0;
    float W[MAX_PARAMS][2] = {}, ga[MAX_PARAMS] = {};
    for (int j = 0; j < 4; j++) {
        const float dx = x - ax[j], dy = y - ay[j];
        const float dist = std::sqrt(dx * dx + dy * dy) + 1e-6f;
        const float ux = dx / dist, uy = dy / dist, r = dist - meff[j], w = weight[j];
        v00 += w * ux * ux;
        v01 += w * ux * uy;
        v11 += w * uy * uy;
        gs0 += w * ux * r;
        gs1 += w * uy * r;
        _cSum[COST] += r * r * std::sqrt(w);  // Geman-McClure: r^2 / (1 + (r / scale)^2)
        _cSum[WEIGHT] += w;
        _cSum[WEIGHTED] += w * r * r;
        _cSum[PLAIN] += r * r;
        _aMax = std::max(_aMax, std::fabs(r));
        if (w < 0.25f) {
            (r < 0 ? _aLong[j] : _aShort)++;
            _aRecent[j] += _next >= _n - RECENT ? 1 : 0;
        }

        int   col[10];
        float val[10];
        int   nnz = 0;
        if (j == 0) {
            col[nnz] = 0, val[nnz++] = -ux;
            col[nnz] = 1, val[nnz++] = -uy;
        } else if (j == 1) {
            col[nnz] = 2, val[nnz++] = -ux;
            col[nnz] = 3, val[nnz++] = -uy;
        } else if (j == 3) {
            col[nnz] = 4, val[nnz++] = -ux;
        }
        if (np > ANCHOR_PARAMS) {
            for (int q = 0; q < 4; q++) {
                if (K[j][q] == 0) {
                    continue;
                }
                const float v = -c[j] * K[j][q];
                col[nnz] = 5 + q, val[nnz++] = v;
                if (np > 9) {
                    col[nnz] = 9 + q, val[nnz++] = v * tau;
                }
            }
        }
        for (int a = 0; a < nnz; a++) {
            const float weighted = w * val[a];
            W[col[a]][0] += weighted * ux;
            W[col[a]][1] += weighted * uy;
            ga[col[a]] += weighted * r;
            for (int b = 0; b < nnz; b++) {
                _cS[col[a] * np + col[b]] += weighted * val[b];
            }
        }
    }

    // Eliminate the sled position: S -= W V^-1 W^T, g -= W V^-1 gs
    const float det = v00 * v11 - v01 * v01;
    if (std::fabs(det) < 1e-9f) {
        return;
    }
    const float i00 = v11 / det, i01 = -v01 / det, i11 = v00 / det;
    for (int a = 0; a < np; a++) {
        const float w0 = W[a][0] * i00 + W[a][1] * i01, w1 = W[a][0] * i01 + W[a][1] * i11;
        _cg[a] += ga[a] - (w0 * gs0 + w1 * gs1);
        if (w0 == 0 && w1 == 0) {
            continue;
        }
        for (int b = 0; b < np; b++) {
            _cS[a * np + b] -= w0 * W[b][0] + w1 * W[b][1];
        }
    }
}

void SpiralSolver::flushChunk() {
    for (int i = 0; i < _np * _np; i++) {
        _aS[i] += _cS[i];
        _cS[i] = 0;
    }
    for (int i = 0; i < _np; i++) {
        _ag[i] += _cg[i];
        _cg[i] = 0;
    }
    for (int i = 0; i < SUMS; i++) {
        _aSum[i] += _cSum[i];
        _cSum[i] = 0;
    }
    _cCount = 0;
}

void SpiralSolver::passDone() {
    double        ssr = _aSum[COST];
    const double  w   = _cfg.residualMm / std::max(_cfg.priorKg, 1e-3f);
    const double* P   = _trial ? _pt : _p;
    for (int a = ANCHOR_PARAMS; a < _np; a++) {
        _aS[a * _np + a] += w * w;
        _ag[a] += w * w * P[a];
        ssr += w * w * P[a] * P[a];
    }

    if (_cfg.rectangleWeight > 0) {
        // The deviations from a rectangle: tlX, trX - brX, tlY - trY
        constexpr int A[3] = { 0, 2, 1 }, B[3] = { -1, 4, 3 };
        const double  w2 = double(_cfg.rectangleWeight) * _cfg.rectangleWeight;
        for (int k = 0; k < 3; k++) {
            const int    a = A[k], b = B[k];
            const double r = P[a] - (b >= 0 ? P[b] : 0.0);
            _aS[a * _np + a] += w2;
            _ag[a] += w2 * r;
            if (b >= 0) {
                _aS[b * _np + b] += w2;
                _aS[a * _np + b] -= w2;
                _aS[b * _np + a] -= w2;
                _ag[b] -= w2 * r;
            }
            ssr += w2 * r * r;
        }
    }

    if (_trial && !(ssr < _ssr)) {
        // The step made things worse: damp more and try again from the same point, unless it is too small to matter: then
        // this is the minimum, as far as sums of floats can tell
        _lambda *= LAMBDA_UP;
        if (_lambda > LAMBDA_MAX || _stepNorm < STEP_DONE_MM) {
            finish(true);
            return;
        }
        solveStep();
        return;
    }

    if (_trial) {
        for (int i = 0; i < _np; i++) {
            _p[i] = _pt[i];
        }
        _iterations++;
        _lambda = std::max(_lambda * LAMBDA_DOWN, LAMBDA_MIN);
    }
    for (int i = 0; i < _np * _np; i++) {
        _sysS[i] = _aS[i];
    }
    for (int i = 0; i < _np; i++) {
        _sysG[i] = _ag[i];
    }
    for (int i = 0; i < SUMS; i++) {
        _data[i] = _aSum[i];
    }
    for (int i = 0; i < 4; i++) {
        _longCount[i]   = _aLong[i];
        _recentCount[i] = _aRecent[i];
    }
    _shortCount  = _aShort;
    _ssr         = ssr;
    _maxResidual = _aMax;

    if (_trial && _stepNorm < STEP_DONE_MM) {
        finish(true);
        return;
    }
    if (_iterations >= _maxIt) {
        finish(false);
        return;
    }
    solveStep();
}

void SpiralSolver::solveStep() {
    // The two work arrays are members: on the machine this object lives in PSRAM, not on the update loop's stack
    static_assert(MAX_PARAMS * MAX_PARAMS <= sizeof(_aS) / sizeof(_aS[0]), "work space");
    double* M   = _aS;  // the pass totals are copied into _sysS already, so they can be reused as work space
    double* rhs = _ag;
    while (true) {
        for (int a = 0; a < _np; a++) {
            for (int b = 0; b < _np; b++) {
                M[a * _np + b] = _sysS[a * _np + b];
            }
            M[a * _np + a] += _lambda * std::max(_sysS[a * _np + a], 1e-9);
            rhs[a] = -_sysG[a];
        }
        if (solveInPlace(M, rhs, _np)) {
            break;
        }
        _lambda *= LAMBDA_UP;
        if (_lambda > LAMBDA_MAX) {
            finish(false);
            return;
        }
    }
    double norm = 0;
    for (int i = 0; i < _np; i++) {
        _pt[i] = _p[i] + rhs[i];
        if (i < ANCHOR_PARAMS) {
            norm += rhs[i] * rhs[i];
        }
    }
    _stepNorm = std::sqrt(norm);
    beginPass(true);
}

void SpiralSolver::finish(bool converged) {
    if (!_weighing && (_cfg.longMm > 0 || _cfg.shortMm > 0)) {
        beginFit(true);
        return;
    }
    _phase     = Phase::Done;
    _converged = converged;

    // Marginal covariance of the anchors: the first five columns of S^-1, scaled by the residual variance (of what the
    // readings count for, less the sled positions and the parameters fitted to them)
    const double sigma2 = _data[WEIGHTED] / std::max(_data[WEIGHT] - 2.0 * _n - _np, 1.0);
    _haveCov            = true;
    for (int col = 0; col < ANCHOR_PARAMS && _haveCov; col++) {
        for (int i = 0; i < _np * _np; i++) {
            _aS[i] = _sysS[i];
        }
        for (int i = 0; i < _np; i++) {
            _ag[i] = i == col ? 1.0 : 0.0;
        }
        if (!solveInPlace(_aS, _ag, _np)) {
            _haveCov = false;
            break;
        }
        for (int row = 0; row < ANCHOR_PARAMS; row++) {
            _cov[row][col] = _ag[row] * sigma2;
        }
    }
}

double SpiralSolver::rms() const {
    return _data[WEIGHT] > 0 ? std::sqrt(_data[WEIGHTED] / _data[WEIGHT]) : 0;
}

double SpiralSolver::plainRms() const {
    return _n > 0 ? std::sqrt(_data[PLAIN] / (4.0 * _n)) : 0;
}

double SpiralSolver::tooLong(int belt) const {
    return _n > 0 ? double(_longCount[belt]) / _n : 0;
}

double SpiralSolver::setAside() const {
    return _n > 0 ? (_longCount[0] + _longCount[1] + _longCount[2] + _longCount[3] + _shortCount) / (4.0 * _n) : 0;
}

double SpiralSolver::recentSetAside(int belt) const {
    return _n >= RECENT ? double(_recentCount[belt]) / RECENT : 0;
}

bool SpiralSolver::anchorCovariance(double cov[ANCHOR_PARAMS][ANCHOR_PARAMS]) const {
    if (!_haveCov) {
        return false;
    }
    for (int i = 0; i < ANCHOR_PARAMS; i++) {
        for (int j = 0; j < ANCHOR_PARAMS; j++) {
            cov[i][j] = _cov[i][j];
        }
    }
    return true;
}

double SpiralSolver::predictedMoveSigma(double x, double y) const {
    if (!_haveCov) {
        return INFINITY;
    }
    double ax[4], ay[4];
    anchorsOf(_p, ax, ay);
    // A move to q with anchors off by dP lands at q + M dP, where M = -H^-1 sum(n n^T dA/dP) and n points from each
    // anchor to q (the belts are set from the wrong anchors, the sled settles where the real ones put it)
    double nx[4], ny[4], hxx = 0, hxy = 0, hyy = 0;
    for (int i = 0; i < 4; i++) {
        const double dx = x - ax[i], dy = y - ay[i], d = std::sqrt(dx * dx + dy * dy) + 1e-9;
        nx[i] = dx / d;
        ny[i] = dy / d;
        hxx += nx[i] * nx[i];
        hxy += nx[i] * ny[i];
        hyy += ny[i] * ny[i];
    }
    const double det = hxx * hyy - hxy * hxy;
    if (std::fabs(det) < 1e-12) {
        return INFINITY;
    }
    double N[2][ANCHOR_PARAMS] = {};
    auto   add                 = [&](int i, int cx, int cy) {
        if (cx >= 0) {
            N[0][cx] += nx[i] * nx[i];
            N[1][cx] += ny[i] * nx[i];
        }
        if (cy >= 0) {
            N[0][cy] += nx[i] * ny[i];
            N[1][cy] += ny[i] * ny[i];
        }
    };
    add(0, 0, 1);
    add(1, 2, 3);
    add(3, 4, -1);
    const double Hi[2][2] = { { hyy / det, -hxy / det }, { -hxy / det, hxx / det } };
    double       M[2][ANCHOR_PARAMS];
    for (int r = 0; r < 2; r++) {
        for (int c = 0; c < ANCHOR_PARAMS; c++) {
            M[r][c] = -(Hi[r][0] * N[0][c] + Hi[r][1] * N[1][c]);
        }
    }
    double tr = 0;
    for (int r = 0; r < 2; r++) {
        for (int a = 0; a < ANCHOR_PARAMS; a++) {
            for (int b = 0; b < ANCHOR_PARAMS; b++) {
                tr += M[r][a] * _cov[a][b] * M[r][b];
            }
        }
    }
    return std::sqrt(std::max(tr, 0.0));
}
