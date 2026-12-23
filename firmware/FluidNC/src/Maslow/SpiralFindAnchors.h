// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#pragma once

#include "MovingPull.h"
#include "SpiralSolver.h"
#include "SpiralSweep.h"

// The spiral Find Anchors run (Maslow_Spiral), without the hardware: the sweep (SpiralSweep), a current loop for
// each pulling belt (MovingPull), anchor estimates while it moves (SpiralSolver, a few samples per loop), the
// uncertainty check that lets the spiral grow, and the final solve. Calibration.cpp reads the sensors, applies the
// output to the motors, logs progress, and checks and saves the result.

struct SpiralFindAnchorsConfig {
    SpiralSweepConfig  sweep;
    SpiralSolverConfig solver;
    unsigned long      resolveMs        = 4000;  // a new anchor estimate this often while moving
    int                onlineIterations = 4;
    // Solver work per update() while moving, ~0.2 ms a sample. Each pass of the loop reads one encoder, and at 32 samples a
    // belt was read only every 35 ms while an estimate was worked out, against every 11 (36vmaslow.local, 2026-12-22)
    int                sliceSamples     = 8;
    int                finalIterations  = 60;
    int                minSamples       = 20;  // before the first estimate
    // The spiral grows while 2 x covInflate x the predicted move error on the next ring stays under gateMm. That
    // limits how far off the path can be, not the calibration accuracy (the pulling belts keep tension anyway).
    float gateMm     = 15;
    float covInflate = 2;  // samples along a path are correlated: the formal covariance is optimistic
    // An estimate that fits worse than this is not used: it moves the path, and a fit this rough was made from bad data
    // (a slack belt, on a Mini, 2026-11-23: 1.9 mm, and it moved a held belt's target 21 mm)
    float acceptRmsMm = 1.0f;
    // The fit sets readings aside that are too long for the others (SpiralSolverConfig), so a belt that slips on its pulley
    // no longer makes the fit itself bad. Two things stop the run after abortAfterLaps: with those readings counted in
    // full, the lengths are off by more than abortRmsMm rms; or a belt has had abortBeltShare of its last
    // SpiralSolver::RECENT readings set aside. A slack belt or an arm that sticks comes and goes, a belt that slips stays
    // off. In simulated runs on two Minis, arms that take 1.5 Nm to turn gave 2.8 mm and 54 % at most, and with 3 Nm 1 run
    // in 48 was stopped; a belt slipping by 0.05 mm/s always was.
    float abortRmsMm     = 5.0f;
    float abortBeltShare = 0.9f;
    float abortAfterLaps = 1.0f;
    // Fewer than noDataSamples samples after noDataLaps: the data gate is rejecting nearly everything (the belts
    // can't hold their currents or follow their targets), and the run stops
    float noDataLaps    = 1.5f;
    int   noDataSamples = 10;
    // Belt per turn of the encoder roller (mm): sets the motors' speed constants for the pulls and the held belts
    float beltPerRevMm = 43.975f;
    // The held belts' drive, per turn of that roller: the motor's speed constant (PWM per turn per second), and the PWM per
    // turn off the target. Paying out at up to 25 mm/s, two Minis' belts needed ~10 + 970 x turns per second, +-60 with the
    // belt's tension, which helps (2026-11-24 and 2026-12-22).
    float holdPwmPerRevS = MovingPull::PWM_PER_REV_S;
    float holdPwmPerRev  = 10500;
    // With frameKnown false the anchors begin() gets are only a guess of the frame's shape: a square with the right distance
    // from the middle to the corners. The middle of any rectangle is as far from all four anchors, so round it the spiral
    // can start all the same: the held belts set its path, stretched one way and squeezed the other, and the pulling belts
    // take up what the guess gets wrong, which grows with the square of the distance from the middle. So it stays within
    // firstRings first rings, on the guess, until the lengths measured there give the frame.
    // That estimate is fitted from three shapes of rectangle, weighed towards a rectangle, and used once it fits well
    // enough and surely enough, the sled has been far enough each way, and no fit of another shape comes near it (from
    // part of a small ring, a frame well off a rectangle can look like a tall one or a wide one). The ring moves to that
    // frame, which is fitted from scratch again every two seconds until the check above lets the spiral grow. Then the
    // run goes on as usual.
    bool  frameKnown = true;
    float firstRings = 1;
    // How well that estimate must fit, mm rms: firstRmsMm while a belt from the middle is no longer than miniBeltMm. A pull that
    // isn't what the current says changes a longer belt's length more, so there the limit grows by what firstRmsKg stretches
    // the rest of the belt: to 1.3 mm on a 3605 x 2302 mm frame, 1.5 mm on a 4340 x 3230 mm one. At 0.7 mm most simulated
    // runs on such frames never got going. It is not what tells a right frame from a wrong one: the checks below do.
    float firstRmsMm    = 0.7f;
    float miniBeltMm    = 550;
    float firstRmsKg    = 3;
    float firstSpreadMm = 60;  // how far the sled must have been from side to side and from top to bottom
    // The solver's own error estimate for the first ring, as a part of its radius. In a Mini's recordings the good first
    // frames came with 0.07 to 0.21, the one wrong one (163 mm too narrow, from a slack belt, yet a 0.46 mm fit) with 0.48.
    float firstSigma = 0.25f;
    float rivalCost  = 4;  // not used while another shape's fit costs less than this many times as much
    // Enough for the fits from all three shapes to finish: the furthest needs 40 to 143, and cut short it looks like a rival
    int   firstIterations = 160;
    float rectangleWeight = 0.02f;  // 20 mm off a rectangle costs as much as one sample 0.4 mm off
    float noFrameLaps     = 3;      // still no frame after this many laps: stop
    // The anchors are saved with a warning if the final fit is rougher than this, mm rms: warnRmsMm on a Mini. On a larger frame
    // good runs fit less well too, so there it is that and what warnRmsKg stretches a belt from the middle beyond miniBeltMm, added
    // as independent errors are: 0.71 mm on a 3605 x 2302 mm frame, 0.86 mm on a 4340 x 3230 mm one. That leaves the same room as
    // on a Mini, about a fifth, above the roughest of 60 good runs in simulation. At 0.5 mm most of them came with the warning.
    // No warning says little: the fit sets aside what doesn't fit, so bad runs and wrong settings mostly end with a good one too.
    float warnRmsMm = 0.5f;
    float warnRmsKg = 2.5f;
    // Until this many laps, estimates fit the anchors only: a few dozen samples from part of a lap can't tell an arm's
    // tension error from an anchor shift, and a loose first estimate moves the path
    float armTermsAfterLaps = 1.0f;
};

