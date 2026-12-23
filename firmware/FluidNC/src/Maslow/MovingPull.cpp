// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#include "MovingPull.h"

#include "../Kinematics/BeltGeometry.h"

#include <algorithm>
#include <cmath>

namespace {
    constexpr float PULL_TABLE_KG[]  = { 0.0f, 12.0f, 15.0f, 16.4f, 20.3f, 25.9f };
    constexpr float PULL_TABLE_ADC[] = { 260, 1000, 1200, 1600, 2000, 2400 };
    constexpr int   PULL_TABLE_SIZE  = sizeof(PULL_TABLE_KG) / sizeof(PULL_TABLE_KG[0]);
}

float MovingPull::adcForKg(float kg) {
    if (kg <= PULL_TABLE_KG[0]) {
        return PULL_TABLE_ADC[0];
    }
    for (int i = 1; i < PULL_TABLE_SIZE; i++) {
        if (kg <= PULL_TABLE_KG[i]) {
            float f = (kg - PULL_TABLE_KG[i - 1]) / (PULL_TABLE_KG[i] - PULL_TABLE_KG[i - 1]);
            return PULL_TABLE_ADC[i - 1] + f * (PULL_TABLE_ADC[i] - PULL_TABLE_ADC[i - 1]);
        }
    }
    return PULL_TABLE_ADC[PULL_TABLE_SIZE - 1];
}

void MovingPull::setBeltPerRev(float mmPerRev) {
    if (mmPerRev > 1) {
        _pwmPerMmS    = PWM_PER_REV_S / mmPerRev;
        _runAdcPerMmS = RUN_ADC_PER_REV_S / mmPerRev;
    }
}

void MovingPull::start(unsigned long now, float pos) {
    MovingPull fresh;
    fresh._adcPerPwm    = _adcPerPwm;
    fresh._pwmPerMmS    = _pwmPerMmS;
    fresh._runAdcPerMmS = _runAdcPerMmS;
    fresh._running      = true;
    fresh._shortest     = pos;
    fresh._lastPos      = pos;
    fresh._lastTick     = now - TICK_MS;  // act on the first update
    *this               = fresh;
}

int MovingPull::fail(const char* why) {
    _failure  = why;
    _running  = false;
    _command  = 0;
    _pwm      = 0;
    _onTarget = false;
    return 0;
}

