// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#pragma once

#include "../State.h"

#include <cstdint>

namespace Spindles {
    // After a spindle fault SpindleBoard requests a feed hold, then waits for the machine to come
    // to rest before it ends the job and re-homes the Z.  What to do on this pass:
    enum class FaultStop : uint8_t {
        Wait,          // still moving, or the feed hold has not been acted on yet
        StopFromHold,  // the hold is complete: ask the hold itself to end the job (rtStopFromHold)
        Stop,          // Idle: run $STOP directly (rtMaslowStop)
    };

    // feedHoldPending is protocol_feedhold_pending().  Until the hold has been acted on, state is
    // the state before it, and an Idle machine goes into Hold right after.  Deciding on that Idle
    // ran $STOP first, and the hold that followed then kept the machine in Hold:0 with nothing to
    // end it (2026-12-11, a fault reported while the machine sat Idle).
    inline FaultStop faultStopStep(State state, bool holdComplete, bool feedHoldPending) {
        if (feedHoldPending) {
            return FaultStop::Wait;
        }
        if (state == State::Hold && holdComplete) {
            return FaultStop::StopFromHold;
        }
        if (state == State::Idle) {
            return FaultStop::Stop;
        }
        return FaultStop::Wait;
    }
}
