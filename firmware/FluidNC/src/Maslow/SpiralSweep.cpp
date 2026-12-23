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
    x = _cx + rho * _hw * std::cos(theta);
    y = _cy + rho * _hh * std::sin(theta);
}

float SpiralSweep::shift() const {
    return std::hypot(_sx, _sy);
}

// The outer ring for these anchors: centred on them and, with frameFraction, sized to their frame
void SpiralSweep::placeRing(const float ax[4], const float ay[4]) {
    _cx = (ax[0] + ax[1] + ax[2] + ax[3]) / 4;
    _cy = (ay[0] + ay[1] + ay[2] + ay[3]) / 4;
    if (_cfg.frameFraction > 0) {
        _hw = std::max(1.0f, _cfg.frameFraction * ((ax[1] - ax[0]) + (ax[3] - ax[2])) / 2);
        _hh = std::max(1.0f, _cfg.frameFraction * ((ay[0] - ay[2]) + (ay[1] - ay[3])) / 2);
        if (_cfg.maxHalfWidth > 0) {
            _hw = std::min(_hw, _cfg.maxHalfWidth);
        }
        if (_cfg.maxHalfHeight > 0) {
            _hh = std::min(_hh, _cfg.maxHalfHeight);
        }
    }
    _rho0 = std::min(std::max(_cfg.firstRing / std::max(std::min(_hw, _hh), 1.0f), 0.05f), 0.6f);
}

