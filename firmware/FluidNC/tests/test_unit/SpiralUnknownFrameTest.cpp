// The spiral Find Anchors from a frame it doesn't know (SpiralFindAnchorsConfig::frameKnown false): the anchors it starts
// with are a square that fits the belts at the start, as Calibration::adjustFrameSizeToMatchFirstMeasurement() makes. Run
// against SpiralDynamicMachine.h, whose belts can only pull: on 36vmaslow.local (2026-12-22) both runs that began this way
// stopped after a third of a lap, with BR further and further behind a path that was sliding out of the frame.
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "Maslow/SpiralFindAnchors.h"
#include "SpiralDynamicMachine.h"
#include "SpiralVirtualMachine.h"

using spiraltest::DynamicMaslow;

namespace {
    const double WIDE[5]   = { 6.7, 685.1, 1217.3, 689.7, 1213.5 };   // 36vmaslow.local
    const double TALL[5]   = { -1.1, 1203.3, 702.1, 1201.6, 704.6 };  // the Mini on the bench
    const double SQUARE[5] = { 5, 820, 790, 812, 800 };
    const double SKEWED[5] = { -40, 1010, 1500, 960, 1430 };  // further off a rectangle than any frame measured so far
    const double LARGE[5]  = { 12, 2300, 3611, 2304, 3611 };  // a full-size Maslow's
    const double LARGEST[5] = { 12, 3238, 4335, 3219, 4347 };  // and about the largest one in use

    double widthOf(const double* p) {
        return ((p[2] - p[0]) + p[4]) / 2;
    }
    double heightOf(const double* p) {
        return (p[1] + p[3]) / 2;
    }

    // The side of the square whose corners are d[i] from some point inside it
    double squareSide(const float d[4]) {
        double best = 0, bestError = 1e18, middle = 0;
        for (int i = 0; i < 4; i++) {
            middle += d[i] * d[i] / 2;
        }
        middle = std::sqrt(middle);
        for (double side = 0.8 * middle; side < 1.1 * middle; side += 0.5) {
            const float ax[4] = { 0, float(side), 0, float(side) }, ay[4] = { float(side), float(side), 0, 0 };
            float       x = float(side / 2), y = x;
            SpiralSolver::fitPosition(d, ax, ay, x, y);
            double e = 0;
            for (int i = 0; i < 4; i++) {
                const double r = std::hypot(x - ax[i], y - ay[i]) - d[i];
                e += r * r;
            }
            if (e < bestError) {
                bestError = e;
                best      = side;
            }
        }
        return best;
    }

    struct Outcome {
        SpiralFindAnchors::Status status = SpiralFindAnchors::Status::Idle;
        std::string               failure;
        double                    seconds = 0, laps = 0;
        double                    usedAt = -1, knownAt = -1;        // s
        double                    knownWidth = 0, knownHeight = 0;  // the frame it went by when it began to grow
        double                    furthestBefore = 0;               // from the frame's centre until then, after the way in, mm
        double                    slackSeconds   = 0;               // with more than 5 mm of a belt loose
        double                    params[5]      = {};
        double                    rms            = 0;
        bool                      rough          = false;  // it came with the warning
        double                    speed = 0, speedSd = 0;  // of the sled on the spiral, mm/s
        int                       halts         = 0;       // times it slowed to a third of the path's speed there
        double                    spiralSeconds = 0;
    };

