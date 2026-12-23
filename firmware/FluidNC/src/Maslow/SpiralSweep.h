// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#pragma once

#include <cstdint>

#include "SpiralSolver.h"  // SpiralSample

// The motion and data side of the spiral Find Anchors (Maslow_Spiral).
//
// The sled spirals out from the centre to the outer ring in about a lap, goes round the outer ring, turns back at
// an end of its short axis and goes round it the other way, so every part of the ring is crossed both ways, then
// returns to the centre. The outer ring is where the readings pin the anchors down; the way out is only as long as
// it takes for the anchor estimate to be good enough to go there. All four belts stay tight the whole time:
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
    float centerX           = 0;  // centre of the spiral at the start, frame coordinates (mm); then it follows the anchors
    float centerY           = 0;
    float halfWidth         = 500;  // the outer ring (mm)
    float halfHeight        = 500;
    // With frameFraction the ring's size follows the anchors too: this fraction of the frame's width and height each way
    // from the centre, up to maxHalfWidth x maxHalfHeight (0: no limit). 0: it stays halfWidth x halfHeight.
    float frameFraction     = 0;
    float maxHalfWidth      = 0;
    float maxHalfHeight     = 0;
    float firstRing         = 150;               // radius of the first ring (mm)
    float speed             = 15;                // along the path (mm/s)
    int   turns             = 4;                 // laps in all: the way out, then the outer ring
    float outLaps           = 1;                 // laps from the first ring out to the outer one (if allowed to grow)
    bool  outAndBack        = true;              // half the outer-ring laps one way, half back the other way
    float tensionKg         = 9;                 // measuring tension
    float frictionKg        = 2;                 // sliding friction of the sled
    float armExtMm          = 153.4f;            // arm length + belt end extension (stretch compensation)
    float stretchPerKgPerMm = BeltGeometry::BELT_STRETCH_PER_KG;  // g / EA
    float windowMm          = 10;                // one sample per this much path
    float takeUpMm          = 1.0f;              // a belt that has just started pulling must come in this far first
    float slackMm           = 3.0f;              // a pulling belt this far off the path's rate within a second: no data
    float offsetDecayMmS    = 1.0f;              // how fast a held belt's starting offset is worked out
    float holdErrorMm       = 8;                 // a held belt this far off its target for HOLD_ERROR_MS: fail
    float payoutMm          = 3;                 // a pulling belt this much (+ stretch) longer than its shortest: fail
    float growStep          = 0.1f;              // how far the spiral may grow per check of the anchor uncertainty
    float accel             = 20;                // mm/s^2 when starting and stopping
    float shiftMmS          = 5;                 // how fast at most the path closes on a ring a new estimate has moved
    // What drives a held belt (Calibration::spiral_loop()): SpiralCommand::holdPwm, which is what paying out at the path's
    // speed takes, plus holdGainPwmPerMm x (target - reading). So a belt that is pulled out as it should be runs on its
    // target, and one that is behind it isn't being pulled out. Until 2026-12-22 the belts' usual loop drove it, with twice the
    // gain and no feed-forward: at that gain a Mini's belts changed direction twice a second and stood still in between.
    float holdPwmPerMmS    = 22;   // 970 / belt mm per turn of the encoder roller (SpiralFindAnchorsConfig)
    float holdStartPwm     = 18;   // on top of that, to turn at all (friction, less the help of the belt's pull)
    float holdGainPwmPerMm = 239;  // 10500 / belt mm per turn
    // The encoder reads the belt after the spool, so a motor that pays out faster than the belt is pulled out unwinds
    // belt inside the arm (docs/arm-behavior.md). A held belt is never driven for more than paying out this much faster than
    // it is really leaving. 0: no limit.
    float leadMarginMmS = 8;
    float slowLagMm     = 1.0f;  // a held belt this far behind its target: the path slows down
    float stopLagMm     = 3.5f;  // and at this much it waits
    // The path slows down and picks up again at these rates (of its full speed, per second), so that the sled isn't jerked
    float feedFallPerS  = 4.0f;
    float feedRisePerS  = 1.5f;
    float waitFailS     = 6;      // waiting this long: the sled isn't coming, fail
    // Waiting, the path still creeps at this fraction of its speed. Stopped dead, the held belts can't pay out and the
    // pulling belts can't give back, so a sled that a pull has drawn a few mm off the path is locked there by three
    // belts and the fourth never comes out (a Mini, 2026-11-24)
    float waitFeed      = 0.05f;
    float boostLagMm    = 0.6f;  // a held belt this far behind: its planned tension is raised
    float boostRiseKgS  = 3;
    float boostFallKgS  = 0.2f;
    float boostMaxKg    = 6;
    // Once the path has to slow down for the sled, the pulls may be stronger, from MIN/MAX_KG_FRAC up to
    // MIN/MAX_KG_FRAC_WAIT over the first of these times, and back over the second once it is following again. An arm
    // can pull several kg less than its current says: planned at the minimum it then pulls nothing at all.
    float strainRiseS = 0.9f;
    float strainFallS = 13.5f;
};

