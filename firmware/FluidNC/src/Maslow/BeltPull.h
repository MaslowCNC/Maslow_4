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
//    has come in TAKEUP_MM from the farthest out it got (other belts can drag it out first), or stalled at
//    TAKEUP_CAP times its target, the PWM keeps rising even with the current on target;
//  - the belt is settled only after the take-up, with its current on target, once it has stopped moving.
// Anything unexpected fails the pull with a reason instead of carrying on:
//  the belt paid out more than PAYOUT_LIMIT_MM, it did not come back in within TAKEUP_TIMEOUT_MS, the
//  current never showed up, the target could not be reached, the current went over OVER_ADC, or the belt
//  did not settle within SETTLE_TIMEOUT_MS.
//
// No hardware access: the caller passes the time, the averaged motor current (ADC) and the encoder
// position (mm, larger = longer belt), and applies the returned command.
//
// Distances are true belt mm. They were tuned on a Maslow Mini set to encoderTeeth 22 instead of 35, whose
// encoder read 22/35 of the true length, so each is its tuned value x 35/22. WIND_LIMIT_MM is not scaled:
// it is estimated from the motor drive, not read from the encoder.

class BeltPull {
public:
    static constexpr unsigned long TICK_MS = 20;
    // 1.3 mm takes ~24 kg off a tight belt (~19 kg/mm), more than a move leaves on it, so every belt
    // approaches its pull from below and ends at the same tension. On a slack belt 250 ms at 160 PWM
    // can unwind at most ~1.5 mm, which the pull winds back.
    static constexpr int           RELEASE_PWM = 160;
    static constexpr float         RELEASE_MM  = 1.3f;
    static constexpr unsigned long RELEASE_MS  = 250;
    static constexpr float         GAIN        = 0.04f;  // PWM per ADC of error, per tick
    static constexpr float         PWM_RISE    = 2;      // most the PWM rises per tick (100/s)
    static constexpr float         PWM_FALL    = 20;     // most the PWM falls per tick
    // Slack the encoder can't see (wound off the spool inside the arm) is reeled in at this PWM at most,
    // ~4 mm/s, so the belt doesn't slam tight when it runs out
    static constexpr float PWM_MAX         = 160;
    static constexpr float ADC_PER_PWM     = 16;    // stall current per PWM count (docs/arm-behavior.md)
    static constexpr float MOVING_MM_S     = 3.2f;   // faster than this, the PWM is not raised
    static constexpr float STILL_MM_S      = 0.8f;   // slower than this, the belt counts as still
    static constexpr float SPEED_ALPHA     = 0.3f;   // smoothing of the belt speed, per tick
    static constexpr float PAYOUT_LIMIT_MM = 2.4f;   // longer than the reference by this much: fail
    static constexpr float TAKEUP_MM       = 0.16f;  // the pull must reel the belt in this far from the farthest it got
    // ... or stall at this times its target current without moving (it is too tight to move: tight enough)
    static constexpr float TAKEUP_CAP = 2.0f;
    // The take-up and settle timeouts count from the last PROGRESS_MM the belt came in, so a belt with
    // a lot of slack (after Extend) is reeled in as long as it keeps coming, up to PULL_LIMIT_MS
    static constexpr float         PROGRESS_MM       = 0.8f;
    static constexpr unsigned long TAKEUP_TIMEOUT_MS = 3000;
    // A motor turning freely (low current for its PWM) is winding in slack the encoder can't see, which
    // counts as progress too, for at most SPIN_LIMIT_MS of spinning per pull. A stalled motor here draws
    // ~9-12 ADC per PWM (Maslow Mini, 2026-11-20); one winding slack inside an arm drew ~1.5 at 160 PWM.
    static constexpr float         SPIN_MIN_PWM      = 60;
    static constexpr float         SPIN_ADC_PER_PWM  = 3.2f;
    static constexpr unsigned long SPIN_LIMIT_MS     = 15000;
    // Winding hidden slack: Find Anchors' moves drive the trailing belts out at 800 PWM for 750 ms, which can
    // leave 20+ mm wound off a spool. At PWM_MAX that took up to 15 s, so while a belt that hasn't been taken
    // up is spinning freely its PWM may rise faster, to PWM_WIND_MAX. The moment the motor loads up (the
    // slack has run out) the PWM drops back to the start PWM, so the belt isn't yanked tight at speed.
    static constexpr float         PWM_WIND_MAX      = 350;
    static constexpr float         PWM_WIND_RISE     = 5;
    // Winding is limited by an estimate of the belt wound onto the spool (free speed ~46 mm/s at full PWM,
    // nothing below ~75 PWM: docs/arm-behavior.md), not just by time: on 2026-11-20 BR spun for 10 s at up to
    // 350 PWM with ~54 mm loose on its spool. More than this much hidden slack fails the pull.
    static constexpr float         WIND_LIMIT_MM     = 40;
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
    static constexpr unsigned long HOLD_STILL_MS     = 100;  // holdWhenTight: settled this long, then stop and hold

