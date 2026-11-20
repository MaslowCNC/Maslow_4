// Tests for BeltPull (Maslow/BeltPull.h), the closed-loop belt pull used by Maslow_Measure_Tension.
//
// The arm is a quasi-static DC motor driving a belt through a gearbox, matched to docs/arm-behavior.md
// and to the 2026-11-20 run on the Maslow Mini:
//  - stall force ~0.016 kg per ADC above ~260 ADC, stall current ~16 ADC per PWM count;
//  - the current follows the load: a motor winding slack at 51 PWM drew ~150 ADC on the machine;
//  - a stopped gearbox needs BREAKAWAY kg more than the load to start;
//  - the belt is ~30 kg/mm stiff; driven out with no tension it goes past the encoder (counted) up to
//    EXT_MAX mm, then winds off the spool inside the arm (not counted);
//  - a stopped motor holds the belt (the gearbox doesn't back-drive at these tensions).
#include <gtest/gtest.h>
#include <algorithm>
#include <cmath>
#include <string>

#include "Maslow/BeltPull.h"

namespace {

    struct Arm {
        float pos       = 400;  // encoder reading, mm (larger = longer)
        float tension   = 0;    // kg, while taut
        float extSlack  = 0;    // mm of slack belt past the encoder (counted by it)
        float intSlack  = 0;    // mm unwound inside the arm (not counted)
        bool  deadSense = false;
        bool  moving    = false;
        float current   = 0;  // what the current sense reads, ADC

        static constexpr float K_BELT      = 30;   // kg/mm
        static constexpr float V_MAX       = 46;   // mm/s, free, full PWM
        static constexpr float DRAG        = 1;    // kg, gearbox drag while turning
        static constexpr float BREAKAWAY   = 3;    // kg more than the load to start a stopped gearbox
        static constexpr float EXT_MAX     = 200;  // slack belt that can be pushed out past the encoder (TR went out 25 mm on the table)
        static constexpr float ADC_PER_PWM = 16;

        static float stallKg(float pwm) { return std::max(0.0f, 0.016f * (ADC_PER_PWM * pwm - 260)); }
        static float speed(float force) { return V_MAX * force / stallKg(1023); }  // mm/s for this much spare force

        bool taut() const { return intSlack <= 0 && extSlack <= 0; }

        // command: > 0 out, < 0 in (PWM), 0 off
        void step(int command, float dt) {
            float pwm = std::fabs(float(command));
            float fs  = stallKg(pwm);
            float i   = 0;
            if (command < 0) {
                float load = (taut() ? tension : 0) + DRAG;
                if (fs > load + (moving ? 0 : BREAKAWAY)) {
                    moving  = true;
                    float v = speed(fs - load) * dt;
                    if (intSlack > 0) {
                        intSlack = std::max(0.0f, intSlack - v);
                    } else if (extSlack > 0) {
                        float d = std::min(extSlack, v);
                        extSlack -= d;
                        pos -= d;
                    } else {
                        float d = std::min(v, (fs - load) / K_BELT);
                        pos -= d;
                        tension += K_BELT * d;
                    }
                    i = ADC_PER_PWM * pwm * load / fs;
                } else {
                    moving = false;
                    i      = ADC_PER_PWM * pwm;  // stalled
                }
            } else if (command > 0) {
                moving  = false;
                float v = speed(std::max(0.0f, fs + tension - DRAG)) * dt;
                if (tension > 0) {
                    float d = std::min(v, tension / K_BELT);
                    pos += d;
                    tension -= K_BELT * d;
                    v -= d;
                }
                if (tension <= 0 && v > 0) {
                    float d = std::min(v, EXT_MAX - extSlack);
                    extSlack += d;
                    pos += d;
                    intSlack += v - d;
                }
                i = ADC_PER_PWM * pwm * DRAG / std::max(fs, 1.0f);
            } else {
                moving = false;
            }
            current = deadSense ? 0 : i;
        }
    };

    const float TARGET_ADC = 822;  // ~9 kg

    struct PullResult {
        bool          settled   = false;
        unsigned long time      = 0;
        int           maxPwm    = 0;
        float         peakAdc   = 0;
        bool          earlyRead = false;  // settled while the belt was still slack
    };