void SpiralSweep::begin(unsigned long now, const float d[4], const double anchors[5], SpiralSample* buffer, int capacity) {
    for (int i = 0; i < 5; i++) {
        _a[i] = anchors[i];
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

    _hw = _cfg.halfWidth;
    _hh = _cfg.halfHeight;
    placeRing(ax, ay);
    _cx = _cfg.centerX;
    _cy = _cfg.centerY;
    _sx = _sy = 0;
    // Out to the outer ring in outLaps, then the rest of the laps on the outer ring: that is where the readings say
    // most about the anchors (the middle says next to nothing). Half of them each way when it goes out and back.
    const float outLaps  = std::max(_cfg.outLaps, 0.25f);
    const float ringLaps = std::max(float(_cfg.turns) - outLaps, 1.0f);
    _ringEach            = _cfg.outAndBack ? ringLaps / 2 : ringLaps;
    _ringTotal           = 0;
    _pitch               = (1 - _rho0) / outLaps;
    _theta               = entryAngle(x, y, ax, ay);
    _rho                = _rho0;
    _backTheta          = 0;
    _heldTheta          = 0;
    _forced             = 0;
    _mayForce            = true;
    _fitted              = false;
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
    _strain     = 0;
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
        _loose[i]         = 0;
        _boost[i]         = 0;
        _plan[i]          = _cfg.tensionKg;
        _Dprev[i]         = std::hypot(x - ax[i], y - ay[i]);
        _cmd.mode[i]      = SpiralBeltMode::Hold;
        _cmd.holdMm[i]    = d[i];
        _cmd.holdPwm[i]   = 0;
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

// Where the sled joins the first ring from (x, y): the end of one of its axes (then it goes round anticlockwise), the one it
// can reach with no belt near the turning point between coming in and paying out. There a frame that is only guessed gives
// a belt the wrong job: going to the bottom from anywhere, as it used to, up to 1 start in 10 failed on wide frames in
// simulation, with a belt pulled out while it pulled.
float SpiralSweep::entryAngle(float x, float y, const float ax[4], const float ay[4]) const {
    float best = -1, angle = 0;
    for (int k = 0; k < 4; k++) {
        const float theta = TWO_PI / 4 * (k - 1);
        float       rx, ry;
        ringPoint(_rho0, theta, rx, ry);
        const float ex = rx - x, ey = ry - y, length = std::hypot(ex, ey);
        float       least = 1;  // how fast the slowest belt changes, for 1 mm of path
        for (int i = 0; i < 4 && length > 1; i++) {
            const float ax0 = ax[i] - x, ay0 = ay[i] - y, ax1 = ax[i] - rx, ay1 = ay[i] - ry;
            least = std::min(least, std::fabs(ex * ax0 + ey * ay0) / (length * std::max(std::hypot(ax0, ay0), 1.0f)));
            least = std::min(least, std::fabs(ex * ax1 + ey * ay1) / (length * std::max(std::hypot(ax1, ay1), 1.0f)));
        }
        if (least > best + 0.01f) {
            best  = least;
            angle = theta;
        }
    }
    return angle;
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

bool SpiralSweep::setAnchors(const double anchors[5]) {
    if (_phase != Phase::Out && _phase != Phase::Ring && _phase != Phase::Back) {
        return false;
    }
    emitWindow();  // the path points in it are in the old frame
    float ax[4], ay[4];
    anchorsOf(anchors, ax, ay);
    const float cx = _cx, cy = _cy, hw = _hw, hh = _hh;
    placeRing(ax, ay);

    // Where the sled is in the new frame: first by all four lengths, then, with two belts held, where their targets put
    // it. Those two set the path, so that is the point the path is at. However far apart the two are: a pulling belt that
    // hangs slack throws the first one off (36vmaslow.local, 2026-12-22: the path was moved 30 mm by one that was 25 mm slack).
    float x = _fx + _cx - cx, y = _fy + _cy - cy;
    SpiralSolver::fitPosition(_dLast, ax, ay, x, y);
    _fx = x;
    _fy = y;
    int held[4], nh = 0;
    for (int i = 0; i < 4; i++) {
        if (_rolesSet && !_pull[i]) {
            held[nh++] = i;
        }
    }
    if (nh == 2) {
        float qx = x, qy = y, step = 0;
        bool  ok = true;
        for (int it = 0; it < 8 && ok; it++) {
            float ux[2], uy[2], r[2], sx, sy;
            for (int k = 0; k < 2; k++) {
                const float dx = qx - ax[held[k]], dy = qy - ay[held[k]], dist = std::max(std::hypot(dx, dy), 1.0f);
                ux[k] = dx / dist;
                uy[k] = dy / dist;
                r[k]  = _dLast[held[k]] - _holdErr[held[k]] - dist;  // its target less the distance
            }
            const float det = ux[0] * uy[1] - uy[0] * ux[1];
            ok              = std::fabs(det) > 0.2f;
            if (ok) {
                sx = (r[0] * uy[1] - r[1] * uy[0]) / det;
                sy = (ux[0] * r[1] - ux[1] * r[0]) / det;
                qx += sx;
                qy += sy;
                step = std::hypot(sx, sy);
            }
        }
        if (ok && step < 0.1f) {
            x = qx;
            y = qy;
        }
    }

    // On the way out, carry on round the new ring's centre from there: the angle and the size of the ring are the sled's,
    // as far as the spiral may go. On the outer ring the angle stays (it says how much of the ring is done).
    if (_phase == Phase::Out) {
        const float ex = (x - _cx) / _hw, ey = (y - _cy) / _hh, r = std::hypot(ex, ey);
        if (r > 1e-3f) {
            _theta += std::remainder(std::atan2(ey, ex) - _theta, TWO_PI);
        }
        _rhoAllowed = std::max(_rhoAllowed, std::max(_rho0, std::min(1.0f, r)));  // it is there already, with its belts tight
        _mayForce   = true;
        _rho        = std::min(std::max(r, _rho0), std::min(_rhoAllowed, 0.999f));
    }
    float px, py;
    ringPoint(_rho, _theta, px, py);
    _sx = x - px;
    _sy = y - py;
    _x = _px = x;
    _y = _py = y;
    if (std::hypot(_cx - cx, _cy - cy) + std::fabs(_hw - hw) + std::fabs(_hh - hh) > 10) {
        _segDist = 0;  // the path turns a corner here: from a standstill
    }
    for (int i = 0; i < 4; i++) {
        const float D = std::hypot(x - ax[i], y - ay[i]);
        if (_rolesSet && !_pull[i]) {
            _offset[i] = _dLast[i] - _holdErr[i] - D;  // the target stays where it was
        }
        _Dprev[i] = D;
    }
    for (int i = 0; i < 5; i++) {
        _a[i] = anchors[i];
    }
    _fitted = true;
    return true;
}

float SpiralSweep::nextRho() const {
    return std::min(1.0f, _rhoAllowed + _cfg.growStep);
}

void SpiralSweep::stayInside(float rings) {
    _rhoAllowed = std::min(1.0f, rings * _rho0);
    _mayForce   = false;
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

float SpiralSweep::pathSpeed(float dpdth, float feed) const {
    const float a = std::max(_cfg.accel, 1.0f);
    float       v = _cfg.speed;
    v             = std::min(v, std::sqrt(2 * a * _segDist + MIN_SPEED * MIN_SPEED));
    v             = std::min(v, std::sqrt(2 * a * segmentRemaining(dpdth) + MIN_SPEED * MIN_SPEED));
    return std::min(v, _cfg.speed * feed);  // no faster than the sled is following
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
            const float dpdth = std::max(std::hypot(_rho * _hw * std::sin(_theta), _rho * _hh * std::cos(_theta)), 1e-3f);
            const float dth = ds / dpdth;
            _laps += dth / TWO_PI;
            bool toLeadOut = false;
            if (_phase == Phase::Out) {
                _theta += dth;
                float want = _rho + _pitch * dth / TWO_PI;
                if (want > _rhoAllowed && _rhoAllowed < 1) {
                    _heldTheta += dth;
                    if (_heldTheta >= TWO_PI && _mayForce) {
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
                    const float side  = _hw > _hh ? TWO_PI / 4 : 0.0f;  // an end of the short axis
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
            _x += _sx;
            _y += _sy;
            if (toLeadOut) {
                _sx = _sy = 0;
                startLine(_cx, _cy, Phase::LeadOut);
            }
            return;
        }
        default:
            return;
    }
}

void SpiralSweep::assignRoles(const float rate[4], const float d[4], const float D[4]) {
    // The two belts getting shorter fastest pull. One that pulls now counts as `hyst` faster than it is, so that they only swap
    // once it is clear. Belt by belt: where the path turns a corner, one belt's turn to pull can be clear while two others are
    // level, and waiting for those too left a belt pulling while it was dragged out (in simulation, at the turn to the centre).
    const float hyst = 0.05f * _cfg.speed;
    float       key[4], fastest = 1e9f, second = 1e9f;  // the two lowest rates
    int         ord[4] = { 0, 1, 2, 3 }, curCount = 0;
    for (int i = 0; i < 4; i++) {
        key[i] = rate[i] - (_rolesSet && _pull[i] ? hyst : 0.0f);
        second = std::min(second, std::max(fastest, rate[i]));
        fastest = std::min(fastest, rate[i]);
        curCount += _pull[i] ? 1 : 0;
    }
    for (int i = 1; i < 4; i++) {
        for (int j = i; j > 0 && key[ord[j]] < key[ord[j - 1]]; j--) {
            std::swap(ord[j], ord[j - 1]);
        }
    }
    // One pulling belt when three are getting longer (the second-fastest-shortening belt is clearly lengthening)
    const bool cur13   = _rolesSet && curCount == 1;
    const bool want13  = second > (cur13 ? 0.0f : hyst);
    bool       want[4] = {};
    want[ord[0]]       = true;
    if (!want13) {
        want[ord[1]] = true;
    }
    bool change = !_rolesSet;
    for (int i = 0; i < 4; i++) {
        change = change || want[i] != _pull[i];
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
            _loose[i]     = 0;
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

    // A ring that a new estimate has moved: the path closes on it, waiting when the path waits
    const float off = std::hypot(_sx, _sy);
    if (off > 0) {
        const float keep = 1 - std::min(1.0f, std::min(off / BLEND_S, _cfg.shiftMmS) * _feed * dt / off);
        _sx *= keep;
        _sy *= keep;
    }
    float ax[4], ay[4];
    anchorsOf(_a, ax, ay);

    // Move along the path
    _px                  = _x;
    _py                  = _y;
    const bool  onSpiral = _phase == Phase::Out || _phase == Phase::Ring || _phase == Phase::Back;
    const float dpdth    = onSpiral ? std::max(std::hypot(_rho * _hw * std::sin(_theta), _rho * _hh * std::cos(_theta)), 1e-3f) : 1;
    const float v        = pathSpeed(dpdth, _feed);
    const float unslowed = pathSpeed(dpdth, 1) / std::max(v, 0.01f);  // how much faster it would be if it weren't waiting for the sled
    const float ds       = v * dt;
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
        // (Until this run has an estimate of its own, a taut belt runs from the path's rate too: by up to 0.45 mm/s on a Mini
        // whose stored anchors are 20 mm off)
        _loose[i] = _pull[i] ? std::max(-1.0f, _loose[i] + (d[i] - _dLast[i]) - (D[i] - Dbefore)) : 0.0f;
        _loose[i] -= _loose[i] * std::min(1.0f, dt / (_fitted ? LOOSE_S : SLIP_S));
        _dLast[i] = d[i];
    }

    if (_phase == Phase::Done) {
        emitWindow();
        for (int i = 0; i < 4; i++) {
            _cmd.mode[i]    = SpiralBeltMode::Hold;
            _cmd.holdMm[i]  = d[i];
            _cmd.holdPwm[i] = 0;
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
    int pl[4] = {}, hl[4] = {}, npl = 0, nhl = 0;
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
    // One that is behind its target has lost its tension, so its planned tension goes up and the path slows down, or
    // waits, until the sled is there.
    float worst     = 0;
    int   worstBelt = -1;
    // (Not while three belts hold: with the anchors still wrong their targets can't all be met, and that isn't slack.)
    for (int i = 0; i < 4 && nhl == 2; i++) {
        if (_pull[i]) {
            continue;
        }
        const float behind = target[i] - d[i];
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
    _feed = std::max(_feed - _cfg.feedFallPerS * dt, std::min(_feed + _cfg.feedRisePerS * dt, feedWant));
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
    int         c0 = pl[0], c1 = pl[1], h0 = hl[0], h1 = hl[1];
    // For the second or so that three belts hold, the one nearest to coming in is planned as if it pulled: it did until
    // just now, or is about to, so the one pull that is left stays what it was. It used to drop to the measuring tension:
    // the belt paying out then fell up to 10 mm behind (a Mini, 2026-11-24, where 8 mm ends a run), and in simulation
    // most of the runs that stopped did so there.
    const bool threeHeld = npl == 1 && nhl == 3;
    if (threeHeld) {
        int k = rate[hl[1]] < rate[hl[0]] ? 1 : 0;
        k     = rate[hl[2]] < rate[hl[k]] ? 2 : k;
        c1    = hl[k];
        h0    = hl[k == 0 ? 1 : 0];
        h1    = hl[k == 2 ? 1 : 2];
    }
    if (npl == 2 || threeHeld) {
        float     tc0, tc1, th0, th1;
        auto      pulls = [&](float w0, float w1, float& p0, float& p1) {  // what leaves the held belts at w0 and w1
            return solve2(ux[c0], uy[c0], ux[c1], uy[c1], f * _vx - w0 * ux[h0] - w1 * ux[h1], f * _vy - w0 * uy[h0] - w1 * uy[h1], p0, p1);
        };
        float w0 = t0 + _boost[h0], w1 = t0 + _boost[h1];  // what the held belts should carry
        planOk = pulls(w0, w1, tc0, tc1);

        _strain = _feed < 0.999f ? std::min(1.0f, _strain + dt / _cfg.strainRiseS) : std::max(0.0f, _strain - dt / _cfg.strainFallS);
        const float most = std::max(MAX_KG_FRAC * t0, std::min(MAX_KG_FRAC_WAIT * t0, MAX_KG_WAIT));
        const float tMax = MAX_KG_FRAC * t0 + _strain * (most - MAX_KG_FRAC * t0);
        const float tMin = (MIN_KG_FRAC + _strain * (MIN_KG_FRAC_WAIT - MIN_KG_FRAC)) * t0;

        // A pull the limit would cut short. It works mostly against the held belt that is tight, and it is the other pull
        // that tightens the slack one: so first the belt that needs less extra tension gives up some of its own, the more
        // the less it needs. Before (2026-12-22, in simulation) the slack belt's extra tension went first, which left the
        // pull it needed at the minimum while the tight belt kept the other one at its limit, and there the run stopped.
        if (planOk && std::max(tc0, tc1) > tMax && _boost[h0] != _boost[h1]) {
            const bool  first = _boost[h0] < _boost[h1];
            float&      w     = first ? w0 : w1;
            const float need  = std::min(_boost[h0], _boost[h1]) / std::max(_boost[h0], _boost[h1]);
            const float low   = w - (w - SHARE_KG_FRAC * t0) * (1 - need);
            float       b0, b1, s = 0;
            if (pulls(first ? low : w0, first ? w1 : low, b0, b1)) {
                if (tc0 > tMax && b0 < tc0) {
                    s = std::max(s, std::min(1.0f, (tc0 - tMax) / (tc0 - b0)));
                }
                if (tc1 > tMax && b1 < tc1) {
                    s = std::max(s, std::min(1.0f, (tc1 - tMax) / (tc1 - b1)));
                }
                tc0 += s * (b0 - tc0);
                tc1 += s * (b1 - tc1);
                w += s * (low - w);
            }
        }
        // Still over it: plan for less extra tension on the held belts, so that both pulls come down together. Cutting
        // only the one leaves the other too strong for it, and that one draws the sled its own way, away from where the
        // held belts would tighten (a Mini, 2026-11-24: BL wanted 20 kg and got 14.4, BR kept its 14, the sled ran 3 mm
        // towards BR and TR never came out)
        if (planOk && std::max(tc0, tc1) > tMax + 0.01f && (_boost[h0] > 0 || _boost[h1] > 0)) {
            float b0, b1;
            if (pulls(std::min(w0, t0), std::min(w1, t0), b0, b1)) {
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
            tc0    = std::min(std::max(tc0, tMin), tMax);
            tc1    = std::min(std::max(tc1, tMin), tMax);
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
            const float stretch = std::max(d[i] - _cfg.armExtMm, 0.0f) * _cfg.stretchPerKgPerMm * MAX_KG_FRAC_WAIT * t0;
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
            slack = slack || std::fabs(_slip[i]) > _cfg.slackMm || _loose[i] > LOOSE_MM;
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
            _cmd.pullSpeed[i] = std::max(0.0f, -rate[i]) * unslowed;
        } else {
            // Never driven for more than paying out a little faster than it is really leaving: more would only unwind belt
            // inside the arm
            const float out   = std::max(rate[i], 0.0f);
            const float drive = _cfg.holdPwmPerMmS * out + _cfg.holdStartPwm * std::min(1.0f, out / START_MM_S);
            float       cmd   = target[i];
            if (_cfg.leadMarginMmS > 0) {
                const float most = _cfg.holdPwmPerMmS * (std::max(_vOut[i], 0.0f) + _cfg.leadMarginMmS) + _cfg.holdStartPwm;
                cmd              = std::min(cmd, d[i] + (most - drive) / _cfg.holdGainPwmPerMm);
            }
            _cmd.mode[i]    = SpiralBeltMode::Hold;
            _cmd.holdMm[i]  = cmd;
            _cmd.holdPwm[i] = drive;
        }
    }
    return _cmd;
}
