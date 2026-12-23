// Tests for BeltGeometry.h: measuring a belt and moving it have to agree on how high its arm is above its anchor.
#include <gtest/gtest.h>

#include <fstream>
#include <string>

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

namespace {
    // One number from the kinematics section of a default config file
    float fromTemplate(const char* file, const std::string& key) {
        std::ifstream in(std::string("FluidNC/data/") + file);  // pio runs the tests in firmware/
        std::string   line;
        while (std::getline(in, line)) {
            const size_t at = line.find_first_not_of(' ');
            if (at != std::string::npos && line.compare(at, key.size() + 1, key + ":") == 0) {
                return std::stof(line.substr(at + key.size() + 1));
            }
        }
        return NAN;
    }

    float templateArmSpan(const char* file) {
        return BeltGeometry::armSpan(
            fromTemplate(file, "tlZ"), fromTemplate(file, "trZ"), fromTemplate(file, "blZ"), fromTemplate(file, "brZ"));
    }
}

// The Mini's files were copied from the full-size Maslow's once, arm heights, arm length and encoder teeth included
TEST(BeltGeometry, EachMachineStartsFromItsOwnArms) {
    if (std::isnan(fromTemplate("maslow-m4.yaml", "tlZ"))) {
        GTEST_SKIP() << "the default configs aren't where they are expected";
    }
    EXPECT_NEAR(templateArmSpan("maslow-m4.yaml"), 66, 1);
    for (const char* mini : { "maslow-mini.yaml", "maslow-mini-36v.yaml" }) {
        EXPECT_LT(templateArmSpan(mini), BeltGeometry::MINI_ARM_SPAN_MAX) << mini;
        EXPECT_GT(templateArmSpan(mini), 30) << mini;
        EXPECT_FLOAT_EQ(fromTemplate(mini, "armLength"), 121) << mini;
        EXPECT_FLOAT_EQ(fromTemplate(mini, "encoderTeeth"), 35) << mini;
    }
    EXPECT_GT(templateArmSpan("maslow-m4.yaml"), BeltGeometry::MINI_ARM_SPAN_MAX);
}
