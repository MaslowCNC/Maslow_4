// Tests for SpiralSweep (Maslow/SpiralSweep.h): the path, the belt roles, the tension plan, the data gate and the
// guards of the spiral Find Anchors, run against the quasi-static machine in SpiralVirtualMachine.h.
#include <gtest/gtest.h>

#include <cmath>
#include <string>
#include <vector>

#include "Maslow/SpiralSweep.h"
#include "SpiralVirtualMachine.h"

using spiraltest::VirtualMaslow;

namespace {
    // The Maslow Mini on the bench, 2026-11-20 (true mm)
    const double MINI[5] = { -1.1, 1203.3, 702.1, 1201.6, 704.6 };

    struct Harness {
        VirtualMaslow             m;
        SpiralSweep               sweep;
        SpiralSweepConfig         cfg;
        std::vector<SpiralSample> buf = std::vector<SpiralSample>(4000);
        double                    est[5];
        unsigned long             now = 0;
        float                     d[4];

        Harness(const double* truth, const double* estimate) {
            for (int i = 0; i < 5; i++) {
                m.P[i] = truth[i];
                est[i] = estimate[i];
            }
            const double cx = (est[0] + est[2] + est[4]) / 4, cy = (est[1] + est[3]) / 4;
            cfg.centerX    = float(cx);
            cfg.centerY    = float(cy);
            cfg.halfWidth  = float(0.2 * ((est[2] - est[0]) + est[4]) / 2);
            cfg.halfHeight = float(0.2 * (est[1] + est[3]) / 2);
            cfg.firstRing  = 50;
            cfg.armExtMm   = 151;
            m.armExt       = 151;
            m.place(cx, cy);
        }
        void begin(bool allowAll = true) {
            sweep.configure(cfg);
            m.readings(d);
            sweep.begin(0, d, est, buf.data(), int(buf.size()));
            if (allowAll) {
                sweep.allowRho(1);
            }
        }
        // One tick: returns false once the sweep is done or failed
        bool tick() {
            now += SpiralSweep::TICK_MS;
            m.readings(d);
            const bool           ok[4] = { true, true, true, true };
            const SpiralCommand& cmd   = sweep.update(now, d, ok);
            if (sweep.done() || sweep.failed()) {
                return false;
            }
            m.step(cmd, now / 1000.0);
            return now < 3600000;
        }
    };
}

TEST(SpiralSweep, CompletesTheSpiralAndEndsAtTheCentre) {
    Harness h(MINI, MINI);
    h.begin();
    while (h.tick()) {}
    ASSERT_TRUE(h.sweep.done()) << h.sweep.failure();
    EXPECT_GT(h.sweep.laps(), 4.0f);
    EXPECT_LT(h.sweep.laps(), 7.0f);
    EXPECT_NEAR(h.sweep.targetX(), h.cfg.centerX, 0.5);
    EXPECT_NEAR(h.sweep.targetY(), h.cfg.centerY, 0.5);
    EXPECT_GT(h.sweep.sampleCount(), 150);
    EXPECT_GT(h.sweep.keptFraction(), 0.6f);
    EXPECT_LT(std::hypot(h.m.x - h.cfg.centerX, h.m.y - h.cfg.centerY), 2.0);
}

TEST(SpiralSweep, PullingBeltsAreTheOnesGettingShorter) {
    // Along the path (the machine's plan; the quasi-static machine itself jumps when a tension target steps)
    Harness h(MINI, MINI);
    h.begin();
    double ax[4], ay[4], prev[4], worst = -1e9;
    spiraltest::anchorsOf(MINI, ax, ay);
    for (int i = 0; i < 4; i++) {
        prev[i] = std::hypot(h.sweep.targetX() - ax[i], h.sweep.targetY() - ay[i]);
    }
    while (h.tick()) {
        for (int i = 0; i < 4; i++) {
            const double D    = std::hypot(h.sweep.targetX() - ax[i], h.sweep.targetY() - ay[i]);
            const double rate = (D - prev[i]) / (SpiralSweep::TICK_MS / 1000.0);
            if (h.sweep.command().mode[i] == SpiralBeltMode::Pull) {
                worst = std::max(worst, rate);
            }
            prev[i] = D;
        }
    }
    // Within the role hysteresis (5 % of the speed): a pulling belt never has to pay out
    EXPECT_LT(worst, 0.1 * h.cfg.speed);
}

