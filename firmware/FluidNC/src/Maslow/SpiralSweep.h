// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#pragma once

#include <cstdint>

#include "SpiralSolver.h"  // SpiralSample

// The motion and data side of the spiral Find Anchors (Maslow_Spiral).
//
// The sled follows an elliptical spiral out from the centre and, by default, back in between the outbound rings
// in the opposite direction, so every part of the area is crossed both ways. All four belts stay tight the whole
// time:
//  - the two belts getting longer fastest are position-controlled: they set the path;
//  - the other two are reeled in at a set current: they take up whatever the real geometry needs, so the belts
//    stay tight even while the anchor estimate is still wrong.
// A belt can't be tension-controlled while it pays out (the gearbox back-drives at 8-21 kg, docs/arm-behavior.md),
// so the pulling belts must be the ones getting shorter. The roles rotate with the direction of travel. When three
// belts get longer at once, all three are position-controlled and nothing is recorded. The pulling targets are
// chosen so the held belts land at the measuring tension: the moving version of planBalancedPull(), with the
// sled's sliding friction in the force balance.
//
// update() takes the four measured XY-plane distances (anchor to router centre, as readBeltDistances() gives them)
// and returns, for each belt, a distance to hold or a tension to pull at. Samples, averaged over ~10 mm of path and
// stretch-compensated with the planned tensions, go into a buffer the caller owns. No hardware access.

struct SpiralSweepConfig {
    float centerX           = 0;  // centre of the spiral, frame coordinates (mm)
    float centerY           = 0;
    float halfWidth         = 500;  // the outer ring (mm)
    float halfHeight        = 500;
    float firstRing         = 150;               // radius of the first ring (mm)
    float speed             = 15;                // along the path (mm/s)
    int   turns             = 4;                 // laps, out and back together
    bool  outAndBack        = true;              // spiral back in between the outbound rings, the other way round
    float tensionKg         = 9;                 // measuring tension
    float frictionKg        = 2;                 // sliding friction of the sled
    float armExtMm          = 153.4f;            // arm length + belt end extension (stretch compensation)
    float stretchPerKgPerMm = 9.81f / 100000.f;  // g / EA
    float windowMm          = 10;                // one sample per this much path
    float takeUpMm          = 1.0f;              // a belt that has just started pulling must come in this far first
    float offsetDecayMmS    = 1.0f;              // how fast a held belt's starting offset is worked out
    float holdErrorMm       = 8;                 // a held belt this far off its target for HOLD_ERROR_MS: fail
    float payoutMm          = 3;                 // a pulling belt this much (+ stretch) longer than its shortest: fail
    float growStep          = 0.05f;             // how far the spiral may grow per check of the anchor uncertainty
    float accel             = 20;                // mm/s^2 when starting and stopping
};

enum class SpiralBeltMode : uint8_t { Hold, Pull };

struct SpiralCommand {
    SpiralBeltMode mode[4]      = { SpiralBeltMode::Hold, SpiralBeltMode::Hold, SpiralBeltMode::Hold, SpiralBeltMode::Hold };
    float          holdMm[4]    = {};  // Hold: the XY-plane distance to hold
    float          pullKg[4]    = {};  // Pull: the tension to pull at
    float          pullSpeed[4] = {};  // Pull: how fast the belt should come in (mm/s), for the feed-forward
};

class SpiralSweep {
public:
    enum class Phase { Idle, LeadIn, Out, Ring, Back, LeadOut, Done, Failed };
    // Why a tick's data was not kept (the first reason that applied), for tuning on a machine: three belts were
    // held; the tension plan could not be solved; starting or stopping; a belt that had just started pulling was
    // still taking up; a pulling belt's current was off its target; a held belt was too far from its target.
    enum class Loss : uint8_t { None, ThreeHeld, NoPlan, Ramp, TakeUp, Current, Lag, COUNT };
    static const char* lossName(Loss why);

    static constexpr unsigned long TICK_MS          = 10;
    static constexpr unsigned long HOLD_ERROR_MS    = 300;
    static constexpr float         BLEND_S          = 2.0f;  // a new anchor estimate is blended in over this long
    static constexpr float         MIN_KG_FRAC      = 0.5f;  // pulling targets stay within these fractions of the tension
    static constexpr float         MAX_KG_FRAC      = 1.6f;
    static constexpr float         FOLLOW_MM        = 2.0f;  // a held belt further than this from its target: no data
    static constexpr int           MIN_WINDOW_TICKS = 5;

    void                     configure(const SpiralSweepConfig& config);
    const SpiralSweepConfig& config() const { return _cfg; }

