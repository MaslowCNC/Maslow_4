// A Maslow whose belts can only pull, for the spiral Find Anchors tests.
//
// The quasi-static machine in SpiralVirtualMachine.h puts the sled wherever the held belts' lengths say, even where one of
// them would have to push it there. Here the belts' tensions move the sled, so a path the belts can't follow leaves a belt
// slack and another one jammed, as on the machine (36vmaslow.local, 2026-12-22). Matched to docs/arm-behavior.md:
//  - an arm reels in at a speed set by its command and its load, needs a breakaway force to start, and delivers less
//    tension than its current says; at rest its gearbox holds until about 21 kg, then slides;
//  - the encoder reads the belt after the spool: paying out faster than the sled takes the belt first pushes a little of it
//    out, then unwinds belt inside the arm, which has to be reeled in again before the arm pulls;
//  - a belt paying out sticks now and then for a moment. In the traces of 2026-11-24 and 2026-12-22 the held belts are over
//    0.35 mm further behind than their loop explains up to 20 % of the time, once or twice a second. That alone drives
//    their planned extra tension up: without it, machines that look like a real run that finished never finish here;
//  - the sled moves only when the belts together pull harder than its sliding friction;
//  - with armStickKgMm, an arm stays where it is until its belt pulls across it hard enough, then turns until half of that is
//    left. Until then the belt goes round a corner: at 10 degrees it reads 2 mm too long for a straight line, at 15 more
//    than 4. The recording of the run of 2026-12-22 15:06 fits best with about 350 kg mm (3.5 Nm) for TR.
#pragma once

#include <algorithm>
#include <cmath>
#include <random>

#include "Maslow/SpiralFindAnchors.h"

namespace spiraltest {

    struct DynamicMaslow {
        double P[5]            = {};     // the real anchors: tlX, tlY, trX, trY, brX
        double armExt          = 153.4;  // arm length + belt end extension, mm
        double mmPerRev        = 69.96;  // belt per turn of the encoder roller (a Mini)
        double frictionKg      = 3;      // sliding friction of the sled
        double stiction        = 1.2;    // static friction, as a multiple of it
        double damping         = 0.08;   // kg per mm/s
        double toeMm           = 0.5;    // how far a belt stretches before it reaches its full stiffness
        double pushMm          = 2.3;    // how much belt a motor can push out of an arm past the encoder
        double breakawayKg     = 2.5;
        double adcPerPwm       = 10.5;            // a Mini's motors: 9 to 12, standing still
        double lossKg[4]       = { 1, 1, 1, 1 };  // a pulling arm's tension is this much under what its current says
        double sticksPerS      = 0.3;             // how often a belt paying out sticks, for 40-120 ms
        double armStickKgMm[4] = {};              // what it takes to turn an arm; 0: it always points at its anchor
        double x = 0, y = 0;                      // the sled

        struct Arm {
            double spool     = 0;  // belt let off the spool, mm
            double belt      = 0;  // belt past the encoder, mm: what is read
            double speed     = 0;  // mm/s, > 0 paying out
            double tension   = 9;  // kg
            double current   = 0;  // ADC, and as the 50 ms average the loops see
            double average   = 0;
            double wait      = 0;  // s until the motor answers a change of direction, or the belt comes loose
            double nextStick = 0;  // s
            int    direction = 0;
            double angle     = 0;  // where the arm points, rad (with armStickKgMm)
            bool   turning   = false;
        } arm[4];

        std::mt19937                     rng { 5 };
        std::normal_distribution<double> gauss { 0.0, 1.0 };
        std::uniform_real_distribution<> any { 0.0, 1.0 };

        double anchorX(int i) const { return i == 0 ? P[0] : i == 1 ? P[2] : i == 3 ? P[4] : 0; }
        double anchorY(int i) const { return i == 0 ? P[1] : i == 1 ? P[3] : 0; }
        double distance(int i) const { return std::hypot(x - anchorX(i), y - anchorY(i)); }
        // The belt's way from the sled's centre: along the arm, then straight to the anchor
        double endX(int i) const { return x + armExt * std::cos(arm[i].angle); }
        double endY(int i) const { return y + armExt * std::sin(arm[i].angle); }
        double way(int i) const {
            return armStickKgMm[i] > 0 ? armExt + std::hypot(anchorX(i) - endX(i), anchorY(i) - endY(i)) : distance(i);
        }
        double stiffness(int i) const { return 1 / (BeltGeometry::BELT_STRETCH_PER_KG * std::max(distance(i) - armExt, 100.0)); }  // kg/mm
        double stretch9(int i) const { return 9 / stiffness(i) + toeMm / 2; }                    // readings are exact at 9 kg
        double tensionAt(int i, double belt) const {
            const double e = way(i) - belt + stretch9(i), k = stiffness(i);
            return e <= 0 ? 0 : e < toeMm ? k * e * e / (2 * toeMm) : k * (e - toeMm / 2);
        }
        // Belt hanging loose, between the arm and the anchor and inside the arm
        double slack(int i) const { return std::max(0.0, arm[i].belt - way(i) - stretch9(i)) + std::max(0.0, arm[i].spool - arm[i].belt); }