struct SpiralOutput {
    SpiralBeltMode mode[4]    = { SpiralBeltMode::Hold, SpiralBeltMode::Hold, SpiralBeltMode::Hold, SpiralBeltMode::Hold };
    float          holdMm[4]  = {};  // Hold: the XY-plane distance to hold
    float          holdPwm[4] = {};  // Hold: the drive that pays out at the path's speed; add holdGain() x (holdMm - reading)
    float          pullKg[4]  = {};  // Pull: the tension target
    float          pullAdc[4] = {};  // Pull: the motor current target
    int            pwm[4]     = {};  // Pull: the motor command (< 0 reels in)
};

class SpiralFindAnchors {
public:
    enum class Status { Idle, Running, Swept, Solving, Done, Failed };

    void                           configure(const SpiralFindAnchorsConfig& config);
    const SpiralFindAnchorsConfig& config() const { return _cfg; }

    // d: XY-plane distances (readBeltDistances()); pos: encoder positions (mm); anchors: tlX, tlY, trX, trY, brX
    void begin(unsigned long now, const float d[4], const float pos[4], const double anchors[5], SpiralSample* buffer, int capacity);

    // Call every loop while Running; afterwards it returns a hold for every belt
    const SpiralOutput& update(unsigned long now, const float d[4], const float pos[4], const float current[4]);

    // Once the sweep is over (Swept), call until it returns true (then Done or Failed). Each call processes at most
    // `budget` samples.
    bool finalSolve(int budget);

