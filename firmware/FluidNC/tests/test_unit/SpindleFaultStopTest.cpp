// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#include <gtest/gtest.h>

#include "../src/Spindles/FaultStop.h"

using Spindles::FaultStop;
using Spindles::faultStopStep;

// A fault while a job cuts: the belts decelerate in the hold, and the job ends once it is complete.
TEST(SpindleFaultStop, JobIsStoppedOnceTheHoldIsComplete) {
    EXPECT_EQ(faultStopStep(State::Cycle, false, true), FaultStop::Wait);  // hold requested, not yet acted on
    EXPECT_EQ(faultStopStep(State::Hold, false, false), FaultStop::Wait);  // decelerating (Hold:1)
    EXPECT_EQ(faultStopStep(State::Hold, true, false), FaultStop::StopFromHold);
}

// 2026-12-11: fault 2 reported while the machine sat Idle.  On the pass that requested the feed
// hold the machine still read Idle; $STOP ran, the hold then put it in Hold:0, and it stayed there
// until the operator pressed Stop.  It must wait for the hold and end it from inside.
TEST(SpindleFaultStop, IdleMachineIsStoppedFromItsHoldNotBeforeIt) {
    EXPECT_EQ(faultStopStep(State::Idle, false, true), FaultStop::Wait);
    // protocol_do_feedhold() puts an Idle machine straight into a complete hold.
    EXPECT_EQ(faultStopStep(State::Hold, true, false), FaultStop::StopFromHold);
}

// Idle with no hold pending: a feed hold during a jog cancels the jog and goes back to Idle
// instead of Hold, so Idle is still the signal to run $STOP directly.
TEST(SpindleFaultStop, IdleAfterTheHoldWasActedOnStopsDirectly) {
    EXPECT_EQ(faultStopStep(State::Jog, false, false), FaultStop::Wait);  // the cancelled jog decelerates
    EXPECT_EQ(faultStopStep(State::Idle, false, false), FaultStop::Stop);
}

TEST(SpindleFaultStop, WaitsWhileAnotherHoldIsPending) {
    EXPECT_EQ(faultStopStep(State::Hold, true, true), FaultStop::Wait);
}

TEST(SpindleFaultStop, WaitsInStatesThatAreNotAtRest) {
    for (State st : { State::Cycle, State::Homing, State::Jog, State::SafetyDoor, State::Sleep }) {
        EXPECT_EQ(faultStopStep(st, false, false), FaultStop::Wait) << static_cast<int>(st);
    }
}
