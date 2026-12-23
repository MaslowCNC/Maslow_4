// End-to-end tests of the spiral Find Anchors (Maslow/SpiralFindAnchors.h): the sweep, the current loops, the anchor
// estimates while moving, the growth check and the final solve, run against the quasi-static machine in
// SpiralVirtualMachine.h with per-arm current -> tension errors, sliding friction the machine misjudges, noise, and
// a starting anchor estimate tens of mm off. The current loops are taken to hold their targets (MovingPullTest
// covers them against an arm); the virtual machine pulls at the commanded tension plus each arm's error.
#include <gtest/gtest.h>

#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "Kinematics/BeltGeometry.h"
#include "Maslow/SpiralFindAnchors.h"
#include "SpiralVirtualMachine.h"

using spiraltest::VirtualMaslow;

namespace {
    const double MINI[5]    = { -1.1, 1203.3, 702.1, 1201.6, 704.6 };  // the Maslow Mini, 2026-11-20
    const double DEFAULT[5] = { 12, 3238, 4335, 3219, 4347 };          // a 4340 x 3230 frame a little off square
    const double WIDE[5]    = { 4.4, 691.9, 1216.7, 696.4, 1214.0 };   // a Mini frame on its side: 36vmaslow.local

    struct Outcome {
        SpiralFindAnchors::Status status = SpiralFindAnchors::Status::Idle;
        std::string               failure;
        double                    params[5] = {};
        double                    rms       = 0;
        int                       samples   = 0;
        int                       estimates = 0;
        double                    seconds   = 0;
        double                    distRms   = 0;
        double                    distMax   = 0;
        double                    heights[4] = {};  // what the belts cost with the arms in each order, against as set
        int                       bestTurn   = -1;
        double                    disturbed  = 0;  // how far trying them moved a sample, mm
    };

    // How far each arm is above its anchor, and how far the machine thinks it is: its readings are off by the difference
    struct ArmHeights {
        float        real[4], set[4];
        const float* stack;  // the arms to try, in the order they are in without a turn
    };

    void rereadWith(const float from[4], const float to[4], double armExt, float d[4]) {
        for (int i = 0; i < 4; i++) {
            d[i] = BeltGeometry::xyFromLength(BeltGeometry::lengthFromXY(d[i], float(armExt), from[i]), float(armExt), to[i]);
        }
    }

    SpiralFindAnchorsConfig configFor(const double* est, double armExt, double firstRing) {
        SpiralFindAnchorsConfig c;
        c.sweep.centerX    = float((est[0] + est[2] + est[4]) / 4);
        c.sweep.centerY    = float((est[1] + est[3]) / 4);
        c.sweep.halfWidth  = float(0.2 * ((est[2] - est[0]) + est[4]) / 2);
        c.sweep.halfHeight = float(0.2 * (est[1] + est[3]) / 2);
        c.sweep.firstRing  = float(firstRing);
        c.sweep.armExtMm   = float(armExt);
        c.sweep.frictionKg = 2.5f;  // the machine's guess; the virtual machine slides at 2 kg
        c.solver.armExtMm  = float(armExt);
        return c;
    }

