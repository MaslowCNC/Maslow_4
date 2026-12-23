// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#pragma once

#include <algorithm>

// How hard the belt position loop may drive a belt outwards.
//
// The encoder reads the belt where it leaves the arm, after the spool (docs/arm-behavior.md, section 4). A belt that
// nothing pulls doesn't come out: its anchor or its arm's height is set a little wrong, or the sled hasn't followed. The
// motor then only unwinds it inside the arm, the encoder stands, and 3.4 mm of error is already full power out. All of
// that belt has to be wound up again before the encoder turns back, and until then it hangs loose (36vmaslow.local,
// 2026-12-22: 38 mm, at the top left of the work area).
//
// So the motor may turn outwards at most a set margin faster than the belt should move (its target) or really moves (the
// encoder), whichever is more. A belt that is pulled out faster takes the limit up with it, so a tight belt isn't held back.
namespace BeltPayOut {
    // PWM that pays out one turn of the encoder roller per second: 25 per mm/s on a 22-tooth roller, 16 on the Mini's 35
    constexpr double PWM_PER_REV_S = 1105;

    // The largest output of the position loop, in its own units (runAtPWM scales 0..1023 onto floorPwm..1023). A margin of
    // 0 is no limit. Speeds are in mm/s, positive paying out.
    inline double limit(double marginMmS, double targetMmS, double beltMmS, double mmPerRev, double floorPwm) {
        if (marginMmS <= 0 || mmPerRev <= 0) {
            return 1023;
        }
        const double pwm = (std::max({ targetMmS, beltMmS, 0.0 }) + marginMmS) * PWM_PER_REV_S / mmPerRev;
        return std::min(pwm * 1023 / (1023 - floorPwm), 1023.0);
    }
}
