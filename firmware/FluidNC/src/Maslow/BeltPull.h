// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#pragma once

// One belt pulled to a set motor current, for measuring belt lengths (Maslow_Measure_Tension).
//
// It is a closed loop on the measured current, like the $TCT bench test that mapped current to belt
// force (docs/arm-behavior.md). A fixed PWM is not enough: the PWM that holds a tight belt is below
// the PWM that turns a free motor, so a slack belt would never be reeled in, and a belt whose encoder
// has stopped can still be slack (the motor may be winding up belt inside the arm). So:
//  - release: pay the belt out RELEASE_MM (at most RELEASE_MS), so it approaches its pull from below;
//  - pull: integral control of the inward PWM on the current. The PWM rises only while the belt is
//    not moving, so a moving belt is not reeled in ever faster and slammed tight;
//  - take-up: a stalled motor draws the current its PWM sets whatever the belt is doing, so a current on
//    target proves nothing until the motor has reeled the belt in and stopped against it. Until the belt
//    has come in TAKEUP_MM since the release, the PWM keeps rising even with the current on target;
//  - the belt is settled only after the take-up, with its current on target, once it has stopped moving.
// Anything unexpected fails the pull with a reason instead of carrying on:
//  the belt paid out more than PAYOUT_LIMIT_MM, it did not come back in within TAKEUP_TIMEOUT_MS, the
//  current never showed up, the target could not be reached, the current went over OVER_ADC, or the belt
//  did not settle within SETTLE_TIMEOUT_MS.
//
// No hardware access: the caller passes the time, the averaged motor current (ADC) and the encoder
// position (mm, larger = longer belt), and applies the returned command.

class BeltPull {
public:
    static constexpr unsigned long TICK_MS = 20;
    // 0.8 mm takes ~24 kg off a tight belt (~30 kg/mm), more than a move leaves on it, so every belt
    // approaches its pull from below and ends at the same tension. On a slack belt 250 ms at 160 PWM
    // can unwind at most ~1 mm, which the pull winds back.
    static constexpr int           RELEASE_PWM = 160;
    static constexpr float         RELEASE_MM  = 0.8f;
    static constexpr unsigned long RELEASE_MS  = 250;
    static constexpr float         GAIN        = 0.04f;  // PWM per ADC of error, per tick
    static constexpr float         PWM_RISE    = 2;      // most the PWM rises per tick (100/s)
    static constexpr float         PWM_FALL    = 20;     // most the PWM falls per tick
    // Slack the encoder can't see (wound off the spool inside the arm) is reeled in at this PWM at most,
    // ~4 mm/s, so the belt doesn't slam tight when it runs out
    static constexpr float PWM_MAX         = 160;
    static constexpr float ADC_PER_PWM     = 16;    // stall current per PWM count (docs/arm-behavior.md)
    static constexpr float MOVING_MM_S     = 2.0f;  // faster than this, the PWM is not raised
    static constexpr float STILL_MM_S      = 0.5f;  // slower than this, the belt counts as still
    static constexpr float SPEED_ALPHA     = 0.3f;  // smoothing of the belt speed, per tick
    static constexpr float PAYOUT_LIMIT_MM = 1.5f;  // longer than the reference by this much: fail
    static constexpr float TAKEUP_MM       = 0.1f;  // the pull must reel the belt in this far
    // The take-up and settle timeouts count from the last PROGRESS_MM the belt came in, so a belt with
    // a lot of slack (after Extend) is reeled in as long as it keeps coming, up to PULL_LIMIT_MS
    static constexpr float         PROGRESS_MM       = 0.5f;
    static constexpr unsigned long TAKEUP_TIMEOUT_MS = 3000;
    static constexpr unsigned long PULL_LIMIT_MS     = 60000;
    // A free-spinning motor at 100 PWM still draws a few hundred ADC, so this much PWM with almost no
    // current for 300 ms means the current sense is dead (the pull would otherwise ramp to PWM_MAX)
    static constexpr float         DEAD_PWM          = 100;
    static constexpr float         DEAD_ADC          = 40;
    static constexpr unsigned long DEAD_MS           = 300;
    static constexpr unsigned long WEAK_MS           = 2000;  // at PWM_MAX, under 70 % of target and not coming in
    static constexpr float         OVER_ADC          = 3500;
    static constexpr int           OVER_TICKS        = 3;
    static constexpr unsigned long SETTLE_TIMEOUT_MS = 8000;

    enum class Phase { Idle, Release, Pull, Failed };

    // refPos: the belt's length before the measurement started; it may never get PAYOUT_LIMIT_MM longer
    void start(unsigned long now, float targetAdc, float pos, float refPos);

    // Call every loop; acts once per TICK_MS. Returns the motor command: > 0 out, < 0 in, 0 off.
    int update(unsigned long now, float current, float pos);

    Phase       phase() const { return _phase; }
    bool        failed() const { return _phase == Phase::Failed; }
    const char* failure() const { return _failure; }
    // Taken up, on target and still since this time (0 = not now)
    unsigned long stableSince() const { return _stableSince; }
    float         target() const { return _target; }
    float         pwm() const { return _pwm; }
    int           command() const { return _command; }

private:
    int  fail(const char* why);
    bool onTarget(float current) const;

    Phase         _phase        = Phase::Idle;
    const char*   _failure      = "";
    float         _target       = 0;
    float         _pwm          = 0;
    int           _command      = 0;
    float         _refPos       = 0;
    float         _releaseFrom  = 0;
    float         _pullFrom     = 0;  // where the belt was when the pull began
    bool          _takenUp      = false;
    float         _progressPos  = 0;  // shortest length so far, in PROGRESS_MM steps
    unsigned long _progressTime = 0;
    float         _lastPos      = 0;
    float         _speed        = 0;
    unsigned long _phaseStart   = 0;
    unsigned long _lastTick     = 0;
    unsigned long _stableSince  = 0;
    unsigned long _deadSince    = 0;
    unsigned long _weakSince    = 0;
    int           _overTicks    = 0;
};
