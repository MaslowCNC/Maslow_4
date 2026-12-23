// Tests for MovingPull (Maslow/MovingPull.h): a belt reeled in at a set current while the sled moves.
//
// The arm is the quasi-static DC motor and gearbox of BeltPullTest (docs/arm-behavior.md), with the force at each current
// that was measured (it bends over above 1200 ADC): ~16 ADC per PWM count when stalled, the current follows the load
// while turning, a stopped gearbox needs BREAKAWAY kg more than the load to start, and a pulling motor is back-driven once the belt pulls
// BACKDRIVE kg harder than the motor does. The belt spans a distance `geo` set by the sled; it is tight (and
// stretched) while the encoder length is shorter than that.
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>

#include "Maslow/MovingPull.h"
#include "Maslow/SpiralSweep.h"

namespace {
    struct Arm {
        double pos     = 1000;  // encoder: belt paid out, mm
        double geo     = 1001;  // the distance the belt must span, mm
        bool   moving  = false;
        double current = 0;

        static constexpr double K_BELT           = 6;            // kg/mm (a ~1.7 m belt)
        static constexpr double PWM_PER_MM_S     = 1023 / 46.0;  // it runs free at 46 mm/s at full PWM
        static constexpr double DRAG             = 1;            // kg, gearbox drag while turning
        double                  BREAKAWAY        = 3;            // kg more than the load to start a stopped gearbox
        static constexpr double BACKDRIVE        = 12;           // kg more than the motor's pull to back-drive it
        double                  ADC_PER_PWM      = 16;
        static constexpr double RUN_ADC_PER_MM_S = 910 / 43.975;  // no-load current at speed (free retractions)

        static double interpolate(double x, const double* from, const double* to) {
            int k = 1;
            while (k < 6 && x > from[k]) {
                k++;
            }
            return std::max(to[0], std::min(to[6], to[k - 1] + (x - from[k - 1]) * (to[k] - to[k - 1]) / (from[k] - from[k - 1])));
        }
        static constexpr double ADC[7] = { 260, 1000, 1200, 1600, 2000, 2400, 2800 };
        static constexpr double KG[7]  = { 0, 12, 15, 16.4, 20.3, 25.9, 27.7 };
        double                  stallKg(double pwm) const { return interpolate(ADC_PER_PWM * pwm, ADC, KG); }
        double                  tension() const { return std::max(0.0, K_BELT * (geo - pos)); }

        // command < 0 reels in (PWM)
        void step(int command, double dt) {
            const double pwm = std::fabs(double(command)), fs = stallKg(pwm);
            if (command < 0) {
                const double load = tension() + DRAG;
                if (fs > load + (moving ? 0 : BREAKAWAY)) {
                    moving             = true;
                    double       v     = std::max(0.0, pwm - interpolate(load, KG, ADC) / ADC_PER_PWM) / PWM_PER_MM_S * dt;
                    double       cap   = tension() > 0 ? (fs - DRAG - tension()) / K_BELT : v;  // stop where the pull balances
                    const double moved = std::max(0.0, std::min(v, cap + std::max(0.0, pos - geo)));
                    pos -= moved;
                    // Turning, the current follows the load, as on the bench table, plus what turning the gearbox takes
                    current = 260 + 62.5 * tension() + RUN_ADC_PER_MM_S * moved / dt;
                } else {
                    moving  = false;
                    current = ADC_PER_PWM * pwm;
                    if (tension() > fs + BACKDRIVE) {
                        pos = geo - (fs + BACKDRIVE) / K_BELT;  // the belt drags the gearbox round
                    }
                }
            } else {
                moving  = false;
                current = 0;
            }
        }
    };

    struct Result {
        bool        failed = false;
        std::string failure;
        double      meanKg   = 0;
        double      minKg    = 1e9;
        double      maxKg    = 0;
        double      onTarget = 0;  // fraction of ticks on target
    };

