// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

// BeltFit: telling one belt with a wrong length count from anchors that are off (Apply Tension).
#include <gtest/gtest.h>

#include "Maslow/BeltFit.h"

#include <cmath>

namespace {
    enum { TL, TR, BL, BR };

    // A frame as MaslowKinematics sees it: calculateCenter() and compute() with fixedZ (the
    // router height doesn't change the belt lengths) and no spoilboard or work thickness.
    struct Frame {
        float anchor[4][3];
        float armLength        = 123.4f;
        float beltEndExtension = 30.0f;
        float centerX          = 0;
        float centerY          = 0;

        Frame(const float (&a)[4][3], float scale = 1.0f) {
            for (int arm = 0; arm < 4; arm++) {
                anchor[arm][0] = a[arm][0] * scale;
                anchor[arm][1] = a[arm][1] * scale;
                anchor[arm][2] = a[arm][2];
            }
            // Where the diagonals cross
            float A = (anchor[TR][1] - anchor[BL][1]) / (anchor[TR][0] - anchor[BL][0]);
            float B = (anchor[BR][1] - anchor[TL][1]) / (anchor[BR][0] - anchor[TL][0]);
            centerX = (anchor[BR][1] - (B * anchor[BR][0]) + (A * anchor[TR][0]) - anchor[TR][1]) / (A - B);
            centerY = A * (centerX - anchor[TR][0]) + anchor[TR][1];
        }

        // Belt length for the sled at (x, y), measured from the frame centre
        float length(int arm, float x, float y) const {
            x                  = x + centerX;
            y                  = y + centerY;
            float a            = anchor[arm][0] - x;
            float b            = anchor[arm][1] - y;
            float c            = 0.0f - anchor[arm][2];
            float XYlength     = std::sqrt(a * a + b * b);
            float XYBeltLength = XYlength - (beltEndExtension + armLength);
            return std::sqrt(XYBeltLength * XYBeltLength + c * c);
        }

        auto model() const {
            return [this](int arm, float x, float y) { return length(arm, x, y); };
        }
    };

    // 36vmaslow.local on 2026-12-07 (anchors from $CD; encoderTeeth 35, so one encoder turn is
    // 35 x 1.9988 = 69.96 mm of belt)
    const float anchors[4][3] = {
        { 188.964f, 2228.514f, 100.0f },  // TL
        { 3853.835f, 2235.166f, 56.0f },  // TR
        { 0.0f, 0.0f, 34.0f },            // BL
        { 3854.301f, 0.0f, 78.0f },       // BR
    };

    // Apply Tension's thresholds (Calibration::blameBeltCount)
    constexpr float agreeMm = 2.0f;
    constexpr float offMm   = 10.0f;

    // The 2026-12-07 case: the TR count lost about one encoder turn in an emergency stop. The
    // position from TL and TR alone was 80 mm out and Apply Tension blamed BL; leaving TR out, the
    // other three agree within 0.4 mm.
    TEST(BeltFit, NamesTheTopRightBeltThatLostCount) {
        Frame       frame(anchors);
        const float measured[4] = { 1997.32f, 1863.02f, 2218.76f, 1991.21f };

        // From the TL/TR position Apply Tension starts at, and from far off it
        const float starts[][2] = { { 125.95f, 100.39f }, { 0, 0 }, { -400, 300 }, { 500, -250 } };
        for (auto& start : starts) {
            auto odd = BeltFit::findOddBelt(measured, frame.model(), start[0], start[1], agreeMm, offMm);
            EXPECT_EQ(odd.arm, TR) << "from " << start[0] << ", " << start[1];
            EXPECT_EQ(odd.other, -1);
            EXPECT_NEAR(odd.offset, -67.8f, 0.2f);  // TR is short by about one encoder turn
            EXPECT_LT(odd.spread, 0.5f);
        }
    }

    // Belt lengths from the same machine, healthy: all four agree within 2.1 mm
    TEST(BeltFit, HealthyMachineHasNoOddBelt) {
        Frame       frame(anchors);
        const float measured[4] = { 2068.270f, 1800.855f, 2349.639f, 1932.453f };

        auto odd = BeltFit::findOddBelt(measured, frame.model(), 0, 0, agreeMm, offMm);
        EXPECT_EQ(odd.arm, -1);
        EXPECT_EQ(odd.other, -1);
    }

    // Anchors that are off (the real frame is 2% smaller than the saved one) put the belts 88 mm
    // out, but no three belts agree, so no belt count is blamed: Find Anchors is the fix
    TEST(BeltFit, AnchorsOffAreNotBlamedOnABelt) {
        Frame saved(anchors);
        Frame real(anchors, 0.98f);
        float measured[4];
        for (int arm = 0; arm < 4; arm++) {
            measured[arm] = real.length(arm, 150, -80);
        }

        auto odd = BeltFit::findOddBelt(measured, saved.model(), 0, 0, agreeMm, offMm);
        EXPECT_EQ(odd.arm, -1);
    }

    // With the sled where the diagonals cross, TL and BR pull along one line, so a wrong TR count
    // fits the lengths as well as a wrong BL count would: both are named
    TEST(BeltFit, BeltsOnOneDiagonalAreBothNamed) {
        Frame frame(anchors);
        float measured[4];
        for (int arm = 0; arm < 4; arm++) {
            measured[arm] = frame.length(arm, 0, 0);
        }
        measured[TR] -= 70.0f;

        auto odd = BeltFit::findOddBelt(measured, frame.model(), 0, 0, agreeMm, offMm);
        EXPECT_EQ(odd.arm, TR);  // the better fit
        EXPECT_EQ(odd.other, BL);
        EXPECT_NEAR(odd.offset, -70.0f, 0.1f);
    }

    // A wrong count on a bottom belt doesn't move the TL/TR position, and is named too
    TEST(BeltFit, NamesABottomBelt) {
        Frame frame(anchors);
        float measured[4];
        for (int arm = 0; arm < 4; arm++) {
            measured[arm] = frame.length(arm, -700, 350);
        }
        measured[BR] += 44.0f;

        auto odd = BeltFit::findOddBelt(measured, frame.model(), 0, 0, agreeMm, offMm);
        EXPECT_EQ(odd.arm, BR);
        EXPECT_EQ(odd.other, -1);
        EXPECT_NEAR(odd.offset, 44.0f, 0.1f);
    }

    TEST(BeltFit, FitFindsTheSledFromThreeBelts) {
        Frame frame(anchors);
        float measured[4];
        for (int arm = 0; arm < 4; arm++) {
            measured[arm] = frame.length(arm, 250, -120);
        }

        float x = 0;
        float y = 0;
        ASSERT_TRUE(BeltFit::fitPosition(measured, (1u << TL) | (1u << TR) | (1u << BL), frame.model(), x, y));
        EXPECT_NEAR(x, 250.0f, 0.05f);
        EXPECT_NEAR(y, -120.0f, 0.05f);
    }
}