enum class SpiralBeltMode : uint8_t { Hold, Pull };

struct SpiralCommand {
    SpiralBeltMode mode[4]      = { SpiralBeltMode::Hold, SpiralBeltMode::Hold, SpiralBeltMode::Hold, SpiralBeltMode::Hold };
    float          holdMm[4]    = {};  // Hold: the XY-plane distance to hold
    float          holdPwm[4]   = {};  // Hold: the drive that pays the belt out at the path's speed
    float          pullKg[4]    = {};  // Pull: the tension to pull at
    // Pull: how fast the belt should come in (mm/s), for the feed-forward. As at the path's full speed even while it waits for the
    // sled, because it is the pulls that bring the sled
    float pullSpeed[4] = {};
};

class SpiralSweep {
public:
    enum class Phase { Idle, LeadIn, Out, Ring, Back, LeadOut, Done, Failed };
    // Why a tick's data was not kept (the first reason that applied), for tuning on a machine: three belts were
    // held; the tension plan could not be solved; starting or stopping; a belt that had just started pulling was
    // still taking up; a pulling belt's current was off its target; a held belt was too far from its target; the path
    // was slowed or stopped to let the sled catch up.
    enum class Loss : uint8_t { None, ThreeHeld, NoPlan, Ramp, TakeUp, Current, Lag, Waiting, Slack, COUNT };
    static const char* lossName(Loss why);

    static constexpr unsigned long TICK_MS          = 10;
    static constexpr unsigned long HOLD_ERROR_MS    = 300;
    static constexpr float         BLEND_S          = 2.0f;  // the path closes on a ring that has moved over this long
    static constexpr float         MIN_KG_FRAC      = 0.7f;  // pulling targets stay within these fractions of the tension
    static constexpr float         MAX_KG_FRAC      = 1.6f;
    static constexpr float         MIN_KG_FRAC_WAIT = 0.9f;  // and within these while the path waits for the sled
    static constexpr float         MAX_KG_FRAC_WAIT = 1.9f;
    static constexpr float         MAX_KG_WAIT      = 17.5f;  // whatever the tension: from about 18 kg a gearbox at rest slides
    static constexpr float         SHARE_KG_FRAC    = 0.5f;   // a tight held belt gives a slack one all but this much
    static constexpr float         FOLLOW_MM        = 2.0f;  // a held belt further than this from its target: no data
    static constexpr int           MIN_WINDOW_TICKS = 5;
    static constexpr float         START_MM_S       = 2.0f;  // a held belt has all of holdStartPwm from this speed on
    static constexpr float         SLIP_S           = 1.0f;  // a pulling belt's run from the path's rate is summed over this long
    // and how far it has fallen behind since it began to pull is forgotten over this long (once this run has an estimate of the
    // anchors): a belt that crawls goes slack slowly
    static constexpr float LOOSE_S  = 10.0f;
    static constexpr float LOOSE_MM = 4.0f;  // no data past this

    void                     configure(const SpiralSweepConfig& config);
    const SpiralSweepConfig& config() const { return _cfg; }

    // Starts at the sled's position (fitted from the measured distances and the anchor estimate: tlX, tlY, trX, trY,
    // brX). Samples go into buffer[0, capacity).
    void begin(unsigned long now, const float d[4], const double anchors[5], SpiralSample* buffer, int capacity);

    // Call every loop; acts once per TICK_MS. pullOk: each pulling belt's current loop is on its target.
    const SpiralCommand& update(unsigned long now, const float d[4], const bool pullOk[4]);

    // A new anchor estimate: the same sled and belts seen in another frame. The ring moves to that frame's centre (and
    // takes its size, with frameFraction), while the path carries on from where the held belts' targets have the sled,
    // so no belt is asked for a jump, and closes on the ring slowly. False, and nothing changes, while the sled is on
    // its way to the first ring or back to the centre.
    bool setAnchors(const double anchors[5]);

