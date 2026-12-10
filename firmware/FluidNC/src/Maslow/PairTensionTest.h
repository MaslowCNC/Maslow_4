// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#pragma once

#include <Arduino.h>
#include <string>

// $TPR: the pair tension ramp, for measuring belt + arm compliance with the belts on the sled.
// With the sled at a position and the belts tensioned (Ready To Cut, Idle), it pays the other
// diagonal's two belts out by `slack` mm so they carry no load, then pulls the named diagonal's
// two belts in together at a series of motor-current levels (raw ADC, the MC units, closed loop on
// the measured current, as $TCT does).  At each level it logs each belt's mean current and how far
// it has reeled in.  With the sled held by friction, reel-in against current is the belt's give.
// The ramp runs `passes` times; between passes both ramp belts are paid out by `relax` mm, so every
// pass starts low and every reading is reeling in (current only tracks force that way).
//
// Runs in the Homing state, called from Maslow_::update() instead of Calibration::home().  It halts
// (motors off, "TPR halt" logged) when a belt moves more than the move limit, a current goes over the
// cap, a current sense reads nothing at real PWM, a level can't be reached at full PWM, a pay-out
// doesn't finish, the time cap is hit, or the machine leaves Homing ($STOP, 0x18).  The belts are
// left off their targets: run Apply Tension before cutting.
class PairTensionTest {
public:
    struct Params {
        int   ramp[2]  = { -1, -1 };  // the diagonal pulled in; the other two are slackened
        float slackMm  = 8;           // how far the other pair is paid out first
        float relaxMm  = 5;           // how far the ramp pair is paid out between passes
        int   passes   = 2;
        float from     = 1000;  // first current level, raw ADC
        float to       = 2200;  // highest current level, raw ADC
        float step     = 200;   // step between levels, raw ADC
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

private:
    enum class Phase { Off, Baseline, Slack, Settle, Hold, Relax, Rest };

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
    void beginLevel();
    void beginPayOut(Phase phase, const int arms[2], float mm);
    bool payOut();  // true once both belts have gone out far enough
    bool drive(Belt& b, double target, unsigned long now);
    bool checkSafety(Belt& b, unsigned long now);
    void logStep();
    static bool onTarget(double current, double target);

    Params        _p;
    Phase         _phase         = Phase::Off;
    int           _startCalState = 0;
    int           _slack[2]      = { -1, -1 };
    Belt          _belt[2];
    float         _levels[32];
    int           _levelCount = 0;
    int           _level      = 0;
    int           _pass       = 0;
    double        _testStartPos[4];  // every belt, at the start
    double        _passStartPos[2];  // the ramp belts, at the start of this pass
    int           _outArms[2]   = { -1, -1 };
    double        _outFrom[2]   = { 0, 0 };
    bool          _outDone[2]   = { false, false };
    float         _outMm        = 0;
    unsigned long _testStart    = 0;
    unsigned long _phaseStart   = 0;
    unsigned long _lastTick     = 0;
};