TEST(SpiralSweep, HeldBeltsStartWhereTheyAre) {
    Harness h(MINI, MINI);
    h.begin();
    SpiralBeltMode last[4];
    for (int i = 0; i < 4; i++) {
        last[i] = SpiralBeltMode::Hold;
    }
    int    handovers = 0;
    double worst     = 0;
    while (true) {
        h.now += SpiralSweep::TICK_MS;
        h.m.readings(h.d);
        const bool           ok[4] = { true, true, true, true };
        const SpiralCommand& cmd   = h.sweep.update(h.now, h.d, ok);
        if (h.sweep.done() || h.sweep.failed()) {
            break;
        }
        for (int i = 0; i < 4; i++) {
            if (last[i] == SpiralBeltMode::Pull && cmd.mode[i] == SpiralBeltMode::Hold) {
                worst = std::max(worst, double(std::fabs(cmd.holdMm[i] - h.d[i])));
                handovers++;
            }
            last[i] = cmd.mode[i];
        }
        h.m.step(cmd, h.now / 1000.0);
    }
    EXPECT_GT(handovers, 10);
    EXPECT_LT(worst, 0.1) << "a belt that stopped pulling was told to jump " << worst << " mm";
}

TEST(SpiralSweep, HeldBeltsLandAtTheMeasuringTension) {
    Harness h(MINI, MINI);  // the machine knows the anchors and the friction exactly
    h.begin();
    double sumErr = 0;
    long   n      = 0;
    while (h.tick()) {
        const SpiralCommand& cmd    = h.sweep.command();
        int                  np     = 0;
        bool                 inside = true;
        for (int i = 0; i < 4; i++) {
            if (cmd.mode[i] == SpiralBeltMode::Pull) {
                np++;
                inside = inside && cmd.pullKg[i] > 0.51f * h.cfg.tensionKg && cmd.pullKg[i] < 1.59f * h.cfg.tensionKg;
            }
        }
        if (np != 2 || !inside) {
            continue;
        }
        for (int i = 0; i < 4; i++) {
            if (cmd.mode[i] == SpiralBeltMode::Hold) {
                sumErr += std::fabs(h.m.tension[i] - h.cfg.tensionKg);
                n++;
            }
        }
    }
    ASSERT_GT(n, 1000);
    EXPECT_LT(sumErr / n, 0.3) << "held belts were off the measuring tension by " << sumErr / n << " kg on average";
}

TEST(SpiralSweep, SamplesComeFromTwoPullingBelts) {
    Harness h(MINI, MINI);
    h.begin();
    while (h.tick()) {}
    ASSERT_TRUE(h.sweep.done());
    for (int k = 0; k < h.sweep.sampleCount(); k++) {
        const SpiralSample& s    = h.buf[k];
        int                 bits = 0;
        for (int i = 0; i < 4; i++) {
            bits += (s.pulling >> i) & 1;
            EXPECT_GT(s.d[i], 200);
            EXPECT_LT(s.d[i], 1500);
        }
        EXPECT_EQ(bits, 2) << "sample " << k;
        EXPECT_TRUE(std::isfinite(s.warmX) && std::isfinite(s.warmY));
    }
    // about one sample per windowMm of the path it kept
    const double expected = h.sweep.pathMm() * h.sweep.keptFraction() / h.cfg.windowMm;
    EXPECT_NEAR(h.sweep.sampleCount(), expected, 0.25 * expected);
}

