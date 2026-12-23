// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#pragma once

#include <algorithm>
#include <cmath>

// A belt runs from its anchor to the end of its arm. The two are at different heights, so the belt is longer than the
// distance between them in the XY plane. Measuring turns belt lengths into XY distances and moving turns XY positions
// into belt lengths: both have to use the same height, or every move leaves the belts too long or too short.
//
// No hardware access, so the native tests can include it.
namespace BeltGeometry {
    // How far an arm is above its anchor, mm. stackZ is the spoilboard plus the work piece. With fixedZ the arms don't
    // move with the router (Maslow Mini), so the router's Z doesn't count.
    inline float armToAnchorHeight(float anchorZ, float stackZ, float routerZ, bool fixedZ) {
        return anchorZ + stackZ + (fixedZ ? 0.0f : routerZ);
    }

    // The four arms sit on top of each other: a full-size Maslow's are 22 mm apart (66 mm from the lowest to the highest),
    // a Mini's 13 mm (39 mm). A Mini that still has the full-size machine's heights makes belts up to 1 cm too long in one
    // corner of its work area and pulls them tight in others (36vmaslow.local, 2026-12-22).
    constexpr float MINI_ARM_SPAN_MAX = 50;

    inline float armSpan(float tlZ, float trZ, float blZ, float brZ) {
        return std::max({ tlZ, trZ, blZ, brZ }) - std::min({ tlZ, trZ, blZ, brZ });
    }

    // How far each arm's belt is above the sled's bottom, mm, in arm order TL, TR, BL, BR: about how far it is above its
    // anchor. The stack is the same on every machine of a kind, but the sled can sit in its frame turned by a quarter, half
    // or three quarters of a turn, and then other belts are on these arms: of two Minis, one has its arms as in the CAD and
    // the other a quarter turn on.
    constexpr float MINI_ARMS[4]      = { 29.5f, 16.5f, 55.5f, 42.5f };
    constexpr float FULL_SIZE_ARMS[4] = { 100, 56, 34, 78 };

    inline void turnedArms(const float arms[4], int quarters, float out[4]) {
        constexpr int RING[4] = { 0, 1, 3, 2 };  // round the sled: TL, TR, BR, BL
        for (int i = 0; i < 4; i++) {
            out[RING[i]] = arms[RING[(i + quarters) % 4]];
        }
    }

    // How stiff the belt is, N: a pull of F makes it longer by F / BELT_AXIAL_STIFFNESS of its length. Measured: 1860.6 mm of
    // it stretched by 6.06 mm between 6.8 and 30.0 kg, in proportion to the pull (PR #1204).
    constexpr float BELT_AXIAL_STIFFNESS = 69850;
    constexpr float BELT_STRETCH_PER_KG  = 9.81f / BELT_AXIAL_STIFFNESS;  // mm per kg per mm of belt: 0.14 mm per kg per metre

    // Belt length for an XY distance from the anchor to the router's center. armExt is the arm plus the belt end extension.
    inline float lengthFromXY(float xyDistance, float armExt, float height) {
        const float xyBelt = xyDistance - armExt;
        return sqrtf(xyBelt * xyBelt + height * height);
    }

    // The XY distance for a belt length, or 0 if the belt is too short to bridge the height
    inline float xyFromLength(float length, float armExt, float height) {
        const float squared = length * length - height * height;
        return squared < 0.0f ? 0.0f : sqrtf(squared) + armExt;
    }
}