    // Runs one pull until it has been stable for 300 ms, it fails, or limitMs pass
    PullResult pull(BeltPull& p, Arm& arm, float refPos, unsigned long limitMs = 15000) {
        PullResult    r;
        unsigned long t = 1000;
        p.start(t, TARGET_ADC, arm.pos, refPos);
        for (; t < 1000 + limitMs; t += 5) {
            int cmd  = p.update(t, arm.current, arm.pos);
            r.maxPwm = std::max(r.maxPwm, std::abs(cmd));
            arm.step(cmd, 0.005f);
            r.peakAdc = std::max(r.peakAdc, arm.current);
            if (p.failed()) {
                break;
            }
            if (p.stableSince() && t - p.stableSince() >= 300) {
                r.settled   = true;
                r.earlyRead = !arm.taut() || arm.tension <= 0.5f;
                break;
            }
        }
        r.time = t - 1000;
        return r;
    }

    TEST(BeltPull, TightBeltSettlesNearWhereItStarted) {
        Arm arm;
        arm.tension      = 15;
        float      start = arm.pos;
        BeltPull   p;
        PullResult r = pull(p, arm, start);
        ASSERT_TRUE(r.settled) << p.failure();
        EXPECT_FALSE(r.earlyRead);
        EXPECT_LT(r.time, 3000u);
        EXPECT_NEAR(arm.pos, start, 0.6f);
        EXPECT_GT(arm.tension, 3.0f);
        EXPECT_LT(arm.tension, 20.0f);
    }

    // The 2026-11-20 failure: a stalled motor's current is set by its PWM, so a loose belt read "on target".
    // The pull must not settle until the motor has reeled the belt in.
    TEST(BeltPull, OnTargetCurrentAloneDoesNotSettle) {
        BeltPull p;
        p.start(0, TARGET_ADC, 400, 400);
        unsigned long t       = 0;
        bool          settled = false;
        while (p.phase() != BeltPull::Phase::Failed && t < 5000) {
            t += 5;
            p.update(t, TARGET_ADC, 400.3f);  // the current is right but the belt never comes in
            settled |= p.stableSince() != 0;
        }
        EXPECT_FALSE(settled);
        ASSERT_TRUE(p.failed());
        EXPECT_EQ(std::string(p.failure()), "belt did not come in");
    }

    TEST(BeltPull, FinalTensionDoesNotDependOnStartingTension) {
        float lo = 1e9f, hi = -1e9f;
        for (float kg : { 0.5f, 3.0f, 9.0f, 15.0f, 25.0f, 30.0f }) {
            Arm arm;
            arm.tension = kg;
            BeltPull   p;
            PullResult r = pull(p, arm, arm.pos);
            ASSERT_TRUE(r.settled) << kg << " kg: " << p.failure();
            EXPECT_FALSE(r.earlyRead) << kg << " kg";
            lo = std::min(lo, arm.tension);
            hi = std::max(hi, arm.tension);
        }
        EXPECT_LT(hi - lo, 3.0f) << "tensions from " << lo << " to " << hi << " kg";  // approached from below
    }

    TEST(BeltPull, SlackBeltIsReeledInAndNeverReadSlack) {
        Arm arm;
        arm.extSlack     = 2;
        arm.intSlack     = 6;  // about what the failed run left inside an arm
        float      start = arm.pos;
        BeltPull   p;
        PullResult r = pull(p, arm, start);
        ASSERT_TRUE(r.settled) << p.failure();
        EXPECT_FALSE(r.earlyRead);
        EXPECT_LT(r.time, 8000u);
        EXPECT_TRUE(arm.taut());
        EXPECT_NEAR(arm.pos, start - 2 - arm.tension / Arm::K_BELT, 0.1f);  // all the slack, plus the stretch
    }

    TEST(BeltPull, LongSlackIsReeledInWhileItKeepsComing) {
        Arm arm;
        arm.extSlack     = 80;  // after Extend, before Apply Tension
        float      start = arm.pos;
        BeltPull   p;
        PullResult r = pull(p, arm, start, 70000);
        ASSERT_TRUE(r.settled) << p.failure();
        EXPECT_FALSE(r.earlyRead);
        EXPECT_GT(r.time, BeltPull::SETTLE_TIMEOUT_MS);  // longer than a fixed timeout would have allowed
        EXPECT_NEAR(arm.pos, start - 80 - arm.tension / Arm::K_BELT, 0.1f);
    }