    // Runs a pull for `seconds` while the sled changes the belt's span at `geoRate` mm/s (< 0: towards the anchor)
    Result run(double targetKg, double geoRate, double seconds, double (*sense)(double) = nullptr) {
        Arm        arm;
        MovingPull pull;
        Result     r;
        pull.start(0, float(arm.pos));
        const double adc = MovingPull::adcForKg(float(targetKg));
        double       sum = 0;
        long         n = 0, on = 0;
        for (unsigned long ms = 1; ms <= (unsigned long)(seconds * 1000); ms++) {
            arm.geo += geoRate * 0.001;
            const double current = sense ? sense(arm.current) : arm.current;
            const int    cmd     = pull.update(ms, float(adc), float(std::max(0.0, -geoRate)), float(current), float(arm.pos));
            if (pull.failed()) {
                r.failed  = true;
                r.failure = pull.failure();
                return r;
            }
            arm.step(cmd, 0.001);
            if (ms > 2000) {  // after it has caught up
                const double t = arm.tension();
                sum += t;
                n++;
                r.minKg = std::min(r.minKg, t);
                r.maxKg = std::max(r.maxKg, t);
                on += pull.onTarget() ? 1 : 0;
            }
        }
        r.meanKg   = n ? sum / n : 0;
        r.onTarget = n ? double(on) / n : 0;
        return r;
    }
}

TEST(MovingPull, TensionTableMatchesTheBench) {
    EXPECT_FLOAT_EQ(MovingPull::adcForKg(0), 260);
    EXPECT_FLOAT_EQ(MovingPull::adcForKg(12), 1000);
    EXPECT_FLOAT_EQ(MovingPull::adcForKg(16.4f), 1600);
    EXPECT_FLOAT_EQ(MovingPull::adcForKg(6), 630);
    EXPECT_FLOAT_EQ(MovingPull::adcForKg(40), 2400);
}

TEST(MovingPull, KeepsTensionWhileTheSledApproaches) {
    for (double speed : { 3.0, 10.0, 20.0 }) {
        Result r = run(9, -speed, 20);
        ASSERT_FALSE(r.failed) << r.failure << " at " << speed << " mm/s";
        EXPECT_NEAR(r.meanKg, 9, 2.0) << "mean tension at " << speed << " mm/s";
        EXPECT_GT(r.minKg, 3) << "the belt nearly went slack at " << speed << " mm/s";
        // Slowly, the gearbox sticks and slips (docs/arm-behavior.md), so the current is off target more often
        EXPECT_GT(r.onTarget, speed < 5 ? 0.7 : 0.8) << "on target at " << speed << " mm/s";
    }
}

TEST(MovingPull, StaysTightWithoutOvershootWhenTheSledStands) {
    // Standing still, a gearbox holds whatever tension it got to (docs/arm-behavior.md): the pull may only take the
    // belt from its 6 kg start up to around its target, not past it
    Result r = run(9, 0, 10);
    ASSERT_FALSE(r.failed) << r.failure;
    EXPECT_GT(r.minKg, 5.5);
    EXPECT_LT(r.maxKg, 13);
}

TEST(MovingPull, NoTensionSpikeWhenTheSledStopsUnexpectedly) {
    // The path still expects the belt to come in at 15 mm/s, but the sled has stopped (a held belt stalled)
    Arm        arm;
    MovingPull pull;
    pull.start(0, float(arm.pos));
    const float adc   = MovingPull::adcForKg(9);
    double      maxKg = 0;
    for (unsigned long ms = 1; ms <= 10000; ms++) {
        if (ms <= 5000) {
            arm.geo -= 15 * 0.001;
        }
        const int cmd = pull.update(ms, adc, 15, float(arm.current), float(arm.pos));
        ASSERT_FALSE(pull.failed()) << pull.failure();
        arm.step(cmd, 0.001);
        if (ms > 2000) {
            maxKg = std::max(maxKg, arm.tension());
        }
    }
    // (a gearbox at rest starts to slide at about 21)
    EXPECT_LT(maxKg, 20) << "a 9 kg pull overshot to " << maxKg << " kg";
}

// A belt whose current jumps as it breaks away stops. If the sled then moves on, the belt must start again: it used to stay
// at its stall PWM for good and go slack (a Mini, 2026-11-23).
TEST(MovingPull, StartsAgainAfterABurstStoppedIt) {
    Arm        arm;
    MovingPull pull;
    pull.start(0, float(arm.pos));
    const float adc     = MovingPull::adcForKg(6);
    double      slackMm = 0;
    for (unsigned long ms = 1; ms <= 12000; ms++) {
        // the sled stands for 2 s, then comes towards the anchor at 5 mm/s
        if (ms > 2000) {
            arm.geo -= 5 * 0.001;
        }
        // one burst of current as the gearbox breaks away
        const double current = (ms > 1000 && ms < 1100) ? 2.0 * adc : arm.current;
        const int    cmd     = pull.update(ms, adc, ms > 2000 ? 5 : 0, float(current), float(arm.pos));
        ASSERT_FALSE(pull.failed()) << pull.failure();
        arm.step(cmd, 0.001);
        if (ms > 6000) {
            slackMm = std::max(slackMm, arm.pos - arm.geo);
        }
    }
    EXPECT_LT(slackMm, 0.5) << "the belt was left " << slackMm << " mm slack";
    EXPECT_GT(arm.tension(), 2.0);
}