    // Runs a whole Find Anchors; perturb(seconds, machine) can break things on the way
    Outcome run(VirtualMaslow&                              m,
                const double*                               est,
                SpiralFindAnchorsConfig                     cfg,
                int                                         capacity     = 4000,
                std::function<void(double, VirtualMaslow&)> perturb      = nullptr,
                double                                      currentScale = 1,
                const ArmHeights*                           arms         = nullptr) {
        std::vector<SpiralSample> buf(capacity);
        SpiralFindAnchors         fa;
        fa.configure(cfg);
        m.place(cfg.sweep.centerX, cfg.sweep.centerY);
        float d[4], pos[4], cur[4] = { 0, 0, 0, 0 };
        m.readings(d);
        if (arms) {
            rereadWith(arms->real, arms->set, m.armExt, d);
        }
        for (int i = 0; i < 4; i++) {
            pos[i] = d[i];
        }
        fa.begin(0, d, pos, est, buf.data(), capacity);

        unsigned long now = 0;
        SpiralCommand cmd;
        while (fa.status() == SpiralFindAnchors::Status::Running && now < 4000000) {
            now += SpiralSweep::TICK_MS;
            m.readings(d);
            if (arms) {
                rereadWith(arms->real, arms->set, m.armExt, d);
            }
            for (int i = 0; i < 4; i++) {
                pos[i] = d[i];  // the encoder, in mm: any monotonic reading will do for the pull's guards
            }
            const SpiralOutput& out = fa.update(now, d, pos, cur);
            for (int i = 0; i < 4; i++) {
                cmd.mode[i]   = out.mode[i];
                cmd.holdMm[i] = out.holdMm[i];
                cmd.pullKg[i] = out.pullKg[i];
                // the current loop holds its target (times currentScale, for a belt that can't)
                cur[i] = out.mode[i] == SpiralBeltMode::Pull ? float(currentScale * out.pullAdc[i]) : 0;
            }
            if (fa.status() != SpiralFindAnchors::Status::Running) {
                break;
            }
            if (arms) {
                rereadWith(arms->set, arms->real, m.armExt, cmd.holdMm);
            }
            m.step(cmd, now / 1000.0);
            if (perturb) {
                perturb(now / 1000.0, m);
            }
        }
        Outcome o;
        if (fa.status() == SpiralFindAnchors::Status::Swept) {
            while (!fa.finalSolve(500)) {}
        }
        o.status    = fa.status();
        o.failure   = fa.failure();
        o.rms       = fa.finalRms();
        o.samples   = fa.sweep().sampleCount();
        o.estimates = fa.estimates();
        o.seconds   = now / 1000.0;
        for (int i = 0; i < 5; i++) {
            o.params[i] = fa.params()[i];
        }
        if (arms && o.status == SpiralFindAnchors::Status::Done) {
            const std::vector<SpiralSample> before = buf;
            float                           sets[4][4];
            for (int turn = 0; turn < 4; turn++) {
                BeltGeometry::turnedArms(arms->stack, turn, sets[turn]);
            }
            while (!fa.tryHeights(arms->set, sets, 4, 500)) {}
            for (int turn = 0; turn < 4; turn++) {
                o.heights[turn] = fa.heightsCost(turn);
            }
            o.bestTurn = fa.bestHeights();
            for (int k = 0; k < o.samples; k++) {
                for (int i = 0; i < 4; i++) {
                    o.disturbed = std::max(o.disturbed, double(std::fabs(buf[k].d[i] - before[k].d[i])));
                }
            }
            EXPECT_EQ(fa.params()[0], o.params[0]);
        }
        return o;
    }

    double anchorError(const double* truth, const double* p) {
        double s = 0;
        for (int i = 0; i < 5; i++) {
            s += (p[i] - truth[i]) * (p[i] - truth[i]);
        }
        return std::sqrt(s);
    }

    void report(const char* name, const Outcome& o, const double* truth) {
        printf("  %s: %d samples, %d estimates, %.1f min, fit rms %.3f mm, anchors off by %.2f mm, distortion rms %.3f max %.3f mm\n",
               name,
               o.samples,
               o.estimates,
               o.seconds / 60,
               o.rms,
               anchorError(truth, o.params),
               o.distRms,
               o.distMax);
    }
}

TEST(SpiralClosedLoop, FindsTheMiniAnchors) {
    VirtualMaslow m;
    for (int i = 0; i < 5; i++) {
        m.P[i] = MINI[i];
    }
    m.armExt          = 151;
    const double b[4] = { 1.2, -0.8, 1.5, -1.9 };
    for (int i = 0; i < 4; i++) {
        m.bias[i] = b[i];
    }
    m.noiseKg           = 0.3;
    const double est[5] = { MINI[0] + 25, MINI[1] - 30, MINI[2] - 20, MINI[3] + 28, MINI[4] + 22 };

    Outcome o = run(m, est, configFor(est, 151, 50));
    ASSERT_EQ(o.status, SpiralFindAnchors::Status::Done) << o.failure;
    o.distRms = spiraltest::distortion(MINI, o.params, 351, 601, 0.6 * 705, 0.6 * 1203, &o.distMax);
    report("Mini", o, MINI);
    EXPECT_GT(o.samples, 250);
    EXPECT_GT(o.estimates, 20);
    EXPECT_LT(o.distRms, 0.1);
    EXPECT_LT(o.rms, 0.2);
}

