// Tests for ExtendDone.h: Done extending ends an Extend only once a belt has been pulled out, so a double press
// on Extend doesn't end it.
#include <gtest/gtest.h>

#include "Maslow/ExtendDone.h"

// 36vmaslow.local, 2026-12-22 21:16:52: $EXTDONE came 0.1 s after $EXT and ended it with these lengths
TEST(ExtendDone, ADoublePressOnExtendIsRefused) {
    EXPECT_FALSE(extendCanBeDone(0.188, 0.239, 0.239, 0.188));
}

TEST(ExtendDone, BeltsJustWoundInAreRefused) {
    EXPECT_FALSE(extendCanBeDone(0, 0, 0, 0));
    EXPECT_FALSE(extendCanBeDone(-0.4, -0.1, 0.3, -0.2));  // the zero is only good to a few tenths
}

// The same machine, 21:17: the Extend that followed, ended with all four belts on their anchors
TEST(ExtendDone, BeltsOnTheirAnchorsAreAccepted) {
    EXPECT_TRUE(extendCanBeDone(658.247, 492.644, 659.118, 537.700));
}

// Extend pressed again after a stop, the belts already out: Done extending works at once
TEST(ExtendDone, OneBeltOutIsEnough) {
    EXPECT_TRUE(extendCanBeDone(700, 0.2, 0.2, 0.2));
    EXPECT_TRUE(extendCanBeDone(0.2, 0.2, 0.2, 700));
}

// The sled pushed right up to one anchor: that belt is short, the others aren't
TEST(ExtendDone, SledBesideAnAnchorIsAccepted) {
    EXPECT_TRUE(extendCanBeDone(5, 1050, 560, 1240));
}

TEST(ExtendDone, TheLimit) {
    EXPECT_FALSE(extendCanBeDone(EXTEND_DONE_MIN_MM - 0.1, 0, 0, 0));
    EXPECT_TRUE(extendCanBeDone(EXTEND_DONE_MIN_MM, 0, 0, 0));
}