    // From (dx, dy) off the middle, with the belts tight. slipMmPerS: BR's reading runs away at this rate. setUp may
    // change the machine.
    Outcome run(
        const double* frame, double dx, double dy, double slipMmPerS = 0, double maxSeconds = 1000, void (*setUp)(DynamicMaslow&) = nullptr) {
        DynamicMaslow m;
        if (setUp) {
            setUp(m);
        }
        for (int i = 0; i < 5; i++) {
            m.P[i] = frame[i];
        }
        const double cx = (frame[0] + frame[2] + frame[4]) / 4, cy = (frame[1] + frame[3]) / 4;
        m.place(cx + dx, cy + dy);
        float d[4], current[4];
        m.readings(d, current);
        const double side       = squareSide(d);
        const double anchors[5] = { 0, side, side, side, side };

        SpiralFindAnchorsConfig cfg;
        cfg.frameKnown          = false;
        cfg.beltPerRevMm        = float(m.mmPerRev);
        cfg.sweep.centerX       = float(side / 2);
        cfg.sweep.centerY       = float(side / 2);
        cfg.sweep.halfWidth     = float(0.2 * side);
        cfg.sweep.halfHeight    = float(0.2 * side);
        cfg.sweep.frameFraction = 0.2f;
        cfg.sweep.firstRing     = m.mmPerRev < 60 ? 150 : 50;  // as Calibration::spiralStart(): a Maslow 4.1's or a Mini's
        std::vector<SpiralSample> samples(3000);
        SpiralFindAnchors         fa;
        fa.configure(cfg);
        fa.begin(0, d, d, anchors, samples.data(), int(samples.size()));

        Outcome       r;
        unsigned long now   = 0;
        double        lastX = m.x, lastY = m.y, sum = 0, sum2 = 0;
        long          speeds = 0;
        bool          halted = false;
        while (fa.status() == SpiralFindAnchors::Status::Running && now < maxSeconds * 1000) {
            now += 2;
            m.readings(d, current);
            d[3] += float(slipMmPerS * now / 1000.0);
            const SpiralOutput& out = fa.update(now, d, d, current);
            if (fa.status() != SpiralFindAnchors::Status::Running) {
                break;
            }
            m.step(out, d, 0.002);
            const SpiralSweep::Phase phase = fa.sweep().phase();
            if (now % 80 == 0) {
                const double v = std::hypot(m.x - lastX, m.y - lastY) / 0.08;
                lastX          = m.x;
                lastY          = m.y;
                if (phase == SpiralSweep::Phase::Out || phase == SpiralSweep::Phase::Ring || phase == SpiralSweep::Phase::Back) {
                    sum += v;
                    sum2 += v * v;
                    speeds++;
                    if (!halted && v < cfg.sweep.speed / 3) {
                        r.halts++;
                    }
                    halted = v < cfg.sweep.speed * (halted ? 0.8 : 1 / 3.0);
                }
            }
            if (r.usedAt < 0 && fa.usedEstimates() > 0) {
                r.usedAt = now / 1000.0;
            }
            if (r.knownAt < 0 && fa.sweep().phase() != SpiralSweep::Phase::LeadIn) {
                r.furthestBefore = std::max(r.furthestBefore, std::hypot(m.x - cx, m.y - cy));
            }
            if (r.knownAt < 0 && fa.frameKnown()) {
                r.knownAt     = now / 1000.0;
                r.knownWidth  = widthOf(fa.params());
                r.knownHeight = heightOf(fa.params());
            }
            for (int i = 0; i < 4; i++) {
                if (m.slack(i) > 5) {
                    r.slackSeconds += 0.002;
                    break;
                }
            }
        }
        r.seconds       = now / 1000.0;
        r.spiralSeconds = speeds * 0.08;
        if (speeds > 0) {
            r.speed   = sum / speeds;
            r.speedSd = std::sqrt(std::max(0.0, sum2 / speeds - r.speed * r.speed));
        }
        r.laps = fa.sweep().laps();
        if (fa.status() == SpiralFindAnchors::Status::Swept) {
            while (!fa.finalSolve(500)) {}
        }
        r.status  = fa.status();
        r.failure = fa.failure();
        r.rms     = fa.finalRms();
        r.rough   = fa.roughFit();
        for (int i = 0; i < 5; i++) {
            r.params[i] = fa.params()[i];
        }
        return r;
    }

    void expectFound(const char* name, const double* frame, double dx, double dy) {
        const Outcome r = run(frame, dx, dy);
        const double  w = widthOf(frame), h = heightOf(frame);
        ASSERT_EQ(r.status, SpiralFindAnchors::Status::Done) << name << " after " << r.seconds << " s, lap " << r.laps << ": " << r.failure;
        const double off = spiraltest::distortion(frame, r.params, w / 2, h / 2, 0.6 * w, 0.6 * h);
        printf("  %s: frame first used at %.0f s, known at %.0f s as %.0f x %.0f (really %.0f x %.0f), %.1f min in all, distortion %.2f mm "
               "rms\n",
               name,
               r.usedAt,
               r.knownAt,
               r.knownWidth,
               r.knownHeight,
               w,
               h,
               r.seconds / 60,
               off);
        EXPECT_GT(r.usedAt, 0);
        EXPECT_LT(r.knownAt, 90) << name;
        EXPECT_NEAR(r.knownWidth, w, 0.05 * w) << name;
        EXPECT_NEAR(r.knownHeight, h, 0.05 * h) << name;
        EXPECT_LT(r.furthestBefore, 0.2 * std::min(w, h)) << name << ": it went out too far before it knew the frame";
        EXPECT_LT(r.slackSeconds, 10) << name;
        EXPECT_LT(off, 0.5) << name;  // 0.04 before the belts of this machine could stick; 0.17 to 0.39 in 48 runs of each since
        EXPECT_LT(r.rms, 0.3) << name;
    }
}

