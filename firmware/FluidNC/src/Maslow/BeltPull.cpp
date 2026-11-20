// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#include "BeltPull.h"

#include <algorithm>
#include <cmath>

void BeltPull::start(unsigned long now, float targetAdc, float pos, float refPos, bool holdWhenTight) {
    _holdWhenTight = holdWhenTight;
    _phase         = Phase::Release;
    _failure     = "";
    _target      = targetAdc;
    _pwm         = 0;
    _command     = RELEASE_PWM;
    _refPos      = refPos;
    _releaseFrom = pos;
    _farthest      = pos;
    _takenUp     = false;
    _takeUpMm      = TAKEUP_MM;
    _takeUpCap     = TAKEUP_CAP * targetAdc;
    _spinMs        = 0;
    _winding       = false;
    _woundMm       = 0;
    _lastPos     = pos;
    _speed       = 0;
    _phaseStart  = now;
    _lastTick    = now;
    _stableSince = 0;
    _deadSince   = 0;
    _weakSince   = 0;
    _overTicks   = 0;
}

void BeltPull::setTarget(unsigned long now, float targetAdc, float pos, float takeUpMm, float takeUpCap) {
    _target        = targetAdc;
    _takenUp       = false;
    _farthest      = pos;
    _takeUpMm      = takeUpMm;
    _takeUpCap     = takeUpCap;
    _spinMs        = 0;
    _winding       = false;
    _woundMm       = 0;
    _holdWhenTight = false;
    _stableSince   = 0;
    _progressTime  = now;
    _weakSince     = 0;
    if (_phase == Phase::Hold) {
        _phase      = Phase::Pull;
        _phaseStart = now;
        _command    = -int(_pwm + 0.5f);
    }
}

int BeltPull::fail(const char* why) {
    _phase       = Phase::Failed;
    _failure     = why;
    _command     = 0;
    _stableSince = 0;
    return 0;
}

bool BeltPull::onTarget(float current) const {
    return std::fabs(current - _target) <= std::max(40.0f, 0.1f * _target);
}

