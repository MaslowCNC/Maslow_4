// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#pragma once

#include <Arduino.h>
#include <string>

// $TPR: the pair tension ramp, for measuring belt + arm compliance with the belts on the sled.
// With the sled at a position and the belts tensioned (Ready To Cut, Idle), it pulls the named
// diagonal's two belts (the ramp pair) in together at a series of motor-current levels (raw ADC,
// the MC units, closed loop on the measured current, as $TCT does).  With the sled held, belt
// position against current is the belt's give.  The gearbox sticks: a belt that has stopped doesn't
// move again until the current rises a long way, so each reading starts fresh.  Both ramp belts are
// paid out `back` mm (or until their encoders stop) and rested, then pulled in to the level, and the
// reading is where they stop: every reading ends in a slip while reeling in (current only tracks
// force that way).  The levels are swept `passes` times, low to high.
//
// The other diagonal's two belts (the cross pair) do one of three things (`cross=`):
//   slack  paid out until their encoders stop, so they carry no load (the default)
//   hold   pulled in at a constant `cross_adc` the whole time, so their encoders follow the sled
//   probe  slack, but after each reading's hold, with the ramp pair still holding its level, they are
//          reeled in to `cross_adc` (default the Find Anchors current), their positions logged, and
//          paid out again before the ramp pair lets go.  Measures the sled's position at every
//          reading without leaving tension in the cross belts that a stuck gearbox could hide.
// A slack belt is paid out until its encoder hasn't moved for half a second: the motor can only
// push a few mm of slack out past the encoder, after which belt piles up inside the arm.  If its
// encoder later shows it going out again (the belt unwinding, or the sled pulling it), the pay-out
// restarts until it stops again.
//
// Runs in the Homing state, called from Maslow_::update() instead of Calibration::home().  It halts
// (motors off, "TPR halt" logged) when a belt moves more than the move limit, a slack belt goes
// further than `slack` mm out, a current goes over the cap, a current sense reads nothing at real
// PWM, a level can't be reached at full PWM, a pay-out doesn't finish, the time cap is hit, or the
// machine leaves Homing ($STOP, 0x18).  It needs the belts tensioned and on their targets to start,
// and leaves them off their targets: run Apply Tension before cutting or before running it again.
class PairTensionTest {
public:
    enum class Cross { Slack, Hold, Probe };

    struct Params {
        int   ramp[2]  = { -1, -1 };  // the diagonal pulled in; the other two are the cross pair
        Cross cross    = Cross::Slack;
        float crossAdc = 0;   // cross pair current for hold/probe; 0 = 700 for hold, the Find Anchors current for probe
        float slackMm  = 15;  // halt if a slack belt goes further than this out in one pay-out
        float backMm   = 3;   // how far the ramp pair is paid out before each reading (less if its encoders stop)
        int   passes   = 3;
        float from     = 1000;  // first current level, raw ADC
        float to       = 2200;  // highest current level, raw ADC
        float step     = 400;   // step between levels, raw ADC
        float holdS    = 3;     // seconds each level is held and averaged
        float settleS  = 2;     // least seconds before the hold; it also waits (up to 15 s more) for both currents on target, belts still
        float moveMm   = 30;    // halt if a ramp belt moves further than this from where the test started
        float maxAdc   = 2400;  // halt if a measured current goes above this
        float maxS     = 400;   // halt after this many seconds in all
        int   outPwm   = 600;   // PWM for paying belts out
    };

    // Parses "$TPR=<TLBR|TRBL>[,key=value...]".  On failure returns false with the reason in `why`.
    static bool parse(const char* value, Params& p, std::string& why);

    // Starts the test.  The caller has checked the machine state and set State::Homing.
    void start(const Params& p);
    void update();
    // Halts the test if it is running: motors off and "TPR halt reason=<reason>" logged.
    void abort(const char* reason);
    bool active() const { return _phase != Phase::Off; }

    // One belt paying out: until it has gone limitMm (if > 0) or its encoder stops.  With restart,
    // it pays out again whenever the encoder shows the belt going out after it stopped.
    struct PayOut {
        int           arm      = -1;
        double        from     = 0;  // where this pay-out started
        double        lastPos  = 0;  // where the encoder last moved to
        double        stopPos  = 0;
        unsigned long lastMove = 0;
        float         limitMm  = 0;
        bool          restart  = false;
        bool          running  = false;
    };

private:
    // Slack: the cross pair going slack (or, for hold, settling at its current).  Probe: the cross
    // pair reeling in after a reading.  Unprobe: the cross pair going slack again after that.
    enum class Phase { Off, Baseline, Slack, Back, Rest, Settle, Hold, Probe, Unprobe };

    // One belt's current loop and the sums over a hold
    struct Belt {
        int           arm;
        double        pwm, lastPos, speed, baseline;
        unsigned long stableSince, saturatedSince, deadSince;
        int           overCount;
        int           n;
        double        sumI, sumI2, sumPwm;
    };

    void halt(const char* reason);
    void finish();
    void beginReading();
    void beginBack();
    void beginCrossSlack(Phase phase);
    void beginDrive(Belt& b);
    void nextReading();
    bool payOut(PayOut& o, unsigned long now);  // true once the belt has stopped
    bool crossSlack(unsigned long now);          // pays out / watches the slack cross pair; true once both are stopped
    bool settled(const Belt belts[2], unsigned long now) const;
    bool drive(Belt& b, double target, unsigned long now);
    bool checkSafety(Belt& b, unsigned long now, double moveLimit);
    void logStep();
    void logProbe(bool settled);
    static bool onTarget(double current, double target);

    Params        _p;
    Phase         _phase         = Phase::Off;
    int           _startCalState = 0;
    float         _crossAdc      = 0;
    Belt          _belt[2];   // the ramp pair
    Belt          _cross[2];  // the cross pair
    float         _levels[32];
    int           _levelCount = 0;
    int           _level      = 0;
    int           _pass       = 0;
    double        _testStartPos[4];  // every belt, at the start
    double        _readStartPos[2];  // the ramp belts, after the pay-out and rest before this reading
    double        _backMm[2];        // how far they went out in that pay-out and rest
    double        _crossReadStartPos[2];  // the cross pair, at the same moment
    double        _stepEndPos[2];    // the ramp belts, when the step line was logged
    double        _probeStartPos[2];  // the cross pair, before reeling in for a probe
    PayOut        _back[2];          // the ramp pair's pay-out before each reading
    PayOut        _slackOut[2];      // the cross pair's, in slack and probe modes
    unsigned long _testStart    = 0;
    unsigned long _phaseStart   = 0;
    unsigned long _lastTick     = 0;
};
