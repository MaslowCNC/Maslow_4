// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#pragma once

// One belt reeled in at a set motor current while the sled moves (the spiral Find Anchors, Maslow_Spiral).
//
// BeltPull is for a sled that is standing still: it raises the PWM only while the belt isn't moving, so it never
// slams a belt tight. Here the belt has to keep coming in at the speed the path needs, so the PWM is a feed-forward: what
// holds the target current against a stalled motor, plus what turning at the path's speed takes. A motor at a set PWM
// steadies itself, because it pulls ~2.3 kg harder for each mm/s that the sled slows it down. So the feed-forward follows
// the belt's own speed only part of the way (following it all the way would undo that), and the measured current only trims
// it, slowly: it is an average over 50 ms or more.
//
// A stopped belt must not be driven harder on the strength of the speed the path expects: a stalled gearbox holds whatever
// tension it was pulled to (docs/arm-behavior.md). So the PWM never goes past what takes the current HEADROOM_ADC over its
// target at the speed the motor really turns, and beyond that it comes down as the current goes up.
//
// Until 2026-12-22 the PWM was cut to its stall value whenever the current went over 1.25 times its target, with a faster
// integrator to make up the rest. On 36vmaslow.local each cut stopped the belt and with it the sled, slack built up, the belt
// raced to take it in, its current surged and was cut again, once every 1.1 s: the sled jerked all the way round.
//
// Current only means tension while a belt is reeling in: paying out, the gearbox back-drives at 8-21 kg
// (docs/arm-behavior.md). So a pulling belt that gets longer is a fault, and it fails the pull.
//
// No hardware access: the caller passes the time, the target and measured motor current (ADC), the expected
// reel-in speed and the encoder position (mm, larger = longer belt), and applies the returned command.
class MovingPull {
public:
    static constexpr unsigned long TICK_MS = 20;
    // Current per PWM count over what the motor's speed takes: 10-11 on two Minis (runs of 2026-11-24 and 2026-12-22), 16-17
    // on the full-size bench machine (docs/arm-behavior.md). A stalled motor shows it, so each belt learns its own whenever it
    // stands, from this to begin with, and keeps it for its next pulls.
    static constexpr float ADC_PER_PWM     = 12;
    static constexpr float ADC_PER_PWM_MIN = 9;
    static constexpr float ADC_PER_PWM_MAX = 17;
    static constexpr int   STALLED_TICKS   = 5;     // standing this long, the averaged current has none left from turning
    static constexpr float LEARN_PWM       = 40;    // and with at least this much PWM
    static constexpr float LEARN           = 0.2f;  // of the difference, per tick
    // The motor's speed constant, per turn of the encoder roller: full PWM runs a free belt at ~46 mm/s on a
    // 22-tooth roller (44 mm per turn) and ~73 mm/s on the Mini's 35 teeth (70 mm). PWM per mm/s = this / mm per turn.
    static constexpr float PWM_PER_REV_S = 970;
    // Current that only turns the gearbox: a belt reeling in with no load draws about this much more per turn per
    // second than the force table's zero (free retractions of a Mini, 2026-11-20: 8-19 ADC per mm/s, arm to arm).
    // The table was measured at a standstill, so the target current is raised by it at speed.
    static constexpr float RUN_ADC_PER_REV_S = 910;
    static constexpr float OWN_SPEED         = 0.3f;  // the feed-forward's speed: this far from the path's to the belt's own
    static constexpr float DRIVE_RISE_MM_S   = 2.0f;  // which rises at most this much per tick (100 mm/s per second)
    static constexpr float DRIVE_FALL_MM_S   = 1.5f;  // and falls at most this much
    static constexpr float HEADROOM_ADC      = 250;   // the PWM may take the current this far over its target (~4 kg)
    // Further over it, what the PWM has for the speed goes too, all of it FOLD_ADC further on, and comes back by PWM_RISE a tick:
    // when the sled stops dead, the motor winds the belt up by 10 kg in a tenth of a second. (Not sooner: a belt that takes a
    // little slack in draws a burst of current, and cutting the PWM for that is what made the sled jerk.)
    static constexpr float FOLD_FROM_ADC = 400;
    static constexpr float FOLD_ADC      = 300;
    static constexpr float PWM_RISE      = 60;
    static constexpr float GAIN          = 0.002f;  // integral trim, PWM per ADC of error, per tick
    static constexpr float TRIM_MAX      = 80;
    static constexpr float PWM_MAX       = 700;
    static constexpr float ON_TARGET     = 0.25f;  // within this fraction of the target current: on target
    // A belt that should be coming in but stands still: its current is at the target only because a stalled motor's
    // current follows its PWM, and a stopped gearbox needs 3-6 kg more than the load to start (docs/arm-behavior.md).
    // After NUDGE_AFTER_TICKS of that, the current allowed goes up tick by tick until the belt turns.
    static constexpr int   NUDGE_AFTER_TICKS = 10;
    static constexpr float NUDGE_ADC         = 20;
    static constexpr float NUDGE_MAX_ADC     = 500;
    static constexpr float NUDGE_FALL_ADC    = 80;    // per tick, once the belt turns
    static constexpr float NUDGE_SPEED_MM_S  = 1.0f;  // the path must expect at least this much
    // The sled has moved on this far without the belt: it hangs slack, so it isn't too tight whatever its current says. It is
    // driven faster to take the slack in, and if it stands, or crawls, it is nudged at once and by more: a Mini's motor needs
    // ~1000 ADC to start even with no load, more than most pulls ask for (36vmaslow.local, 2026-12-22: BR stood or crawled for
    // 16 s at 1150 ADC, all that it could get then, while the sled went on)
    static constexpr float BEHIND_MM        = 1.5f;
    static constexpr float NUDGE_BEHIND_ADC = 60;
    static constexpr float CATCH_UP_PER_S   = 1.5f;  // mm/s faster per mm of slack over BEHIND_MM
    static constexpr float CATCH_UP_MM_S    = 4.0f;  // at most
    static constexpr float CRAWL            = 0.7f;  // a slack belt slower than this part of the speed it should have
    // No nudge takes the current allowed past this (~20 kg, where a gearbox at rest starts to slide). It has to stay well over
    // the spiral's largest pull (SpiralSweep::MAX_KG_FRAC_WAIT), or a pull at that limit can't be started from rest at all (a
    // Mini, 2026-11-24: the turn back came where one pull needs 13 kg even before any extra, and the sled stood there)
    static constexpr float         NUDGE_CEIL_ADC   = 2000;
    static constexpr unsigned long STANDING_FAIL_MS = 8000;  // standing this long although nudged: fail
    static constexpr float         TURNING_MM_S     = 1.0f;  // coming in faster than this, the motor is turning
    static constexpr float         SPEED_ALPHA      = 0.3f;  // smoothing of the measured speed, per tick
    // Reeling in, the belt may not get this much longer than the shortest it has been since the pull began, plus what a drop in
    // the pull of PAYOUT_LIMIT_KG (from the spiral's strongest to none) takes off its stretch: 1 mm on a Mini, 7 mm at 3 m
    static constexpr float PAYOUT_LIMIT_MM = 5.0f;
    static constexpr float PAYOUT_LIMIT_KG = 17.0f;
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
    // sled has moved on without it (SpiralSweep::behind()).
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
    float       adcPerPwm() const { return _adcPerPwm; }
    int         command() const { return _command; }

private:
    int fail(const char* why);

