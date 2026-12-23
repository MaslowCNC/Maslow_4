// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#include "SpiralFindAnchors.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {
    const char    BELT_NAMES[4][3] = { "TL", "TR", "BL", "BR" };  // not pointers: a pointer table lands in RAM
    constexpr int RING_CHECKS      = 16;                          // points of the next ring checked before the spiral may grow
    constexpr int SHAPES           = 3;                           // rectangles the first estimate starts from
}

void SpiralFindAnchors::configure(const SpiralFindAnchorsConfig& config) {
    _cfg = config;
    _sweep.configure(config.sweep);
    _solver.configure(config.solver);
    _status = Status::Idle;
}

void SpiralFindAnchors::begin(
    unsigned long now, const float d[4], const float pos[4], const double anchors[5], SpiralSample* buffer, int capacity) {
    (void)pos;
    _buf = buffer;
    _cap = capacity;
    _cfg.sweep.holdPwmPerMmS    = _cfg.holdPwmPerRevS / std::max(_cfg.beltPerRevMm, 1.0f);
    _cfg.sweep.holdGainPwmPerMm = _cfg.holdPwmPerRev / std::max(_cfg.beltPerRevMm, 1.0f);
    _sweep.configure(_cfg.sweep);
    _solver.configure(_cfg.solver);
    _sweep.begin(now, d, anchors, buffer, capacity);
    for (int i = 0; i < SpiralSolver::MAX_PARAMS; i++) {
        _params[i] = i < 5 ? anchors[i] : 0.0;
    }
    for (int i = 0; i < 4; i++) {
        _mode[i]  = SpiralBeltMode::Hold;
        _pulls[i] = MovingPull();  // not running until the belt starts pulling
        _pulls[i].setBeltPerRev(_cfg.beltPerRevMm);
    }
    _solving        = false;
    _nextSolve      = now + _cfg.resolveMs;
    _estimates      = 0;
    _used           = 0;
    _frameKnown     = _cfg.frameKnown;
    _haveFrame      = _frameKnown;
    _shape          = 0;
    if (!_frameKnown) {
        _sweep.stayInside(_cfg.firstRings);
    }
    _estimateRms    = 0;
    _estimatePlain  = 0;
    _estimateAside  = 0;
    _finalRms       = 0;
    _finalPlain     = 0;
    _finalMax       = 0;
    _finalAside     = 0;
    for (double& share : _finalLong) {
        share = 0;
    }
    _finalConverged = false;
    _finalCost      = 0;
    _heightSet      = -1;
    _heightSets     = 0;
    for (double& cost : _heightsCost) {
        cost = 1;
    }
    _failure        = "";
    _status         = Status::Running;
    holdAll(d);
}

void SpiralFindAnchors::holdAll(const float d[4]) {
    for (int i = 0; i < 4; i++) {
        _out.mode[i]    = SpiralBeltMode::Hold;
        _out.holdMm[i]  = d[i];
        _out.holdPwm[i] = 0;
        _out.pullKg[i]  = 0;
        _out.pullAdc[i] = 0;
        _out.pwm[i]     = 0;
    }
}

void SpiralFindAnchors::fail(const char* why, const char* detail) {
    if (detail) {
        snprintf(_failText, sizeof(_failText), "%s: %s", why, detail);
    } else {
        snprintf(_failText, sizeof(_failText), "%s", why);
    }
    _failure = _failText;
    _status  = Status::Failed;
    _solving = false;
}

