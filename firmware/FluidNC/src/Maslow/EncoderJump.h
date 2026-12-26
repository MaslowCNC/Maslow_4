// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#pragma once

#include <cstdint>
#include <cstdlib>

// Spotting encoder reads that can't be right.  I2C has no checksum, so a read that was corrupted
// on the way arrives as a wrong angle with no error.  What gives it away is the distance: a belt
// can only travel so far between two reads, and a corrupted read usually lands much further off.
// Nothing here depends on the rest of the firmware, so it is unit tested (tests/test_unit).
namespace EncoderJump {
    // Faster than any belt moves.  Jobs and jogs stay under 33 mm/s (the belt axes' max_rate), and a
    // retract at full power pulled in 2 m of belt in 35 s (2026-12-07, 36 V board): about 60-70 mm/s.
    // Several times that, so that real motion isn't counted.  If it ever is, raise this.
    constexpr double MAX_BELT_SPEED = 250;  // mm/s
    // Allowed on top of that, for the encoder's noise and the jitter in when each read is timed
    constexpr double MARGIN = 0.25;  // mm

    // Whether an encoder that moved `counts` (of 4096 a turn) in `micros` microseconds moved further
    // than its belt can travel in that time.  mmPerRevolution is the belt length per encoder turn.
    inline bool tooFar(int32_t counts, uint32_t micros, double mmPerRevolution) {
        double moved   = std::abs(double(counts)) * mmPerRevolution / 4096.0;
        double allowed = MARGIN + MAX_BELT_SPEED * (micros / 1e6);
        return moved > allowed;
    }

    // One encoder's good reads, each judged against the one before.  A read that is too far from it
    // is a jump: a wrong angle that came with no error, or a real jolt.  It only counts them.  One
    // wrong read is two jumps, out and back; a turn lost for good is one.
    class Tracker {
    public:
        // A good read: the encoder's running count, and micros() when it was taken.  True if it
        // is a jump.  Either way it becomes what the next read is judged against.
        bool read(int32_t count, uint32_t micros, double mmPerRevolution) {
            bool jumped = false;
            if (_valid) {
                int32_t moved = std::abs(count - _count);
                if (tooFar(moved, micros - _micros, mmPerRevolution)) {
                    _jumps++;
                    if (moved > _largest) {
                        _largest = moved;
                    }
                    jumped = true;
                }
            }
            _valid  = true;
            _count  = count;
            _micros = micros;
            return jumped;
        }
        // The count was set to a new value (the belt was zeroed): the next read starts afresh
        void restart() { _valid = false; }
        // Jumps since boot
        uint32_t jumps() const { return _jumps; }
        // The largest jump since the last call, in counts
        int32_t takeLargest() {
            int32_t largest = _largest;
            _largest        = 0;
            return largest;
        }

    private:
        bool     _valid   = false;
        int32_t  _count   = 0;
        uint32_t _micros  = 0;
        uint32_t _jumps   = 0;
        int32_t  _largest = 0;
    };
}