TEST(SpiralUnknownFrame, FindsAWideFrame) {
    expectFound("wide", WIDE, 31, 100);  // where the sled stood before the second run of 2026-12-22
    expectFound("wide", WIDE, -90, -40);
}

TEST(SpiralUnknownFrame, FindsATallFrame) {
    expectFound("tall", TALL, 40, -60);
}

TEST(SpiralUnknownFrame, FindsASquareFrame) {
    expectFound("square", SQUARE, -50, 50);
}

TEST(SpiralUnknownFrame, IsNotFooledByAFrameThatIsNoRectangle) {
    expectFound("skewed", SKEWED, 60, 40);
}

// A pull that isn't what the current says changes a long belt's length more than a Mini's, so on a large frame even right anchors
// fit less well. With the Mini's 0.7 mm there too, this machine stopped after three laps ("rms 0.98 mm after 3.2 laps"), as did
// most full-size ones in the simulation.
TEST(SpiralUnknownFrame, FindsAFullSizeFrame) {
    const Outcome r = run(LARGE, 150, -120, 0, 3000, [](DynamicMaslow& m) {
        m.mmPerRev   = 43.975;  // a Maslow 4.1's encoder roller and motors
        m.adcPerPwm  = 16;
        m.frictionKg = 4;
        m.sticksPerS = 1;
        m.lossKg[0] = m.lossKg[1] = 2;
        m.lossKg[2] = m.lossKg[3] = 4;
    });
    const double  w = widthOf(LARGE), h = heightOf(LARGE);
    ASSERT_EQ(r.status, SpiralFindAnchors::Status::Done) << "after " << r.seconds << " s, lap " << r.laps << ": " << r.failure;
    const double off = spiraltest::distortion(LARGE, r.params, w / 2, h / 2, 0.6 * w, 0.6 * h);
    printf("  full size: frame known at %.0f s as %.0f x %.0f (really %.0f x %.0f), %.1f min in all, fit rms %.2f mm, distortion %.2f mm "
           "rms\n",
           r.knownAt,
           r.knownWidth,
           r.knownHeight,
           w,
           h,
           r.seconds / 60,
           r.rms,
           off);
    EXPECT_NEAR(r.knownWidth, w, 0.05 * w);
    EXPECT_NEAR(r.knownHeight, h, 0.05 * h);
    EXPECT_LT(off, 3);
}

// Good runs end with a rougher fit on a large frame. At the Mini's 0.5 mm, this one came with the warning to check the settings.
TEST(SpiralUnknownFrame, SaysNothingOfAGoodFitOnALargeFrame) {
    const Outcome r = run(LARGEST, 150, -120, 0, 3000, [](DynamicMaslow& m) {
        m.mmPerRev   = 43.975;
        m.adcPerPwm  = 16;
        m.frictionKg = 4;
        m.sticksPerS = 1;
        m.lossKg[0]  = 0;
        m.lossKg[1] = m.lossKg[2] = 3;
        m.lossKg[3]               = 6;
    });
    ASSERT_EQ(r.status, SpiralFindAnchors::Status::Done) << "after " << r.seconds << " s, lap " << r.laps << ": " << r.failure;
    const double w = widthOf(LARGEST), h = heightOf(LARGEST), off = spiraltest::distortion(LARGEST, r.params, w / 2, h / 2, 0.6 * w, 0.6 * h);
    printf("  largest: %.1f min, fit rms %.2f mm, distortion %.2f mm rms\n", r.seconds / 60, r.rms, off);
    EXPECT_LT(off, 3);
    EXPECT_GT(r.rms, 0.5);
    EXPECT_FALSE(r.rough);
}

TEST(SpiralUnknownFrame, AllowsLongBeltsALooserFit) {
    struct Limits {
        float first, warn;
    };
    auto limits = [](const double* frame, float armExtMm) {
        // From the guess: a square with the frame's diagonal
        const double            side      = std::hypot(widthOf(frame), heightOf(frame)) / std::sqrt(2.0);
        const double            square[5] = { 0, side, side, side, side };
        const float             d[4]      = { float(side), float(side), float(side), float(side) };
        SpiralSample            samples[1];
        SpiralFindAnchorsConfig cfg;
        SpiralFindAnchors       fa;
        cfg.solver.armExtMm = armExtMm;
        fa.configure(cfg);
        fa.begin(0, d, d, square, samples, 1);
        return Limits { fa.firstRmsLimit(), fa.warnRmsLimit() };
    };
    for (const double* mini : { WIDE, TALL, SQUARE }) {
        EXPECT_FLOAT_EQ(limits(mini, 151).first, 0.7f);  // no looser than the recordings of two Minis need
        EXPECT_FLOAT_EQ(limits(mini, 151).warn, 0.5f);
    }
    EXPECT_NEAR(limits(LARGE, 153.4f).first, 1.3, 0.05);
    EXPECT_NEAR(limits(LARGE, 153.4f).warn, 0.71, 0.02);
    EXPECT_NEAR(limits(LARGEST, 153.4f).warn, 0.86, 0.02);
}

