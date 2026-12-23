// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#pragma once

#include <cstdint>

#include "../Kinematics/BeltGeometry.h"

// Anchor solver for the spiral Find Anchors (Maslow_Spiral).
//
// The spiral measures while it moves: every ~10 mm of path it stores one averaged sample of the four belt
// distances. Each sample has two more distances than unknowns (the sled's x and y), and those spare equations
// pin down the anchors: the same redundancy recomputeAnchorsWithLevenbergMarquardt() uses for the grid. With
// ~1,500 samples, keeping every sample's sled position as a parameter (as that solver does) would be wasteful,
// so this one uses variable projection: each pass re-fits every sample's sled position to the current anchors
// and builds only the small reduced (Schur-complement) system of the anchor parameters. At convergence that is
// the same estimate.
//
// It can also fit each arm's current -> tension error, and that error's drift over the run. During the spiral a
// pulling belt's tension carries its own arm's error, while a position-controlled belt carries the pulling belts'
// errors through the force balance. As roles rotate, that pattern lets the fit tell the arms' tension errors
// apart from the geometry, which the grid can't (docs/calibration-simulation/spiral-simulator.js).
//
// The work is done in slices: run(budget) processes at most `budget` samples, so the solver can run from the
// update loop while the sled keeps moving. Per-sample arithmetic is in float (the ESP32-S3 does double in
// software), summed in chunks into double totals. No hardware access and no allocation: the caller owns the
// samples (in PSRAM on the machine).

// One sample of the spiral, averaged over ~10 mm of path. 48 bytes.
struct SpiralSample {
    float d[4];  // XY-plane distance from each anchor to the router centre, stretch-compensated with the planned
                 // tensions (mm), in arm order TL, TR, BL, BR
    // The force balance at this sample: how the tensions of the two position-controlled belts respond to an error
    // in the two pulling belts' tensions. coef[2 * j + k] = d T(held j) / d T(pulling k), with the held and the
    // pulling belts each taken in arm order. Unused when all four belts were pulling.
    float   coef[4];
    float   warmX, warmY;  // a starting guess for the sled position (frame coordinates, mm); NAN for none
    float   t;             // seconds since the start of the sweep (mean over the window)
    uint8_t pulling;       // bit i set: belt i was reeled in at a set current; the others were position-controlled
    uint8_t reserved[3];
};
static_assert(sizeof(SpiralSample) == 48, "SpiralSample is stored by the thousand: keep it at 48 bytes");

struct SpiralSolverConfig {
    float armExtMm          = 153.4f;                             // arm length + belt end extension: the part of a distance that isn't belt
    float stretchPerKgPerMm = BeltGeometry::BELT_STRETCH_PER_KG;  // g / EA: mm of stretch per kg of tension per mm of belt
    int   tensionTerms      = 8;                                  // 0; 4: each arm's tension error; 8: and its drift over the run
    float priorKg           = 2.0f;                               // the size expected for an arm's error (kg) and its drift (kg per 1000 s)
    // How much that prior weighs against the data: priorKg costs as much as one reading this far off (mm). The errors of
    // readings that follow each other go together, so hundreds of them say much less than their number suggests. At 0.15
    // the terms soaked up slack belts and stuck arms instead (36vmaslow.local, 2026-12-22: -17 to -32 kg, for a frame
    // about 6 mm too narrow and 6 mm too tall, which left the belts loose at the top left).
    float residualMm = 1.0f;
    // How strongly the frame is taken for a rectangle (mm of residual per mm that TL is off x = 0, TR off BR's x and the
    // two top anchors are apart in height). 0: not at all. Part of a small ring can't tell the five numbers apart, and
    // without this the fit can settle on a frame hundreds of mm wrong.
    float rectangleWeight = 0;
    // A belt often reads too long: it hangs slack, or its arm sticks and doesn't point at the anchor. It hardly ever reads
    // too short, only by its stretch. A reading this much longer than the others allow counts for a quarter, and one further
    // off for less and less (Geman-McClure); shortMm does the same for one that is too short. Each fit starts from where a
    // plain one gets to. 0 for both: only the plain fit.
    float longMm  = 1.0f;
    float shortMm = 3.0f;
    // Both limits grow with what this much tension stretches the belt: on a large frame the errors of the pulls alone move a
    // reading by a millimetre, and setting those aside bends the frame (4000 x 1800 in simulation: moves 1.5 mm off without
    // this, 1.3 mm with it). On a Mini it adds next to nothing.
    float limitKg = 5;
};

class SpiralSolver {
public:
    static constexpr int ANCHOR_PARAMS = 5;   // tlX, tlY, trX, trY, brX (BL is the origin, BR is on the x axis)
    static constexpr int MAX_PARAMS    = 13;  // + 4 arm tension errors (kg) + 4 drifts (kg per 1000 s)
    static constexpr int MIN_SAMPLES   = 8;
    static constexpr int CHUNK         = 32;  // samples summed in float before they join the double totals
    static constexpr int RECENT        = 96;  // the latest samples, about a lap: see recentSetAside()