const SpiralOutput& SpiralFindAnchors::update(unsigned long now, const float d[4], const float pos[4], const float current[4]) {
    if (_status != Status::Running) {
        holdAll(d);
        return _out;
    }

    bool pullOk[4];
    for (int i = 0; i < 4; i++) {
        pullOk[i] = _pulls[i].running() && _pulls[i].onTarget();
    }
    const SpiralCommand& cmd = _sweep.update(now, d, pullOk);
    if (_sweep.failed()) {
        fail(_sweep.failure());
        holdAll(d);
        return _out;
    }
    if (_sweep.done()) {
        _status  = Status::Swept;
        _solving = false;  // the final solve starts over with every sample
        holdAll(d);
        return _out;
    }
    // Almost nothing usable after the first laps: stop now rather than circle for the rest of the run and then fail
    if (_sweep.laps() >= _cfg.noDataLaps && _sweep.sampleCount() < _cfg.noDataSamples) {
        char detail[80];
        snprintf(detail,
                 sizeof(detail),
                 "%d samples in %.1f laps, most lost to %s",
                 _sweep.sampleCount(),
                 double(_sweep.laps()),
                 SpiralSweep::lossName(_sweep.mainLoss()));
        fail("too little usable data", detail);
        holdAll(d);
        return _out;
    }

    for (int i = 0; i < 4; i++) {
        if (cmd.mode[i] == SpiralBeltMode::Pull) {
            if (_mode[i] != SpiralBeltMode::Pull) {
                _pulls[i].start(now, pos[i]);
            }
            const float adc = MovingPull::adcForKg(cmd.pullKg[i]);
            const int   pwm = _pulls[i].update(now, adc, cmd.pullSpeed[i], current[i], pos[i], _sweep.behind(i));
            if (_pulls[i].failed()) {
                fail(BELT_NAMES[i], _pulls[i].failure());
                holdAll(d);
                return _out;
            }
            _out.mode[i]    = SpiralBeltMode::Pull;
            _out.pullKg[i]  = cmd.pullKg[i];
            _out.pullAdc[i] = _pulls[i].targetAdc();  // with the running current
            _out.pwm[i]     = pwm;
        } else {
            _out.mode[i]    = SpiralBeltMode::Hold;
            _out.holdMm[i]  = cmd.holdMm[i];
            _out.holdPwm[i] = cmd.holdPwm[i];
            _out.pwm[i]     = 0;
        }
        _mode[i] = cmd.mode[i];
    }

    // Anchor estimates while moving, a slice per loop
    if (!_solving && now >= _nextSolve && _sweep.sampleCount() >= _cfg.minSamples) {
        _shape        = 0;
        _firstSamples = _sweep.sampleCount();
        _solving      = startEstimate(_sweep.sampleCount());
        if (!_solving) {
            _nextSolve = now + _cfg.resolveMs;
        }
    }
    if (_solving && _solver.run(_cfg.sliceSamples)) {
        _solving = false;
        if (!_frameKnown) {
            firstEstimate(now);
            return _out;
        }
        _nextSolve       = now + _cfg.resolveMs;
        const double rms = _solver.rms();
        if (std::isfinite(rms) && rms < 5.0) {
            _estimateRms   = rms;
            _estimatePlain = _solver.plainRms();
            _estimateAside = _solver.setAside();
            _estimates++;
            if (rms <= _cfg.acceptRmsMm) {
                useEstimate();
            }
            if (_sweep.laps() >= _cfg.abortAfterLaps && misfit()) {
                holdAll(d);
            }
        }
    }
    return _out;
}

// Whether the lengths fit no anchors at all, going by the solver's latest fit: then the run has failed
bool SpiralFindAnchors::misfit() {
    char detail[80];
    for (int i = 0; i < 4; i++) {
        if (_solver.recentSetAside(i) >= _cfg.abortBeltShare) {
            snprintf(detail, sizeof(detail), "%s no longer agrees with the other three (a slipping belt or a stuck arm)", BELT_NAMES[i]);
            fail("the belt lengths don't fit any anchor positions", detail);
            return true;
        }
    }
    if (_solver.plainRms() > _cfg.abortRmsMm) {
        snprintf(detail, sizeof(detail), "rms %.2f mm after %.1f laps", _solver.plainRms(), double(_sweep.laps()));
        fail("the belt lengths don't fit any anchor positions", detail);
        return true;
    }
    return false;
}

// From corner to corner of the frame in use. A guess has it right, whatever the frame's real shape is.
double SpiralFindAnchors::frameDiagonal() const {
    const double w = ((_params[2] - _params[0]) + _params[4]) / 2, h = (_params[1] + _params[3]) / 2;
    return std::sqrt(w * w + h * h);
}

// How much more 1 kg stretches a belt from the middle of the frame than it does on a Mini (mm)
float SpiralFindAnchors::extraStretchPerKg() const {
    const float belt = float(frameDiagonal() / 2) - _cfg.solver.armExtMm;
    return _cfg.solver.stretchPerKgPerMm * std::max(belt - _cfg.miniBeltMm, 0.0f);
}

float SpiralFindAnchors::firstRmsLimit() const {
    return _cfg.firstRmsMm + _cfg.firstRmsKg * extraStretchPerKg();
}

float SpiralFindAnchors::warnRmsLimit() const {
    return std::hypot(_cfg.warnRmsMm, _cfg.warnRmsKg * extraStretchPerKg());
}