    // Once Done, to check the heights of the arms: fits the same belt lengths again as if the arms were sets[k] above their
    // anchors (mm) instead of now, the heights the samples were made with. Wrong heights still give a good fit, just not the
    // best one, and anchors that leave belts loose in some places. Call until it returns true; the samples are then as they
    // were, and params() stays what finalSolve() found.
    static constexpr int MAX_HEIGHT_SETS = 4;
    bool                 tryHeights(const float now[4], const float (*sets)[4], int count, int budget);
    double               heightsCost(int set) const { return _heightsCost[set]; }  // as a part of the final fit's cost
    int                  bestHeights() const;

    Status              status() const { return _status; }
    const char*         failure() const { return _failure; }
    const SpiralSweep&  sweep() const { return _sweep; }
    const SpiralSolver& solver() const { return _solver; }
    const SpiralOutput& output() const { return _out; }
    float               holdGain() const { return _cfg.sweep.holdGainPwmPerMm; }  // for the held belts, PWM per mm
    const double*       params() const { return _params; }  // the latest estimate: anchors, then tension terms
    bool                frameKnown() const { return _frameKnown; }  // false: still close to the centre, the spiral may not grow
    float               firstRmsLimit() const;                      // mm, see SpiralFindAnchorsConfig::firstRmsMm
    float               warnRmsLimit() const;                       // mm, see SpiralFindAnchorsConfig::warnRmsMm
    bool                roughFit() const { return _finalRms > warnRmsLimit(); }
    int                 estimates() const { return _estimates; }
    int                 usedEstimates() const { return _used; }  // those the path was moved to
    double              estimateRms() const { return _estimateRms; }
    double              estimatePlainRms() const { return _estimatePlain; }  // with the readings set aside counting in full
    double              estimateSetAside() const { return _estimateAside; }
    double              finalRms() const { return _finalRms; }
    double              finalPlainRms() const { return _finalPlain; }
    double              finalTooLong(int belt) const { return _finalLong[belt]; }  // share of its readings set aside as too long
    double              finalSetAside() const { return _finalAside; }              // share of all readings set aside
    double              finalMaxResidual() const { return _finalMax; }
    bool                finalConverged() const { return _finalConverged; }
    const MovingPull&   pull(int belt) const { return _pulls[belt]; }

private:
    void holdAll(const float d[4]);
    void fail(const char* why, const char* detail = nullptr);
    bool startEstimate(int samples);
    void useEstimate();
    bool misfit();
    bool mayGrow();
    void firstEstimate(unsigned long now);
    void changeHeights(const float from[4], const float to[4]);

    double frameDiagonal() const;
    float  extraStretchPerKg() const;

    SpiralFindAnchorsConfig _cfg;
    SpiralSweep             _sweep;
    SpiralSolver            _solver;
    MovingPull              _pulls[4];
    SpiralBeltMode          _mode[4] = {};
    SpiralOutput            _out;
    Status                  _status = Status::Idle;

    SpiralSample* _buf = nullptr;
    int           _cap = 0;

    double        _params[SpiralSolver::MAX_PARAMS] = {};
    bool          _solving                          = false;
    unsigned long _nextSolve                        = 0;
    int           _estimates                        = 0;
    int           _used                             = 0;
    double        _estimateRms                      = 0;
    double        _estimatePlain                    = 0;
    double        _estimateAside                    = 0;
    bool          _frameKnown                       = true;
    bool          _haveFrame                        = false;  // unknown at the start: has had an estimate it could use
    int           _shape                            = 0;      // which shape of rectangle the estimate is starting from
    int           _firstSamples                     = 0;
    double        _bestCost                         = 0;
    double        _bestRms                          = 0;
    double        _best[5]                          = {};
    double        _shapeCost[3]                     = {};  // each shape's fit: its cost and the width it came to
    double        _shapeWidth[3]                    = {};
    double        _finalRms = 0, _finalPlain = 0, _finalMax = 0, _finalAside = 0;
    double        _finalLong[4]   = {};
    bool          _finalConverged = false;
    double        _finalCost      = 0;

    int    _heightSet  = -1;  // the one being tried
    int    _heightSets = 0;
    double _heightsCost[MAX_HEIGHT_SETS];

    const char* _failure       = "";
    char        _failText[128] = {};
};
