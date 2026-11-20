// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#include "BeltPull.h"

#include <algorithm>
#include <cmath>

void BeltPull::start(unsigned long now, float targetAdc, float pos, float refPos) {
    _phase       = Phase::Release;
    _failure     = "";
    _target      = targetAdc;
    _pwm         = 0;
    _command     = RELEASE_PWM;
    _refPos      = refPos;
    _releaseFrom = pos;
    _pullFrom    = pos;
    _takenUp     = false;
    _lastPos     = pos;
    _speed       = 0;
    _phaseStart  = now;
    _lastTick    = now;
    _stableSince = 0;
    _deadSince   = 0;
    _weakSince   = 0;
    _overTicks   = 0;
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

    if (_phase == Phase::Release) {
        if (pos - _releaseFrom >= RELEASE_MM || now - _phaseStart >= RELEASE_MS) {
            _phase        = Phase::Pull;
            _phaseStart   = now;
            _pullFrom     = pos;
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
    if (!_takenUp && _pullFrom - pos >= TAKEUP_MM) {
        _takenUp = true;
    }
    if (_progressPos - pos >= PROGRESS_MM) {
        _progressPos  = pos;
        _progressTime = now;
    }
    bool  moving = std::fabs(_speed) > MOVING_MM_S;
    float delta  = GAIN * (_target - current);
    if (!_takenUp) {
        delta = std::max(delta, PWM_RISE);  // the belt hasn't come in yet: keep raising the PWM until it does
    }
    delta    = std::max(-PWM_FALL, std::min(delta, moving ? 0.0f : PWM_RISE));
    _pwm     = std::max(0.0f, std::min(PWM_MAX, _pwm + delta));
    _command = -int(_pwm + 0.5f);

    if (!_takenUp && now - _progressTime > TAKEUP_TIMEOUT_MS) {
        return fail("belt did not come in");
    }

    if (_takenUp && onTarget(current) && std::fabs(_speed) < STILL_MM_S) {
        if (_stableSince == 0) {
            _stableSince = now;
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
