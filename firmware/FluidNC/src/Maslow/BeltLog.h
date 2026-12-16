// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#pragma once

#include <cstddef>
#include <string>

// Debug capture of the belt position loop for tuning ($BLOG): one sample per encoder read while
// the belts are under position control (~250 per belt per second), kept in PSRAM, then written to
// the SD card as CSV.  The status report is too coarse (50 ms) to see a stop overshoot.
namespace BeltLog {
    // Makes room for `seconds` of samples and records from the next belt motion.  False with
    // `why` set if the memory isn't there.
    bool start(float seconds, std::string& why);
    // Frees the buffer and drops any samples
    void stop();
    bool recording();  // started and not yet full
    void record(int arm, double target, double position, double pwm);
    size_t count();
    size_t capacity();
    // Writes the samples to `path` on the SD card: us,arm,target,position,pwm,line
    bool save(const char* path, std::string& why);
}