    // 2026-11-20: a top belt with slack inside its arm sat at 160 PWM drawing ~250 ADC (spinning, winding
    // it in) with its encoder still, and the take-up timed out after 3 s
    TEST(BeltPull, WindingHiddenSlackCountsAsProgress) {
        Arm arm;
        arm.intSlack     = 30;  // takes far longer than TAKEUP_TIMEOUT_MS to wind in
        float      start = arm.pos;
        BeltPull   p;
        PullResult r = pull(p, arm, start, 30000);
        ASSERT_TRUE(r.settled) << p.failure();
        EXPECT_GT(r.time, BeltPull::TAKEUP_TIMEOUT_MS);
        EXPECT_FLOAT_EQ(arm.intSlack, 0.0f);
    }

    // 2026-11-20: TL was dragged out ~1.6 mm by the other belts, reeled itself back in 1.4 mm and stalled at
    // 1583 ADC, but was still longer than where its pull began, so the take-up never counted
    TEST(BeltPull, BeltDraggedOutAndReeledBackInCountsAsTakenUp) {
        Arm arm;
        arm.intSlack = 3;
        BeltPull      p;
        unsigned long t       = 1000;
        bool          dragged = false, settled = false;
        p.start(t, TARGET_ADC, arm.pos, arm.pos + 10);  // generous pay-out limit: this test is about the take-up
        for (; t < 20000 && !p.failed() && !settled; t += 5) {
            arm.step(p.update(t, arm.current, arm.pos), 0.005f);
            if (!dragged && p.phase() == BeltPull::Phase::Pull) {  // the sled pulls 1.6 mm of the loose belt out
                float d = std::min(1.6f, arm.intSlack);
                arm.intSlack -= d;
                arm.pos += d;
                dragged = true;
            }
            settled = p.stableSince() && t - p.stableSince() >= 300;
        }
        ASSERT_TRUE(settled) << p.failure();
        EXPECT_TRUE(arm.taut());
    }

    TEST(BeltPull, BeltTooTightToMoveCountsAsTakenUpAtTheCap) {
        BeltPull p;
        p.start(0, 400, 400, 400);
        unsigned long t       = 0;
        bool          settled = false;
        float         pwm     = 0;
        while (!p.failed() && !settled && t < 20000) {
            t += 5;
            // stalled throughout: the current follows the PWM (16 ADC/PWM) and the belt never moves
            int cmd = p.update(t, 16 * pwm, 400.5f);
            pwm     = cmd < 0 ? -cmd : 0;
            settled = p.stableSince() && t - p.stableSince() >= 300;
        }
        EXPECT_TRUE(settled) << p.failure();
    }

    // 2026-11-20: after a move had driven BR out at 800 PWM for 750 ms, BR spun at 160 PWM for 15 s winding
    // in the slack and the pull failed. Winding must be quick, and must not yank the belt tight at speed.
    TEST(BeltPull, LotsOfHiddenSlackIsWoundQuicklyAndGently) {
        Arm arm;
        arm.intSlack = 25;
        BeltPull   p;
        PullResult r = pull(p, arm, arm.pos);
        ASSERT_TRUE(r.settled) << p.failure();
        EXPECT_LT(r.time, 6000u);                     // at PWM_MAX it would take ~6 s just to wind
        EXPECT_GT(r.maxPwm, int(BeltPull::PWM_MAX));  // it wound faster than PWM_MAX
        EXPECT_LE(r.maxPwm, int(BeltPull::PWM_WIND_MAX));
        EXPECT_LT(r.peakAdc, BeltPull::OVER_ADC);
        EXPECT_LT(arm.tension, 25.0f);
        EXPECT_FLOAT_EQ(arm.intSlack, 0.0f);
    }

    TEST(BeltPull, FarTooMuchHiddenSlackFails) {
        Arm arm;
        arm.intSlack = 150;  // more than any bounded move should leave
        BeltPull   p;
        PullResult r = pull(p, arm, arm.pos, 30000);
        EXPECT_FALSE(r.settled);
        ASSERT_TRUE(p.failed());
        EXPECT_EQ(std::string(p.failure()), "too much slack inside the arm");
        EXPECT_GT(arm.intSlack, 80.0f);  // it stopped long before winding it all in
    }

