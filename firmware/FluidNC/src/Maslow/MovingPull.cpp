// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#include "MovingPull.h"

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
    _running     = true;
    _primed      = false;
    _overLatched = false;
    _latchedAt   = now;
    _latchPos    = pos;
    _latchHold   = RETRY_MS / 2;  // doubled at each latch: the first wait is RETRY_MS
    _nudge       = 0;
    _stallTicks  = 0;
    _standingSince = 0;
    _failure     = nullptr;
    _pwm         = 0;
    _trim        = 0;
    _command     = 0;
    _shortest    = pos;
    _target      = 0;  // taken from the first target given
    _targetUsed  = 0;
    _lastPos     = pos;
    _speed       = 0;
    _follow        = 0;
    _onTarget    = false;
    _overTicks   = 0;
    _lastTick    = now - TICK_MS;  // act on the first update
    _deadSince   = 0;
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
    if (pos - _shortest > PAYOUT_LIMIT_MM) {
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
    _target   = _primed ? _target + std::max(-TARGET_SLEW_ADC, std::min(TARGET_SLEW_ADC, targetAdc - _target)) : targetAdc;
    // At speed, part of the current only turns the gearbox: add it, for the speed the belt really has (never more
    // than the path expects, so a belt that runs ahead isn't driven harder still)
    targetAdc   = _target + _runAdcPerMmS * std::max(0.0f, std::min(_speed, std::max(0.0f, speedMmS)));
    _targetUsed = targetAdc;

    // While a standing belt is nudged its current is wanted that much higher: otherwise the trim takes the nudge
    // straight back out to hold the stalled motor on its target, and the belt stands for good (a Mini, 2026-11-24: a
    // belt planned at 4.5 kg stood for 8 s on exactly its target current while the sled moved on, 55 mm slack)
    const float nudgeAdc = std::min(_nudge * ADC_PER_PWM, std::max(0.0f, NUDGE_CEIL_ADC - targetAdc));
    const float error    = targetAdc + nudgeAdc - current;
    if (_primed) {
        const float delta = std::max(-TRIM_FALL, std::min(TRIM_RISE, GAIN * error));
        _trim             = std::max(-TRIM_MAX, std::min(TRIM_MAX, _trim + delta));
    }
    _primed = true;
    // The current only shows the belt tension while the motor turns: stalled, it follows the PWM. So only a turning
    // belt that is looser than wanted is driven in at the speed the path needs (to catch up). Otherwise the speed
    // feed-forward follows how fast the belt really comes in, so a belt that has stopped isn't driven harder.
    const bool turning = _speed > TURNING_MM_S;
    const bool behind  = behindMm > BEHIND_MM;
    float      follow  = std::max(0.0f, speedMmS);
    if (!turning || current >= targetAdc) {
        // Down a step at a time, not at once: the tick after a step up in PWM reads a burst of current whatever the
        // tension, and dropping the whole feed-forward on that reading, then restoring it on the next, flipped the
        // PWM between ~200 and ~30 every tick while the belt crawled and went slack (a Mini, 2026-11-24: 27 mm)
        const float measured = std::min(follow, std::max(0.0f, _speed) + FOLLOW_MARGIN_MM_S);
        follow               = std::max(measured, std::min(follow, _follow - FOLLOW_FALL_MM_S));
    }
    // And up a step at a time, for the same reason: a belt that starts turning below its target would otherwise get
    // the whole feed-forward in one tick, and the burst that follows reads as far too tight
    follow = std::min(follow, _follow + FOLLOW_RISE_MM_S);
    // Much too tight: the speed feed-forward is taken off until a turning belt is looser than wanted again
    const float wanted = targetAdc + nudgeAdc;
    if (current > std::max(OVER_TARGET * wanted, wanted + OVER_MIN_ADC)) {
        if (!_overLatched) {
            _latchedAt = now;
            _latchPos  = pos;
            _latchHold = std::min(2 * _latchHold, 8 * RETRY_MS);
        }
        _overLatched = true;
    } else if (current < targetAdc && (turning || behind || now - _latchedAt > _latchHold)) {
        // Released once the belt turns freely again, once the sled has moved on without it, or after a wait. A stalled
        // motor's current says nothing about the belt, so without the wait a belt the latch has just stopped would stay
        // stopped for good while the sled moves on and it goes slack (a Mini, 2026-11-23: 5.5 s, 35 mm). If the sled really
        // has stopped, each retry tightens the belt by one breakaway, so the wait doubles each time until the belt has come
        // in again.
        _overLatched = false;
    }
    if (behind || pos < _latchPos - RETRY_RESET_MM) {
        _latchHold = RETRY_MS;
    }
    if (_overLatched) {
        // Quickly, but still not in one tick: all of it back at the release would be the largest step up there is
        follow = std::min(follow, std::max(0.0f, _follow - LATCH_FALL_MM_S));
        _trim  = std::min(_trim, 0.0f);
    }
    _follow             = follow;
    const float ffSpeed = _pwmPerMmS * follow;
    // Standing still although the path expects it in: nudge it over its breakaway
    if (turning || _overLatched || speedMmS < NUDGE_SPEED_MM_S) {
        _stallTicks = 0;
        _nudge      = std::max(0.0f, _nudge - 5.0f);
    } else if (++_stallTicks > NUDGE_AFTER_TICKS || behind) {
        _nudge = std::min(NUDGE_MAX, _nudge + (behind ? NUDGE_BEHIND : 1.0f));
    }
    _pwm      = std::max(0.0f, std::min(PWM_MAX, targetAdc / ADC_PER_PWM + ffSpeed + _trim + _nudge));
    _command  = -int(_pwm + 0.5f);
    // A belt that stands still when it should be coming in is not on target, whatever its current says
    const bool standing = _stallTicks > NUDGE_AFTER_TICKS;
    _onTarget           = !standing && std::fabs(targetAdc - current) <= ON_TARGET * targetAdc;
    if (!standing) {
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