    enum class Phase { Idle, Release, Pull, Hold, Failed };

    // refPos: the belt's length before the measurement started; it may never get PAYOUT_LIMIT_MM longer.
    // holdWhenTight: once settled, stop the motor (the gearbox holds the belt) and wait in Hold for setTarget().
    void start(unsigned long now, float targetAdc, float pos, float refPos, bool holdWhenTight = false);

    // New target current; a belt in Hold starts pulling again from where it stopped. A raised target only
    // counts once the belt has come in takeUpMm more (a stopped gearbox needs ~3 kg more than the load
    // before it moves, so a current on target alone doesn't mean the tension rose), or once its current
    // reaches takeUpCap without it moving (the other belts are holding it that tight).
    void setTarget(unsigned long now, float targetAdc, float pos, float takeUpMm, float takeUpCap);

    // Call every loop; acts once per TICK_MS. Returns the motor command: > 0 out, < 0 in, 0 off.
    int update(unsigned long now, float current, float pos);

    Phase       phase() const { return _phase; }
    bool        failed() const { return _phase == Phase::Failed; }
    const char* failure() const { return _failure; }
    // Taken up, on target and still since this time (0 = not now; kept while in Hold)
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
    float         _farthest      = 0;  // the longest the belt has been since the pull began (it can be dragged out)
    bool          _takenUp      = false;
    float         _takeUpMm      = TAKEUP_MM;
    float         _takeUpCap     = 0;
    bool          _holdWhenTight = false;
    float         _progressPos   = 0;  // reference for PROGRESS_MM steps in; follows the belt out
    unsigned long _progressTime = 0;
    unsigned long _spinMs        = 0;  // time spent turning freely in this pull
    bool          _winding       = false;  // spinning freely before the take-up: winding in hidden slack
    float         _woundMm       = 0;      // estimate of the hidden slack wound in by this pull
    float         _lastPos      = 0;
    float         _speed        = 0;
    unsigned long _phaseStart   = 0;
    unsigned long _lastTick     = 0;
    unsigned long _stableSince  = 0;
    unsigned long _deadSince    = 0;
    unsigned long _weakSince    = 0;
    int           _overTicks    = 0;
};

// The belts of one measurement pulled together without dragging the sled. Pulling every belt to its
// force-balanced target at once only stays balanced if every belt is already tight: on the Maslow Mini
// (2026-11-20) the bottom belts got tight first and dragged the sled ~2 mm while the top belts were still
// winding in slack from the start of Find Anchors. So:
//  1. take-up: each belt is reeled in to a low current (STAGE1_FRACTION of its target) and then stopped;
//     the stopped gearbox holds it, so it can't drag the sled while the others finish;
//  2. ramp: once every belt is tight and holding, all of them are pulled to their targets together.
// Done when every pulled belt has been on its target and still for STILL_MS.
class BeltPullGroup {
public:
    static constexpr int           N                = 4;
    static constexpr float         STAGE1_FRACTION  = 0.4f;
    static constexpr float         STAGE1_MIN_ADC   = 300;
    static constexpr unsigned long STILL_MS         = 300;
    static constexpr float         STAGE2_TAKEUP_MM = 0.08f;  // each belt must come in this much as the targets rise
    static constexpr float         STAGE2_CAP       = 1.4f;   // ... or reach this times its target current without moving

    // target[i] <= 0: belt i is not pulled (the caller holds it); refPos as for BeltPull::start
    void start(unsigned long now, const float target[N], const float pos[N], const float refPos[N]);

    // Fills command[i] for the pulled belts (> 0 out, < 0 in, 0 off). True once the measurement can be read.
    bool update(unsigned long now, const float current[N], const float pos[N], int command[N]);

    bool            failed() const { return _failed >= 0; }
    int             failedBelt() const { return _failed; }
    const char*     failure() const { return _failed >= 0 ? _belt[_failed].failure() : ""; }
    int             stage() const { return _stage; }
    bool            pulled(int i) const { return _pull[i]; }
    const BeltPull& belt(int i) const { return _belt[i]; }

private:
    BeltPull _belt[N];
    bool     _pull[N]  = {};
    float    _final[N] = {};
    int      _stage    = 0;  // 1 take-up, 2 ramp
    int      _failed   = -1;
};