    TEST(BeltPull, SlackInsideTheArmIsWoundInWithoutSlammingTheBelt) {
        Arm arm;
        arm.intSlack = 6;
        BeltPull   p;
        PullResult r = pull(p, arm, arm.pos);
        ASSERT_TRUE(r.settled) << p.failure();
        EXPECT_LE(r.peakAdc, Arm::ADC_PER_PWM * BeltPull::PWM_MAX + 1);  // the first version peaked at 3760 ADC here
        EXPECT_LT(arm.tension, 25.0f);
    }

    TEST(BeltPull, RepeatedPullsDoNotWalkTheBeltOut) {
        Arm arm;
        arm.tension    = 12;
        float    start = arm.pos;
        BeltPull p;
        for (int i = 0; i < 10; i++) {
            PullResult r = pull(p, arm, start);
            ASSERT_TRUE(r.settled) << "run " << i << ": " << p.failure();
            ASSERT_FALSE(r.earlyRead) << "run " << i;
            arm.step(0, 0.005f);  // the caller stops the motor after reading
        }
        EXPECT_NEAR(arm.pos, start, 0.6f);
    }

    TEST(BeltPull, DeadCurrentSenseFailsQuickly) {
        Arm arm;
        arm.tension   = 10;
        arm.deadSense = true;
        BeltPull   p;
        PullResult r = pull(p, arm, arm.pos);
        EXPECT_FALSE(r.settled);
        ASSERT_TRUE(p.failed());
        EXPECT_EQ(std::string(p.failure()), "no motor current");
        EXPECT_LT(r.time, 2000u);
        EXPECT_LT(arm.tension, 25.0f);
        EXPECT_EQ(p.update(20000, 0, arm.pos), 0);  // a failed pull commands nothing
    }

    TEST(BeltPull, BeltThatKeepsPayingOutFails) {
        Arm arm;
        arm.tension    = 10;
        float      ref = arm.pos - 1.4f;  // already 1.4 mm longer than at the start of the measurement
        BeltPull   p;
        PullResult r = pull(p, arm, ref);
        EXPECT_FALSE(r.settled);
        ASSERT_TRUE(p.failed());
        EXPECT_EQ(std::string(p.failure()), "belt paid out");
        EXPECT_LT(arm.pos - ref, BeltPull::PAYOUT_LIMIT_MM + 0.2f);
    }

    TEST(BeltPull, OverCurrentFails) {
        BeltPull p;
        p.start(0, TARGET_ADC, 400, 400);
        unsigned long t = 0;
        for (int i = 0; i < 40 && !p.failed(); i++) {
            t += BeltPull::TICK_MS;
            p.update(t, 3600, 400);
        }
        ASSERT_TRUE(p.failed());
        EXPECT_EQ(std::string(p.failure()), "over current");
    }

    TEST(BeltPull, ReleaseIsShortAndBounded) {
        Arm arm;  // slack: nothing to pay out against
        arm.extSlack = 0.5f;
        BeltPull p;
        p.start(0, TARGET_ADC, arm.pos, arm.pos);
        unsigned long t    = 0;
        float         pos0 = arm.pos, int0 = arm.intSlack;
        while (p.phase() == BeltPull::Phase::Release && t < 1000) {
            t += 5;
            int cmd = p.update(t, arm.current, arm.pos);
            EXPECT_LE(cmd, BeltPull::RELEASE_PWM);
            arm.step(cmd, 0.005f);
        }
        float out = (arm.pos - pos0) + (arm.intSlack - int0);
        EXPECT_LE(t, BeltPull::RELEASE_MS + BeltPull::TICK_MS);
        EXPECT_LT(out, 1.6f);  // at most this much belt, outside or inside the arm
    }

    // ---- BeltPullGroup: the four belts of a measurement

    struct GroupRun {
        bool          done                 = false;
        unsigned long time                 = 0;
        float         maxTakeUpTarget      = 0;  // highest target any tight belt had while another was still taking up
        unsigned long heldWhileOthersSlack = 0;  // ms belt 0 spent stopped (Hold) while belt 2 was still taking up
    };

