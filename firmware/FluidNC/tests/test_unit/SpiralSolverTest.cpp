// Tests for SpiralSolver (Maslow/SpiralSolver.h), the anchor solver of the spiral Find Anchors.
//
// The samples are made the way SpiralSweep makes them: on a spiral over the middle 40 % of the frame, the two belts
// getting shorter fastest along the path pulling at a set tension and the other two held, with the force-balance
// coefficients of the held belts. A belt's measured distance is short by its stretch from the tension error it
// carries (its own arm's error if pulling, the pulling arms' errors through the force balance if held).
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

#include "Maslow/SpiralSolver.h"

namespace {
    const double TRUTH[5]  = { 12, 3238, 4335, 3219, 4347 };  // a 4340 x 3230 frame a little off square
    const double START[5]  = { 12 + 40, 3238 - 35, 4335 - 30, 3219 + 45, 4347 + 38 };
    const float  ARM_EXT   = 153.4f;
    const float  STRETCH   = 9.81f / 100000.f;
    const float  NO_ERR[4] = { 0, 0, 0, 0 };

    std::vector<SpiralSample> makeSamples(int n, const float armErr[4], double noiseMm, unsigned seed) {
        std::mt19937                     rng(seed);
        std::normal_distribution<double> gauss(0, 1);
        const double                     ax[4] = { TRUTH[0], TRUTH[2], 0, TRUTH[4] }, ay[4] = { TRUTH[1], TRUTH[3], 0, 0 };
        const double                     cx = (ax[0] + ax[1] + ax[2] + ax[3]) / 4, cy = (ay[0] + ay[1] + ay[2] + ay[3]) / 4;
        const double                     hw = 0.2 * 4340, hh = 0.2 * 3230;

        std::vector<SpiralSample> out(n);
        for (int k = 0; k < n; k++) {
            const double f = (k + 0.5) / n, rho = 0.2 + 0.8 * f, th = 2 * M_PI * 4 * f;
            const double x = cx + rho * hw * std::cos(th), y = cy + rho * hh * std::sin(th);
            double       vx = -std::sin(th) * hw, vy = std::cos(th) * hh, vl = std::hypot(vx, vy);
            vx /= vl;
            vy /= vl;
            double D[4], ux[4], uy[4], rate[4];
            for (int i = 0; i < 4; i++) {
                D[i]    = std::hypot(x - ax[i], y - ay[i]);
                ux[i]   = (ax[i] - x) / D[i];
                uy[i]   = (ay[i] - y) / D[i];
                rate[i] = -(ux[i] * vx + uy[i] * vy);
            }
            int ord[4] = { 0, 1, 2, 3 };
            std::sort(ord, ord + 4, [&](int a, int b) { return rate[a] < rate[b]; });
            SpiralSample& s = out[k];
            s.pulling       = uint8_t((1 << ord[0]) | (1 << ord[1]));
            int pl[2], hl[2], np = 0, nh = 0;
            for (int i = 0; i < 4; i++) {
                if (s.pulling & (1 << i)) {
                    pl[np++] = i;
                } else {
                    hl[nh++] = i;
                }
            }
            const double det = ux[hl[0]] * uy[hl[1]] - uy[hl[0]] * ux[hl[1]];
            for (int c = 0; c < 2; c++) {
                const double fx = ux[pl[c]], fy = uy[pl[c]];
                s.coef[c]     = float(-(fx * uy[hl[1]] - fy * ux[hl[1]]) / det);
                s.coef[2 + c] = float(-(ux[hl[0]] * fy - uy[hl[0]] * fx) / det);
            }
            float te[4];
            SpiralSolver::beltTensionErrors(s, armErr, te);
            for (int i = 0; i < 4; i++) {
                const double c = std::max(D[i] - ARM_EXT, 0.0) * STRETCH;
                s.d[i]         = float(D[i] - c * te[i] + noiseMm * gauss(rng));
            }
            s.warmX = s.warmY = NAN;
            s.t               = float(k);
        }
        return out;
    }

    SpiralSolverConfig config(int terms) {
        SpiralSolverConfig c;
        c.armExtMm          = ARM_EXT;
        c.stretchPerKgPerMm = STRETCH;
        c.tensionTerms      = terms;
        return c;
    }

    void solve(SpiralSolver& s, std::vector<SpiralSample>& samples, const double* start, int maxIt, int budget = 1 << 30) {
        double p[SpiralSolver::MAX_PARAMS] = {};
        for (int i = 0; i < 5; i++) {
            p[i] = start[i];
        }
        ASSERT_TRUE(s.start(samples.data(), int(samples.size()), p, maxIt));
        int guard = 0;
        while (!s.run(budget)) {
            ASSERT_LT(++guard, 1000000);
        }
    }

    double anchorError(const double* p) {
        double s = 0;
        for (int i = 0; i < 5; i++) {
            s += (p[i] - TRUTH[i]) * (p[i] - TRUTH[i]);
        }
        return std::sqrt(s);
    }
}

