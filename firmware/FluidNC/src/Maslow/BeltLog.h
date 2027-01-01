// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#pragma once

#include <cstddef>
#include <string>

// Debug capture of the belt position loop for tuning ($BLOG): samples taken at each belt's
// encoder reads while the belts are under position control, kept in PSRAM, then written to the SD
// card as CSV.  The status report is too coarse (50 ms) to see a stop overshoot.
namespace BeltLog {
    // One sample is kept for every this many reads of a belt unless $BLOG says otherwise.  The
    // belts are read every 2 or 3 ms, so that is a sample of each every 8 to 12 ms: about what the
    // capture gave when the belts were read less often and what the scoring scripts were written
    // around, for a quarter of the memory of keeping every read.
    constexpr int DEFAULT_EVERY = 4;

    // Makes room for `seconds` of samples, one for every `every` reads of a belt, and records from
    // the next belt motion.  False with `why` set if the memory isn't there.
    bool start(float seconds, int every, std::string& why);
    // Frees the buffer and drops any samples
    void stop();
    bool recording();  // started and not yet full
    // Call at every read of a belt: keeps the ones start() asked for
    void record(int arm, double target, double position, double pwm);
    size_t count();
    size_t capacity();
    int    every();  // as given to start()
    // Writes the samples to `path` on the SD card: us,arm,target,position,pwm,line
    bool save(const char* path, std::string& why);
}
