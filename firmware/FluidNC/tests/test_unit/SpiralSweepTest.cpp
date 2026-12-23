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
    // A Mini frame lying the other way (36vmaslow.local, 2026-12-22): wider than it is tall
    const double WIDE[5] = { 4.4, 691.9, 1216.7, 696.4, 1214.0 };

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
            // This machine has no motors: a held belt is where it is told to be. The limit on how hard its motor may be
            // driven, given as a distance the target may lead it, says nothing here (SpiralClosedLoopTest has motors).
            cfg.leadMarginMmS = 0;
            m.armExt          = 151;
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

// On the way to the first ring no belt may be near the turning point between coming in and paying out: with the frame only
// guessed (a square, for one 2.5 times as wide as it is high, or as high as it is wide) it would be given the wrong job and
// be pulled out while it pulls
TEST(SpiralSweep, JoinsTheFirstRingWithEveryBeltDoingTheRightJob) {
    const double frames[2][5] = { { 3, 600, 1500, 604, 1497 }, { -2, 1500, 600, 1496, 603 } };
    const double side         = std::hypot(1500, 600) / std::sqrt(2.0);
    const double guess[5]     = { 0, side, side, side, side };
    double       worst        = 0;
    int          starts       = 0;
    for (const auto& frame : frames) {
        for (int dx = -100; dx <= 100; dx += 20) {
            for (int dy = -100; dy <= 100; dy += 20) {
                Harness h(frame, guess);
                h.m.place((frame[0] + frame[2] + frame[4]) / 4 + dx, (frame[1] + frame[3]) / 4 + dy);
                h.begin(false);
                h.sweep.stayInside(1);
                double shortest[4] = { 1e9, 1e9, 1e9, 1e9 };
                while (h.sweep.phase() == SpiralSweep::Phase::LeadIn && h.tick()) {
                    for (int i = 0; i < 4; i++) {
                        const bool pulls = h.sweep.command().mode[i] == SpiralBeltMode::Pull;
                        shortest[i]      = pulls ? std::min(shortest[i], double(h.d[i])) : 1e9;
                        worst            = std::max(worst, h.d[i] - shortest[i]);
                    }
                }
                ASSERT_FALSE(h.sweep.failed()) << h.sweep.failure() << ", started " << dx << ", " << dy << " mm off the middle";
                starts++;
            }
        }
    }
    printf("  %d starts: a pulling belt was drawn out %.1f mm at most on the way to the first ring\n", starts, worst);
    EXPECT_LT(worst, 1.5);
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
                inside = inside && cmd.pullKg[i] > 0.71f * h.cfg.tensionKg && cmd.pullKg[i] < 1.59f * h.cfg.tensionKg;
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

// The path goes round the ring and back the other way, turning back at an end of the ring's short axis whichever way the
// frame lies.
static void expectTurnsBackAtTheShortAxis(const double* frame) {
    Harness h(frame, frame);
    h.begin();
    const bool wide = h.cfg.halfWidth > h.cfg.halfHeight;
    double     px = h.sweep.targetX(), py = h.sweep.targetY();
    int        anticlockwise = 0, clockwise = 0, turns = 0, lastSign = 0, onRing = 0;
    double     turnX = 0, turnY = 0;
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
                turnX = x;
                turnY = y;
            }
            onRing += h.sweep.rho() > 0.999f;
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
    // Most of the run is on the outer ring, about as far each way
    EXPECT_GT(onRing, 0.6 * (anticlockwise + clockwise));
    EXPECT_NEAR(double(clockwise) / anticlockwise, 0.6, 0.25);
    if (wide) {  // the top or bottom of a wide frame
        EXPECT_NEAR(std::fabs(turnY - h.cfg.centerY), h.cfg.halfHeight, 2.0);
        EXPECT_NEAR(turnX, h.cfg.centerX, 5.0);
    } else {  // the left or right of a tall one
        EXPECT_NEAR(std::fabs(turnX - h.cfg.centerX), h.cfg.halfWidth, 2.0);
        EXPECT_NEAR(turnY, h.cfg.centerY, 5.0);
    }
}

