// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#pragma once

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
