// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#include "SpiralSweep.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {
    constexpr float TWO_PI           = 6.28318531f;
    constexpr float MIN_SPEED        = 1.0f;                        // mm/s at the very start and end of a segment
    const char      BELT_NAMES[4][3] = { "TL", "TR", "BL", "BR" };  // not pointers: a pointer table lands in RAM

    void anchorsOf(const double* a, float ax[4], float ay[4]) {
        ax[0] = float(a[0]);
        ay[0] = float(a[1]);
        ax[1] = float(a[2]);
        ay[1] = float(a[3]);
        ax[2] = 0;
        ay[2] = 0;
        ax[3] = float(a[4]);
        ay[3] = 0;
    }

    // T_i u_i + T_j u_j = (fx, fy). False when the two belts are within ~3 degrees of being in line.
    bool solve2(float uix, float uiy, float ujx, float ujy, float fx, float fy, float& ti, float& tj) {
        const float det = uix * ujy - uiy * ujx;
        if (std::fabs(det) < 0.05f) {
            return false;
        }
        ti = (fx * ujy - fy * ujx) / det;
        tj = (uix * fy - uiy * fx) / det;
        return true;
    }
}

const char* SpiralSweep::lossName(Loss why) {
    switch (why) {
        case Loss::ThreeHeld:
            return "three belts held";
        case Loss::NoPlan:
            return "no tension plan";
        case Loss::Ramp:
            return "starting or stopping";
        case Loss::TakeUp:
            return "belts taking up";
        case Loss::Slack:
            return "a pulling belt not keeping up";
        case Loss::Current:
            return "current off target";
        case Loss::Lag:
            return "held belts lagging";
        case Loss::Waiting:
            return "waiting for the sled";
        default:
            return "none";
    }
}

SpiralSweep::Loss SpiralSweep::mainLoss() const {
    Loss worst = Loss::None;
    long most  = 0;
    for (int i = 1; i < int(Loss::COUNT); i++) {
        if (_lost[i] > most) {
            most  = _lost[i];
            worst = Loss(i);
        }
    }
    return worst;
}

void SpiralSweep::configure(const SpiralSweepConfig& config) {
    _cfg   = config;
    _phase = Phase::Idle;
}

void SpiralSweep::ringPoint(float rho, float theta, float& x, float& y) const {
    x = _cfg.centerX + rho * _cfg.halfWidth * std::cos(theta);
    y = _cfg.centerY + rho * _cfg.halfHeight * std::sin(theta);
}

void SpiralSweep::begin(unsigned long now, const float d[4], const double anchors[5], SpiralSample* buffer, int capacity) {
    for (int i = 0; i < 5; i++) {
        _a[i] = _aTarget[i] = anchors[i];
    }
    float ax[4], ay[4];
    anchorsOf(_a, ax, ay);
    float x = (ax[0] + ax[1] + ax[2] + ax[3]) / 4, y = (ay[0] + ay[1] + ay[2] + ay[3]) / 4;
    SpiralSolver::fitPosition(d, ax, ay, x, y);
    _x = _px = x;
    _y = _py = y;
    _fx      = x;
    _fy      = y;

    _buf   = buffer;
    _cap   = buffer ? std::max(capacity, 0) : 0;
    _count = 0;

    const float minHalf = std::max(std::min(_cfg.halfWidth, _cfg.halfHeight), 1.0f);
    _rho0               = std::min(std::max(_cfg.firstRing / minHalf, 0.05f), 0.6f);
    // Out to the outer ring in outLaps, then the rest of the laps on the outer ring: that is where the readings say
    // most about the anchors (the middle says next to nothing). Half of them each way when it goes out and back.
    const float outLaps  = std::max(_cfg.outLaps, 0.25f);
    const float ringLaps = std::max(float(_cfg.turns) - outLaps, 1.0f);
    _ringEach            = _cfg.outAndBack ? ringLaps / 2 : ringLaps;
    _ringTotal           = 0;
    _pitch               = (1 - _rho0) / outLaps;
    _theta              = -TWO_PI / 4;  // start at the bottom of the first ring, heading +x (anticlockwise)
    _rho                = _rho0;
    _backTheta          = 0;
    _heldTheta          = 0;
    _forced             = 0;
    _laps               = 0;
    _rhoAllowed         = std::min(1.0f, _rho0 + 2 * _cfg.growStep);

    _start = _last = now;
    _t             = 0;
    _pathMm        = 0;
    _movingTicks = _keptTicks = 0;
    for (long& n : _lost) {
        n = 0;
    }
    _failure  = "";
    _segDist  = 0;
    _speedNow = 0;
    _rolesSet   = false;
    _feed       = 1;
    _waitSince  = 0;
    _heldBefore = 0;
    _wn         = 0;
    _wLen     = 0;
    for (int i = 0; i < 4; i++) {
        _pull[i]          = false;
        _offset[i]        = 0;
        _holdErrSince[i]  = 0;
        _dLast[i]         = d[i];
        _vOut[i]          = 0;
        _slip[i]          = 0;
        _boost[i]         = 0;
        _plan[i]          = _cfg.tensionKg;
        _Dprev[i]         = std::hypot(x - ax[i], y - ay[i]);
        _cmd.mode[i]      = SpiralBeltMode::Hold;
        _cmd.holdMm[i]    = d[i];
        _cmd.pullKg[i]    = 0;
        _cmd.pullSpeed[i] = 0;
    }

    float sx, sy;
    ringPoint(_rho0, _theta, sx, sy);
    startLine(sx, sy, Phase::LeadIn);
    if (_lLen > 1e-3f) {
        _vx = (_lx1 - _lx0) / _lLen;
        _vy = (_ly1 - _ly0) / _lLen;
    }
}