TEST(SpiralSweep, TurnsRoundForTheWayBack) {
    Harness h(MINI, MINI);
    h.begin();
    double px = h.sweep.targetX(), py = h.sweep.targetY();
    int    anticlockwise = 0, clockwise = 0, turns = 0, lastSign = 0;
    while (h.tick()) {
        const double x = h.sweep.targetX(), y = h.sweep.targetY();
        const double cross = (px - h.cfg.centerX) * (y - py) - (py - h.cfg.centerY) * (x - px);
        if (h.sweep.phase() == SpiralSweep::Phase::Out || h.sweep.phase() == SpiralSweep::Phase::Ring ||
            h.sweep.phase() == SpiralSweep::Phase::Back) {
            const int sign = cross > 1e-6 ? 1 : (cross < -1e-6 ? -1 : 0);
            anticlockwise += sign > 0;
            clockwise += sign < 0;
            if (sign != 0 && lastSign != 0 && sign != lastSign) {
                turns++;
            }
            if (sign != 0) {
                lastSign = sign;
            }
        }
        px = x;
        py = y;
    }
    EXPECT_GT(anticlockwise, 1000);
    EXPECT_GT(clockwise, 1000);
    EXPECT_EQ(turns, 1);
}

TEST(SpiralSweep, GrowsOnlyAsFarAsAllowed) {
    Harness h(MINI, MINI);
    h.begin(false);  // nothing ever allows growth: it may still grow one step per lap held at the limit
    float worst = 0;
    while (h.tick()) {
        if (h.sweep.phase() == SpiralSweep::Phase::Out) {
            worst = std::max(worst, h.sweep.rho() - h.sweep.allowedRho());
        }
    }
    EXPECT_TRUE(h.sweep.done()) << h.sweep.failure();
    EXPECT_LE(worst, 1e-5f);
    EXPECT_GT(h.sweep.forcedGrowth(), 3);
}

TEST(SpiralSweep, FailsWhenAHeldBeltCannotFollow) {
    Harness h(MINI, MINI);
    h.begin();
    bool stuck = false;
    while (h.tick()) {
        if (!stuck && h.now > 20000) {
            for (int i = 0; i < 4; i++) {
                if (h.sweep.command().mode[i] == SpiralBeltMode::Hold) {
                    h.m.stick(i);
                    stuck = true;
                    break;
                }
            }
        }
    }
    ASSERT_TRUE(h.sweep.failed());
    EXPECT_NE(std::string(h.sweep.failure()).find("could not follow its target"), std::string::npos) << h.sweep.failure();
}

TEST(SpiralSweep, FailsWhenAPullingBeltIsPulledOut) {
    Harness h(MINI, MINI);
    h.begin();
    int victim = -1;
    while (h.tick()) {
        if (victim < 0 && h.now > 20000) {
            for (int i = 0; i < 4; i++) {
                if (h.sweep.command().mode[i] == SpiralBeltMode::Pull) {
                    victim = i;
                    break;
                }
            }
        }
        if (victim >= 0) {
            h.m.extraRead[victim] += 10 * SpiralSweep::TICK_MS / 1000.0;  // dragged out at 10 mm/s
        }
    }
    ASSERT_TRUE(h.sweep.failed());
    EXPECT_NE(std::string(h.sweep.failure()).find("was pulled out"), std::string::npos) << h.sweep.failure();
}

TEST(SpiralSweep, EveryTickIsKeptOrHasAReason) {
    Harness h(MINI, MINI);
    h.begin();
    while (h.tick()) {}
    ASSERT_TRUE(h.sweep.done());
    long lost = 0;
    for (int i = 1; i < int(SpiralSweep::Loss::COUNT); i++) {
        lost += h.sweep.lostTicks(SpiralSweep::Loss(i));
    }
    EXPECT_EQ(h.sweep.movingTicks(), h.sweep.keptTicks() + lost);
    EXPECT_EQ(h.sweep.lostTicks(SpiralSweep::Loss::None), 0);
    EXPECT_GT(h.sweep.lostTicks(SpiralSweep::Loss::TakeUp), 0);     // after every handover
    EXPECT_GT(h.sweep.lostTicks(SpiralSweep::Loss::ThreeHeld), 0);  // a few percent of the path
    EXPECT_GT(h.sweep.lostTicks(SpiralSweep::Loss::Ramp), 0);       // the start, the turn and the end
    EXPECT_EQ(h.sweep.lostTicks(SpiralSweep::Loss::Current), 0);    // this harness always reports the current on target
}