    // The spiral grows only as far as the caller allows: it checks the anchor uncertainty on the ring at nextRho()
    // and calls allowRho(). Held at the limit for a whole lap, it grows by growStep anyway (circling one ring adds
    // little, and slow tension drift builds up).
    float nextRho() const;
    void  allowRho(float rho);
    float allowedRho() const { return _rhoAllowed; }
    // The frame's shape isn't known yet: the spiral stays within `rings` first rings of its centre, without the growth after
    // a whole lap until there has been a setAnchors()
    void  stayInside(float rings);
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
    float                targetX() const { return _x; }  // the path point, in the frame of the anchors in use
    float                targetY() const { return _y; }
    float                centerX() const { return _cx; }  // the ring now
    float                centerY() const { return _cy; }
    float                halfWidth() const { return _hw; }
    float                halfHeight() const { return _hh; }
    float                shift() const;  // how far the path still is from the ring, after new estimates (mm)
    int                  forcedGrowth() const { return _forced; }
    float                keptFraction() const { return _movingTicks ? float(_keptTicks) / _movingTicks : 0; }
    long                 movingTicks() const { return _movingTicks; }
    long                 keptTicks() const { return _keptTicks; }
    long                 lostTicks(Loss why) const { return _lost[int(why)]; }
    Loss                 mainLoss() const;                                     // the reason that cost the most ticks so far
    float                holdError(int belt) const { return _holdErr[belt]; }  // held belt: reading minus target, mm
    bool                 pulling(int belt) const { return _pull[belt]; }
    // > 0: how far the path has left the belt behind, mm, within the last second (slip) or since it began to pull, whichever is more
    float                slip(int belt) const { return _slip[belt]; }
    float                behind(int belt) const { return _slip[belt] > _loose[belt] ? _slip[belt] : _loose[belt]; }
    float                feed() const { return _feed; }                  // 1: full path speed; 0: waiting for the sled
    float                boost(int belt) const { return _boost[belt]; }  // kg added to a held belt's planned tension
    float                plannedKg(int belt) const { return _plan[belt]; }
    float                speedNow() const { return _speedNow; }

private:
    void  advance(float ds);
    float pathSpeed(float dpdth, float feed) const;
    float segmentRemaining(float dpdth) const;
    void  startLine(float x1, float y1, Phase phase);
    float entryAngle(float x, float y, const float ax[4], const float ay[4]) const;
    void  placeRing(const float ax[4], const float ay[4]);
    void  assignRoles(const float rate[4], const float d[4], const float D[4]);
    void  emitWindow();
    void  fail(const char* why, int belt);

    SpiralSweepConfig _cfg;
    Phase             _phase = Phase::Idle;

    double _a[5] = {};  // anchors in use

    // Path
    float _x = 0, _y = 0, _px = 0, _py = 0;  // the point on the path now and one tick ago
    float _vx = 1, _vy = 0;                  // direction of travel
    float _cx = 0, _cy = 0, _hw = 1, _hh = 1;  // the outer ring: centre and half size
    float _sx = 0, _sy = 0;                    // the path is this far off the spiral, and closing on it
    float _fx = 0, _fy = 0;                  // the sled position fitted to the measured lengths
    float _theta = 0, _rho = 0, _rho0 = 0, _pitch = 0, _rhoAllowed = 1;
    float _backTheta = 0;  // angle travelled on the way back
    float _ringLeft  = 0;
    float _ringEach  = 1;  // laps of the outer ring each way
    float _ringTotal = 0;  // angle of the outer ring travelled before the turn back
    float _heldTheta = 0;  // angle travelled while held at the allowed ring
    int   _forced    = 0;
    bool  _mayForce  = true;
    bool  _fitted    = false;  // the anchors in use are an estimate from this run
    float _strain    = 0;  // 0..1: how far the pulls' limits have moved to the _WAIT ones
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
    float         _dLast[4]        = {};  // last readings, for the belts' measured speeds
    float         _vOut[4]         = {};  // measured pay-out speed, mm/s (smoothed)
    float         _slip[4]         = {};  // reading minus path, as it changed over the last SLIP_S, mm
    float         _loose[4]        = {};  // and over the last LOOSE_S of its pull
    float         _boost[4]        = {};
    float         _plan[4]         = {};
    float         _feed            = 1;
    unsigned long _waitSince       = 0;
    int           _heldBefore      = 0;  // how many belts were held a tick ago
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
    char        _failText[72]           = {};
};
