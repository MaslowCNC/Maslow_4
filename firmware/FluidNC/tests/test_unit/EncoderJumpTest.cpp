// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#include <gtest/gtest.h>

#include "../src/Maslow/EncoderJump.h"

#include <cmath>
#include <cstdint>

namespace {
    const double MM_PER_REV = 43.975;  // MotorUnit's default: belt per encoder turn on a Maslow 4

    int32_t counts(double mm, double mmPerRev = MM_PER_REV) {
        return int32_t(std::lround(mm * 4096.0 / mmPerRev));
    }
}

// The limit is 0.25 mm plus 250 mm/s times the time between the two reads, in either direction
TEST(EncoderJump, LimitGrowsWithTheTimeBetweenReads) {
    EXPECT_FALSE(EncoderJump::tooFar(counts(0.70), 2000, MM_PER_REV));  // 0.75 mm allowed in 2 ms
    EXPECT_TRUE(EncoderJump::tooFar(counts(0.80), 2000, MM_PER_REV));
    EXPECT_FALSE(EncoderJump::tooFar(-counts(0.70), 2000, MM_PER_REV));
    EXPECT_TRUE(EncoderJump::tooFar(-counts(0.80), 2000, MM_PER_REV));
    EXPECT_FALSE(EncoderJump::tooFar(counts(2.4), 9000, MM_PER_REV));  // 2.5 mm allowed in 9 ms
    EXPECT_TRUE(EncoderJump::tooFar(counts(2.6), 9000, MM_PER_REV));
    EXPECT_FALSE(EncoderJump::tooFar(counts(0.2), 0, MM_PER_REV));  // two reads in the same microsecond
    EXPECT_TRUE(EncoderJump::tooFar(counts(0.3), 0, MM_PER_REV));
}

TEST(EncoderJump, RealMotionIsNotAJump) {
    for (uint32_t us : { 400u, 1500u, 2000u, 3000u, 9000u, 100000u }) {
        EXPECT_FALSE(EncoderJump::tooFar(counts(70.0 * us / 1e6), us, MM_PER_REV)) << us;   // the fastest belt seen
        EXPECT_FALSE(EncoderJump::tooFar(counts(250.0 * us / 1e6), us, MM_PER_REV)) << us;  // the speed limit itself
    }
}

// What a corrupted read looks like with reads 2 ms apart
TEST(EncoderJump, FlippedBitsAndLostTurns) {
    EXPECT_FALSE(EncoderJump::tooFar(64, 2000, MM_PER_REV));  // bit 6: 0.69 mm, under the limit
    for (int bit = 7; bit <= 11; bit++) {
        EXPECT_TRUE(EncoderJump::tooFar(1 << bit, 2000, MM_PER_REV)) << bit;
    }
    EXPECT_TRUE(EncoderJump::tooFar(4096, 2000, MM_PER_REV));     // a whole turn
    EXPECT_TRUE(EncoderJump::tooFar(4096, 150000, MM_PER_REV));   // still one after 150 ms (37.75 mm allowed)
    EXPECT_FALSE(EncoderJump::tooFar(4096, 180000, MM_PER_REV));  // not after 180 ms: the belt could have got there
}

// A 35-tooth encoder turns once per 70 mm of belt, so the same counts are 1.6 times the distance
TEST(EncoderJump, UsesTheBeltLengthPerTurn) {
    EXPECT_FALSE(EncoderJump::tooFar(43, 2000, 70.0));  // 0.735 mm
    EXPECT_TRUE(EncoderJump::tooFar(44, 2000, 70.0));   // 0.752 mm
}

TEST(EncoderJumpTracker, SteadyMotionHasNoJumps) {
    EncoderJump::Tracker tracker;
    uint32_t             now = 1000;
    double               mm  = 0;
    for (int i = 0; i < 5000; i++) {  // 10 s at 33 mm/s, read every 2 ms; belt lengths count down
        now += 2000;
        mm += 33.0 * 0.002;
        EXPECT_FALSE(tracker.read(-counts(mm), now, MM_PER_REV));
    }
    EXPECT_EQ(tracker.jumps(), 0u);
    EXPECT_EQ(tracker.takeLargest(), 0);
}