// A short burst of current must not stop the belt. The PWM used to be cut to its stall value whenever the current passed 1.25
// times its target: the belt stopped, slack built up, the belt raced to take it in, and that made the next burst. So
// 36vmaslow.local jerked once every 1.1 s all the way round the spiral (2026-12-22). A Mini's motor and roller here.
TEST(MovingPull, ABurstOfCurrentDoesNotStopTheBelt) {
    Arm arm;
    arm.ADC_PER_PWM = 10.5;
    MovingPull pull;
    pull.start(0, float(arm.pos));
    const float adc = MovingPull::adcForKg(11);
    double      sum = 0, least = 1e9, minKg = 1e9, maxKg = 0;
    long        n = 0;
    for (unsigned long ms = 1; ms <= 20000; ms++) {
        arm.geo -= 15 * 0.001;
        const double burst = ms % 1000 < 100 ? 350 : 0;
        const int    cmd   = pull.update(ms, adc, 15, float(arm.current + burst), float(arm.pos));
        ASSERT_FALSE(pull.failed()) << pull.failure();
        arm.step(cmd, 0.001);
        if (ms > 2000) {
            sum += -cmd;
            n++;
            least = std::min(least, double(-cmd));
            minKg = std::min(minKg, arm.tension());
            maxKg = std::max(maxKg, arm.tension());
        }
    }
    EXPECT_GT(least, 0.5 * sum / n) << "a burst cut the PWM from " << sum / n << " to " << least;
    EXPECT_GT(minKg, 8);
    EXPECT_LT(maxKg, 16);
}

// A Mini's motors draw 10 to 11 ADC per PWM standing still, the full-size machine's 16 to 17. Each belt finds out while it
// stands, and knows it at its next pull.
TEST(MovingPull, LearnsWhatItsMotorDraws) {
    for (double adcPerPwm : { 10.0, 16.0 }) {
        Arm arm;
        arm.ADC_PER_PWM = adcPerPwm;
        MovingPull pull;
        pull.start(0, float(arm.pos));
        const float adc = MovingPull::adcForKg(9);
        for (unsigned long ms = 1; ms <= 2000; ms++) {
            arm.step(pull.update(ms, adc, 0, float(arm.current), float(arm.pos)), 0.001);
        }
        EXPECT_NEAR(pull.adcPerPwm(), adcPerPwm, 0.5);
        EXPECT_NEAR(arm.current, adc, 0.1 * adc) << "standing still, the current should be the target's";
        pull.start(2000, float(arm.pos));
        EXPECT_NEAR(pull.adcPerPwm(), adcPerPwm, 0.5);
    }
}

// How far the path leaves a belt behind, as SpiralSweep::slip() says it: summed over about the last second
struct LeftBehind {
    double mm = 0, last;
    explicit LeftBehind(double pos) : last(pos) {}
    float step(double pos, double pathMmS) {
        mm += (pos - last) + pathMmS * 0.001;
        mm -= mm * 0.001;
        last = pos;
        return float(mm);
    }
};

// A belt that a burst of current stopped must start at once when the path leaves it behind: then it hangs slack and can't be
// too tight. BR of 36vmaslow.local came in too fast, was stopped, and was held off for 4.5 s while the sled went on: 19 mm
// slack (2026-12-22). A Mini's motor, which draws less at a standstill and needs more to start than the bench's.
TEST(MovingPull, ABeltThatIsLeftBehindStartsAtOnce) {
    Arm arm;
    arm.ADC_PER_PWM = 10;
    arm.BREAKAWAY   = 6;
    MovingPull pull;
    pull.start(0, float(arm.pos));
    LeftBehind  behind(arm.pos);
    const float adc     = MovingPull::adcForKg(8);
    double      slackMm = 0, maxKg = 0;
    for (unsigned long ms = 1; ms <= 30000; ms++) {
        const double speed = ms > 2000 ? 8 : 0;
        arm.geo -= speed * 0.001;
        // every 3 s the belt runs tight for a moment, long enough to stop it
        const double current = ms > 3000 && ms % 3000 < 200 ? 2.5 * adc : arm.current;
        const int    cmd     = pull.update(ms, adc, float(speed), float(current), float(arm.pos), behind.step(arm.pos, speed));
        ASSERT_FALSE(pull.failed()) << pull.failure();
        arm.step(cmd, 0.001);
        slackMm = std::max(slackMm, arm.pos - arm.geo);
        maxKg   = std::max(maxKg, arm.tension());
    }
    EXPECT_LT(slackMm, 10) << "the belt was left " << slackMm << " mm slack";
    EXPECT_LT(maxKg, 20);
}

