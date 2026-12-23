// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#pragma once

#include <algorithm>

// Whether Done extending ($EXTDONE: all four belts are on their anchors) can be true.  On any frame the
// machine fits in, at least one belt is then out by far more than this, wherever the sled stands.  While
// every belt is still wound in it can't be: that is a double press on Extend, whose second press lands on
// the Done extending button that has taken its place, about 0.1 s after the Extend began.
constexpr double EXTEND_DONE_MIN_MM = 50.0;

// Belt lengths in mm, 0 fully wound in.  Counted from there, not from where this Extend began, so
// extending again with the belts already out can be finished at once.
inline bool extendCanBeDone(double tl, double tr, double bl, double br) {
    return std::max({ tl, tr, bl, br }) >= EXTEND_DONE_MIN_MM;
}
