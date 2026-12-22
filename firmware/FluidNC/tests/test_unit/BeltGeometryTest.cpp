// Tests for BeltGeometry.h: measuring a belt and moving it have to agree on how high its arm is above its anchor.
#include <gtest/gtest.h>

#include "Kinematics/BeltGeometry.h"

namespace {
    // A Maslow Mini (36vmaslow.local, 2026-12-22), whose arms don't move with the router (fixedZ): TL, TR, BL, BR
    const float ANCHOR_Z[4]     = { 100, 56, 34, 78 };
    const float TIGHT_BELTS[4]  = { 564.959f, 524.343f, 572.610f, 531.773f };  // read with every belt pulled tight, mm
    const float ROUTER_Z        = -18;
    const float ARM_EXT         = 153.4f;
    const float SPOIL_PLUS_WORK = 19;

    float height(int arm, float routerZ, bool fixedZ) {
        return BeltGeometry::armToAnchorHeight(ANCHOR_Z[arm], SPOIL_PLUS_WORK, routerZ, fixedZ);
    }
}

TEST(BeltGeometry, RouterZCountsOnlyIfTheArmsMoveWithIt) {
    EXPECT_FLOAT_EQ(height(0, ROUTER_Z, false), 100 + 19 - 18);
    EXPECT_FLOAT_EQ(height(0, ROUTER_Z, true), 100 + 19);
}

TEST(BeltGeometry, MovingAsksForTheBeltsThatWereMeasured) {
    for (int arm = 0; arm < 4; arm++) {
        for (bool fixedZ : { false, true }) {
            const float h  = height(arm, ROUTER_Z, fixedZ);
            const float xy = BeltGeometry::xyFromLength(TIGHT_BELTS[arm], ARM_EXT, h);
            EXPECT_NEAR(BeltGeometry::lengthFromXY(xy, ARM_EXT, h), TIGHT_BELTS[arm], 0.001) << "arm " << arm << " fixedZ " << fixedZ;
        }
    }
}

// Raising the router after measuring must not ask for longer belts when the arms stay where they are
TEST(BeltGeometry, FixedArmsKeepTheirBeltsWhenTheRouterMoves) {
    for (int arm = 0; arm < 4; arm++) {
        const float xy = BeltGeometry::xyFromLength(TIGHT_BELTS[arm], ARM_EXT, height(arm, ROUTER_Z, true));
        EXPECT_NEAR(BeltGeometry::lengthFromXY(xy, ARM_EXT, height(arm, 0, true)), TIGHT_BELTS[arm], 0.001) << "arm " << arm;
        EXPECT_GT(BeltGeometry::lengthFromXY(xy, ARM_EXT, height(arm, 18, false)), TIGHT_BELTS[arm] + 0.5) << "arm " << arm;
    }
}

TEST(BeltGeometry, ABeltTooShortForTheHeightHasNoDistance) {
    EXPECT_FLOAT_EQ(BeltGeometry::xyFromLength(99, ARM_EXT, 100), 0);
}