// The sled can also have stopped with the path still going on for a moment: the belt is tight, though the path says that
// it was left behind. It may be nudged then, by as much as any belt that stands, and no more
TEST(MovingPull, ATightBeltThatSeemsLeftBehindIsNotPulledMuchHarder) {
    for (double adcPerPwm : { 10.0, 16.0 }) {
        Arm arm;
        arm.ADC_PER_PWM = adcPerPwm;
        MovingPull pull;
        pull.start(0, float(arm.pos));
        LeftBehind  behind(arm.pos);
        const float adc   = MovingPull::adcForKg(9);
        double      maxKg = 0;
        for (unsigned long ms = 1; ms <= 12000; ms++) {
            if (ms <= 5000) {
                arm.geo -= 15 * 0.001;
            }
            const int cmd = pull.update(ms, adc, 15, float(arm.current), float(arm.pos), behind.step(arm.pos, 15));
            if (pull.failed()) {
                break;  // it stands still instead of reeling in: for the spiral to stop at
            }
            arm.step(cmd, 0.001);
            maxKg = std::max(maxKg, arm.tension());
        }
        EXPECT_LT(maxKg, 20) << "a 9 kg pull reached " << maxKg << " kg with " << adcPerPwm << " ADC per PWM";
    }
}

// A belt standing at its target current against a sticky gearbox, with the path expecting it in (the path is waiting
// for the sled, which only this belt can bring): it must get moving, not stand there on target
TEST(MovingPull, NudgesABeltThatStandsStillOnTarget) {
    Arm arm;
    arm.BREAKAWAY = 8;
    MovingPull pull;
    pull.start(0, float(arm.pos));
    const float  adc   = MovingPull::adcForKg(9);
    const double start = arm.pos;
    double       maxKg = 0;
    for (unsigned long ms = 1; ms <= 6000; ms++) {
        arm.geo -= 4 * 0.001;  // the rest of the machine lets the sled come at 4 mm/s
        const int cmd = pull.update(ms, adc, 4, float(arm.current), float(arm.pos));
        ASSERT_FALSE(pull.failed()) << pull.failure();
        arm.step(cmd, 0.001);
        maxKg = std::max(maxKg, arm.tension());
    }
    EXPECT_LT(arm.pos, start - 15) << "the belt came in only " << start - arm.pos << " mm in 6 s";
    EXPECT_LT(maxKg, 18);
}

// A pull at the spiral's limit that stands still has to have room for the nudge that starts it
TEST(MovingPull, TheStrongestPullOfTheSpiralCanStillBeNudged) {
    const float strongest = SpiralSweep::MAX_KG_FRAC_WAIT * SpiralSweepConfig().tensionKg;
    EXPECT_GT(MovingPull::NUDGE_CEIL_ADC, MovingPull::adcForKg(strongest) + 300);
    EXPECT_LT(MovingPull::NUDGE_CEIL_ADC, MovingPull::adcForKg(21));  // where a gearbox at rest slides at the latest
}

// A lightly loaded belt whose gearbox won't start on its small target current: the current loop must not hold the
// stalled motor on target while the sled moves on and the belt goes slack (a Mini, 2026-11-24: 8 s, 55 mm). And while
// it stands, it does not count as on target.
TEST(MovingPull, ALightPullThatStandsGetsGoingAndIsNotOnTargetMeanwhile) {
    Arm arm;
    arm.BREAKAWAY = 9;
    MovingPull pull;
    pull.start(0, float(arm.pos));
    const float  adc      = MovingPull::adcForKg(4.5f);
    const double start    = arm.pos;
    double       maxSlack = 0;
    long         falseOn  = 0;
    double       lastPos  = arm.pos;
    long         still    = 0;
    for (unsigned long ms = 1; ms <= 10000; ms++) {
        arm.geo -= 5 * 0.001;
        const int cmd = pull.update(ms, adc, 5, float(arm.current), float(arm.pos));
        ASSERT_FALSE(pull.failed()) << pull.failure();
        arm.step(cmd, 0.001);
        maxSlack = std::max(maxSlack, arm.pos - arm.geo);
        still    = arm.pos == lastPos ? still + 1 : 0;
        lastPos  = arm.pos;
        if (still > 1000 && pull.onTarget()) {
            falseOn++;
        }
    }
    EXPECT_LT(arm.pos, start - 35) << "the belt came in only " << start - arm.pos << " mm in 10 s";
    EXPECT_LT(maxSlack, 8.0);
    EXPECT_EQ(falseOn, 0) << "a belt that had stood for a second still counted as on target";
}