bool SpiralFindAnchors::startEstimate(int samples) {
    SpiralSolverConfig sc = _cfg.solver;
    if (_sweep.laps() < _cfg.armTermsAfterLaps || !_frameKnown) {
        sc.tensionTerms = 0;
    }
    if (!_frameKnown) {
        // Far from the frame, readings that don't fit say how far: none of them may be set aside
        sc.longMm = sc.shortMm = 0;
    }
    if (_frameKnown) {
        _solver.configure(sc);
        return _solver.start(_buf, samples, _params, _cfg.onlineIterations);
    }
    // The guess's distance from the middle to a corner, in a wide, a square and a tall rectangle: the diagonal at 30, 45
    // and 60 degrees. (Numbers, not cos() and sin(): in double precision those are 5 KB of flash used nowhere else.)
    sc.rectangleWeight = _cfg.rectangleWeight;
    const double diagonal = frameDiagonal();
    const double w        = diagonal * (_shape == 0 ? 0.8660 : _shape == 1 ? 0.7071 : 0.5);
    const double h        = diagonal * (_shape == 0 ? 0.5 : _shape == 1 ? 0.7071 : 0.8660);
    double       start[SpiralSolver::MAX_PARAMS] = { 0, h, w, h, w };
    for (int i = 0; i < 5 && _shape == SHAPES; i++) {
        start[i] = _best[i];  // the best of the three once more, for its covariance
    }
    _solver.configure(sc);
    return _solver.start(_buf, samples, start, _cfg.firstIterations);
}

// Puts the solver's estimate to use, and lets the spiral grow when it can
void SpiralFindAnchors::useEstimate() {
    for (int i = 0; i < _solver.paramCount(); i++) {
        _params[i] = _solver.params()[i];
    }
    if (_sweep.setAnchors(_params)) {
        _used++;
    }
    mayGrow();
}

// The spiral may grow when the move error the solver predicts on the next ring is small enough
bool SpiralFindAnchors::mayGrow() {
    const float r     = _sweep.nextRho();
    double      worst = 0;
    for (int k = 0; k < RING_CHECKS; k++) {
        float x, y;
        _sweep.ringPoint(r, 6.28318531f * k / RING_CHECKS, x, y);
        worst = std::max(worst, _solver.predictedMoveSigma(x, y));
    }
    if (2 * _cfg.covInflate * worst < _cfg.gateMm) {
        _sweep.allowRho(r);
        return true;
    }
    return false;
}

// One of the fits for a frame that isn't known yet has finished: on to the next shape, or see whether the best will do
void SpiralFindAnchors::firstEstimate(unsigned long now) {
    const double cost = std::isfinite(_solver.cost()) ? _solver.cost() : 1e18;
    if (_shape == 0 || cost <= _bestCost || _shape == SHAPES) {
        _bestCost = cost;
        _bestRms  = cost < 1e18 ? _solver.rms() : 1e9;
        for (int i = 0; i < 5; i++) {
            _best[i] = _solver.params()[i];
        }
    }
    auto width = [](const double* p) { return ((p[2] - p[0]) + p[4]) / 2; };
    if (_shape < SHAPES) {
        _shapeCost[_shape]  = cost;
        _shapeWidth[_shape] = width(_solver.params());
    }
    if (++_shape <= SHAPES) {
        _solving = startEstimate(_firstSamples);
        return;
    }
    _nextSolve = now + _cfg.resolveMs / 2;

    // How far the sled has been each way, in the frame just fitted
    float ax[4] = { float(_best[0]), float(_best[2]), 0, float(_best[4]) }, ay[4] = { float(_best[1]), float(_best[3]), 0, 0 };
    float lowX = 1e9f, highX = -1e9f, lowY = 1e9f, highY = -1e9f;
    for (int i = 0; i < _firstSamples; i++) {
        float x = _buf[i].warmX, y = _buf[i].warmY;
        SpiralSolver::fitPosition(_buf[i].d, ax, ay, x, y);
        lowX  = std::min(lowX, x);
        highX = std::max(highX, x);
        lowY  = std::min(lowY, y);
        highY = std::max(highY, y);
    }
    bool good = _bestRms <= firstRmsLimit() && std::min(highX - lowX, highY - lowY) >= _cfg.firstSpreadMm;
    for (int k = 0; k < SHAPES; k++) {
        const bool different = std::fabs(_shapeWidth[k] - width(_best)) > 0.05 * std::fabs(width(_best));
        good                 = good && !(different && _shapeCost[k] < _cfg.rivalCost * _bestCost);
    }
    // Samples from a belt that went slack can fit a wrong frame well, but not firmly: how far off the solver thinks the
    // first ring could be tells them from good ones
    const float cx = (ax[0] + ax[1] + ax[2] + ax[3]) / 4, cy = (ay[0] + ay[1]) / 4, ring = _cfg.sweep.firstRing;
    double      unsure = 0;
    for (int k = 0; k < RING_CHECKS; k++) {
        const float at = 6.28318531f * k / RING_CHECKS;
        unsure         = std::max(unsure, _solver.predictedMoveSigma(cx + ring * std::cos(at), cy + ring * std::sin(at)));
    }
    good = good && unsure <= _cfg.firstSigma * ring;
    if (_bestRms < 5) {
        _estimateRms = _bestRms;
        _estimates++;
    }
    if (good && _sweep.setAnchors(_best)) {
        for (int i = 0; i < SpiralSolver::MAX_PARAMS; i++) {
            _params[i] = i < 5 ? _best[i] : 0.0;
        }
        _used++;
        _haveFrame  = true;
        _frameKnown = mayGrow();
    }
    if (_sweep.laps() >= _cfg.noFrameLaps && !_frameKnown) {
        if (_haveFrame) {
            _frameKnown = true;  // good fits all along: carry on
        } else {
            char detail[48];
            snprintf(detail, sizeof(detail), "rms %.2f mm after %.1f laps", _bestRms, double(_sweep.laps()));
            fail("the belt lengths don't fit any anchor positions", detail);
        }
    }
}