    static constexpr int PAST_TICKS = 3;  // the current is an average over about this many ticks

    bool          _running          = false;
    bool          _primed           = false;  // the current read on the first tick still shows the motor's earlier state
    const char*   _failure          = nullptr;
    float         _pwm              = 0;
    float         _past[PAST_TICKS] = {};  // the PWMs before it, latest first
    float         _turnPwm          = 0;   // what the motor's speed takes, going by its PWM and current
    float         _drive            = 0;   // the speed the feed-forward is for, mm/s
    float         _trim             = 0;
    float         _nudge            = 0;  // ADC
    int           _standTicks       = 0;
    int           _stillTicks       = 0;
    unsigned long _standingSince    = 0;
    int           _command          = 0;
    float         _shortest         = 0;
    float         _target           = 0;  // the target current in use (slewed), without the running current
    float         _targetUsed       = 0;
    float         _adcPerPwm        = ADC_PER_PWM;
    float         _pwmPerMmS        = PWM_PER_REV_S / 43.975f;
    float         _runAdcPerMmS     = RUN_ADC_PER_REV_S / 43.975f;
    float         _lastPos          = 0;
    float         _speed            = 0;  // measured reel-in speed, mm/s (> 0 coming in)
    bool          _onTarget         = false;
    int           _overTicks        = 0;
    unsigned long _lastTick         = 0;
    unsigned long _deadSince        = 0;
};