    GroupRun runGroup(BeltPullGroup& g, Arm (&arm)[4], const float (&target)[4], int (&cmd)[4]) {
        GroupRun      r;
        float         pos[4], ref[4], cur[4];
        unsigned long t = 1000;
        for (int i = 0; i < 4; i++) {
            pos[i] = ref[i] = arm[i].pos;
        }
        g.start(t, target, pos, ref);
        for (; t < 40000 && !r.done && !g.failed(); t += 5) {
            for (int i = 0; i < 4; i++) {
                cur[i] = arm[i].current;
                pos[i] = arm[i].pos;
            }
            r.done = g.update(t, cur, pos, cmd);
            for (int i = 0; i < 4; i++) {
                if (g.pulled(i)) {
                    arm[i].step(cmd[i], 0.005f);
                }
            }
            if (g.stage() == 1) {
                for (int i = 0; i < 4; i++) {
                    if (g.pulled(i) && i != 2) {
                        r.maxTakeUpTarget = std::max(r.maxTakeUpTarget, g.belt(i).target());
                    }
                }
                if (g.belt(0).phase() == BeltPull::Phase::Hold && g.belt(2).phase() != BeltPull::Phase::Hold) {
                    r.heldWhileOthersSlack += 5;
                }
            }
        }
        r.time = t - 1000;
        return r;
    }

    TEST(BeltPullGroup, TightBeltsWaitAtTheTakeUpCurrentUntilEveryBeltIsTight) {
        Arm arm[4];
        arm[0].tension          = 12;
        arm[1].tension          = 12;
        arm[2].intSlack         = 6;  // what Find Anchors' orientation check left in the top arms on 2026-11-20
        arm[3].tension          = 12;
        const float   target[4] = { 800, 800, 800, 800 };
        int           cmd[4]    = {};
        BeltPullGroup g;
        GroupRun      r = runGroup(g, arm, target, cmd);
        ASSERT_TRUE(r.done) << "belt " << g.failedBelt() << ": " << g.failure();
        EXPECT_LE(r.maxTakeUpTarget, BeltPullGroup::STAGE1_FRACTION * 800 + 1);  // never pulled hard while a belt was slack
        EXPECT_GT(r.heldWhileOthersSlack, 300u);                                 // it stopped and waited instead
        for (int i = 0; i < 4; i++) {
            EXPECT_TRUE(arm[i].taut()) << i;
            EXPECT_NEAR(arm[i].current, 800, 80) << i;  // read while pulling at the target
        }
        EXPECT_LT(r.time, 10000u);
    }

    TEST(BeltPullGroup, FourTightBeltsEndAtTheSameTension) {
        Arm         arm[4];
        const float start[4] = { 4, 12, 20, 28 };
        for (int i = 0; i < 4; i++) {
            arm[i].tension = start[i];
        }
        const float   target[4] = { 800, 800, 800, 800 };
        int           cmd[4]    = {};
        BeltPullGroup g;
        GroupRun      r = runGroup(g, arm, target, cmd);
        ASSERT_TRUE(r.done) << "belt " << g.failedBelt() << ": " << g.failure();
        float lo = 1e9f, hi = -1e9f;
        for (int i = 0; i < 4; i++) {
            lo = std::min(lo, arm[i].tension);
            hi = std::max(hi, arm[i].tension);
        }
        EXPECT_LT(hi - lo, 3.0f) << lo << " to " << hi << " kg";
        EXPECT_LT(r.time, 5000u);
    }

    TEST(BeltPullGroup, OneFailedBeltStopsThemAll) {
        Arm arm[4];
        for (auto& a : arm) {
            a.tension = 10;
        }
        arm[1].deadSense        = true;
        const float   target[4] = { 800, 800, 800, 800 };
        int           cmd[4]    = {};
        BeltPullGroup g;
        GroupRun      r = runGroup(g, arm, target, cmd);
        EXPECT_FALSE(r.done);
        ASSERT_TRUE(g.failed());
        EXPECT_EQ(g.failedBelt(), 1);
        EXPECT_EQ(std::string(g.failure()), "no motor current");
        for (int i = 0; i < 4; i++) {
            EXPECT_EQ(cmd[i], 0) << i;
        }
    }

    TEST(BeltPullGroup, BeltsThatAreNotPulledAreLeftAlone) {
        Arm arm[4];
        for (auto& a : arm) {
            a.tension = 10;
        }
        const float   target[4] = { 0, 0, 800, 800 };  // vertical: the top belts hold their position
        int           cmd[4]    = { 99, 99, 0, 0 };
        BeltPullGroup g;
        GroupRun      r = runGroup(g, arm, target, cmd);
        ASSERT_TRUE(r.done) << g.failure();
        EXPECT_EQ(cmd[0], 99);
        EXPECT_EQ(cmd[1], 99);
        EXPECT_FALSE(g.pulled(0));
        EXPECT_TRUE(g.pulled(3));
    }

}  // namespace
