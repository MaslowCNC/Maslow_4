// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#pragma once

#include <Arduino.h>
#include <string>

// $TDRAG: drag the sled in a straight line with two belts, while the other two pay out to keep the
// pullers' tension near a target.  A test of a compliant calibration move (notes:
// compliant-calibration-2026-12-03.md).
//
// The two "pullers" are the belts on the side the sled moves toward (TL+BL for a move left). They
// follow setpoints along the path under the machine's position loop (MotorUnit::recomputePID).
// Each of the other two, the "outfeeds", has its own position target, which only ever moves out,
// and is held on it by the same position loop.  Each tick an outfeed's target moves out by
//     ratio x (how far its partner reeled in this tick)
// where ratio = 1 + (partner current - tension) / span, between 0 and rmax.  So the partner's current
// settles wherever the ratio matches the geometry: at `tension` for a 1:1 pay-out, under it for less
// (the outfeed slows, and holds only `span` below), over it for more.  An earlier version held at
// any current under `tension` and jumped to 1:1 above it; the two outfeeds then took turns holding,
// which rocked the sled about once a second (notes, section 11).  There's no integral to wind up,
// no pre-tension, and a partner that isn't moving gives no outfeed (a held motor's current is only
// its floor drive's).
// A motor's current only measures belt tension while it reels in, so only the pullers' is used.
// With couple=diag an outfeed follows the puller in the opposite corner (TL-BR, TR-BL), the belt it
// mostly balances near the center; with couple=mean both follow the pullers' average.
// "Reeled in" is a high-water mark of each puller's travel, so encoder jitter can't pay belt out.
//
// Phases: move, hold, then all motors off, a short settle, and the planner position is set to where
// the pullers say the sled got to along the path.  Samples (all four belts' length, command and
// current from the same tick, the outfeeds' targets and ratios, and their length against the
// geometry) are kept in RAM and printed after the run, so logging can't slow the loop.  The live
// line once a second carries the lengths and currents too.
// Runs in the Homing state from Ready To Cut, like $TRV runs from Idle.
class DragTest {
public:
    struct Params {
        int   dir     = 0;      // 0 left, 1 right, 2 up, 3 down
        float distMm  = 0;
        float tension = 0;      // target puller current, ADC
        float speed   = 2;      // mm/s
        float span    = 500;    // ADC of partner current per 1 of pay-out ratio
        float rmax    = 3;      // most an outfeed pays out per mm its partner reels in
        bool  diag    = true;
        float holdS   = 1;
        float maxAdc  = -1;     // any motor above this halts; -1: tension + 1000
        float ferrMm  = 3;      // any motor this far off its target halts
        float maxS    = 60;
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
    bool driving() const { return _phase == Phase::Move || _phase == Phase::Hold; }

private:
    enum class Phase { Off, Move, Hold, Settle, Dump };

    struct Sample {
        uint32_t t;        // ms since start
        int16_t  s;        // path setpoint, 0.01 mm
        int16_t  sEst;     // path position from the pullers' encoders, 0.01 mm
        int16_t  pos[4];   // encoder, 0.01 mm from the start length (+ is out)
        int16_t  cmd[4];   // commanded PWM before the floor (+ is out)
        uint16_t adc[4];
        int16_t  tgt[2];   // outfeeds' targets, 0.01 mm from the start length
        int16_t  ratio[2]; // outfeeds' pay-out ratio, 0.01
        int16_t  dev[2];   // outfeeds: encoder minus geometric length at sEst, 0.01 mm
        uint8_t  phase;    // Phase
    };
    static constexpr int MAX_SAMPLES = 600;  // 29 KB: the heap has ~70 KB free with WiFi up

    struct Stats {
        int    n;
        double effSum[2], effMax[2], ratioSum[2], adcSum[4], adcMax[4], ferrMax, devMin[2], devMax[2];
    };

    double geom(int arm, double s) const;  // kinematic belt length at path position s
    double pullerSetpoint(int i, double s) const;
    double estimateProgress() const;
    void   beginPhase(Phase ph);
    void   endPhase();
    void   haltDrive();  // all four motors off, move on to Settle
    void   resyncPlanner();
    void   freeSamples();
    const char* phaseName(Phase ph) const;

    Params _p;
    Phase  _phase       = Phase::Off;
    int    _pullers[2]  = { 0, 0 };
    int    _outfeeds[2] = { 0, 0 };  // _outfeeds[i] is in the corner opposite _pullers[i]
    double _ux = 0, _uy = 0;         // path direction
    double _x0 = 0, _y0 = 0, _z0 = 0;
    double _len0[4]     = {};        // encoder lengths at the start
    double _geom0[4]    = {};        // kinematic lengths at the start
    double _s           = 0;         // path setpoint, mm
    double _sEst        = 0;
    double _eff[2]      = {};        // pullers' filtered current
    double _reeled[2]   = {};        // pullers' reel-in high-water mark, mm from the start
    double _target[2]   = {};        // outfeeds' position targets
    double _ratio[2]    = {};
    double _dev[2]      = {};
    bool   _halted      = false;
    Stats  _st;

    unsigned long _testStart    = 0;
    unsigned long _phaseStart   = 0;
    unsigned long _lastCtl      = 0;
    unsigned long _lastSample   = 0;
    unsigned long _lastProgress = 0;
    unsigned long _lastDumpLine = 0;
    unsigned long _sampleMs     = 20;
    unsigned long _ferrSince    = 0;
    int           _overCount    = 0;

    Sample* _samples = nullptr;
    int     _n       = 0;
    int     _dumpIdx = 0;
};
