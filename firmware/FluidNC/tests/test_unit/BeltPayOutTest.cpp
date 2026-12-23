// Tests for BeltPayOut.h: a belt that nothing pulls must not be unwound inside its arm at full power, and one that is
// pulled must get all the drive it needs.
#include <gtest/gtest.h>

#include "Maslow/BeltPayOut.h"

namespace {
    const double MINI   = 35 * 1.9988;  // belt per turn of the encoder roller, mm
    const double M4     = 22 * 1.9988;
    const double FLOOR  = 75;  // MotorUnit::Control::floor
    const double MARGIN = 4;   // and lead

    // What the motor gets for an output of the position loop: DCMotor::runAtPWM
    double pwm(double output) {
        return FLOOR + output * (1023 - FLOOR) / 1023;
    }

    double limitPwm(double target, double belt, double mmPerRev = MINI) {
        return pwm(BeltPayOut::limit(MARGIN, target, belt, mmPerRev, FLOOR));
    }
}

TEST(BeltPayOut, NoMarginIsNoLimit) {
    EXPECT_EQ(BeltPayOut::limit(0, 0, 0, MINI, FLOOR), 1023);
    EXPECT_EQ(BeltPayOut::limit(0, 30, 0, M4, FLOOR), 1023);
}

// At rest a belt that reads too short is let out gently, not at full power, but still with enough to start the motor:
// a Mini's needs about 100-120 PWM with nothing on the belt (36vmaslow.local, 2026-12-22)
TEST(BeltPayOut, AStandingBeltGetsJustEnoughToStart) {
    EXPECT_NEAR(limitPwm(0, 0), FLOOR + 63, 1);
    EXPECT_GT(limitPwm(0, 0), 120);
    EXPECT_NEAR(limitPwm(0, 0, M4), FLOOR + 101, 1);
}

// The target's speed always leaves enough to follow it: tuned machines needed 18-21 PWM per mm/s on a 22-tooth roller
TEST(BeltPayOut, AMovingTargetIsAlwaysFollowed) {
    for (double speed = 1; speed <= 33; speed += 4) {
        EXPECT_GT(limitPwm(speed, 0, M4), FLOOR + 21 * speed + 90) << speed;
        EXPECT_GT(limitPwm(speed, 0), FLOOR + 21 * M4 / MINI * speed + 55) << speed;
    }
}

TEST(BeltPayOut, ABeltThatIsPulledOutTakesTheLimitWithIt) {
    EXPECT_DOUBLE_EQ(limitPwm(5, 20), limitPwm(20, 5));
    EXPECT_GT(limitPwm(0, 20), limitPwm(0, 10));
    EXPECT_EQ(BeltPayOut::limit(MARGIN, 0, 70, MINI, FLOOR), 1023);  // as fast as the motor goes
}

TEST(BeltPayOut, ReelingInDoesNotLowerIt) {
    EXPECT_DOUBLE_EQ(limitPwm(-30, -30), limitPwm(0, 0));
    EXPECT_DOUBLE_EQ(limitPwm(-30, 2), limitPwm(0, 2));
}