TEST(SpiralClosedLoop, FindsAWideMiniFramesAnchors) {
    // At the speed it is used at and the one it is meant to reach
    for (float speed : { 15.0f, 25.0f }) {
        VirtualMaslow m;
        for (int i = 0; i < 5; i++) {
            m.P[i] = WIDE[i];
        }
        const double b[4] = { 1.2, -0.8, 1.5, -1.9 };
        for (int i = 0; i < 4; i++) {
            m.bias[i] = b[i];
        }
        m.noiseKg           = 0.3;
        const double est[5] = { WIDE[0] + 25, WIDE[1] - 30, WIDE[2] - 20, WIDE[3] + 28, WIDE[4] + 22 };

        SpiralFindAnchorsConfig cfg = configFor(est, 153.4, 50);
        cfg.sweep.speed             = speed;
        Outcome o                   = run(m, est, cfg);
        ASSERT_EQ(o.status, SpiralFindAnchors::Status::Done) << "at " << speed << " mm/s: " << o.failure;
        o.distRms = spiraltest::distortion(WIDE, o.params, 607, 347, 0.6 * 1214, 0.6 * 694, &o.distMax);
        report(speed < 20 ? "wide Mini, 15 mm/s" : "wide Mini, 25 mm/s", o, WIDE);
        EXPECT_GT(o.samples, 250);
        EXPECT_GT(o.estimates, 15);
        EXPECT_LT(o.distRms, 0.1);
        EXPECT_LT(o.rms, 0.2);
    }
}

// 36vmaslow.local had a full-size Maslow's arm heights. The run found anchors with a good fit, and its belts then hung loose
// at the top left.
TEST(SpiralClosedLoop, NoticesArmsAtOtherHeightsThanSet) {
    const double est[5] = { WIDE[0] + 15, WIDE[1] - 12, WIDE[2] - 14, WIDE[3] + 11, WIDE[4] + 9 };
    for (int turn = 0; turn < 4; turn++) {
        for (int set = 0; set < 3; set++) {  // the right heights, those of a sled turned once more, a full-size Maslow's
            VirtualMaslow m;
            for (int i = 0; i < 5; i++) {
                m.P[i] = WIDE[i];
            }
            const double b[4] = { 1.2, -0.8, 1.5, -1.9 };
            for (int i = 0; i < 4; i++) {
                m.bias[i] = b[i];
            }
            m.noiseKg = 0.3;
            ArmHeights arms;
            arms.stack = BeltGeometry::MINI_ARMS;
            BeltGeometry::turnedArms(arms.stack, turn, arms.real);
            BeltGeometry::turnedArms(set == 2 ? BeltGeometry::FULL_SIZE_ARMS : arms.stack, set == 2 ? 0 : turn + set, arms.set);
            for (float& z : arms.real) {
                z -= 6;  // the belt at an anchor isn't right on the table, but the machine has the CAD's heights
            }
            const Outcome o = run(m, est, configFor(est, m.armExt, 50), 4000, nullptr, 1, &arms);
            ASSERT_EQ(o.status, SpiralFindAnchors::Status::Done) << o.failure;
            printf("  turned %d, %s: fit rms %.3f mm, the four orders cost x%.2f x%.2f x%.2f x%.2f\n",
                   turn,
                   set == 0 ? "set right" :
                   set == 1 ? "set to another turn" :
                              "full-size heights",
                   o.rms,
                   o.heights[0],
                   o.heights[1],
                   o.heights[2],
                   o.heights[3]);
            EXPECT_EQ(o.bestTurn, turn);
            if (set == 0) {
                EXPECT_NEAR(o.heights[turn], 1, 0.02);
            } else {
                EXPECT_LT(o.heights[turn], 0.8);
            }
            EXPECT_LT(o.disturbed, 0.001);
        }
    }
}

