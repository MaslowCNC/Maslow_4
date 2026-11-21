// A quasi-static Maslow for the spiral Find Anchors tests (SpiralSweep, SpiralFindAnchors).
//
// Matched to docs/arm-behavior.md and docs/calibration-simulation/spiral-simulator.js:
//  - a held (position-controlled) belt reads exactly its commanded distance;
//  - a pulling belt sits at its commanded tension plus its arm's current -> tension error (bias, drift, noise);
//  - the held belts' tensions are whatever the force balance with the pulling belts and the sled's sliding friction
//    (against the direction of travel) makes them, and the sled sits where the held belts put it;
//  - belts stretch: a reading is short by beltLength * g / EA * (tension - measuring tension).
#pragma once

#include <algorithm>
#include <cmath>
#include <random>

#include "Maslow/SpiralSweep.h"

namespace spiraltest {

    inline void anchorsOf(const double* P, double ax[4], double ay[4]) {
        ax[0] = P[0];
        ay[0] = P[1];
        ax[1] = P[2];
        ay[1] = P[3];
        ax[2] = 0;
        ay[2] = 0;
        ax[3] = P[4];
        ay[3] = 0;
    }

    // Least-squares sled position from four distances
    inline void solvePosition(const double d[4], const double* P, double& x, double& y) {
        double ax[4], ay[4];
        anchorsOf(P, ax, ay);
        for (int it = 0; it < 40; it++) {
            double hxx = 0, hxy = 0, hyy = 0, gx = 0, gy = 0;
            for (int j = 0; j < 4; j++) {
                double dx = x - ax[j], dy = y - ay[j], r = std::hypot(dx, dy) + 1e-12;
                double jx = dx / r, jy = dy / r, e = r - d[j];
                hxx += jx * jx;
                hxy += jx * jy;
                hyy += jy * jy;
                gx += jx * e;
                gy += jy * e;
            }
            double det = hxx * hyy - hxy * hxy;
            double sx = (hyy * gx - hxy * gy) / det, sy = (hxx * gy - hxy * gx) / det;
            x -= sx;
            y -= sy;
            if (std::fabs(sx) + std::fabs(sy) < 1e-10) {
                break;
            }
        }
    }

    // Error of "move to q" over an area when the machine uses `est` but the anchors are `truth`, after removing the
    // best-fit rigid motion (a shift or rotation of the whole work is not a part error). Returns the rms, mm.
    inline double distortion(const double* truth, const double* est, double cx, double cy, double w, double h, double* maxOut = nullptr) {
        double ex[4], ey[4];
        anchorsOf(est, ex, ey);
        const int nx = 13, ny = 9;
        double    qx[nx * ny], qy[nx * ny], errx[nx * ny], erry[nx * ny];
        int       n = 0;
        for (int i = 0; i < nx; i++) {
            for (int j = 0; j < ny; j++) {
                double x = cx + (double(i) / (nx - 1) - 0.5) * w, y = cy + (double(j) / (ny - 1) - 0.5) * h;
                double L[4];
                for (int k = 0; k < 4; k++) {
                    L[k] = std::hypot(x - ex[k], y - ey[k]);
                }
                double px = x, py = y;
                solvePosition(L, truth, px, py);
                qx[n]   = x;
                qy[n]   = y;
                errx[n] = px - x;
                erry[n] = py - y;
                n++;
            }
        }
        double mqx = 0, mqy = 0, mex = 0, mey = 0;
        for (int k = 0; k < n; k++) {
            mqx += qx[k] / n;
            mqy += qy[k] / n;
            mex += errx[k] / n;
            mey += erry[k] / n;
        }
        double num = 0, den = 0;
        for (int k = 0; k < n; k++) {
            double dx = qx[k] - mqx, dy = qy[k] - mqy;
            num += -dy * (errx[k] - mex) + dx * (erry[k] - mey);
            den += dx * dx + dy * dy;
        }
        const double w0 = num / den;
        double       ss = 0, mx = 0;
        for (int k = 0; k < n; k++) {
            double dx = qx[k] - mqx, dy = qy[k] - mqy;
            double e = std::hypot(errx[k] - mex + w0 * dy, erry[k] - mey - w0 * dx);
            ss += e * e;
            mx = std::max(mx, e);
        }
        if (maxOut) {
            *maxOut = mx;
        }
        return std::sqrt(ss / n);
    }

    struct VirtualMaslow {
        double                           P[5]       = {};               // the real anchors: tlX, tlY, trX, trY, brX
        double                           armExt     = 153.4;            // arm length + belt end extension
        double                           stretch    = 9.81 / 100000.0;  // g / EA
        double                           t0         = 9;                // the measuring tension (where readings are exact)
        double                           frictionKg = 2;                // sliding friction of the sled
        double                           bias[4]    = {};               // each arm's current -> tension error, kg
        double                           drift[4]   = {};               // its drift, kg per second
        double                           noiseKg    = 0;                // per tick
        double                           tension[4] = { 9, 9, 9, 9 };
        double                           x = 0, y = 0;         // the sled
        double                           vx = 1, vy = 0;       // direction it is moving (smoothed)
        double                           svx = 0, svy = 0;     // smoothed displacement per tick
        double                           tickS        = 0.01;  // how often step() is called
        bool                             stuck[4]     = {};    // a belt whose motor doesn't move (guard tests)
        double                           stuckRead[4] = {};
        double                           extraRead[4] = {};  // added to a reading (a belt being dragged out, for guard tests)
        std::mt19937                     rng { 7 };
        std::normal_distribution<double> gauss { 0.0, 1.0 };