    // Starts at the sled's position (fitted from the measured distances and the anchor estimate: tlX, tlY, trX, trY,
    // brX). Samples go into buffer[0, capacity).
    void begin(unsigned long now, const float d[4], const double anchors[5], SpiralSample* buffer, int capacity);

    // Call every loop; acts once per TICK_MS. pullOk: each pulling belt's current loop is on its target.
    const SpiralCommand& update(unsigned long now, const float d[4], const bool pullOk[4]);

    // A new anchor estimate (blended in over BLEND_S)
    void setAnchors(const double anchors[5]);

    // The spiral grows only as far as the caller allows: it checks the anchor uncertainty on the ring at nextRho()
    // and calls allowRho(). Held at the limit for a whole lap, it grows by growStep anyway (circling one ring adds
    // little, and slow tension drift builds up).
    float nextRho() const;
    void  allowRho(float rho);
    float allowedRho() const { return _rhoAllowed; }
    void  ringPoint(float rho, float theta, float& x, float& y) const;  // a point of the ring at rho (frame coordinates)

    Phase                phase() const { return _phase; }
    bool                 done() const { return _phase == Phase::Done; }
    bool                 failed() const { return _phase == Phase::Failed; }
    const char*          failure() const { return _failure; }
    const SpiralCommand& command() const { return _cmd; }
    int                  sampleCount() const { return _count; }
    bool                 bufferFull() const { return _count >= _cap; }
    float                rho() const { return _rho; }
    float                laps() const { return _laps; }
    float                pathMm() const { return _pathMm; }
    float                seconds() const { return _t; }
    float                targetX() const { return _x; }
    float                targetY() const { return _y; }
    int                  forcedGrowth() const { return _forced; }
    float                keptFraction() const { return _movingTicks ? float(_keptTicks) / _movingTicks : 0; }
    long                 movingTicks() const { return _movingTicks; }
    long                 keptTicks() const { return _keptTicks; }
    long                 lostTicks(Loss why) const { return _lost[int(why)]; }
    Loss                 mainLoss() const;                                     // the reason that cost the most ticks so far
    float                holdError(int belt) const { return _holdErr[belt]; }  // held belt: reading minus target, mm
    bool                 pulling(int belt) const { return _pull[belt]; }

private:
    void  advance(float ds);
    float pathSpeed(float dpdth) const;
    float segmentRemaining(float dpdth) const;
    void  startLine(float x1, float y1, Phase phase);
    void  assignRoles(const float rate[4], const float d[4], const float D[4]);
    void  emitWindow();
    void  fail(const char* why, int belt);

    SpiralSweepConfig _cfg;
    Phase             _phase = Phase::Idle;

    double _a[5]       = {};  // anchors in use (blending toward _aTarget)
    double _aTarget[5] = {};

    // Path
    float _x = 0, _y = 0, _px = 0, _py = 0;  // the point on the path now and one tick ago
    float _vx = 1, _vy = 0;                  // direction of travel
    float _fx = 0, _fy = 0;                  // the sled position fitted to the measured lengths
    float _theta = 0, _rho = 0, _rho0 = 0, _pitch = 0, _rhoAllowed = 1;
    float _backTheta = 0;  // angle travelled on the way back
    float _ringLeft  = 0;
    float _heldTheta = 0;  // angle travelled while held at the allowed ring
    int   _forced    = 0;
    float _laps      = 0;
    float _lx0 = 0, _ly0 = 0, _lx1 = 0, _ly1 = 0, _lLen = 0, _lPos = 0;  // lead-in / lead-out line
    float _segDist  = 0;                                                 // path travelled since the last stop
    float _speedNow = 0;

    // Time
    unsigned long _start = 0, _last = 0;
    float         _t = 0;

    // Belts
    bool          _pull[4]         = {};
    bool          _rolesSet        = false;
    float         _roleStart[4]    = {};  // measured distance when the belt started pulling
    float         _shortest[4]     = {};  // shortest it has been since
    float         _offset[4]       = {};  // a held belt's target = model distance + offset
    unsigned long _holdErrSince[4] = {};
    float         _Dprev[4]        = {};
    SpiralCommand _cmd;

    // Sample window
    float   _wd[4] = {}, _wc[4] = {}, _wt = 0, _wx = 0, _wy = 0, _wLen = 0;
    int     _wn    = 0;
    uint8_t _wMask = 0;

    SpiralSample* _buf   = nullptr;
    int           _cap   = 0;
    int           _count = 0;

    float       _pathMm      = 0;
    long        _movingTicks = 0, _keptTicks = 0;
    long        _lost[int(Loss::COUNT)] = {};
    float       _holdErr[4]             = {};
    const char* _failure                = "";
    char        _failText[48]           = {};
};
