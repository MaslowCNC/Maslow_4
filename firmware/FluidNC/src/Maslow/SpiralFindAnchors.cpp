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
    _cfg.sweep.holdPwmPerMmS = MovingPull::PWM_PER_REV_S / std::max(_cfg.beltPerRevMm, 1.0f);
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
    _estimateRms    = 0;
    _finalRms       = 0;
    _finalMax       = 0;
    _finalConverged = false;
    _failure        = "";
    _status         = Status::Running;
    holdAll(d);
}

void SpiralFindAnchors::holdAll(const float d[4]) {
    for (int i = 0; i < 4; i++) {
        _out.mode[i]    = SpiralBeltMode::Hold;
        _out.holdMm[i]  = d[i];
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
            const int   pwm = _pulls[i].update(now, adc, cmd.pullSpeed[i], current[i], pos[i]);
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
            _out.mode[i]   = SpiralBeltMode::Hold;
            _out.holdMm[i] = cmd.holdMm[i];
            _out.pwm[i]    = 0;
        }
        _mode[i] = cmd.mode[i];
    }

    // Anchor estimates while moving, a slice per loop
    if (!_solving && now >= _nextSolve && _sweep.sampleCount() >= _cfg.minSamples) {
        SpiralSolverConfig sc = _cfg.solver;
        if (_sweep.laps() < _cfg.armTermsAfterLaps) {
            sc.tensionTerms = 0;
        }
        _solver.configure(sc);
        _solving = _solver.start(_buf, _sweep.sampleCount(), _params, _cfg.onlineIterations);
        if (!_solving) {
            _nextSolve = now + _cfg.resolveMs;
        }
    }
    if (_solving && _solver.run(_cfg.sliceSamples)) {
        _solving         = false;
        _nextSolve       = now + _cfg.resolveMs;
        const double rms = _solver.rms();
        if (std::isfinite(rms) && rms < 5.0) {
            _estimateRms = rms;
            _estimates++;
            if (rms <= _cfg.acceptRmsMm) {
                for (int i = 0; i < _solver.paramCount(); i++) {
                    _params[i] = _solver.params()[i];
                }
                _sweep.setAnchors(_params);

                // Grow when the move error predicted on the next ring is small enough
                const float r     = _sweep.nextRho();
                double      worst = 0;
                for (int k = 0; k < RING_CHECKS; k++) {
                    float x, y;
                    _sweep.ringPoint(r, 6.28318531f * k / RING_CHECKS, x, y);
                    worst = std::max(worst, _solver.predictedMoveSigma(x, y));
                }
                if (2 * _cfg.covInflate * worst < _cfg.gateMm) {
                    _sweep.allowRho(r);
                }
            }

            if (_sweep.laps() >= _cfg.abortAfterLaps && rms > _cfg.abortRmsMm) {
                char detail[48];
                snprintf(detail, sizeof(detail), "rms %.2f mm after %.1f laps", rms, double(_sweep.laps()));
                fail("the belt lengths don't fit any anchor positions", detail);
                holdAll(d);
            }
        }
    }
    return _out;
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
    _finalMax       = _solver.maxResidual();
    _finalConverged = _solver.converged();
    _status         = Status::Done;
    return true;
}
