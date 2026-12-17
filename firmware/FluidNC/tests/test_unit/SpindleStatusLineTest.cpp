// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#include <gtest/gtest.h>

#include "../src/Spindles/StatusLine.h"

using Spindles::statusLineFault;

namespace {
    // The code statusLineFault() reads, or -1 if it rejects the line (fault left alone).
    int code(const char* line) {
        uint8_t fault = 77;
        if (!statusLineFault(line, fault)) {
            EXPECT_EQ(fault, 77) << line;
            return -1;
        }
        return fault;
    }
}

TEST(SpindleStatusLine, ReadsWellFormedLines) {
    EXPECT_EQ(code("T:FAULT,P:-945.0,R:0,F:2,L:0"), 2);  // G474 and ESP32 spindle firmware
    EXPECT_EQ(code("T:RUN,P:-945.0,R:20000,F:0,L:3"), 0);
    EXPECT_EQ(code("T:FAULT,P:-945.0,R:0,F:3,L:0,Z:2"), 3);  // ESP32 firmware with the tool state
    EXPECT_EQ(code("T:RUN,P:12.5,R:12000,F:0,L:1,Z:0"), 0);
    EXPECT_EQ(code("T:IDLE,P:0.0,R:0,F:0"), 0);  // older firmware, no L field
    EXPECT_EQ(code("T:FAULT,P:nan,R:0,F:1,L:0"), 1);  // a NaN phase must not hide a fault
}

// What is left of a status line when the link drops bytes mid-line, run into a later line.  The
// old strstr("F:") + strtol read these as fault 0 or 1.
TEST(SpindleStatusLine, RejectsClippedLines) {
    EXPECT_EQ(code("T:FAULT,P:-945.0,R:0,F:"), -1);
    EXPECT_EQ(code("T:FAULT,P:-945.0,R:0,F:0.62,14.76,1,2,20000,19948,-6."), -1);  // trip CSV tail
    EXPECT_EQ(code("T:FAULT,P:-945.0,R:0,F:1,2,20000,19948,-6.71"), -1);
    EXPECT_EQ(code("T:FAULT,P:-94-0.08,1.08,-1.00,-0.17,1.19,10"), -1);
    EXPECT_EQ(code("T:RUN,P:0.0,R:20000,F:0,L:0TRIPCSV,-12,40,39"), -1);
    EXPECT_EQ(code("T:FAULT,P:-945.0,R:0,F:2x,L:0"), -1);
    EXPECT_EQ(code("T:FAULT,P:-945.0,R:0,F:2,L:0,L:0"), -1);
    EXPECT_EQ(code("T:FAULT,P:-945.0,R:0,F:2,L:0,Z:"), -1);
    EXPECT_EQ(code("T:FAULT,P:-945.0,R:0,F:2,L:0,Z:1x"), -1);
    EXPECT_EQ(code("T:FAULT,P:-945.0,R:0,F:2,L:0,Z:1,Z:1"), -1);
    EXPECT_EQ(code("T:FAULT,P:-945.0,R:0,F:2,Z:1"), -1);  // Z only after L
    EXPECT_EQ(code("T:RUN,P:0.0,R:20000,F:0,L:0,Z:0TRIPCSV,-12,40,39"), -1);
    EXPECT_EQ(code("T:FAULT,P:-945.0,F:2,L:0"), -1);  // a field missing
    EXPECT_EQ(code("T:FAULT,P:,R:0,F:2,L:0"), -1);   // an empty field
    EXPECT_EQ(code("T:FAULT,P:-945.0,R:0,F:300,L:0"), -1);
}

TEST(SpindleStatusLine, IgnoresOtherLines) {
    EXPECT_EQ(code("MSG:BKF: break filter 9 (9 = fDTS/8 x 8 = 0.38 us)"), -1);  // had "F:" in it
    EXPECT_EQ(code("ZHOMED"), -1);
    EXPECT_EQ(code("WARN:a rotor fell 90 deg off its reference angle in closed loop (slip)"), -1);
    EXPECT_EQ(code("I:G474"), -1);
    EXPECT_EQ(code(""), -1);
}