// One read with its top bit flipped is half a turn off (22 mm): a jump out and a jump back
TEST(EncoderJumpTracker, OneWrongReadIsTwoJumps) {
    EncoderJump::Tracker tracker;
    uint32_t             now = 1000;
    double               mm  = 0;
    for (int i = 0; i < 5000; i++) {
        now += 2000;
        mm += 33.0 * 0.002;
        bool jumped = tracker.read(counts(mm) + (i == 2500 ? 2048 : 0), now, MM_PER_REV);
        EXPECT_EQ(jumped, i == 2500 || i == 2501) << i;
    }
    EXPECT_EQ(tracker.jumps(), 2u);
    EXPECT_NEAR(tracker.takeLargest(), 2048, 8);  // half a turn, give or take one read's travel
    EXPECT_EQ(tracker.takeLargest(), 0);          // taking it clears it
    EXPECT_EQ(tracker.jumps(), 2u);               // but not the count
}

// The count steps by a whole turn and stays there: one jump of 44 mm
TEST(EncoderJumpTracker, ALostTurnIsOneJump) {
    EncoderJump::Tracker tracker;
    uint32_t             now = 1000;
    double               mm  = 0;
    for (int i = 0; i < 5000; i++) {
        now += 2000;
        mm += 33.0 * 0.002;
        tracker.read(counts(mm) - (i >= 2500 ? 4096 : 0), now, MM_PER_REV);
    }
    EXPECT_EQ(tracker.jumps(), 1u);
    EXPECT_NEAR(tracker.takeLargest(), 4096, 8);
}

// Failed reads are not passed in, so they leave a gap.  The belt may have moved all that time.
TEST(EncoderJumpTracker, AGapInTheReadsAllowsMoreTravel) {
    EncoderJump::Tracker tracker;
    EXPECT_FALSE(tracker.read(0, 1000, MM_PER_REV));
    EXPECT_FALSE(tracker.read(counts(3.3), 51000, MM_PER_REV));              // 66 mm/s across a 50 ms gap
    EXPECT_TRUE(tracker.read(counts(3.3) + counts(5), 53000, MM_PER_REV));  // but not 5 mm in the next 2 ms
    EXPECT_EQ(tracker.jumps(), 1u);
}

// Nothing to judge the first read against, nor the first after the count is set to a new value
TEST(EncoderJumpTracker, FirstReadAndRestartAreNeverJumps) {
    EncoderJump::Tracker tracker;
    EXPECT_FALSE(tracker.read(-180000, 1000, MM_PER_REV));
    EXPECT_FALSE(tracker.read(-180001, 3000, MM_PER_REV));
    tracker.restart();  // the belt was zeroed
    EXPECT_FALSE(tracker.read(0, 5000, MM_PER_REV));
    EXPECT_FALSE(tracker.read(3, 7000, MM_PER_REV));
    EXPECT_TRUE(tracker.read(-180000, 9000, MM_PER_REV));  // without the restart the zero would have looked like this
    EXPECT_EQ(tracker.jumps(), 1u);
}

// micros() wraps every 71.6 minutes
TEST(EncoderJumpTracker, SurvivesTheMicrosecondCounterWrapping) {
    EncoderJump::Tracker tracker;
    uint32_t             now = 0xFFFFFF00u;
    EXPECT_FALSE(tracker.read(1000, now, MM_PER_REV));
    now += 2000;
    ASSERT_LT(now, 2000u);  // wrapped
    EXPECT_FALSE(tracker.read(1005, now, MM_PER_REV));
    now += 2000;
    EXPECT_TRUE(tracker.read(1505, now, MM_PER_REV));
}