void SpiralSweep::startLine(float x1, float y1, Phase phase) {
    _lx0     = _x;
    _ly0     = _y;
    _lx1     = x1;
    _ly1     = y1;
    _lLen    = std::hypot(x1 - _x, y1 - _y);
    _lPos    = 0;
    _phase   = phase;
    _segDist = 0;
}

void SpiralSweep::setAnchors(const double anchors[5]) {
    for (int i = 0; i < 5; i++) {
        _aTarget[i] = anchors[i];
    }
}

float SpiralSweep::nextRho() const {
    return std::min(1.0f, _rhoAllowed + _cfg.growStep);
}

void SpiralSweep::allowRho(float rho) {
    _rhoAllowed = std::max(_rhoAllowed, std::min(1.0f, rho));
}

// Path length to the next stop (a corner or the turn back), for slowing down in time
float SpiralSweep::segmentRemaining(float dpdth) const {
    switch (_phase) {
        case Phase::LeadIn:
        case Phase::LeadOut:
            return _lLen - _lPos;
        case Phase::Ring:
            return _ringLeft * dpdth;
        case Phase::Back:
            return std::max(0.0f, _ringTotal - _backTheta) * dpdth;
        default:
            return 1e9f;  // the way out runs straight into the outer ring
    }
}

float SpiralSweep::pathSpeed(float dpdth) const {
    const float a = std::max(_cfg.accel, 1.0f);
    float       v = _cfg.speed;
    v             = std::min(v, std::sqrt(2 * a * _segDist + MIN_SPEED * MIN_SPEED));
    v             = std::min(v, std::sqrt(2 * a * segmentRemaining(dpdth) + MIN_SPEED * MIN_SPEED));
    return std::min(v, _cfg.speed * _feed);  // no faster than the sled is following
}