        // The sled at (px, py) with every belt tight
        void place(double px, double py, double kg = 10) {
            x = px;
            y = py;
            for (int i = 0; i < 4; i++) {
                arm[i]         = Arm();
                arm[i].angle   = std::atan2(anchorY(i) - y, anchorX(i) - x);
                arm[i].belt    = distance(i) + stretch9(i) - toeMm / 2 - kg / stiffness(i);
                arm[i].spool   = arm[i].belt;
                arm[i].tension = tensionAt(i, arm[i].belt);
            }
        }

        void readings(float d[4], float current[4]) {
            for (int i = 0; i < 4; i++) {
                d[i]       = float(std::round(arm[i].belt / 0.0171) * 0.0171);  // the encoder's steps
                current[i] = float(std::max(0.0, arm[i].average + 40 * gauss(rng)));
            }
        }

        void step(const SpiralOutput& out, const float d[4], double seconds) {
            double pwm[4];
            for (int i = 0; i < 4; i++) {
                if (out.mode[i] == SpiralBeltMode::Pull) {
                    pwm[i] = out.pwm[i];
                } else {
                    // MotorUnit::recomputePID() with the gains Calibration::spiral_loop() gives it
                    const double gain = SpiralFindAnchorsConfig().holdPwmPerRev / mmPerRev;
                    pwm[i]            = std::max(-1023.0, std::min(1023.0, out.holdPwm[i] + gain * (out.holdMm[i] - d[i])));
                }
            }
            const int    n = std::max(1, int(std::lround(seconds / 0.0005)));
            const double h = seconds / n;
            for (int k = 0; k < n; k++) {
                double fx = 0, fy = 0;
                for (int i = 0; i < 4; i++) {
                    drive(i, pwm[i], h);
                    turn(i, h);
                    const bool   sticks = armStickKgMm[i] > 0;
                    const double dx = anchorX(i) - (sticks ? endX(i) : x), dy = anchorY(i) - (sticks ? endY(i) : y), D = std::hypot(dx, dy);
                    fx += arm[i].tension * dx / D;
                    fy += arm[i].tension * dy / D;
                }
                const double f = std::hypot(fx, fy);
                if (f > frictionKg * (std::hypot(_vx, _vy) > 0.2 ? 1 : stiction)) {
                    _vx = (f - frictionKg) / damping * fx / f;
                    _vy = (f - frictionKg) / damping * fy / f;
                } else {
                    _vx = _vy = 0;
                }
                x += _vx * h;
                y += _vy * h;
            }
        }

    private:
        double _vx = 0, _vy = 0;

        void turn(int i, double h) {
            Arm& a = arm[i];
            if (armStickKgMm[i] <= 0) {
                return;
            }
            const double off    = std::remainder(std::atan2(anchorY(i) - endY(i), anchorX(i) - endX(i)) - a.angle, 2 * M_PI);
            const double moment = std::fabs(a.tension * armExt * std::sin(off)), stops = 0.5 * armStickKgMm[i];
            a.turning = moment > (a.turning ? stops : armStickKgMm[i]);
            if (a.turning) {
                a.angle += (off > 0 ? 1 : -1) * std::min(8.0, (moment - stops) / 12) * h;
            }
        }

        void drive(int i, double pwm, double h) {
            Arm&         a = arm[i];
            const double u = std::fabs(pwm), perInch = (adcPerPwm * 970 + 910) / mmPerRev;  // ADC per mm/s reeling in
            const int    want  = pwm > 0 ? 1 : pwm < 0 ? -1 : 0;
            double       speed = 0;
            a.tension          = tensionAt(i, a.belt);
            if (want < 0) {
                const bool   standing = a.speed > -0.3;
                const double spare    = adcPerPwm * u - 260 - 61.7 * (a.tension + lossKg[i]);  // ADC left over to move with
                if (spare > (standing ? 61.7 * breakawayKg : 0)) {
                    speed = -spare / perInch;
                }
            } else if (want > 0) {
                speed = std::max(0.0, (u - 22 - (a.tension < 1 ? 12 : 0)) * mmPerRev / 1105);
            }
            if (want != a.direction) {
                a.wait      = 0.04;
                a.direction = want;
            }
            if (want > 0 && sticksPerS > 0) {
                a.nextStick -= h;
                if (a.nextStick < 0) {
                    a.wait      = 0.04 + 0.08 * any(rng);
                    a.nextStick = -std::log(1 - 0.999 * any(rng)) / sticksPerS;
                }
            }
            if (a.wait > 0) {
                a.wait -= h;
                speed = 0;
            }
            a.speed += (speed - a.speed) * std::min(1.0, h / 0.03);
            a.current = want < 0 ? std::max(0.0, adcPerPwm * (u + 970 / mmPerRev * std::min(0.0, a.speed))) :
                        want > 0 ? std::max(80.0, 5.6 * u) :
                                   0;
            a.average += (a.current - a.average) * std::min(1.0, h / 0.025);
            a.spool += a.speed * h;
            if (a.tension > 21) {
                a.spool += (a.tension - 21) * 3 * h;  // the gearbox slides
            }
            a.belt             = std::min(a.belt, a.spool);
            const double loose = a.spool - a.belt;  // inside the arm
            if (loose > 0 && a.tension > 0.3) {
                a.belt += std::min(loose, (a.tension - 0.3) / std::max(2.0, stiffness(i) / 2));  // drawn out by the sled
            } else if (loose > 0 && a.speed > 0 && a.belt - way(i) - stretch9(i) < pushMm) {
                a.belt += std::min(loose, a.speed * h);  // pushed out by the motor
            }
            a.tension = tensionAt(i, a.belt);
        }
    };

}