int MovingPull::update(unsigned long now, float targetAdc, float speedMmS, float current, float pos, float behindMm) {
    if (!_running) {
        return 0;
    }
    if (now - _lastTick < TICK_MS) {
        return _command;
    }
    const float dt = (now - _lastTick) / 1000.0f;
    _lastTick      = now;
    _speed += SPEED_ALPHA * ((_lastPos - pos) / dt - _speed);
    _lastPos = pos;

    _shortest = std::min(_shortest, pos);
    if (pos - _shortest > PAYOUT_LIMIT_MM + PAYOUT_LIMIT_KG * BeltGeometry::BELT_STRETCH_PER_KG * std::max(pos, 0.0f)) {
        return fail("pulled out while reeling in");
    }

    if (current > OVER_ADC) {
        if (++_overTicks >= OVER_TICKS) {
            return fail("motor current too high");
        }
    } else {
        _overTicks = 0;
    }

    // Move the target in steps small enough not to let the gearbox slide
    _target = _primed ? _target + std::max(-TARGET_SLEW_ADC, std::min(TARGET_SLEW_ADC, targetAdc - _target)) : targetAdc;
    // At speed, part of the current only turns the gearbox: add it, for the speed the belt really has (never more
    // than the path expects, so a belt that runs ahead isn't driven harder still)
    speedMmS           = std::max(0.0f, speedMmS);
    const float own    = std::max(0.0f, _speed);
    const float wanted = _target + _runAdcPerMmS * std::min(own, speedMmS);
    _targetUsed        = wanted;

    // The speed to drive for: the path's, or faster for a slack belt, and part of the way from there to the belt's own. A
    // step at a time, because a step up in PWM shows as a burst of current whatever the tension
    const bool  behind = behindMm > BEHIND_MM;
    const float expect = speedMmS + (behind ? std::min(CATCH_UP_MM_S, CATCH_UP_PER_S * (behindMm - BEHIND_MM)) : 0.0f);
    const float drive  = expect + OWN_SPEED * (own - expect);
    _drive             = std::max(_drive - DRIVE_FALL_MM_S, std::min(_drive + DRIVE_RISE_MM_S, drive));

    // Standing still although the path expects it in: nudge it over its breakaway
    const bool turning  = own > TURNING_MM_S;
    const bool standing = speedMmS >= NUDGE_SPEED_MM_S && (!turning || (behind && own < CRAWL * expect));
    _standTicks         = standing ? _standTicks + 1 : 0;
    if (!standing) {
        _nudge = std::max(0.0f, _nudge - NUDGE_FALL_ADC);
    } else if (behind || _standTicks > NUDGE_AFTER_TICKS) {
        const float room = std::max(0.0f, NUDGE_CEIL_ADC - HEADROOM_ADC - wanted);
        _nudge           = behind ? std::min(room, _nudge + NUDGE_BEHIND_ADC) : std::min(std::min(room, NUDGE_MAX_ADC), _nudge + NUDGE_ADC);
    }

    // The current is an average over the last few ticks, so it goes with the PWM of those
    float past = 0;
    for (float p : _past) {
        past += p / PAST_TICKS;
    }
    // Stalled, the current follows the PWM and says nothing about the tension, so the trim learns only from a belt that turns;
    // but it says what the motor draws per count
    _stillTicks = turning ? 0 : _stillTicks + 1;
    if (_primed && !standing) {
        _trim = std::max(-TRIM_MAX, std::min(TRIM_MAX, _trim + GAIN * (wanted - current)));
    }
    if (_stillTicks > STALLED_TICKS && past >= LEARN_PWM) {
        _adcPerPwm += LEARN * (std::max(ADC_PER_PWM_MIN, std::min(ADC_PER_PWM_MAX, current / past)) - _adcPerPwm);
    }
    const float pwm = (wanted + _nudge) / _adcPerPwm + _pwmPerMmS * _drive + _trim;

    // What the current would be with that much PWM: _adcPerPwm for each count over what the motor's speed takes. That speed
    // shows at once in the motor's own voltage and current, long before the encoder and its smoothing have it
    _turnPwm         = _primed ? _turnPwm + 0.5f * ((past - current / _adcPerPwm) - _turnPwm) : 0;
    const float over = current - (wanted + _nudge + FOLD_FROM_ADC);
    const float keep = std::max(0.0f, std::min(1.0f, 1 - over / FOLD_ADC));
    float       most = std::min(PWM_MAX, (wanted + _nudge + HEADROOM_ADC) / _adcPerPwm + keep * std::max(0.0f, _turnPwm));
    if (_primed) {
        most = std::min(most, std::max(_pwm, (wanted + _nudge) / _adcPerPwm) + PWM_RISE);
    }
    _pwm     = std::max(0.0f, std::min(pwm, most));
    _command = -int(_pwm + 0.5f);
    for (int i = PAST_TICKS - 1; i > 0; i--) {
        _past[i] = _past[i - 1];
    }
    _past[0] = _pwm;
    _primed  = true;

    // A belt that stands still when it should be coming in is not on target, whatever its current says
    const bool stands = !turning && _standTicks > NUDGE_AFTER_TICKS;
    _onTarget         = !stands && std::fabs(wanted - current) <= ON_TARGET * wanted;
    if (!stands) {
        _standingSince = 0;
    } else if (_standingSince == 0) {
        _standingSince = now;
    } else if (now - _standingSince > STANDING_FAIL_MS) {
        return fail("stands still instead of reeling in");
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
    return _command;
}