void SpiralSweep::advance(float ds) {
    switch (_phase) {
        case Phase::LeadIn:
        case Phase::LeadOut: {
            _lPos         = std::min(_lLen, _lPos + ds);
            const float f = _lLen > 0 ? _lPos / _lLen : 1;
            _x            = _lx0 + f * (_lx1 - _lx0);
            _y            = _ly0 + f * (_ly1 - _ly0);
            if (_lPos >= _lLen) {
                if (_phase == Phase::LeadIn) {
                    _phase   = Phase::Out;  // the corner into the spiral: it stopped here
                    _segDist = 0;
                } else {
                    _phase = Phase::Done;
                }
            }
            return;
        }
        case Phase::Out:
        case Phase::Ring:
        case Phase::Back: {
            const float dpdth =
                std::max(std::hypot(_rho * _cfg.halfWidth * std::sin(_theta), _rho * _cfg.halfHeight * std::cos(_theta)), 1e-3f);
            const float dth = ds / dpdth;
            _laps += dth / TWO_PI;
            bool toLeadOut = false;
            if (_phase == Phase::Out) {
                _theta += dth;
                float want = _rho + _pitch * dth / TWO_PI;
                if (want > _rhoAllowed && _rhoAllowed < 1) {
                    _heldTheta += dth;
                    if (_heldTheta >= TWO_PI) {
                        _rhoAllowed = std::min(1.0f, _rhoAllowed + _cfg.growStep);
                        _heldTheta  = 0;
                        _forced++;
                    }
                    want = std::min(want, _rhoAllowed);
                } else {
                    _heldTheta = 0;
                }
                _rho = std::min(want, 1.0f);
                if (_rho >= 1) {
                    // Round the outer ring, and on to the next end of its short axis to turn back there (the sides of a
                    // tall ring, the top and bottom of a wide one): around it the same two belts pull for a fifth of
                    // the lap, while near the ends of the long axis the roles change every 15 to 45 degrees. On a
                    // Mini's tall ring the two runs that turned back at a side carried on; the one that turned back 47
                    // degrees past the top never got going (2026-11-24), though what held it there, a limit on the
                    // nudge a standing belt gets, has been raised since.
                    _phase            = Phase::Ring;
                    const float half  = TWO_PI / 2;
                    const float side  = _cfg.halfWidth > _cfg.halfHeight ? TWO_PI / 4 : 0.0f;  // an end of the short axis
                    const float end   = _theta + TWO_PI * _ringEach;
                    const float atEnd = _cfg.outAndBack ? side + std::ceil((end - side) / half - 1e-3f) * half : end;
                    _ringLeft         = atEnd - _theta;
                    _ringTotal        = _ringLeft;
                }
            } else if (_phase == Phase::Ring) {
                _theta += dth;
                _ringLeft -= dth;
                if (_ringLeft <= 0) {
                    if (_cfg.outAndBack) {
                        _phase     = Phase::Back;  // turn round: it stopped here
                        _backTheta = 0;
                        _segDist   = 0;
                    } else {
                        toLeadOut = true;
                    }
                }
            } else {
                // Back round the outer ring the other way, as far as it came: every belt that pulled on the way
                // round now holds and the other way about
                _theta -= dth;
                _backTheta += dth;
                if (_backTheta >= _ringTotal) {
                    toLeadOut = true;
                }
            }
            ringPoint(_rho, _theta, _x, _y);
            if (toLeadOut) {
                startLine(_cfg.centerX, _cfg.centerY, Phase::LeadOut);
            }
            return;
        }
        default:
            return;
    }
}

void SpiralSweep::assignRoles(const float rate[4], const float d[4], const float D[4]) {
    int ord[4] = { 0, 1, 2, 3 };
    for (int i = 1; i < 4; i++) {
        for (int j = i; j > 0 && rate[ord[j]] < rate[ord[j - 1]]; j--) {
            std::swap(ord[j], ord[j - 1]);
        }
    }
    const float hyst     = 0.05f * _cfg.speed;
    int         curCount = 0;
    for (int i = 0; i < 4; i++) {
        curCount += _pull[i] ? 1 : 0;
    }
    // One pulling belt when three are getting longer (the second-fastest-shortening belt is clearly lengthening)
    const bool cur13   = _rolesSet && curCount == 1;
    const bool want13  = cur13 ? rate[ord[1]] > 0 : rate[ord[1]] > hyst;
    bool       want[4] = {};
    want[ord[0]]       = true;
    if (!want13) {
        want[ord[1]] = true;
    }

    bool change = !_rolesSet;
    if (_rolesSet) {
        bool same = true;
        for (int i = 0; i < 4; i++) {
            same = same && want[i] == _pull[i];
        }
        if (!same) {
            if (want13 != cur13) {
                change = true;
            } else {
                // Swap only once it is clear: each belt that would start pulling must be getting shorter faster than
                // each belt that would stop, by the hysteresis
                float worstNew = -1e9f, bestOld = 1e9f;
                for (int i = 0; i < 4; i++) {
                    if (want[i] && !_pull[i]) {
                        worstNew = std::max(worstNew, rate[i]);
                    }
                    if (!want[i] && _pull[i]) {
                        bestOld = std::min(bestOld, rate[i]);
                    }
                }
                change = worstNew + hyst < bestOld;
            }
        }
    }
    if (!change) {
        return;
    }
    for (int i = 0; i < 4; i++) {
        if (_rolesSet && want[i] == _pull[i]) {
            continue;
        }
        if (want[i]) {
            _roleStart[i] = d[i];  // starts pulling: it must come in takeUpMm before its data counts
            _slip[i]      = 0;
            _shortest[i]  = d[i];
        } else {
            _offset[i]       = d[i] - D[i];  // starts holding where it is (bumpless)
            _holdErrSince[i] = 0;
        }
        _pull[i] = want[i];
    }
    _rolesSet = true;
}