// Each step up in PWM shows as a burst of current on the next reading, whatever the belt's tension (the motor's
// inrush). A light pull took that for a belt that was too tight and dropped its speed feed-forward, then saw the
// current fall and put it back: the PWM flipped between ~200 and ~30 every tick and the belt crawled in at 3 mm/s
// while the sled came at 22 (a Mini, 2026-11-24: 27 mm slack for 4 s, and samples were taken meanwhile).
TEST(MovingPull, ACurrentBurstAfterEachStepUpDoesNotStallALightPull) {
    for (double speed : { 8.0, 15.0, 22.0 }) {
        Arm arm;
        arm.geo = arm.pos + 0.5;  // 3 kg to begin with
        MovingPull pull;
        pull.start(0, float(arm.pos));
        const float adc      = MovingPull::adcForKg(4.5f);
        double      maxSlack = 0, burst = 0, maxKg = 0;
        int         last = 0;
        for (unsigned long ms = 1; ms <= 15000; ms++) {
            arm.geo -= speed * 0.001;
            const int cmd = pull.update(ms, adc, float(speed), float(arm.current + burst), float(arm.pos));
            ASSERT_FALSE(pull.failed()) << pull.failure() << " at " << speed << " mm/s";
            if (cmd != last) {
                burst = 2.0 * std::max(0, std::abs(cmd) - std::abs(last));  // ~350 ADC for a step of 170 PWM
                last  = cmd;
            }
            arm.step(cmd, 0.001);
            if (ms > 2000) {
                maxSlack = std::max(maxSlack, arm.pos - arm.geo);
                maxKg    = std::max(maxKg, arm.tension());
            }
        }
        EXPECT_LT(maxSlack, 1.0) << "the belt went " << maxSlack << " mm slack at " << speed << " mm/s";
        EXPECT_LT(maxKg, 12) << "a 4.5 kg pull reached " << maxKg << " kg at " << speed << " mm/s";
    }
}

// One that can't be started at all fails rather than standing slack for the rest of the run
TEST(MovingPull, FailsWhenTheBeltWillNotStart) {
    Arm arm;
    arm.BREAKAWAY = 60;
    MovingPull pull;
    pull.start(0, float(arm.pos));
    const float   adc = MovingPull::adcForKg(4.5f);
    unsigned long ms  = 1;
    for (; ms <= 20000 && !pull.failed(); ms++) {
        arm.geo -= 5 * 0.001;
        arm.step(pull.update(ms, adc, 5, float(arm.current), float(arm.pos)), 0.001);
    }
    ASSERT_TRUE(pull.failed());
    EXPECT_NE(std::string(pull.failure()).find("stands still"), std::string::npos) << pull.failure();
    EXPECT_LT(ms, 12000u);
}

TEST(MovingPull, FailsWhenTheBeltIsPulledOut) {
    Result r = run(9, +6, 10);  // the sled moves away: the pulling belt is dragged out
    EXPECT_TRUE(r.failed);
    EXPECT_EQ(r.failure, "pulled out while reeling in");
}

TEST(MovingPull, FailsWithoutCurrentSense) {
    Result r = run(9, -5, 5, [](double) { return 0.0; });
    EXPECT_TRUE(r.failed);
    EXPECT_EQ(r.failure, "no motor current");
}

TEST(MovingPull, FailsOnOverCurrent) {
    Result r = run(9, -5, 5, [](double) { return 3600.0; });
    EXPECT_TRUE(r.failed);
    EXPECT_EQ(r.failure, "motor current too high");
}

TEST(MovingPull, DoesNothingUntilStarted) {
    MovingPull pull;
    EXPECT_EQ(pull.update(100, 800, 5, 800, 1000), 0);
    EXPECT_FALSE(pull.running());
}
