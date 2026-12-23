// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#pragma once

// One belt reeled in at a set motor current while the sled moves (the spiral Find Anchors, Maslow_Spiral).
//
// BeltPull is for a sled that is standing still: it raises the PWM only while the belt isn't moving, so it never
// slams a belt tight. Here the belt has to keep coming in at the speed the path needs, so the PWM is a
// feed-forward (the PWM that holds the target current against a stalled motor, plus what turning at the expected
// speed takes) with an integral trim on the measured current.
//
// Current only means tension while a belt is reeling in: paying out, the gearbox back-drives at 8-21 kg
// (docs/arm-behavior.md). So a pulling belt that gets longer is a fault, and it fails the pull.
//
// No hardware access: the caller passes the time, the target and measured motor current (ADC), the expected
// reel-in speed and the encoder position (mm, larger = longer belt), and applies the returned command.
class MovingPull {
public:
    static constexpr unsigned long TICK_MS      = 20;
    static constexpr float         ADC_PER_PWM  = 16;     // stall current per PWM count (docs/arm-behavior.md)
    // The motor's speed constant, per turn of the encoder roller: full PWM runs a free belt at ~46 mm/s on a
    // 22-tooth roller (44 mm per turn) and ~73 mm/s on the Mini's 35 teeth (70 mm). PWM per mm/s = this / mm per turn.
    static constexpr float PWM_PER_REV_S = 970;
    // Current that only turns the gearbox: a belt reeling in with no load draws about this much more per turn per
    // second than the force table's zero (free retractions of a Mini, 2026-11-20: 8-19 ADC per mm/s, arm to arm).
    // The table was measured at a standstill, so the target current is raised by it at speed.
    static constexpr float         RUN_ADC_PER_REV_S = 910;
    // Integral trim, PWM per ADC of error, per tick. At twice this the current swung +-300 ADC about once a second
    // on a Mini (a stiff belt against the integrator). A proportional term was tried and dropped: near a stall one
    // PWM count is a quarter of a kg, and it over-tightened a slow belt in the tests.
    static constexpr float         GAIN         = 0.02f;
    static constexpr float         TRIM_RISE    = 4;      // the trim rises at most this much per tick (200 PWM/s)
    static constexpr float         TRIM_FALL    = 20;     // and falls at most this much
    static constexpr float         TRIM_MAX     = 250;
    static constexpr float         PWM_MAX      = 700;
    static constexpr float         ON_TARGET    = 0.25f;  // within this fraction of the target current: on target
    // More current than this times the target: the belt is tighter than wanted (the sled may have stopped), so the
    // speed feed-forward is dropped and the trim may not stay positive. A stalled gearbox holds whatever tension it
    // was pulled to (docs/arm-behavior.md), so overshoot doesn't go away by itself.
    static constexpr float OVER_TARGET = 1.25f;
    // and at least this much over (~4 kg): a quarter of a small target is less than the current swings by itself
    static constexpr float OVER_MIN_ADC = 250;
    // A latched belt that isn't turning tries again after this long, doubling up to 8 times this until the belt has
    // come in RETRY_RESET_MM since it latched
    static constexpr unsigned long RETRY_MS       = 1000;
    // A belt that should be coming in but stands still: its current is at the target only because a stalled motor's
    // current follows its PWM, and a stopped gearbox needs 3-6 kg more than the load to start (docs/arm-behavior.md).
    // After NUDGE_AFTER_TICKS of that, the PWM is raised a count per tick, by NUDGE_MAX at most (~5 kg), until the
    // belt turns; then the current means something again and the nudge is taken away.
    static constexpr int           NUDGE_AFTER_TICKS = 15;
    static constexpr float         NUDGE_MAX         = 25;
    static constexpr float         NUDGE_SPEED_MM_S  = 1.0f;  // the path must expect at least this much
    // The sled has moved on this far without the belt: it hangs slack, so it isn't too tight whatever its current says. The
    // latch lets go at once, and standing, the belt is nudged without the wait and by this much per tick: a Mini's motor needs
    // ~1000 ADC to start even with no load, more than most pulls ask for (36vmaslow.local, 2026-12-22: BR latched, stood for
    // 4.5 s and was 19 mm slack; in simulation such stands also stopped 1 run in 15, with the sled not following)
    static constexpr float BEHIND_MM    = 1.0f;
    static constexpr float NUDGE_BEHIND = 4.0f;
    // While nudged, the current wanted goes up with the PWM, but not past this (~20 kg). It has to stay well over the
    // spiral's largest pull (SpiralSweep::MAX_KG_FRAC_WAIT), or a pull at that limit can't be started from rest at all (a
    // Mini, 2026-11-24, with 1200 here and 14.4 kg there: the turn back came where one pull needs 13 kg even before any
    // extra, and the sled stood there)
    static constexpr float         NUDGE_CEIL_ADC   = 2000;
    static constexpr unsigned long STANDING_FAIL_MS = 8000;  // standing this long although nudged: fail
    static constexpr float         RETRY_RESET_MM = 1.0f;
    // At or over its target current, the speed feed-forward follows how fast the belt is really coming in (plus this
    // much), never more than the path expects. A stalled motor's current shows its PWM, not the belt tension, so a
    // belt that has stopped (the sled stopped, or the gearbox stuck) must not be driven harder on the strength of the
    // expected speed: that ratchets the tension up to the motor's limit.
    static constexpr float FOLLOW_MARGIN_MM_S = 0.5f;
    // The feed-forward comes down to the measured speed by this much per tick (50 mm/s per second): a belt that has
    // really stopped is still let off within half a second, and one reading over the target changes almost nothing
    static constexpr float FOLLOW_FALL_MM_S   = 1.0f;
    static constexpr float FOLLOW_RISE_MM_S   = 2.0f;  // and rises by this much per tick (100 mm/s per second)
    static constexpr float LATCH_FALL_MM_S    = 5.0f;  // per tick while the belt is much too tight
    static constexpr float TURNING_MM_S       = 1.0f;  // coming in faster than this, the motor is turning
    static constexpr float SPEED_ALPHA        = 0.3f;  // smoothing of the measured speed, per tick
    // Reeling in, the belt may not get this much longer than the shortest it has been since the pull began
    static constexpr float PAYOUT_LIMIT_MM = 5.0f;
    // The target current moves at most this much per tick (~0.24 kg): a sudden drop in pull of ~5 kg lets a gearbox
    // slide back (docs/arm-behavior.md), and the plan steps when the other pulling belt changes
    static constexpr float         TARGET_SLEW_ADC = 15;
    static constexpr float         OVER_ADC        = 3500;
    static constexpr int           OVER_TICKS      = 3;
    static constexpr float         DEAD_PWM        = 100;  // this much PWM with almost no current: the sense is dead
    static constexpr float         DEAD_ADC        = 40;
    static constexpr unsigned long DEAD_MS         = 300;

