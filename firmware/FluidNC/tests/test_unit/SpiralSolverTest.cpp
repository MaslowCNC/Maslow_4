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

#include "Maslow/SpiralFindAnchors.h"
#include "Maslow/SpiralSolver.h"

namespace {
    const double TRUTH[5]  = { 12, 3238, 4335, 3219, 4347 };  // a 4340 x 3230 frame a little off square
    const double START[5]  = { 12 + 40, 3238 - 35, 4335 - 30, 3219 + 45, 4347 + 38 };
    const double MINI[5]       = { 8.8, 698.9, 1213.3, 698.2, 1209 };  // 36vmaslow.local
    const double MINI_START[5] = { 8.8 + 20, 698.9 - 18, 1213.3 - 15, 698.2 + 22, 1209 + 19 };
    const float  ARM_EXT   = 153.4f;
    const float  STRETCH   = BeltGeometry::BELT_STRETCH_PER_KG;
    const float  NO_ERR[4] = { 0, 0, 0, 0 };

    std::vector<SpiralSample> makeSamples(int n, const float armErr[4], double noiseMm, unsigned seed, const double* frame = TRUTH) {
        std::mt19937                     rng(seed);
        std::normal_distribution<double> gauss(0, 1);
        const double                     ax[4] = { frame[0], frame[2], 0, frame[4] }, ay[4] = { frame[1], frame[3], 0, 0 };
        const double                     cx = (ax[0] + ax[1] + ax[2] + ax[3]) / 4, cy = (ay[0] + ay[1] + ay[2] + ay[3]) / 4;
        const double                     hw = 0.2 * (ax[1] - ax[0]), hh = 0.2 * ay[0];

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

    double anchorError(const double* p, const double* frame = TRUTH) {
        double s = 0;
        for (int i = 0; i < 5; i++) {
            s += (p[i] - frame[i]) * (p[i] - frame[i]);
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

// Readings too long by up to 12 mm, a stretch at a time, as from a slack belt or an arm that sticks: a plain fit bends the
// anchors to suit them, and this one says which belts they came from
TEST(SpiralSolver, SetsReadingsThatAreTooLongAside) {
    auto a = makeSamples(600, NO_ERR, 0.1, 9, MINI);
    for (int k = 0; k < 600; k++) {
        a[k].d[1] += k % 100 < 25 ? 0.2f * float(k % 100) : 0;              // TR, a quarter of the time, up to 4.8 mm
        a[k].d[3] += k >= 400 && k < 440 ? 12 - 0.2f * float(k - 400) : 0;  // BR, once, up to 12 mm
    }
    auto               b = a;
    SpiralSolverConfig c = config(8);
    SpiralSolver       weighed, plain;
    weighed.configure(c);
    c.longMm = c.shortMm = 0;
    plain.configure(c);
    solve(weighed, a, MINI_START, 60);
    solve(plain, b, MINI_START, 60);
    const double errWeighed = anchorError(weighed.params(), MINI), errPlain = anchorError(plain.params(), MINI);
    printf("  anchors off by %.2f mm, by %.2f mm with every reading counted; set aside: TL %.0f TR %.0f BL %.0f BR %.0f %%\n",
           errWeighed,
           errPlain,
           100 * weighed.tooLong(0),
           100 * weighed.tooLong(1),
           100 * weighed.tooLong(2),
           100 * weighed.tooLong(3));
    EXPECT_TRUE(weighed.converged());
    EXPECT_LT(errWeighed, 1);
    EXPECT_LT(errWeighed, errPlain / 10);
    // Two opposite belts pull almost in line, so which of them is the long one isn't always clear, but the pair is
    EXPECT_NEAR(weighed.tooLong(1) + weighed.tooLong(2), 0.18, 0.03);
    EXPECT_NEAR(weighed.tooLong(3) + weighed.tooLong(0), 0.067, 0.02);
    EXPECT_GT(weighed.tooLong(1), 1.5 * weighed.tooLong(2));
    EXPECT_LT(weighed.rms(), 0.3);
    EXPECT_GT(weighed.plainRms(), 1);
    EXPECT_EQ(plain.setAside(), 0);
}

// On a large frame the pulls' errors alone stretch the belts by a millimetre or more, up and down. Those readings are as good
// as the others: setting aside the long ones among them would bend the frame
TEST(SpiralSolver, StretchOnLongBeltsIsNotTakenForSlack) {
    std::mt19937                          rng(5);
    std::uniform_real_distribution<float> pull(-6, 0);
    std::vector<SpiralSample>             a = makeSamples(600, NO_ERR, 0.1, 11);
    for (int k = 0; k < 600; k += 15) {  // every arm pulls differently each time
        const float err[4] = { pull(rng), pull(rng), pull(rng), pull(rng) };
        const auto  other  = makeSamples(600, err, 0.1, 11);
        std::copy(other.begin() + k, other.begin() + k + 15, a.begin() + k);
    }
    auto               b = a;
    SpiralSolverConfig c = config(8);
    SpiralSolver       weighed, plain;
    weighed.configure(c);
    c.longMm = c.shortMm = 0;
    plain.configure(c);
    solve(weighed, a, START, 60);
    solve(plain, b, START, 60);
    const double errWeighed = anchorError(weighed.params()), errPlain = anchorError(plain.params());
    printf("  anchors off by %.2f mm, by %.2f mm with every reading counted, %.0f %% set aside\n",
           errWeighed,
           errPlain,
           100 * weighed.setAside());
    EXPECT_LT(errWeighed, 1.15 * errPlain);
    EXPECT_LT(weighed.setAside(), 0.05);
}

// Set aside from the first step, every reading would be when the anchors start this far off, and nothing would move them
TEST(SpiralSolver, FindsTheSameAnchorsFromFarOff) {
    auto a = makeSamples(300, NO_ERR, 0.1, 10);
    for (int k = 0; k < 300; k += 7) {
        a[k].d[2] += 6;
    }
    auto         b      = a;
    const double far[5] = { TRUTH[0] - 150, TRUTH[1] + 130, TRUTH[2] + 140, TRUTH[3] - 120, TRUTH[4] - 160 };
    SpiralSolver close, away;
    close.configure(config(8));
    away.configure(config(8));
    solve(close, a, TRUTH, 60);
    solve(away, b, far, 60);
    EXPECT_TRUE(away.converged());
    for (int i = 0; i < 5; i++) {
        EXPECT_NEAR(close.params()[i], away.params()[i], 0.02) << "anchor parameter " << i;
    }
}

// A belt slipping on its pulley runs away from the other three: soon nearly every recent reading of it is set aside
TEST(SpiralSolver, TellsWhichBeltIsSlipping) {
    auto samples = makeSamples(400, NO_ERR, 0.1, 11, MINI);
    for (int k = 0; k < 400; k++) {
        samples[k].d[3] += 0.03f * float(k);
    }
    SpiralSolver s;
    s.configure(config(8));
    solve(s, samples, MINI_START, 60);
    EXPECT_GT(s.recentSetAside(3), 0.8);
    for (int i = 0; i < 3; i++) {
        EXPECT_LT(s.recentSetAside(i), 0.2) << "belt " << i;
    }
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

// The first 16 s of two recordings from the same Mini (706 x 1202 mm), in the first small circle: the belts' lengths, a row
// about every 10 mm. In the first one a belt was going slack. Both fit well, but only one gives the right frame, and the
// solver's own error estimate tells which.
TEST(SpiralSolver, IsUnsureOfAFrameFittedToASlackBelt) {
    const std::vector<std::vector<float>> slack = {
        // 2026-11-23 16:23
        { 664.04f, 643.71f, 749.36f, 733.62f }, { 671.06f, 652.04f, 741.32f, 726.09f }, { 679.02f, 661.87f, 730.97f, 717.74f },
        { 686.89f, 671.07f, 722.25f, 709.39f }, { 694.76f, 680.55f, 712.26f, 701.67f }, { 702.61f, 689.84f, 703.39f, 693.39f },
        { 710.55f, 699.11f, 694.23f, 685.52f }, { 718.51f, 708.50f, 684.80f, 677.41f }, { 726.74f, 717.96f, 675.89f, 669.06f },
        { 733.29f, 725.91f, 668.12f, 662.58f }, { 742.75f, 736.48f, 657.86f, 653.28f }, { 750.97f, 746.12f, 648.39f, 645.98f },
        { 759.33f, 755.60f, 640.06f, 637.78f }, { 764.14f, 761.57f, 633.84f, 634.06f }, { 777.90f, 766.53f, 630.71f, 619.94f },
        { 779.29f, 762.24f, 636.03f, 617.30f }, { 779.76f, 754.40f, 644.39f, 617.05f }, { 778.32f, 745.82f, 653.54f, 617.85f },
        { 777.86f, 736.78f, 663.21f, 620.36f }, { 777.81f, 727.42f, 672.78f, 624.02f },
    };
    const std::vector<std::vector<float>> taut = {
        // 2026-11-24 10:49
        { 817.32f, 861.88f, 531.97f, 606.46f }, { 813.70f, 855.23f, 538.86f, 607.27f }, { 808.88f, 844.95f, 549.21f, 608.81f },
        { 804.84f, 835.32f, 559.22f, 610.36f }, { 799.65f, 824.99f, 569.32f, 612.26f }, { 795.25f, 815.30f, 579.23f, 614.22f },
        { 790.80f, 805.41f, 589.24f, 616.32f }, { 785.74f, 795.51f, 599.36f, 618.64f }, { 782.04f, 785.74f, 609.51f, 621.13f },
        { 778.64f, 778.88f, 616.54f, 622.91f }, { 780.28f, 769.68f, 628.26f, 619.02f }, { 781.83f, 763.74f, 633.76f, 617.87f },
        { 782.56f, 756.54f, 641.87f, 616.52f }, { 782.36f, 747.27f, 651.07f, 616.54f }, { 780.70f, 738.67f, 660.62f, 618.84f },
        { 776.26f, 728.74f, 670.30f, 622.99f }, { 770.45f, 719.39f, 679.83f, 628.60f }, { 763.90f, 709.59f, 689.37f, 634.97f },
        { 757.47f, 699.92f, 698.64f, 642.00f }, { 750.95f, 689.97f, 707.98f, 649.53f }, { 743.48f, 680.40f, 717.01f, 657.62f },
    };
    const SpiralFindAnchorsConfig cfg;
    for (const auto& rows : { slack, taut }) {
        std::vector<SpiralSample> samples(rows.size());
        double                    best[5] = {}, bestCost = 1e18, rms = 0, sigma = 0;
        SpiralSolverConfig        sc;
        SpiralSolver              solver;
        sc.armExtMm        = 151;
        sc.tensionTerms    = 0;
        sc.rectangleWeight = cfg.rectangleWeight;
        sc.longMm = sc.shortMm = 0;  // none set aside while the frame isn't known
        solver.configure(sc);
        const double shapes[3][2] = { { 0.866, 0.5 }, { 0.7071, 0.7071 }, { 0.5, 0.866 } };
        for (int k = 0; k < 4; k++) {  // the best of the three once more, for its covariance
            for (size_t i = 0; i < rows.size(); i++) {
                samples[i] = SpiralSample();
                for (int j = 0; j < 4; j++) {
                    samples[i].d[j] = rows[i][j];
                }
            }
            const double w = 1400 * shapes[std::min(k, 2)][0], h = 1400 * shapes[std::min(k, 2)][1];
            const double start[5] = { 0, h, w, h, w };
            ASSERT_TRUE(solver.start(samples.data(), int(samples.size()), k < 3 ? start : best, cfg.firstIterations));
            while (!solver.run(1000)) {}
            EXPECT_TRUE(solver.converged()) << "shape " << k;
            if (k == 3 || solver.cost() < bestCost) {
                bestCost = solver.cost();
                rms      = solver.rms();
                std::copy(solver.params(), solver.params() + 5, best);
            }
        }
        const double cx = (best[0] + best[2] + best[4]) / 4, cy = (best[1] + best[3]) / 4, ring = 50;
        for (int k = 0; k < 16; k++) {
            sigma = std::max(
                sigma, solver.predictedMoveSigma(float(cx + ring * std::cos(k * M_PI / 8)), float(cy + ring * std::sin(k * M_PI / 8))));
        }
        const double width = ((best[2] - best[0]) + best[4]) / 2;
        const bool   right = std::fabs(width - 706) < 20;
        printf(
            "  %zu samples: %.0f mm wide (really 706), fit rms %.2f mm, unsure by %.1f mm on the first ring\n", rows.size(), width, rms, sigma);
        EXPECT_EQ(right, rows.size() == taut.size());
        EXPECT_LT(rms, cfg.firstRmsMm);
        EXPECT_EQ(right, sigma <= cfg.firstSigma * ring);
    }
}