TEST(SpiralSweep, TurnsRoundForTheWayBack) {
    expectTurnsBackAtTheShortAxis(MINI);
}

TEST(SpiralSweep, TurnsRoundForTheWayBackOnAWideFrame) {
    expectTurnsBackAtTheShortAxis(WIDE);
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

// A held belt that stops coming out (the sled isn't being pulled away, or is blocked): the path waits for it instead
// of running on, the belt's target stays close to its reading so its motor doesn't unwind belt inside the arm, its
// planned tension is raised, and the run gives up after a few seconds
TEST(SpiralSweep, WaitsForAHeldBeltThatStopsComingOutThenFails) {
    Harness h(MINI, MINI);
    h.cfg.leadMarginMmS = SpiralSweepConfig().leadMarginMmS;
    h.begin();
    int           stuck    = -1;
    unsigned long stuckAt  = 0;
    double        worstLag = 0, lastPwm = 0, mostPwm = 0, pathAtStick = 0, pathAfter = 0, boost = 0;
    float         lowFeed = 1, lastFeed = 1, steepest = 0;
    for (; h.tick(); lastFeed = h.sweep.feed()) {
        if (stuck < 0 && h.now > 20000 && h.sweep.feed() > 0.99f) {
            int held = 0;
            for (int i = 0; i < 4; i++) {
                held += h.sweep.command().mode[i] == SpiralBeltMode::Hold;
            }
            for (int i = 0; i < 4 && held == 2; i++) {
                if (h.sweep.command().mode[i] == SpiralBeltMode::Hold) {
                    h.m.stick(i);
                    stuck       = i;
                    stuckAt     = h.now;
                    pathAtStick = h.sweep.pathMm();
                    break;
                }
            }
        } else if (stuck >= 0 && h.sweep.command().mode[stuck] == SpiralBeltMode::Hold) {
            worstLag                 = std::max(worstLag, double(-h.sweep.holdError(stuck)));
            const SpiralCommand& cmd = h.sweep.command();
            lastPwm                  = cmd.holdPwm[stuck] + h.cfg.holdGainPwmPerMm * (cmd.holdMm[stuck] - h.m.stuckRead[stuck]);
            mostPwm                  = std::max(mostPwm, lastPwm);
            pathAfter                = h.sweep.pathMm();
            boost                    = std::max(boost, double(h.sweep.boost(stuck)));
            lowFeed                  = std::min(lowFeed, h.sweep.feed());
            steepest                 = std::max(steepest, lastFeed - h.sweep.feed());
        }
    }
    ASSERT_GE(stuck, 0);
    ASSERT_TRUE(h.sweep.failed());
    EXPECT_NE(std::string(h.sweep.failure()).find("is not being pulled out"), std::string::npos) << h.sweep.failure();
    EXPECT_LT(worstLag, 7.5) << "the path ran on ahead of a belt that wasn't coming";
    EXPECT_LT(pathAfter - pathAtStick, 10.0);
    // It creeps rather than stops: stopped dead, three belts lock the sled where it is
    EXPECT_GT(pathAfter - pathAtStick, 1.0);
    EXPECT_GE(lowFeed, h.cfg.waitFeed - 1e-4f);
    EXPECT_LT(steepest, h.cfg.feedFallPerS * SpiralSweep::TICK_MS / 1000.0f * 1.01f) << "the path braked too hard";
    // (it was moving when it stuck, and what it was given then falls as its measured speed does)
    EXPECT_LT(mostPwm, h.cfg.holdStartPwm + h.cfg.holdPwmPerMmS * (h.cfg.speed + h.cfg.leadMarginMmS));
    EXPECT_LT(lastPwm, h.cfg.holdStartPwm + h.cfg.holdPwmPerMmS * h.cfg.leadMarginMmS + 1)
        << "the belt's motor was told to pay out belt that wasn't leaving";
    EXPECT_GT(boost, 3.0) << "the stuck belt's planned tension was not raised";
    EXPECT_NEAR((h.now - stuckAt) / 1000.0, h.cfg.waitFailS, 1.5);
}

// A belt that isn't coming out needs extra tension, and a pull that would pass its limit for it. The other held belt, which
// is tight, gives up some of its own tension first, down to half, and the stuck belt keeps what it needs. (The stuck
// belt's extra tension used to go first: that left the pull it needed at the minimum, and simulated runs stopped there.)
TEST(SpiralSweep, ATightBeltGivesUpTensionForOneThatIsStuck) {
    const float t0       = SpiralSweepConfig().tensionKg;
    double      lowTight = 100, lowStuck = 100, meanTight = 0, meanStuck = 0, mostPull = 0;
    int         limited = 0;
    for (unsigned long at = 12000; at < 60000; at += 4000) {
        for (int which = 0; which < 2; which++) {
            Harness h(MINI, MINI);
            h.begin();
            int stuck = -1;
            while (h.tick()) {
                int held[4], n = 0;
                for (int i = 0; i < 4; i++) {
                    if (h.sweep.command().mode[i] == SpiralBeltMode::Hold) {
                        held[n++] = i;
                    } else {
                        mostPull = std::max(mostPull, double(h.sweep.plannedKg(i)));
                    }
                }
                if (stuck < 0 && h.now > at && n == 2 && h.sweep.feed() > 0.99f) {
                    stuck = held[which];
                    h.m.stick(stuck);
                } else if (stuck >= 0 && n == 2 && h.sweep.boost(stuck) > 3 && (held[0] == stuck || held[1] == stuck)) {
                    const int tight   = held[0] == stuck ? held[1] : held[0];
                    bool      atLimit = false;
                    for (int i = 0; i < 4; i++) {
                        atLimit = atLimit || (h.sweep.command().mode[i] == SpiralBeltMode::Pull &&
                                              h.sweep.plannedKg(i) > SpiralSweep::MAX_KG_FRAC * t0 - 0.01f);
                    }
                    if (atLimit && h.sweep.boost(tight) < 0.5f) {
                        limited++;
                        lowTight = std::min(lowTight, double(h.sweep.plannedKg(tight)));
                        lowStuck = std::min(lowStuck, double(h.sweep.plannedKg(stuck)));
                        meanTight += h.sweep.plannedKg(tight);
                        meanStuck += h.sweep.plannedKg(stuck);
                    }
                }
            }
        }
    }
    ASSERT_GT(limited, 100) << "no pull reached its limit: the test shows nothing";
    printf("  tight belt %.1f kg on average, %.1f at least; stuck belt %.1f on average, %.1f at least; strongest pull %.1f (%d ticks)\n",
           meanTight / limited,
           lowTight,
           meanStuck / limited,
           lowStuck,
           mostPull,
           limited);
    EXPECT_GT(lowTight, SpiralSweep::SHARE_KG_FRAC * t0 - 0.5f);
    EXPECT_GT(lowStuck, t0);
    EXPECT_GT(meanStuck / limited, t0 + 3);
    EXPECT_LE(mostPull, SpiralSweep::MAX_KG_FRAC_WAIT * t0 + 0.01f);
}

// Where a belt stops coming in and starts paying out, three belts hold for a moment and one pulls. That pull goes on as
// planned: dropped to the measuring tension, as it used to be, it no longer drew out the belt on the far side.
TEST(SpiralSweep, TheLastPullKeepsItsTensionWhileThreeBeltsHold) {
    Harness h(MINI, MINI);
    h.begin();
    double before[4] = {}, worst = 0, most = 0;
    int    pullsBefore = 0, stretches = 0;
    while (h.tick()) {
        int pulls = 0, last = -1;
        for (int i = 0; i < 4; i++) {
            if (h.sweep.command().mode[i] == SpiralBeltMode::Pull) {
                pulls++;
                last = i;
            }
        }
        if (pulls == 1 && pullsBefore == 2 && h.sweep.speedNow() > 0.99f * h.cfg.speed) {
            stretches++;
            worst = std::max(worst, std::fabs(h.sweep.plannedKg(last) - before[last]));
            most  = std::max(most, std::fabs(before[last] - h.cfg.tensionKg));
        }
        for (int i = 0; i < 4; i++) {
            before[i] = h.sweep.plannedKg(i);
        }
        pullsBefore = pulls;
    }
    ASSERT_TRUE(h.sweep.done()) << h.sweep.failure();
    printf("  %d stretches: the pull changed by %.2f kg at most on going into one; it was up to %.1f kg off the measuring tension\n",
           stretches,
           worst,
           most);
    EXPECT_GT(stretches, 5);
    EXPECT_GT(most, 1.5) << "every pull was at the measuring tension anyway: the test shows nothing";
    EXPECT_LT(worst, 0.5);
}

// A belt that is only slow for a moment: the path slows down and picks up again, and the run completes
TEST(SpiralSweep, SlowsDownForABeltThatFallsBehindAndCarriesOn) {
    Harness h(MINI, MINI);
    h.begin();
    int           stuck      = -1;
    unsigned long stuckAt    = 0;
    float         lowestFeed = 1;
    while (h.tick()) {
        if (stuck < 0 && h.now > 20000 && h.now < 21000) {
            int held = 0;
            for (int i = 0; i < 4; i++) {
                held += h.sweep.command().mode[i] == SpiralBeltMode::Hold;
            }
            for (int i = 0; i < 4 && held == 2; i++) {
                if (h.sweep.command().mode[i] == SpiralBeltMode::Hold) {
                    h.m.stick(i);
                    stuck   = i;
                    stuckAt = h.now;
                    break;
                }
            }
        } else if (stuck >= 0 && h.m.stuck[stuck] && h.now - stuckAt > 1500) {
            h.m.stuck[stuck] = false;  // it comes free again
        }
        if (stuck >= 0) {
            lowestFeed = std::min(lowestFeed, h.sweep.feed());
        }
    }
    ASSERT_GE(stuck, 0);
    EXPECT_TRUE(h.sweep.done()) << h.sweep.failure();
    EXPECT_LT(lowestFeed, 0.1f);
    EXPECT_GT(h.sweep.feed(), 0.99f);
    EXPECT_GT(h.sweep.lostTicks(SpiralSweep::Loss::Waiting), 50);
}

// A pulling belt that stops coming in while the sled moves on is going slack, whatever its motor current says, and
// when it races to catch up it isn't taut yet either: no samples from then (a Mini, 2026-11-24: 27 mm slack for 4 s
// with the current on target, and the samples taken meanwhile took the fit from 0.49 to 0.86 mm)
TEST(SpiralSweep, TakesNoSamplesWhileAPullingBeltFallsBehind) {
    Harness h(MINI, MINI);
    h.begin();
    int    belt   = -1;
    double frozen = 0, from = 0, to = 0;
    long   before = 0;
    while (true) {
        h.now += SpiralSweep::TICK_MS;
        h.m.readings(h.d);
        if (belt < 0 && h.now > 30000 && h.sweep.feed() > 0.99f) {
            for (int i = 0; i < 4 && belt < 0; i++) {
                if (h.sweep.pulling(i) && std::fabs(h.sweep.slip(i)) < 0.5f && h.sweep.command().pullSpeed[i] > 8) {
                    belt   = i;
                    frozen = h.d[i];
                    from   = h.now / 1000.0;
                    before = h.sweep.lostTicks(SpiralSweep::Loss::Slack);
                }
            }
        }
        if (belt >= 0 && h.now / 1000.0 < from + 1.5) {
            h.d[belt] = float(frozen);  // it stands while the sled comes on: 12 mm or more behind in the end
            to        = h.now / 1000.0;
        }
        const bool           ok[4] = { true, true, true, true };  // the current says nothing
        const SpiralCommand& cmd   = h.sweep.update(h.now, h.d, ok);
        if (h.sweep.done() || h.sweep.failed()) {
            break;
        }
        h.m.step(cmd, h.now / 1000.0);
        ASSERT_LT(h.now, 3600000u);
    }
    ASSERT_GE(belt, 0);
    ASSERT_FALSE(h.sweep.failed()) << h.sweep.failure();
    EXPECT_GT(h.sweep.lostTicks(SpiralSweep::Loss::Slack), 100);
    EXPECT_LT(before, 0.02 * from * 1000 / SpiralSweep::TICK_MS) << "slack was seen in normal running";
    for (int k = 0; k < h.sweep.sampleCount(); k++) {
        const double t = h.buf[k].t;
        EXPECT_FALSE(t > from + 0.3 && t < to + 0.5) << "a sample at " << t << " s, belt behind from " << from << " to " << to;
    }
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

// A new estimate that moves the frame a long way (here from a square guess to the real, wide frame): the ring goes to the
// new frame's centre and takes its size, but no belt is asked for a jump, and the path closes on the new ring slowly.
TEST(SpiralSweep, ANewEstimateMovesTheRingNotTheBelts) {
    const double side     = std::hypot(WIDE[4], WIDE[1]) / std::sqrt(2.0);
    const double guess[5] = { 0, side, side, side, side };
    Harness      h(WIDE, guess);
    h.cfg.frameFraction = 0.2f;
    h.m.armExt          = h.cfg.armExtMm;
    // The sled really stands in the middle of the wide frame, which looks like the middle of the square too
    h.m.place((WIDE[0] + WIDE[2] + WIDE[4]) / 4, (WIDE[1] + WIDE[3]) / 4);
    h.begin(false);
    h.sweep.stayInside(1);
    while (h.now < 15000 && h.tick()) {}
    ASSERT_EQ(h.sweep.phase(), SpiralSweep::Phase::Out) << h.sweep.failure();
    EXPECT_LE(h.sweep.rho() * h.cfg.halfWidth, h.cfg.firstRing + 0.1f) << "it left the first ring before it knew the frame";
    EXPECT_FLOAT_EQ(h.sweep.centerX(), h.cfg.centerX);

    const SpiralCommand before = h.sweep.command();
    ASSERT_TRUE(h.sweep.setAnchors(WIDE));
    EXPECT_NEAR(h.sweep.centerX(), (WIDE[0] + WIDE[2] + WIDE[4]) / 4, 0.01);
    EXPECT_NEAR(h.sweep.centerY(), (WIDE[1] + WIDE[3]) / 4, 0.01);
    EXPECT_NEAR(h.sweep.halfWidth(), 0.2 * ((WIDE[2] - WIDE[0]) + WIDE[4]) / 2, 0.01);
    EXPECT_NEAR(h.sweep.halfHeight(), 0.2 * (WIDE[1] + WIDE[3]) / 2, 0.01);

    float last[4];
    for (int i = 0; i < 4; i++) {
        last[i] = before.holdMm[i];
    }
    SpiralBeltMode mode[4];
    std::copy(before.mode, before.mode + 4, mode);
    const double perTick = (h.cfg.speed + h.cfg.shiftMmS + h.cfg.offsetDecayMmS) * SpiralSweep::TICK_MS / 1000.0;
    for (int k = 0; k < 300; k++) {
        ASSERT_TRUE(h.tick()) << h.sweep.failure();
        for (int i = 0; i < 4; i++) {
            const SpiralCommand& cmd = h.sweep.command();
            if (mode[i] == SpiralBeltMode::Hold && cmd.mode[i] == SpiralBeltMode::Hold) {
                // (0.35 mm: how far the limit on a target's lead over its belt may move it by itself)
                EXPECT_LT(std::fabs(cmd.holdMm[i] - last[i]), perTick + 0.35) << "belt " << i << ", tick " << k;
            }
            mode[i] = cmd.mode[i];
            last[i] = cmd.holdMm[i];
        }
    }
    h.sweep.allowRho(1);
    while (h.tick()) {}
    EXPECT_TRUE(h.sweep.done()) << h.sweep.failure();
    EXPECT_LT(h.sweep.shift(), 0.1f);
    EXPECT_NEAR(h.m.x, (WIDE[0] + WIDE[2] + WIDE[4]) / 4, 2.0);
    EXPECT_NEAR(h.m.y, (WIDE[1] + WIDE[3]) / 4, 2.0);
}

// A pulling belt that hangs slack reads too long, so the four lengths together say that the sled is somewhere else. The path
// must stay where the held belts are: on 36vmaslow.local (2026-12-22) a new estimate moved it 30 mm at once.
TEST(SpiralSweep, ANewEstimateWithASlackBeltLeavesThePathWhereItIs) {
    int tried = 0;
    for (unsigned long at = 15000; at < 90000; at += 5000) {
        Harness h(MINI, MINI);
        h.begin();
        while (h.now < at && h.tick()) {}
        int belt = -1, held = 0;
        for (int i = 0; i < 4; i++) {
            const bool pulls = h.sweep.command().mode[i] == SpiralBeltMode::Pull;
            held += !pulls;
            belt = pulls && (belt < 0 || h.sweep.command().pullSpeed[i] > h.sweep.command().pullSpeed[belt]) ? i : belt;
        }
        if (held != 2 || h.sweep.command().pullSpeed[belt] < 8) {
            continue;
        }
        h.m.stick(belt);  // it stops coming in, and the held belts let the sled go on
        const unsigned long stuckAt = h.now;
        while (h.now < stuckAt + 2500 && h.tick() && h.sweep.command().mode[belt] == SpiralBeltMode::Pull) {}
        held = 0;
        for (int i = 0; i < 4; i++) {
            held += h.sweep.command().mode[i] == SpiralBeltMode::Hold;
        }
        if (held != 2 || h.sweep.failed() || h.sweep.behind(belt) < 6) {
            continue;
        }
        tried++;
        const float x = h.sweep.targetX(), y = h.sweep.targetY();
        ASSERT_TRUE(h.sweep.setAnchors(MINI));
        EXPECT_LT(std::hypot(h.sweep.targetX() - x, h.sweep.targetY() - y), 0.5)
            << "with a belt " << h.sweep.behind(belt) << " mm slack at " << at / 1000 << " s";
    }
    EXPECT_GE(tried, 4);
}

// No belt goes on pulling where the path takes the sled away from its anchor. Belts change over one by one: where the path
// turned to the centre straight across the line between two opposite anchors, those two belts were level, and that kept a
// third from being let go. It was pulled out, and the run stopped (in simulation, on a tall Mini, 2026-12-22). With these
// ways out the path turns there, to about half a degree.
TEST(SpiralSweep, NoBeltPullsWhileThePathDragsItOut) {
    for (const double* frame : { MINI, WIDE }) {
        for (float outLaps : { 0.696f, 0.698f, 1.0f, 1.196f, 1.198f }) {
            Harness h(frame, frame);
            h.cfg.outLaps = outLaps;
            h.begin();
            double ax[4], ay[4], last[4] = {}, worst = 0;
            spiraltest::anchorsOf(frame, ax, ay);
            while (h.tick()) {
                for (int i = 0; i < 4; i++) {
                    const double D = std::hypot(h.sweep.targetX() - ax[i], h.sweep.targetY() - ay[i]);
                    // (slower than that, the belts keep the jobs that they have)
                    if (last[i] > 0 && h.sweep.command().mode[i] == SpiralBeltMode::Pull && h.sweep.speedNow() > 0.2f * h.cfg.speed) {
                        worst = std::max(worst, (D - last[i]) * 1000 / SpiralSweep::TICK_MS / h.sweep.speedNow());
                    }
                    last[i] = D;
                }
            }
            EXPECT_TRUE(h.sweep.done()) << h.sweep.failure();
            // 0.05 of the path's speed is where they change over
            EXPECT_LT(worst, 0.07) << outLaps << " laps out, " << (frame == MINI ? "tall" : "wide") << " frame";
        }
    }
}

// Stored anchors 20 mm off: until the first estimate, tight belts run from the path's rate, and over several seconds that adds
// up to more than the slack that spoils the data. Their data must count all the same, or there never is an estimate (8 of 576
// simulated runs stopped that way, 2026-12-22).
TEST(SpiralSweep, TightBeltsDoNotLookSlackWhileTheStoredAnchorsAreOff) {
    int least = 1000;
    for (const double* frame : { MINI, WIDE }) {
        for (int signs = 0; signs < 32; signs++) {
            double stored[5];
            for (int i = 0; i < 5; i++) {
                stored[i] = frame[i] + (signs >> i & 1 ? 20 : -20);
            }
            Harness h(frame, stored);
            h.begin(false);
            while (h.tick() && h.sweep.laps() < 1.0f) {}
            ASSERT_FALSE(h.sweep.failed()) << h.sweep.failure();
            least = std::min(least, h.sweep.sampleCount());
        }
    }
    EXPECT_GE(least, 30);  // the first estimate takes 20
}

// What the held belts' motors get: the drive that pays out as fast as the path wants, none for a belt that comes in
TEST(SpiralSweep, HeldBeltsAreDrivenAtThePathsSpeed) {
    Harness h(MINI, MINI);
    h.begin();
    double ax[4], ay[4], last[4] = {}, most = 0;
    spiraltest::anchorsOf(MINI, ax, ay);
    long n = 0;
    while (h.tick()) {
        for (int i = 0; i < 4; i++) {
            const double D    = std::hypot(h.sweep.targetX() - ax[i], h.sweep.targetY() - ay[i]),
                         rate = (D - last[i]) * 1000 / SpiralSweep::TICK_MS;
            if (last[i] > 0 && h.sweep.command().mode[i] == SpiralBeltMode::Hold) {
                const double pwm = h.sweep.command().holdPwm[i];
                if (rate > 3) {
                    EXPECT_NEAR(pwm, h.cfg.holdStartPwm + h.cfg.holdPwmPerMmS * rate, 2);
                    n++;
                } else if (rate < -0.1) {
                    EXPECT_FLOAT_EQ(float(pwm), 0);
                }
                most = std::max(most, pwm);
            }
            last[i] = D;
        }
    }
    EXPECT_GT(n, 5000);
    // (on the way out the path also moves outwards, up to a tenth faster than its set speed)
    EXPECT_LT(most, h.cfg.holdStartPwm + h.cfg.holdPwmPerMmS * h.cfg.speed * 1.12);
}

TEST(SpiralSweep, TakesNoNewEstimateOnTheWayInOrOut) {
    Harness h(MINI, MINI);
    h.m.place(h.cfg.centerX + 80, h.cfg.centerY + 80);
    h.begin();
    const double moved[5] = { MINI[0] + 10, MINI[1] + 10, MINI[2] - 10, MINI[3] - 10, MINI[4] + 5 };
    ASSERT_TRUE(h.tick());
    ASSERT_EQ(h.sweep.phase(), SpiralSweep::Phase::LeadIn);
    EXPECT_FALSE(h.sweep.setAnchors(moved));
    EXPECT_FLOAT_EQ(h.sweep.centerX(), h.cfg.centerX);
    while (h.tick() && h.sweep.phase() != SpiralSweep::Phase::LeadOut) {}
    ASSERT_EQ(h.sweep.phase(), SpiralSweep::Phase::LeadOut) << h.sweep.failure();
    EXPECT_FALSE(h.sweep.setAnchors(moved));
}

TEST(SpiralSweep, StaysOnTheFirstRingUntilThereIsAFrame) {
    Harness h(MINI, MINI);
    h.begin(false);
    h.sweep.stayInside(1);
    float widest = 0;
    while (h.now < 120000 && h.tick()) {
        widest = std::max(widest, h.sweep.rho() * std::min(h.cfg.halfWidth, h.cfg.halfHeight));
    }
    ASSERT_FALSE(h.sweep.failed()) << h.sweep.failure();
    EXPECT_GT(h.sweep.laps(), 2.0f);  // not even after the whole lap at the limit that lets it grow otherwise
    EXPECT_LE(widest, h.cfg.firstRing + 0.1f);
}