    // Motor current for a belt tension, approached from below: the force-current table in docs/arm-behavior.md
    // (bench, reeling in to a stop against a load). Shared with the balanced measurement.
    static float adcForKg(float kg);

    // mmPerRev: belt per turn of the encoder roller (belt tooth spacing x roller teeth)
    void setBeltPerRev(float mmPerRev);
    void start(unsigned long now, float pos);

    // targetAdc: the current to pull at; speedMmS: how fast the belt is expected to come in (>= 0); behindMm: how far the
    // sled has lately moved on without it (SpiralSweep::slip()).
    // Returns the motor command: < 0 in, > 0 out (never, today), 0 off. Acts once per TICK_MS.
    int update(unsigned long now, float targetAdc, float speedMmS, float current, float pos, float behindMm = 0);

    bool        running() const { return _running; }
    bool        failed() const { return _failure != nullptr; }
    const char* failure() const { return _failure ? _failure : ""; }
    bool        onTarget() const { return _onTarget; }
    float       pwm() const { return _pwm; }
    float       targetAdc() const { return _targetUsed; }  // the target in use: slewed, plus the running current
    float       speed() const { return _speed; }           // measured reel-in speed, mm/s
    float       trim() const { return _trim; }
    int         command() const { return _command; }

private:
    int fail(const char* why);

    bool          _running     = false;
    bool          _primed      = false;  // the current read on the first tick still shows the motor's earlier state
    bool          _overLatched = false;  // went over OVER_TARGET; cleared once below the target again
    unsigned long _latchedAt = 0, _latchHold = RETRY_MS / 2;
    float         _latchPos     = 0;
    float         _nudge        = 0;
    int           _stallTicks   = 0;
    unsigned long _standingSince = 0;
    const char*   _failure     = nullptr;
    float         _pwm         = 0;
    float         _trim        = 0;
    int           _command     = 0;
    float         _shortest    = 0;
    float         _target       = 0;  // the target current in use (slewed), without the running current
    float         _targetUsed   = 0;
    float         _pwmPerMmS    = PWM_PER_REV_S / 43.975f;
    float         _runAdcPerMmS = RUN_ADC_PER_REV_S / 43.975f;
    float         _lastPos     = 0;
    float         _speed       = 0;  // measured reel-in speed, mm/s (> 0 coming in)
    float         _follow        = 0;  // the speed the feed-forward is for, mm/s
    bool          _onTarget    = false;
    int           _overTicks   = 0;
    unsigned long _lastTick    = 0;
    unsigned long _deadSince   = 0;
};