        void place(double px, double py) {
            x = px;
            y = py;
            for (double& t : tension) {
                t = t0;
            }
        }
        double distance(int i) const {
            double ax[4], ay[4];
            anchorsOf(P, ax, ay);
            return std::hypot(x - ax[i], y - ay[i]);
        }
        double stretchK(double D) const { return std::max(D - armExt, 0.0) * stretch; }
        double reading(int i) const {
            if (stuck[i]) {
                return stuckRead[i];
            }
            double D = distance(i);
            return D - stretchK(D) * (tension[i] - t0) + extraRead[i];
        }
        void readings(float d[4]) const {
            for (int i = 0; i < 4; i++) {
                d[i] = float(reading(i));
            }
        }
        // the true distance at which a belt reads `target` with tension T
        double distanceFor(double target, double T) const {
            double k = stretch * (T - t0);
            return (target - armExt * k) / (1 - k);
        }
        void stick(int i) {
            stuckRead[i] = reading(i);
            stuck[i]     = true;
        }

        static bool intersect(double x0, double y0, double r0, double x1, double y1, double r1, double& x, double& y) {
            double dx = x1 - x0, dy = y1 - y0, d = std::hypot(dx, dy);
            if (d < 1e-9 || d > r0 + r1 || d < std::fabs(r0 - r1)) {
                return false;
            }
            double a = (r0 * r0 - r1 * r1 + d * d) / (2 * d), h = std::sqrt(std::max(r0 * r0 - a * a, 0.0));
            double mx = x0 + a * dx / d, my = y0 + a * dy / d;
            double p1x = mx + h * dy / d, p1y = my - h * dx / d, p2x = mx - h * dy / d, p2y = my + h * dx / d;
            if (std::hypot(p1x - x, p1y - y) < std::hypot(p2x - x, p2y - y)) {
                x = p1x;
                y = p1y;
            } else {
                x = p2x;
                y = p2y;
            }
            return true;
        }

        // One tick: the pulling belts pull, and the sled settles where the held belts and the force balance put it
        void step(const SpiralCommand& cmd, double seconds) {
            double ax[4], ay[4];
            anchorsOf(P, ax, ay);
            int held[4], pull[4], nh = 0, np = 0;
            for (int i = 0; i < 4; i++) {
                if (cmd.mode[i] == SpiralBeltMode::Hold) {
                    held[nh++] = i;
                } else {
                    pull[np++] = i;
                    tension[i] = cmd.pullKg[i] + bias[i] + drift[i] * seconds + noiseKg * gauss(rng);
                }
            }
            const double ox = x, oy = y;
            auto         holdRead = [&](int i) { return stuck[i] ? stuckRead[i] : double(cmd.holdMm[i]); };
            if (nh == 2) {
                const int h0 = held[0], h1 = held[1];
                for (int it = 0; it < 4; it++) {
                    double ux[4], uy[4];
                    for (int i = 0; i < 4; i++) {
                        double D = std::hypot(ax[i] - x, ay[i] - y);
                        ux[i]    = (ax[i] - x) / D;
                        uy[i]    = (ay[i] - y) / D;
                    }
                    // Sliding friction only once it is really sliding: near standstill friction is static and takes any
                    // direction, and a kinetic model would flip with every tiny wobble
                    const double sliding = std::min(1.0, std::hypot(svx, svy) / (tickS * 2.0));
                    double       fx = frictionKg * sliding * vx, fy = frictionKg * sliding * vy;
                    for (int k = 0; k < np; k++) {
                        fx -= tension[pull[k]] * ux[pull[k]];
                        fy -= tension[pull[k]] * uy[pull[k]];
                    }
                    double det = ux[h0] * uy[h1] - uy[h0] * ux[h1];
                    if (std::fabs(det) > 1e-6) {
                        tension[h0] = std::max(0.1, (fx * uy[h1] - fy * ux[h1]) / det);
                        tension[h1] = std::max(0.1, (ux[h0] * fy - uy[h0] * fx) / det);
                    }
                    intersect(
                        ax[h0], ay[h0], distanceFor(holdRead(h0), tension[h0]), ax[h1], ay[h1], distanceFor(holdRead(h1), tension[h1]), x, y);
                }
            } else if (nh >= 3) {
                // Three held belts: the sled settles at the best fit of their circles
                for (int it = 0; it < 20; it++) {
                    double hxx = 0, hxy = 0, hyy = 0, gx = 0, gy = 0;
                    for (int k = 0; k < nh; k++) {
                        int    i  = held[k];
                        double dx = x - ax[i], dy = y - ay[i], D = std::hypot(dx, dy);
                        double jx = dx / D, jy = dy / D, e = D - distanceFor(holdRead(i), t0);
                        hxx += jx * jx;
                        hxy += jx * jy;
                        hyy += jy * jy;
                        gx += jx * e;
                        gy += jy * e;
                    }
                    double det = hxx * hyy - hxy * hxy;
                    if (std::fabs(det) < 1e-9) {
                        break;
                    }
                    x -= (hyy * gx - hxy * gy) / det;
                    y -= (hxx * gy - hxy * gx) / det;
                }
                for (int k = 0; k < nh; k++) {
                    tension[held[k]] = t0;
                }
            }
            // Friction opposes the velocity, which inertia and damping keep smooth: a quasi-static model that took the
            // last tick's displacement would let stretch and friction chase each other round
            svx += 0.1 * ((x - ox) - svx);
            svy += 0.1 * ((y - oy) - svy);
            double sl = std::hypot(svx, svy);
            if (sl > 1e-9) {
                vx = svx / sl;
                vy = svy / sl;
            }
        }
    };

}