bool SpiralFindAnchors::finalSolve(int budget) {
    if (_status == Status::Swept) {
        _solver.configure(_cfg.solver);
        if (!_solver.start(_buf, _sweep.sampleCount(), _params, _cfg.finalIterations)) {
            fail("too few samples to fit");
            return true;
        }
        _status = Status::Solving;
    }
    if (_status != Status::Solving) {
        return true;
    }
    if (!_solver.run(budget)) {
        return false;
    }
    for (int i = 0; i < _solver.paramCount(); i++) {
        _params[i] = _solver.params()[i];
    }
    _finalRms       = _solver.rms();
    _finalPlain     = _solver.plainRms();
    _finalMax       = _solver.maxResidual();
    _finalAside     = _solver.setAside();
    for (int i = 0; i < 4; i++) {
        _finalLong[i] = _solver.tooLong(i);
    }
    _finalConverged = _solver.converged();
    _finalCost      = _solver.cost();
    if (!misfit()) {
        _status = Status::Done;
    }
    return true;
}

// The samples hold distances in the XY plane. What was measured is the belt from the arm to the anchor, which is the long
// side of a triangle with the height: with another height, the same belt spans another distance.
void SpiralFindAnchors::changeHeights(const float from[4], const float to[4]) {
    const float arm = _cfg.solver.armExtMm;
    for (int k = 0; k < _sweep.sampleCount(); k++) {
        for (int i = 0; i < 4; i++) {
            const float span = _buf[k].d[i] - arm;
            _buf[k].d[i]     = arm + sqrtf(std::max(1.0f, span * span + from[i] * from[i] - to[i] * to[i]));
        }
    }
}

bool SpiralFindAnchors::tryHeights(const float now[4], const float (*sets)[4], int count, int budget) {
    if (_status != Status::Done || _finalCost <= 0) {
        return true;
    }
    if (_heightSet < 0) {
        _heightSet  = 0;
        _heightSets = std::min(count, MAX_HEIGHT_SETS);
    } else if (_heightSet < _heightSets) {
        if (!_solver.run(budget)) {
            return false;
        }
        _heightsCost[_heightSet] = _solver.cost() / _finalCost;
        changeHeights(sets[_heightSet++], now);
    }
    if (_heightSet >= _heightSets) {
        return true;
    }
    changeHeights(now, sets[_heightSet]);
    _solver.start(_buf, _sweep.sampleCount(), _params, _cfg.finalIterations);
    return false;
}

int SpiralFindAnchors::bestHeights() const {
    int best = 0;
    for (int k = 1; k < _heightSets; k++) {
        best = _heightsCost[k] < _heightsCost[best] ? k : best;
    }
    return best;
}
