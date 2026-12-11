// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#pragma once

#include <cmath>

// Which belt doesn't fit with the others.
//
// Two belt lengths are enough to place the sled, so four leave room to check them. Fitting the
// sled position to each set of three belts, leaving one belt out at a time, tells one belt with a
// wrong length count from anchors that are off: with one bad count, the three good belts agree on
// a position and the bad one doesn't fit it. With wrong anchors, three belts seldom agree.
//
// The belt-length model is a parameter, length(arm, x, y), so the firmware passes
// MaslowKinematics::compute() and the host test (tests/test_unit/BeltFitTest.cpp) its own frame.
// No firmware headers here, so that test can build it.
namespace BeltFit {
    constexpr int ARMS = 4;  // TL, TR, BL, BR, as MaslowArm

    // Fits the sled position (x, y) to the belts in `arms` (a bit per arm) by least squares,
    // starting from (x, y). Returns false if the fit doesn't settle.
    template <typename Length>
    bool fitPosition(const float measured[ARMS], unsigned arms, const Length& length, float& x, float& y) {
        constexpr float  h       = 0.5f;   // mm, for the slopes
        constexpr double maxStep = 200.0;  // mm, so a start far from the sled can't overshoot
        constexpr double settled = 0.01;   // mm
        for (int iteration = 0; iteration < 30; iteration++) {
            // Gauss-Newton: solve (J'J) step = -J'r for the two unknowns
            double jxx = 0, jxy = 0, jyy = 0, jxr = 0, jyr = 0;
            for (int arm = 0; arm < ARMS; arm++) {
                if (!(arms & (1u << arm))) {
                    continue;
                }
                const double r  = length(arm, x, y) - measured[arm];
                const double dx = (length(arm, x + h, y) - length(arm, x - h, y)) / (2 * h);
                const double dy = (length(arm, x, y + h) - length(arm, x, y - h)) / (2 * h);
                jxx += dx * dx;
                jxy += dx * dy;
                jyy += dy * dy;
                jxr += dx * r;
                jyr += dy * r;
            }
            const double det = jxx * jyy - jxy * jxy;
            if (!(std::fabs(det) > 1e-9)) {
                return false;  // the belts pull along one line, so they can't place the sled
            }
            double       stepX = (jxy * jyr - jyy * jxr) / det;
            double       stepY = (jxy * jxr - jxx * jyr) / det;
            const double step  = std::sqrt(stepX * stepX + stepY * stepY);
            if (!std::isfinite(step)) {
                return false;
            }
            if (step > maxStep) {
                stepX *= maxStep / step;
                stepY *= maxStep / step;
            }
            x += float(stepX);
            y += float(stepY);
            if (step < settled) {
                return true;
            }
        }
        return false;
    }

    // other is a second belt that would explain the lengths as well: the other belt on arm's
    // diagonal. With the sled near the other diagonal, the two belts there pull along nearly one
    // line, and then a wrong count on either belt of arm's diagonal fits the lengths the same way.
    struct OddBelt {
        int   arm    = -1;  // the belt that doesn't fit, or -1 for none
        int   other  = -1;  // or -1
        float offset = 0;   // arm's measured length minus the length the other three give it, mm
        float spread = 0;   // how far the other three are from their own fit (the largest), mm
    };

    // Leaves each belt out in turn and fits the sled to the other three, starting from (x0, y0).
    // A belt is the odd one out when the other three agree within agreeMm and it is at least offMm
    // from where they put the sled. Returns none if no belt is, or if more than two are.
    template <typename Length>
    OddBelt findOddBelt(const float measured[ARMS], const Length& length, float x0, float y0, float agreeMm, float offMm) {
        OddBelt found[ARMS];
        int     count = 0;
        for (int out = 0; out < ARMS; out++) {
            float x = x0;
            float y = y0;
            if (!fitPosition(measured, ((1u << ARMS) - 1) & ~(1u << out), length, x, y)) {
                continue;  // these three don't settle on a position, so they don't agree
            }
            float spread = 0;
            for (int arm = 0; arm < ARMS; arm++) {
                if (arm != out) {
                    spread = std::fmax(spread, std::fabs(length(arm, x, y) - measured[arm]));
                }
            }
            const float offset = measured[out] - length(out, x, y);
            if (spread <= agreeMm && std::fabs(offset) >= offMm) {
                found[count].arm    = out;
                found[count].offset = offset;
                found[count].spread = spread;
                count++;
            }
        }
        if (count == 0 || count > 2) {
            return OddBelt();
        }
        if (count == 1) {
            return found[0];
        }
        // Two candidates: name the one whose other three agree best first
        OddBelt best = found[0].spread <= found[1].spread ? found[0] : found[1];
        best.other   = best.arm == found[0].arm ? found[1].arm : found[0].arm;
        return best;
    }
}