TEST(SpiralSweep, NamesTheMainReasonDataWasLost) {
    Harness h(MINI, MINI);
    h.begin();
    const bool never[4] = { false, false, false, false };  // no pulling belt ever reaches its current
    for (int k = 0; k < 6000; k++) {
        h.now += SpiralSweep::TICK_MS;
        h.m.readings(h.d);
        const SpiralCommand& cmd = h.sweep.update(h.now, h.d, never);
        ASSERT_FALSE(h.sweep.failed()) << h.sweep.failure();
        h.m.step(cmd, h.now / 1000.0);
    }
    EXPECT_EQ(h.sweep.sampleCount(), 0);
    EXPECT_EQ(h.sweep.mainLoss(), SpiralSweep::Loss::Current);
    EXPECT_STREQ(SpiralSweep::lossName(h.sweep.mainLoss()), "current off target");
}

TEST(SpiralSweep, OffsetsAreWorkedOutOnlyWhileTwoBeltsHold) {
    // With the anchors wrong, a belt that starts holding is off the model's distance by some mm (its offset), and
    // its target then closes on the model at offsetDecayMmS. While three belts hold, the targets must follow the
    // model's distance exactly instead: shortening one would pull it against the two that set the sled's position.
    const double wrong[5] = { MINI[0] + 40, MINI[1] - 35, MINI[2] - 30, MINI[3] + 45, MINI[4] + 38 };
    Harness      h(MINI, wrong);
    h.begin();
    double ex[4], ey[4];
    spiraltest::anchorsOf(wrong, ex, ey);
    SpiralBeltMode lastMode[4];
    double         lastTarget[4] = {}, lastModel[4] = {};
    bool           have            = false;
    long           threeHeldChecks = 0, twoHeldDecays = 0;
    double         worstThreeHeld = 0;
    const double   step           = h.cfg.offsetDecayMmS * SpiralSweep::TICK_MS / 1000.0;
    while (true) {
        h.now += SpiralSweep::TICK_MS;
        h.m.readings(h.d);
        const bool           ok[4] = { true, true, true, true };
        const SpiralCommand& cmd   = h.sweep.update(h.now, h.d, ok);
        if (h.sweep.done() || h.sweep.failed()) {
            break;
        }
        int held = 0;
        for (int i = 0; i < 4; i++) {
            held += cmd.mode[i] == SpiralBeltMode::Hold;
        }
        for (int i = 0; i < 4; i++) {
            const double model = std::hypot(h.sweep.targetX() - ex[i], h.sweep.targetY() - ey[i]);
            if (have && cmd.mode[i] == SpiralBeltMode::Hold && lastMode[i] == SpiralBeltMode::Hold) {
                const double drift = std::fabs((cmd.holdMm[i] - lastTarget[i]) - (model - lastModel[i]));
                if (held == 3) {
                    worstThreeHeld = std::max(worstThreeHeld, drift);
                    threeHeldChecks++;
                } else if (drift > 0.5 * step) {
                    twoHeldDecays++;
                }
            }
            lastMode[i]   = cmd.mode[i];
            lastTarget[i] = cmd.holdMm[i];
            lastModel[i]  = model;
        }
        have = true;
        h.m.step(cmd, h.now / 1000.0);
    }
    ASSERT_GT(threeHeldChecks, 100);
    EXPECT_GT(twoHeldDecays, 1000);  // the offsets are being worked out the rest of the time
    EXPECT_LT(worstThreeHeld, 0.2 * step) << "a held belt's target moved off the model's path while three belts held";
}

TEST(SpiralSweep, KeepsTheBeltsTightWithAWrongAnchorEstimate) {
    const double wrong[5] = { MINI[0] + 40, MINI[1] - 35, MINI[2] - 30, MINI[3] + 45, MINI[4] + 38 };
    Harness      h(MINI, wrong);
    h.begin();
    double lowest = 1e9;
    while (h.tick()) {
        if (h.now > 2000) {
            for (int i = 0; i < 4; i++) {
                lowest = std::min(lowest, h.m.tension[i]);
            }
        }
    }
    EXPECT_TRUE(h.sweep.done()) << h.sweep.failure();
    EXPECT_GT(lowest, 2.0) << "a belt went nearly slack (" << lowest << " kg) with anchors 40 mm off";
}