    void configure(const SpiralSolverConfig& config);
    int  paramCount() const { return _np; }

    // Begins a solve over samples[0, n) starting from params (paramCount() values: the five anchor coordinates, then
    // the tension terms). The solver updates the samples' warm starts and nothing else. False if n is too small.
    // maxIterations: for the plain fit, and again for the one with readings set aside.
    bool start(SpiralSample* samples, int n, const double* params, int maxIterations);

    // Processes at most `budget` samples (plus the small matrix work between passes). True once the solve is done.
    bool run(int budget);

    bool          finished() const { return _phase == Phase::Done; }
    bool          converged() const { return _converged; }
    int           iterations() const { return _iterations; }  // of the last fit: a plain one, then one with readings set aside
    int           sampleCount() const { return _n; }
    const double* params() const { return _p; }  // the best parameters found
    double        rms() const;                   // rms of the distance residuals at params(), mm, each as much as it counts
    double        plainRms() const;              // and with every reading counting in full
    double        tooLong(int belt) const;       // the share of a belt's readings set aside as too long: more than longMm
    double        setAside() const;              // the share of all readings that count for less than a quarter
    double        recentSetAside(int belt) const;  // that share of a belt's last RECENT readings; 0 with fewer samples
    double        maxResidual() const { return _maxResidual; }
    double        cost() const { return _ssr; }  // what the fit minimises: the squared residuals plus the priors (mm^2)

    // Marginal covariance of the five anchor parameters at params(), scaled by the residual variance (mm^2). Samples
    // along a path are correlated, so it is optimistic. False if the system was singular.
    bool anchorCovariance(double cov[ANCHOR_PARAMS][ANCHOR_PARAMS]) const;

    // The 1-sigma error (mm) of a move to (x, y), in frame coordinates, that the anchor covariance implies
    double predictedMoveSigma(double x, double y) const;

    // Fits the sled position to four anchor distances (Gauss-Newton starting from x, y)
    static void fitPosition(const float d[4], const float ax[4], const float ay[4], float& x, float& y);

    // The tension error of each belt (kg) for arm errors e[4]: a pulling belt carries its own arm's error, a
    // position-controlled belt the pulling belts' errors through the force balance
    static void beltTensionErrors(const SpiralSample& s, const float e[4], float out[4]);

private:
    enum class Phase { Idle, Pass, Done };

    void placeSled(const float d[4], const float ax[4], const float ay[4], float& x, float& y, float weight[4]) const;
    void accumulate(SpiralSample& s, const float* p);
    void flushChunk();
    void beginFit(bool weighing);
    void beginPass(bool trial);
    void passDone();
    void solveStep();
    void finish(bool converged);

    SpiralSolverConfig _cfg;
    int                _np         = ANCHOR_PARAMS;
    SpiralSample*      _s          = nullptr;
    int                _n          = 0;
    int                _maxIt      = 0;
    int                _iterations = 0;
    bool               _converged  = false;
    Phase              _phase      = Phase::Idle;
    bool               _trial      = false;  // the pass in progress evaluates _pt rather than _p
    bool               _weighing   = false;  // readings that don't fit are set aside; first comes a plain fit
    int                _next       = 0;      // the next sample of the pass in progress
    double             _lambda     = 0;
    double             _stepNorm   = 0;

    double _p[MAX_PARAMS]  = {};  // accepted parameters
    double _pt[MAX_PARAMS] = {};  // trial parameters

    // Reduced system at _p: S (row-major), g, and the sums of squares (with and without the prior)
    double _sysS[MAX_PARAMS * MAX_PARAMS] = {};
    double _sysG[MAX_PARAMS]              = {};
    double _ssr = 0, _maxResidual = 0;

    // Sums over the readings: what the fit minimises, the weights, the squared residuals times those and as they are
    enum { COST, WEIGHT, WEIGHTED, PLAIN, SUMS };
    double _data[SUMS]   = {};  // at _p
    int    _longCount[4] = {}, _recentCount[4] = {}, _shortCount = 0;

    // Totals of the pass in progress, and the float chunk being summed
    double _aS[MAX_PARAMS * MAX_PARAMS] = {};
    double _ag[MAX_PARAMS]              = {};
    double _aSum[SUMS]                  = {};
    float  _aMax                        = 0;
    int    _aLong[4] = {}, _aRecent[4] = {}, _aShort = 0;
    float  _cS[MAX_PARAMS * MAX_PARAMS] = {};
    float  _cg[MAX_PARAMS]              = {};
    float  _cSum[SUMS]                  = {};
    int    _cCount                      = 0;

    bool   _haveCov                           = false;
    double _cov[ANCHOR_PARAMS][ANCHOR_PARAMS] = {};
};