TEST(SpiralSolver, FitPositionConverges) {
    const float ax[4] = { 12, 4335, 0, 4347 }, ay[4] = { 3238, 3219, 0, 0 };
    const float x0 = 1800, y0 = 1400;
    float       d[4];
    for (int i = 0; i < 4; i++) {
        d[i] = std::hypot(x0 - ax[i], y0 - ay[i]);
    }
    float x = x0 + 100, y = y0 - 80;
    SpiralSolver::fitPosition(d, ax, ay, x, y);
    EXPECT_NEAR(x, x0, 2e-3);
    EXPECT_NEAR(y, y0, 2e-3);
}

TEST(SpiralSolver, RecoversAnchorsFromCleanSamples) {
    auto         samples = makeSamples(300, NO_ERR, 0, 1);
    SpiralSolver s;
    s.configure(config(0));
    solve(s, samples, START, 50);
    EXPECT_TRUE(s.converged());
    for (int i = 0; i < 5; i++) {
        EXPECT_NEAR(s.params()[i], TRUTH[i], 0.02) << "anchor parameter " << i;
    }
    EXPECT_LT(s.rms(), 0.005);
}

TEST(SpiralSolver, TensionTermsStayNearZeroWithoutArmErrors) {
    auto         samples = makeSamples(300, NO_ERR, 0, 2);
    SpiralSolver s;
    s.configure(config(8));
    solve(s, samples, START, 50);
    for (int i = 0; i < 5; i++) {
        EXPECT_NEAR(s.params()[i], TRUTH[i], 0.02) << "anchor parameter " << i;
    }
    for (int i = 5; i < 13; i++) {
        EXPECT_NEAR(s.params()[i], 0, 0.05) << "tension term " << i;
    }
}

TEST(SpiralSolver, FittingArmErrorsRemovesTheirBias) {
    const float armErr[4] = { 1.5f, -1.0f, 0.5f, -1.0f };  // kg, no common part
    auto        a = makeSamples(600, armErr, 0.02, 3), b = a;

    SpiralSolver plain, fitted;
    plain.configure(config(0));
    fitted.configure(config(4));
    solve(plain, a, START, 60);
    solve(fitted, b, START, 60);
    const double errPlain = anchorError(plain.params()), errFitted = anchorError(fitted.params());
    EXPECT_LT(errFitted, errPlain / 3) << "plain " << errPlain << " mm, fitted " << errFitted << " mm";
    for (int q = 0; q < 4; q++) {
        EXPECT_NEAR(fitted.params()[5 + q], armErr[q], 0.5) << "arm " << q;
    }
}

TEST(SpiralSolver, SlicedRunGivesTheSameAnswer) {
    auto         a = makeSamples(250, NO_ERR, 0.1, 4), b = a;
    SpiralSolver whole, sliced;
    whole.configure(config(8));
    sliced.configure(config(8));
    solve(whole, a, START, 20);
    solve(sliced, b, START, 20, 7);
    for (int i = 0; i < 13; i++) {
        EXPECT_NEAR(whole.params()[i], sliced.params()[i], 1e-6) << "parameter " << i;
    }
    EXPECT_EQ(whole.iterations(), sliced.iterations());
}

TEST(SpiralSolver, UncertaintyShrinksWithMoreSamples) {
    auto         few = makeSamples(100, NO_ERR, 0.1, 5), many = makeSamples(800, NO_ERR, 0.1, 5);
    SpiralSolver a, b;
    a.configure(config(0));
    b.configure(config(0));
    solve(a, few, TRUTH, 20);
    solve(b, many, TRUTH, 20);
    const double sa = a.predictedMoveSigma(2170, 1600), sb = b.predictedMoveSigma(2170, 1600);
    EXPECT_GT(sa, 0);
    EXPECT_LT(sb, sa);
    double cov[5][5];
    ASSERT_TRUE(b.anchorCovariance(cov));
    for (int i = 0; i < 5; i++) {
        EXPECT_GT(cov[i][i], 0);
    }
}

TEST(SpiralSolver, RefusesTooFewSamples) {
    auto         samples = makeSamples(3, NO_ERR, 0, 6);
    SpiralSolver s;
    s.configure(config(0));
    double p[13] = { TRUTH[0], TRUTH[1], TRUTH[2], TRUTH[3], TRUTH[4] };
    EXPECT_FALSE(s.start(samples.data(), int(samples.size()), p, 10));
    EXPECT_FALSE(s.finished());
}

TEST(SpiralSolver, StopsAtTheIterationLimit) {
    auto         samples = makeSamples(200, NO_ERR, 0, 7);
    SpiralSolver s;
    s.configure(config(0));
    solve(s, samples, START, 2);
    EXPECT_EQ(s.iterations(), 2);
    EXPECT_FALSE(s.converged());
    EXPECT_LT(anchorError(s.params()), anchorError(START));  // but closer than where it started
}

// Weighed towards a rectangle, the fit of a whole run on a frame a little off one must not give way
TEST(SpiralSolver, TheRectangleWeightDoesNotBendAWellMeasuredFrame) {
    auto               samples = makeSamples(300, NO_ERR, 0, 8);
    SpiralSolver       s;
    SpiralSolverConfig c = config(0);
    c.rectangleWeight    = 0.02f;
    s.configure(c);
    solve(s, samples, START, 60);
    EXPECT_LT(anchorError(s.params()), 0.5);
    EXPECT_GT(s.cost(), 0);
}