TEST(SpiralClosedLoop, FindsTheDefaultFrameAnchors) {
    VirtualMaslow m;
    for (int i = 0; i < 5; i++) {
        m.P[i] = DEFAULT[i];
    }
    const double b[4] = { -1.0, 1.4, 0.6, -1.3 };
    for (int i = 0; i < 4; i++) {
        m.bias[i]  = b[i];
        m.drift[i] = (i % 2 ? 1 : -1) * 1.0 / 1000;  // 1 kg over the run
    }
    m.noiseKg           = 0.3;
    const double est[5] = { DEFAULT[0] + 40, DEFAULT[1] - 35, DEFAULT[2] - 30, DEFAULT[3] + 45, DEFAULT[4] + 38 };

    Outcome o = run(m, est, configFor(est, 153.4, 150));
    ASSERT_EQ(o.status, SpiralFindAnchors::Status::Done) << o.failure;
    o.distRms = spiraltest::distortion(DEFAULT, o.params, 2170, 1610, 2440, 1220, &o.distMax);  // a 4 x 8 sheet
    report("default frame", o, DEFAULT);
    EXPECT_GT(o.samples, 1000);
    EXPECT_LT(o.distRms, 0.3);
    EXPECT_LT(o.rms, 0.3);
}

TEST(SpiralClosedLoop, StopsWhenTheLengthsDontFit) {
    // A belt slipping on its pulley: 1 mm more on BR every 20 s, a little at a time (faster, and a pulling belt is pulled
    // out far enough for its current loop to stop the run first). No set of anchors explains the lengths. The belt guards
    // are opened wide here, so this checks that the estimate while moving stops the run by itself, and names the belt.
    VirtualMaslow m;
    for (int i = 0; i < 5; i++) {
        m.P[i] = MINI[i];
    }
    m.armExt                    = 151;
    SpiralFindAnchorsConfig cfg = configFor(MINI, 151, 50);
    cfg.sweep.holdErrorMm       = 100;
    cfg.sweep.payoutMm          = 100;
    double  next                = 0.4;
    Outcome o                   = run(m, MINI, cfg, 4000, [&](double t, VirtualMaslow& vm) {
        if (t >= next) {
            vm.extraRead[3] += 0.1;
            next += 2;
        }
    });
    ASSERT_EQ(o.status, SpiralFindAnchors::Status::Failed);
    EXPECT_NE(o.failure.find("don't fit"), std::string::npos) << o.failure;
    EXPECT_NE(o.failure.find("BR no longer agrees"), std::string::npos) << o.failure;
}

TEST(SpiralClosedLoop, StopsWhenABeltSlips) {
    // Bigger slips (3 mm every 8 s) trip a belt guard first
    VirtualMaslow m;
    for (int i = 0; i < 5; i++) {
        m.P[i] = MINI[i];
    }
    m.armExt     = 151;
    double  next = 8;
    Outcome o    = run(m, MINI, configFor(MINI, 151, 50), 4000, [&](double t, VirtualMaslow& vm) {
        if (t >= next) {
            vm.extraRead[3] += 3;
            next += 8;
        }
    });
    ASSERT_EQ(o.status, SpiralFindAnchors::Status::Failed);
    EXPECT_EQ(o.failure.rfind("BR ", 0), 0u) << o.failure;
}

TEST(SpiralClosedLoop, StopsEarlyWhenAlmostNoDataIsUsable) {
    // The pulling belts never get near their target currents, so no sample passes the gate. The run must stop after
    // the first laps and say why, not circle for the rest of the run.
    VirtualMaslow m;
    for (int i = 0; i < 5; i++) {
        m.P[i] = MINI[i];
    }
    m.armExt  = 151;
    Outcome o = run(m, MINI, configFor(MINI, 151, 50), 4000, nullptr, 0.5);
    ASSERT_EQ(o.status, SpiralFindAnchors::Status::Failed);
    EXPECT_NE(o.failure.find("too little usable data"), std::string::npos) << o.failure;
    EXPECT_NE(o.failure.find("current off target"), std::string::npos) << o.failure;
    EXPECT_LT(o.seconds, 120) << "it took " << o.seconds << " s to give up";
}

TEST(SpiralClosedLoop, FinishesWithAFullBuffer) {
    VirtualMaslow m;
    for (int i = 0; i < 5; i++) {
        m.P[i] = MINI[i];
    }
    m.armExt  = 151;
    Outcome o = run(m, MINI, configFor(MINI, 151, 50), 120);
    ASSERT_EQ(o.status, SpiralFindAnchors::Status::Done) << o.failure;
    EXPECT_EQ(o.samples, 120);
    EXPECT_LT(anchorError(MINI, o.params), 5);
}
