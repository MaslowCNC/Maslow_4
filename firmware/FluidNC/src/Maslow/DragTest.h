// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#pragma once

#include <Arduino.h>
#include <string>

// $TDRAG: drag the sled in a straight line with two belts, while the other two hold tension.
// A first test of a compliant calibration move (notes: compliant-calibration-2026-12-03.md).
//
// The two "pullers" are the belts on the side the sled moves toward (TL+BL for a move left). They
// follow setpoints along the path under the machine's position loop (MotorUnit::recomputePID).
// The two "tensioners" (TR+BR for a move left) have no position target.  Each one drives from a
// PI loop on the pullers' effort: if the pullers work harder than the target the tensioner pays
// out more, if less it pays out less or reels in.  Effort is the pullers' motor current (fb=adc,
// the default: a motor whose belt is moving in has overcome its gearbox's stickiness, so its
// current says how hard the belt pulls), or their commanded reel-in PWM (fb=pwm, the P output,
// which is 300 x their following error and stays near 0 while the pullers' gearboxes hold).
// With couple=diag a tensioner follows the puller in the opposite corner (TL-BR, TR-BL), which is
// the belt it mostly balances near the center; with couple=mean both follow the average.
// A tensioner keeps its pre-tension drive until its puller has reeled in 0.1 mm: before that the
// puller's gearbox holds and its current is only its floor drive's.
//
// Phases: pre (pullers hold; each tensioner reels in on a slow loop on its own current until it
// holds `pret` ADC), move, hold, then all motors off, a short settle, and the planner position is
// set to where the pullers say the sled got to along the path.  Pre-tension stretches belts and
// flexes the frame without moving the sled, so lengths and the tensioners' deviation from the
// geometric length are measured from the start of the move.  Samples (all four belts' position,
// command and current, plus that deviation) are kept in RAM and printed after the run, so
// logging can't slow the loop.
// Runs in the Homing state from Ready To Cut, like $TRV runs from Idle.
class DragTest {
public:
    struct Params {
        int   dir     = 0;      // 0 left, 1 right, 2 up, 3 down
        float distMm  = 0;
        float tension = 0;      // target puller effort: ADC (fb=adc) or PWM (fb=pwm)
        bool  fbAdc   = true;
        float preAdc  = -1;     // tensioners' pre-tension current; -1: `tension` (fb=adc) or 1500
        float speed   = 5;      // mm/s
        float kp      = -1;     // -1: default for the feedback kind
        float ki      = -1;     // per second
        bool  diag    = true;
        float preS    = 5;      // longest the pre-tension may take
        float holdS   = 1;
        bool  floor   = false;  // tensioners through runAtPWM's 75-PWM floor (1) or raw PWM (0)
        float pmax    = 600;    // cap on the tensioners' drive
        float maxAdc  = 2800;   // any motor above this halts
        float ferrMm  = 3;      // puller following error that halts
        float devMm   = 5;      // tensioner length off the geometry that halts (slack or overload)
        float maxS    = 120;
    };

    // Parses "$TDRAG=<dist mm>,<tension>[,key=value...]".
    static bool parse(const char* value, Params& p, std::string& why);

    // Starts the test.  The caller has checked the machine state and set State::Homing.  Returns
    // false (nothing started) if the geometry is unavailable or the sample buffer can't be allocated.
    bool start(const Params& p);
    // The control loop.  Called from Maslow_::update() in the Homing state instead of calibration.home().
    void update();
    // Settle, planner resync and sample printout after the run.  Called on every Maslow update,
    // whatever the state, so a run ended by $STOP or 0x18 still resyncs and prints.
    void service();
    // Halts the run if the motors are under its control: motors off, "TDRAG halt" logged.
    void abort(const char* reason);
    bool active() const { return _phase != Phase::Off; }
    bool driving() const { return _phase == Phase::Pre || _phase == Phase::Move || _phase == Phase::Hold; }

private:
    enum class Phase { Off, Pre, Move, Hold, Settle, Dump };

    struct Sample {
        uint32_t t;        // ms since start
        int16_t  s;        // path setpoint, 0.01 mm
        int16_t  sEst;     // path position from the pullers' encoders, 0.01 mm
        int16_t  pos[4];   // encoder, 0.01 mm from the start length (+ is out)
        int16_t  cmd[4];   // commanded PWM before the floor (+ is out)
        uint16_t adc[4];
        int16_t  dev[2];   // tensioners: encoder minus geometric length at sEst, 0.01 mm
        uint8_t  phase;    // Phase
    };
    static constexpr int MAX_SAMPLES = 700;  // 25 KB: the heap has ~70 KB free with WiFi up

    struct Stats {
        int    n;
        double effSum[2], effMax[2], uSum[2], adcSum[4], adcMax[4], ferrMax, devMin[2], devMax[2];
    };

    double geom(int arm, double s) const;  // kinematic belt length at path position s
    double pullerSetpoint(int i, double s) const;
    double estimateProgress() const;
    void   beginPhase(Phase ph);
    void   endPhase();
    void   drive(int arm, double u);
    void   haltDrive();  // all four motors off, move on to Settle
    void   resyncPlanner();
    void   freeSamples();
    const char* phaseName(Phase ph) const;

    Params _p;
    Phase  _phase       = Phase::Off;
    int    _pullers[2]  = { 0, 0 };
    int    _tensioners[2] = { 0, 0 };
    double _ux = 0, _uy = 0;      // path direction
    double _x0 = 0, _y0 = 0, _z0 = 0;
    double _len0[4]     = {};     // encoder lengths at the start
    double _lenMove[4]  = {};     // encoder lengths at the start of the move (pullers' setpoints, deviation)
    double _preDrive[2] = {};     // tensioners' reel-in PWM during pre-tension
    unsigned long _preOkSince[2] = {};
    double _geom0[4]    = {};     // kinematic lengths at the start
    double _s           = 0;      // path setpoint, mm
    double _sEst        = 0;
    double _eff[2]      = {};     // filtered puller effort
    double _integ[2]    = {};     // tensioner PI integrators
    double _u[2]        = {};     // tensioner drive
    double _dev[2]      = {};
    double _kp = 0, _ki = 0;
    bool   _halted      = false;
    Stats  _st;

    unsigned long _testStart   = 0;
    unsigned long _phaseStart  = 0;
    unsigned long _lastCtl     = 0;
    unsigned long _lastSample  = 0;
    unsigned long _lastProgress = 0;
    unsigned long _lastDumpLine = 0;
    unsigned long _sampleMs    = 20;
    unsigned long _ferrSince   = 0;
    int           _overCount   = 0;

    Sample* _samples = nullptr;
    int     _n       = 0;
    int     _dumpIdx = 0;
};