int BeltPull::update(unsigned long now, float current, float pos) {
    if (_phase == Phase::Idle || _phase == Phase::Failed) {
        return 0;
    }
    // Checked on every call: the release must never walk the belt out
    if (pos - _refPos > PAYOUT_LIMIT_MM) {
        return fail("belt paid out");
    }
    if (now - _lastTick < TICK_MS) {
        return _command;
    }
    float dt  = (now - _lastTick) / 1000.0f;
    _lastTick = now;
    _speed    = SPEED_ALPHA * (pos - _lastPos) / dt + (1 - SPEED_ALPHA) * _speed;
    _lastPos  = pos;

    if (current > OVER_ADC) {
        if (++_overTicks >= OVER_TICKS) {
            return fail("over current");
        }
    } else {
        _overTicks = 0;
    }

    if (_phase == Phase::Hold) {  // motor off, the gearbox holds the belt; only the pay-out check above runs
        _command = 0;
        return 0;
    }

    if (_phase == Phase::Release) {
        if (pos - _releaseFrom >= RELEASE_MM || now - _phaseStart >= RELEASE_MS) {
            _phase        = Phase::Pull;
            _phaseStart   = now;
            _farthest     = pos;
            _progressPos  = pos;
            _progressTime = now;
            _pwm          = std::min(PWM_MAX, 0.6f * _target / ADC_PER_PWM);  // a little under the stall PWM
            _command      = -int(_pwm + 0.5f);
        } else {
            _command = RELEASE_PWM;
        }
        return _command;
    }

    // Pull: integral control of the PWM on the current; never raised while the belt moves
    _farthest = std::max(_farthest, pos);
    if (!_takenUp && (_farthest - pos >= _takeUpMm || (_takeUpCap > 0 && current >= _takeUpCap && std::fabs(_speed) < STILL_MM_S))) {
        _takenUp = true;
    }
    _progressPos = std::max(_progressPos, pos);  // a belt dragged out and coming back in is making progress too
    if (_progressPos - pos >= PROGRESS_MM) {
        _progressPos  = pos;
        _progressTime = now;
    }
    // Turning freely while the encoder stands still: winding in slack inside the arm
    bool spinning = _pwm >= SPIN_MIN_PWM && current < SPIN_ADC_PER_PWM * _pwm && current >= DEAD_ADC && std::fabs(_speed) < STILL_MM_S;
    if (spinning) {
        _spinMs += (unsigned long)(dt * 1000);
        _woundMm += 46.0f * std::max(0.0f, _pwm - 75) / (1023 - 75) * dt;
        if (_woundMm > WIND_LIMIT_MM) {
            return fail("too much slack inside the arm");
        }
        if (_spinMs > SPIN_LIMIT_MS) {
            return fail("belt did not come in");
        }
        _progressTime = now;
    }
    if (spinning && !_takenUp) {
        _winding = true;
    } else if (_winding) {  // the hidden slack has run out (or the belt is coming in where the encoder sees it)
        _winding = false;
        _pwm     = std::min(_pwm, std::max(20.0f, 0.6f * _target / ADC_PER_PWM));
    }
    float cap    = _winding ? PWM_WIND_MAX : PWM_MAX;
    float rise   = _winding ? PWM_WIND_RISE : PWM_RISE;
    bool  moving = std::fabs(_speed) > MOVING_MM_S;
    float delta  = GAIN * (_target - current);
    if (!_takenUp && (_takeUpCap <= 0 || current < _takeUpCap)) {
        delta = std::max(delta, rise);  // the belt hasn't come in yet: keep raising the PWM until it does
    }
    delta    = std::max(-PWM_FALL, std::min(delta, moving ? 0.0f : rise));
    _pwm     = std::max(0.0f, std::min(cap, _pwm + delta));
    _command = -int(_pwm + 0.5f);

    if (!_takenUp && now - _progressTime > TAKEUP_TIMEOUT_MS) {
        return fail("belt did not come in");
    }

    if (_takenUp && onTarget(current) && std::fabs(_speed) < STILL_MM_S) {
        if (_stableSince == 0) {
            _stableSince = now;
        }
        if (_holdWhenTight && now - _stableSince >= HOLD_STILL_MS) {
            _phase   = Phase::Hold;
            _command = 0;
            return 0;
        }
    } else {
        _stableSince = 0;
    }

    if (_pwm >= DEAD_PWM && current < DEAD_ADC) {
        if (_deadSince == 0) {
            _deadSince = now;
        } else if (now - _deadSince > DEAD_MS) {
            return fail("no motor current");
        }
    } else {
        _deadSince = 0;
    }

    // Full PWM, well short of the target, and the belt is not coming in either (reeling in slack draws little current)
    if (_pwm >= PWM_MAX && current < 0.7f * _target && now - _progressTime > WEAK_MS) {
        if (_weakSince == 0) {
            _weakSince = now;
        } else if (now - _weakSince > WEAK_MS) {
            return fail("target current not reached");
        }
    } else {
        _weakSince = 0;
    }

    if (now - _progressTime > SETTLE_TIMEOUT_MS || now - _phaseStart > PULL_LIMIT_MS) {
        return fail("did not settle");
    }
    return _command;
}

void BeltPullGroup::start(unsigned long now, const float target[N], const float pos[N], const float refPos[N]) {
    _stage  = 1;
    _failed = -1;
    for (int i = 0; i < N; i++) {
        _pull[i]  = target[i] > 0;
        _final[i] = target[i];
        if (_pull[i]) {
            float takeUp = std::min(target[i], std::max(STAGE1_MIN_ADC, STAGE1_FRACTION * target[i]));
            _belt[i].start(now, takeUp, pos[i], refPos[i], true);
        }
    }
}

bool BeltPullGroup::update(unsigned long now, const float current[N], const float pos[N], int command[N]) {
    if (_failed >= 0 || _stage == 0) {
        return false;
    }
    for (int i = 0; i < N; i++) {
        if (!_pull[i]) {
            continue;
        }
        command[i] = _belt[i].update(now, current[i], pos[i]);
        if (_belt[i].failed()) {
            _failed = i;
            for (int j = 0; j < N; j++) {
                if (_pull[j]) {
                    command[j] = 0;
                }
            }
            return false;
        }
    }
    if (_stage == 1) {
        for (int i = 0; i < N; i++) {
            if (_pull[i] && _belt[i].phase() != BeltPull::Phase::Hold) {
                return false;
            }
        }
        for (int i = 0; i < N; i++) {  // every belt is tight and holding: pull them all to their targets together
            if (_pull[i]) {
                _belt[i].setTarget(now, _final[i], pos[i], STAGE2_TAKEUP_MM, STAGE2_CAP * _final[i]);
                command[i] = _belt[i].command();
            }
        }
        _stage = 2;
        return false;
    }
    for (int i = 0; i < N; i++) {
        if (_pull[i]) {
            unsigned long since = _belt[i].stableSince();
            if (since == 0 || now - since < STILL_MS) {
                return false;
            }
        }
    }
    return true;
}