void SpiralSweep::emitWindow() {
    if (_wn >= MIN_WINDOW_TICKS && _count < _cap) {
        SpiralSample& s = _buf[_count++];
        for (int i = 0; i < 4; i++) {
            s.d[i]    = _wd[i] / _wn;
            s.coef[i] = _wc[i] / _wn;
        }
        s.warmX   = _wx / _wn;
        s.warmY   = _wy / _wn;
        s.t       = _wt / _wn;
        s.pulling = _wMask;
        for (auto& r : s.reserved) {
            r = 0;
        }
    }
    _wn   = 0;
    _wLen = 0;
}

void SpiralSweep::fail(const char* why, int belt) {
    if (belt >= 0 && belt < 4) {
        snprintf(_failText, sizeof(_failText), "%s %s", BELT_NAMES[belt], why);
    } else {
        snprintf(_failText, sizeof(_failText), "%s", why);
    }
    _failure = _failText;
    _phase   = Phase::Failed;
}

const SpiralCommand& SpiralSweep::update(unsigned long now, const float d[4], const bool pullOk[4]) {
    if (_phase == Phase::Idle || _phase == Phase::Done || _phase == Phase::Failed) {
        return _cmd;
    }
    for (int i = 0; i < 4; i++) {
        if (!std::isfinite(d[i]) || d[i] <= 0) {
            fail("bad belt reading", i);
            return _cmd;
        }
    }
    if (now - _last < TICK_MS) {
        return _cmd;
    }
    const float dt = std::min((now - _last) / 1000.0f, 0.1f);  // a stalled loop must not make the path jump
    _last          = now;
    _t             = (now - _start) / 1000.0f;

    const float blend = std::min(1.0f, dt / BLEND_S);
    for (int i = 0; i < 5; i++) {
        _a[i] += (_aTarget[i] - _a[i]) * blend;
    }
    float ax[4], ay[4];
    anchorsOf(_a, ax, ay);

    // Move along the path
    _px                  = _x;
    _py                  = _y;
    const bool  onSpiral = _phase == Phase::Out || _phase == Phase::Ring || _phase == Phase::Back;
    const float dpdth =
        onSpiral ? std::max(std::hypot(_rho * _cfg.halfWidth * std::sin(_theta), _rho * _cfg.halfHeight * std::cos(_theta)), 1e-3f) : 1;
    const float v  = pathSpeed(dpdth);
    const float ds = v * dt;
    advance(ds);
    _segDist += ds;
    _pathMm += ds;
    _speedNow      = v;
    const float mx = _x - _px, my = _y - _py, ml = std::hypot(mx, my);
    if (ml > 1e-6f) {
        _vx = mx / ml;
        _vy = my / ml;
    }

    // Where the sled is, as best the measured lengths say (with the anchors in use). The tension plan uses the belt
    // directions there rather than at the path point: while the anchors are still wrong, the two can be tens of mm
    // apart on a small frame, enough to turn the belts' pull by ten degrees and leave a held belt nearly slack.
    SpiralSolver::fitPosition(d, ax, ay, _fx, _fy);
    float D[4], rate[4], ux[4], uy[4];
    for (int i = 0; i < 4; i++) {
        D[i]          = std::max(std::hypot(_x - ax[i], _y - ay[i]), 1.0f);
        const float Dbefore = _Dprev[i];
        rate[i]       = (D[i] - _Dprev[i]) / dt;
        _Dprev[i]     = D[i];
        const float F = std::max(std::hypot(ax[i] - _fx, ay[i] - _fy), 1.0f);
        ux[i]         = (ax[i] - _fx) / F;  // the direction the belt pulls the sled
        uy[i]         = (ay[i] - _fy) / F;
        _vOut[i] += 0.2f * ((d[i] - _dLast[i]) / dt - _vOut[i]);
        // How far the belt has run from the path's rate over the last second or so (> 0: left behind, going slack)
        _slip[i] += (d[i] - _dLast[i]) - (D[i] - Dbefore);
        _slip[i] -= _slip[i] * std::min(1.0f, dt / SLIP_S);
        _dLast[i] = d[i];
    }

    if (_phase == Phase::Done) {
        emitWindow();
        for (int i = 0; i < 4; i++) {
            _cmd.mode[i]   = SpiralBeltMode::Hold;
            _cmd.holdMm[i] = d[i];
        }
        return _cmd;
    }

    // Roles go by the rates at full path speed, so that a path slowed for the sled keeps the same hysteresis. Stopped,
    // the rates say nothing and the roles stay.
    if (!_rolesSet || v > 0.05f * _cfg.speed) {
        const float scale = _cfg.speed / std::max(v, 0.05f * _cfg.speed);
        float       full[4];
        for (int i = 0; i < 4; i++) {
            full[i] = rate[i] * scale;
        }
        assignRoles(full, d, D);
    }
    int pl[4], hl[4], npl = 0, nhl = 0;
    for (int i = 0; i < 4; i++) {
        if (_pull[i]) {
            pl[npl++] = i;
        } else {
            hl[nhl++] = i;
        }
    }

    // Back to two held belts from three: with the anchors still wrong, the three targets could not all be met, so a
    // belt that stays held may be millimetres from its target. It carries on from where it is, like one that has just
    // started holding.
    if (nhl == 2 && _heldBefore == 3) {
        for (int i = 0; i < 4; i++) {
            if (!_pull[i]) {
                _offset[i]       = d[i] - D[i];
                _holdErrSince[i] = 0;
            }
        }
    }
    _heldBefore = nhl;

    // A held belt follows the model's distance plus the offset it started with, which is worked out slowly. Not while
    // three belts hold: two set the sled's position, so shortening a third one's target would pull it against them.
    float       target[4] = {};
    const float decay     = nhl == 2 ? _cfg.offsetDecayMmS * dt : 0.0f;
    for (int i = 0; i < 4; i++) {
        _holdErr[i] = 0;
        if (!_pull[i]) {
            _offset[i]  = _offset[i] > decay ? _offset[i] - decay : (_offset[i] < -decay ? _offset[i] + decay : 0.0f);
            target[i]   = D[i] + _offset[i];
            _holdErr[i] = d[i] - target[i];
        }
    }

    // Is the sled following? A belt can't push: a held belt only gets longer as the pulling belts draw the sled away.
    // One that is further behind its target than its position loop explains has lost its tension, so its planned
    // tension goes up and the path slows down, or waits, until the sled is there. The loop's own lag is not a sign of
    // anything: it is the same at any tension.
    float worst     = 0;
    int   worstBelt = -1;
    // (Not while three belts hold: with the anchors still wrong their targets can't all be met, and that isn't slack.)
    for (int i = 0; i < 4 && nhl == 2; i++) {
        if (_pull[i]) {
            continue;
        }
        const float own    = std::max(0.0f, (_cfg.holdPwmPerMmS * std::max(rate[i], 0.0f) - _cfg.holdFloorPwm) / _cfg.holdGainPwmPerMm);
        const float behind = (target[i] - d[i]) - own;
        if (behind > _cfg.boostLagMm) {
            _boost[i] = std::min(_cfg.boostMaxKg, _boost[i] + _cfg.boostRiseKgS * dt);
        } else if (behind < 0.4f * _cfg.boostLagMm) {
            _boost[i] = std::max(0.0f, _boost[i] - _cfg.boostFallKgS * dt);
        }
        if (behind > worst) {
            worst     = behind;
            worstBelt = i;
        }
    }
    const float feedWant =
        std::min(1.0f, std::max(_cfg.waitFeed, (_cfg.stopLagMm - worst) / std::max(_cfg.stopLagMm - _cfg.slowLagMm, 0.01f)));
    _feed                = feedWant < _feed ? feedWant : std::min(feedWant, _feed + 2.0f * dt);
    if (_feed < 0.25f) {
        if (_waitSince == 0) {
            _waitSince = now;
        } else if (now - _waitSince > (unsigned long)(_cfg.waitFailS * 1000)) {
            fail("is not being pulled out: the sled isn't following", worstBelt);
            return _cmd;
        }
    } else {
        _waitSince = 0;
    }

    // Tension plan: the pulling targets that leave the held belts at the measuring tension, with friction along the
    // path. The coefficients say how the held tensions follow an error in the pulling ones (for the solver).
    const float t0 = _cfg.tensionKg, f = _cfg.frictionKg;
    float       plan[4] = { t0, t0, t0, t0 }, coef[4] = {};
    bool        planOk = false;
    if (npl == 2) {
        const int c0 = pl[0], c1 = pl[1], h0 = hl[0], h1 = hl[1];
        float     tc0, tc1, th0, th1;
        const float w0 = t0 + _boost[h0], w1 = t0 + _boost[h1];  // what the held belts should carry
        planOk = solve2(ux[c0], uy[c0], ux[c1], uy[c1], f * _vx - w0 * ux[h0] - w1 * ux[h1], f * _vy - w0 * uy[h0] - w1 * uy[h1], tc0, tc1);
        // A pull the limit would cut short: plan for less extra tension on the held belts instead, so that both pulls
        // come down together. Cutting only the one leaves the other too strong for it, and that one draws the sled
        // its own way, away from where the held belts would tighten (a Mini, 2026-11-24: BL wanted 20 kg and got
        // 14.4, BR kept its 14, the sled ran 3 mm towards BR and TR never came out)
        const float tMax = MAX_KG_FRAC * t0;
        if (planOk && std::max(tc0, tc1) > tMax && (_boost[h0] > 0 || _boost[h1] > 0)) {
            float b0, b1;
            if (solve2(ux[c0], uy[c0], ux[c1], uy[c1], f * _vx - t0 * (ux[h0] + ux[h1]), f * _vy - t0 * (uy[h0] + uy[h1]), b0, b1)) {
                float s = 1;
                if (tc0 > tMax && tc0 > b0) {
                    s = std::min(s, (tMax - b0) / (tc0 - b0));
                }
                if (tc1 > tMax && tc1 > b1) {
                    s = std::min(s, (tMax - b1) / (tc1 - b1));
                }
                s   = std::max(s, 0.0f);
                tc0 = b0 + s * (tc0 - b0);
                tc1 = b1 + s * (tc1 - b1);
            }
        }
        if (planOk) {
            tc0    = std::min(std::max(tc0, MIN_KG_FRAC * t0), MAX_KG_FRAC * t0);
            tc1    = std::min(std::max(tc1, MIN_KG_FRAC * t0), MAX_KG_FRAC * t0);
            planOk = solve2(
                ux[h0], uy[h0], ux[h1], uy[h1], f * _vx - tc0 * ux[c0] - tc1 * ux[c1], f * _vy - tc0 * uy[c0] - tc1 * uy[c1], th0, th1);
            for (int k = 0; k < 2 && planOk; k++) {
                const int c = pl[k];
                float     k0, k1;
                planOk      = solve2(ux[h0], uy[h0], ux[h1], uy[h1], ux[c], uy[c], k0, k1);
                coef[k]     = -k0;  // held belt 0 (lower index)
                coef[2 + k] = -k1;  // held belt 1
            }
            if (planOk) {
                plan[c0] = tc0;
                plan[c1] = tc1;
                plan[h0] = th0;
                plan[h1] = th1;
            }
        }
    }

    // Guards
    for (int i = 0; i < 4; i++) {
        if (_pull[i]) {
            // Allow for stretch too: across its range of targets a long belt's reading moves a few mm by itself
            const float stretch = std::max(d[i] - _cfg.armExtMm, 0.0f) * _cfg.stretchPerKgPerMm * MAX_KG_FRAC * t0;
            _shortest[i]        = std::min(_shortest[i], d[i]);
            if (d[i] - _shortest[i] > _cfg.payoutMm + stretch) {
                fail("was pulled out while pulling", i);
                return _cmd;
            }
        } else if (std::fabs(d[i] - target[i]) > _cfg.holdErrorMm) {
            if (_holdErrSince[i] == 0) {
                _holdErrSince[i] = now;
            } else if (now - _holdErrSince[i] > HOLD_ERROR_MS) {
                fail("could not follow its target", i);
                return _cmd;
            }
        } else {
            _holdErrSince[i] = 0;
        }
    }

    // Data: only when two belts pull at known tensions, both have taken up, both held belts follow, and the speed is steady
    const bool moving = _phase != Phase::Done;
    if (moving) {
        _movingTicks++;
    }
    uint8_t mask     = 0;
    bool    takingUp = false, offCurrent = false, lagging = false, slack = false;
    for (int i = 0; i < 4; i++) {
        if (_pull[i]) {
            mask |= uint8_t(1 << i);
            takingUp   = takingUp || _roleStart[i] - d[i] < _cfg.takeUpMm;
            offCurrent = offCurrent || !pullOk[i];
            // A pulling belt's current can sit on its target while the belt crawls and the sled leaves it behind, or
            // while it races to take the slack back up (a Mini, 2026-11-24: 27 mm slack for 4 s, and the samples
            // taken meanwhile took the fit from 0.49 to 0.86 mm). Taut, it comes in as fast as the path says.
            slack = slack || std::fabs(_slip[i]) > _cfg.slackMm;
        } else {
            lagging = lagging || std::fabs(d[i] - target[i]) > FOLLOW_MM;
        }
    }
    Loss why = Loss::None;
    if (npl != 2) {
        why = Loss::ThreeHeld;
    } else if (!planOk) {
        why = Loss::NoPlan;
    } else if (_feed < 0.999f) {
        why = Loss::Waiting;
    } else if (v < 0.5f * _cfg.speed) {
        why = Loss::Ramp;
    } else if (takingUp) {
        why = Loss::TakeUp;
    } else if (slack) {
        why = Loss::Slack;
    } else if (offCurrent) {
        why = Loss::Current;
    } else if (lagging) {
        why = Loss::Lag;
    }
    const bool ok = moving && why == Loss::None;
    if (moving && !ok) {
        _lost[int(why)]++;
    }
    if (_wn > 0 && slack) {
        _wn   = 0;  // what was gathered while the belt fell behind is no better
        _wLen = 0;
    } else if (_wn > 0 && (!ok || mask != _wMask)) {
        emitWindow();
    }
    if (ok) {
        _keptTicks++;
        if (_wn == 0) {
            for (int i = 0; i < 4; i++) {
                _wd[i] = 0;
                _wc[i] = 0;
            }
            _wt = _wx = _wy = 0;
            _wMask          = mask;
        }
        for (int i = 0; i < 4; i++) {
            const float c = std::max(d[i] - _cfg.armExtMm, 0.0f) * _cfg.stretchPerKgPerMm;
            _wd[i] += d[i] + c * (plan[i] - t0);  // stretch-compensated to the measuring tension
            _wc[i] += coef[i];
        }
        _wt += _t;
        _wx += _x;
        _wy += _y;
        _wn++;
        _wLen += ds;
        if (_wLen >= _cfg.windowMm) {
            emitWindow();
        }
    }

    for (int i = 0; i < 4; i++) {
        _plan[i] = plan[i];
        if (_pull[i]) {
            _cmd.mode[i]      = SpiralBeltMode::Pull;
            _cmd.pullKg[i]    = plan[i];
            _cmd.pullSpeed[i] = std::max(_feed < 0.999f ? _cfg.catchUpMmS : 0.0f, -rate[i]);
        } else {
            // Never further ahead of the belt than paying out a little faster than it is really leaving would take:
            // more would only unwind belt inside the arm
            float cmd = target[i];
            if (_cfg.leadMarginMmS > 0) {
                const float lead =
                    (_cfg.holdPwmPerMmS * (std::max(_vOut[i], 0.0f) + _cfg.leadMarginMmS) - _cfg.holdFloorPwm) / _cfg.holdGainPwmPerMm;
                cmd = std::min(cmd, d[i] + std::max(lead, 0.1f));
            }
            _cmd.mode[i]   = SpiralBeltMode::Hold;
            _cmd.holdMm[i] = cmd;
        }
    }
    return _cmd;
}