TEST(SpiralUnknownFrame, StopsWhenTheBeltsFitNoFrame) {
    // BR's reading runs away by 0.15 mm/s, as with a belt slipping on its pulley: no frame explains the lengths. It must
    // not take one for good, and must give up rather than go round for ever.
    const Outcome r = run(WIDE, 31, 100, 0.15, 600);
    EXPECT_EQ(r.status, SpiralFindAnchors::Status::Failed);
    EXPECT_LT(r.seconds, 240) << r.failure;
}

// The sled goes round without jerking. On 36vmaslow.local (2026-12-22) its speed swung by 4.3 mm/s about its mean of 14, and it
// all but stopped every 7 s: the pulling belts' drive was cut at each burst of current, and the held belts hunted.
TEST(SpiralUnknownFrame, MovesSmoothly) {
    double sd = 0, seconds = 0;
    int    halts = 0;
    for (const double* frame : { WIDE, TALL }) {
        const Outcome r = run(frame, 31, 60);
        ASSERT_EQ(r.status, SpiralFindAnchors::Status::Done) << "after " << r.seconds << " s, lap " << r.laps << ": " << r.failure;
        printf("  %s frame: %.1f +- %.1f mm/s, all but stopped %d times in %.0f s\n",
               frame == WIDE ? "wide" : "tall",
               r.speed,
               r.speedSd,
               r.halts,
               r.spiralSeconds);
        EXPECT_GT(r.speed, 13.5);
        sd += r.speedSd / 2;
        halts += r.halts;
        seconds += r.spiralSeconds;
    }
    EXPECT_LT(sd, 2.0);
    EXPECT_GT(seconds / std::max(halts, 1), 25) << "it all but stopped " << halts << " times in " << seconds << " s";
}

// Arms that stick and snap round, as on 36vmaslow.local on 2026-12-22: the anchors must come out right all the same. Before
// readings that are too long were set aside, runs like these ended 0.6 mm off on average and 6 mm at worst.
TEST(SpiralUnknownFrame, FindsTheFrameWithArmsThatStick) {
    const Outcome r = run(WIDE, 31, 100, 0, 1000, [](DynamicMaslow& m) {
        for (int i = 0; i < 4; i++) {
            m.armStickKgMm[i] = i == 1 ? 300 : 150;
        }
    });
    ASSERT_EQ(r.status, SpiralFindAnchors::Status::Done) << "after " << r.seconds << " s, lap " << r.laps << ": " << r.failure;
    const double off =
        spiraltest::distortion(WIDE, r.params, widthOf(WIDE) / 2, heightOf(WIDE) / 2, 0.6 * widthOf(WIDE), 0.6 * heightOf(WIDE));
    printf("  sticking arms: %.1f min, fit rms %.2f mm, distortion %.2f mm rms\n", r.seconds / 60, r.rms, off);
    EXPECT_LT(off, 0.5);
}

// The kind of machine the recording of 2026-12-22 looks like: more friction than the plan allows for, and bottom arms that
// pull 4 kg less than their current says. Before the tension plan took from the tight belt first and let the pulls grow
// while the path waits, none of 48 simulated runs on it finished; then 45 did.
TEST(SpiralUnknownFrame, GetsThroughWithFrictionAndWeakArms) {
    const Outcome r = run(WIDE, 31, 100, 0, 1000, [](DynamicMaslow& m) {
        m.frictionKg = 5;
        m.lossKg[0] = m.lossKg[1] = 2;
        m.lossKg[2] = m.lossKg[3] = 4;
    });
    ASSERT_EQ(r.status, SpiralFindAnchors::Status::Done) << "after " << r.seconds << " s, lap " << r.laps << ": " << r.failure;
    const double off =
        spiraltest::distortion(WIDE, r.params, widthOf(WIDE) / 2, heightOf(WIDE) / 2, 0.6 * widthOf(WIDE), 0.6 * heightOf(WIDE));
    printf("  weak arms: frame known at %.0f s, %.1f min in all, fit rms %.2f mm, distortion %.2f mm rms\n",
           r.knownAt,
           r.seconds / 60,
           r.rms,
           off);
    EXPECT_LT(r.knownAt, 90);
    EXPECT_LT(off, 0.6);
}
