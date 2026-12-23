#include "Calibration.h"
#include "Maslow.h"
#include "BoardId.h"
#include "BeltPull.h"
#include "ExtendDone.h"
#include "../Kinematics/MaslowKinematics.h"
#include "../Kinematics/BeltGeometry.h"
#include "../Machine/MachineConfig.h"  // config->_axes, for each belt's max_travel_mm
#include "../Serial.h"
#include "../Settings.h"
#include "../System.h"
#include "SquareCalculation.h"
#include "SpiralFindAnchors.h"
#include "../FileStream.h"
#include "../Stepper.h"
#include <cstring>
#include <cstddef>
#include <esp_task_wdt.h>
#if __has_include(<esp_heap_caps.h>)
#    include <esp_heap_caps.h>
#endif
#include <algorithm>
#include <cmath>
#include <new>
#include <cstdio>
#include <vector>

namespace {
    inline void serviceCalibrationWatchdogs(bool yieldToScheduler = false) {
        // Keep both Maslow's update-loop watchdog and ESP task watchdog fed.
        Maslow.resetUpdateWatchdog();
        esp_task_wdt_reset();
        if (yieldToScheduler) {
            // During long compute loops, cooperatively yield so the scheduler can
            // run idle tasks on this core and avoid task-starvation resets.
            delay(0);
        }
    }

    struct CalibrationMeasurement {
        double tl;
        double tr;
        double bl;
        double br;
    };

    constexpr double LM_INITIAL_LAMBDA        = 0.001;
    constexpr double LM_LAMBDA_INCREASE       = 10.0;
    constexpr double LM_LAMBDA_DECREASE       = 0.1;
    constexpr int    LM_MAX_ITERATIONS        = 100;
    constexpr int    LM_MAX_REJECTIONS        = 20;
    constexpr double LM_CONVERGENCE_THRESHOLD = 1e-4;

    // Fitness gate thresholds — tune against real-machine logs before tightening
    constexpr double FITNESS_RMS_FAIL_MM              = 5.0;   // average belt error too large
    constexpr double FITNESS_MAX_RES_FAIL_MM          = 15.0;  // single-waypoint outlier

    struct CalibrationFitness {
        double rms;             // sqrt(SSR / 4N) — overall fitness analog, units: mm
        double maxResidual;     // max|r_i| — single worst belt-length error, mm
        double rmsPerAnchor[4]; // {tl, tr, bl, br} per-anchor RMS, mm
        bool   converged;       // true if step-norm < threshold within iteration cap
    };

    void bundleResiduals(const std::vector<CalibrationMeasurement>& measurements, const std::vector<double>& params, std::vector<double>& residuals) {
        const double tlX = params[0], tlY = params[1];
        const double trX = params[2], trY = params[3];
        const double brX = params[4];

        residuals.assign(measurements.size() * 4, 0.0);
        for (size_t i = 0; i < measurements.size(); i++) {
            const double sx = params[5 + 2 * i];
            const double sy = params[5 + 2 * i + 1];
            const auto&  m  = measurements[i];

            const double dTl = std::sqrt((sx - tlX) * (sx - tlX) + (sy - tlY) * (sy - tlY));
            const double dTr = std::sqrt((sx - trX) * (sx - trX) + (sy - trY) * (sy - trY));
            const double dBl = std::sqrt((sx) * (sx) + (sy) * (sy));
            const double dBr = std::sqrt((sx - brX) * (sx - brX) + (sy) * (sy));

            residuals[4 * i + 0] = dTl - m.tl;
            residuals[4 * i + 1] = dTr - m.tr;
            residuals[4 * i + 2] = dBl - m.bl;
            residuals[4 * i + 3] = dBr - m.br;
        }
    }

    double sumSquaredResiduals(const std::vector<double>& residuals) {
        double sum = 0.0;
        for (const double r : residuals) {
            sum += r * r;
        }
        return sum;
    }

    void estimateSledPosition(const CalibrationMeasurement& measurement, double tlX, double tlY, double trX, double trY, double brX, double& sx, double& sy) {
        sx = (tlX + trX) / 2.0;
        sy = (tlY + trY) / 4.0;

        const double anchorX[4] = { tlX, trX, 0.0, brX };
        const double anchorY[4] = { tlY, trY, 0.0, 0.0 };
        const double belt[4]    = { measurement.tl, measurement.tr, measurement.bl, measurement.br };

        for (int iter = 0; iter < 20; iter++) {
            double hxx = 0.0, hyy = 0.0, hxy = 0.0, gx = 0.0, gy = 0.0;
            for (int j = 0; j < 4; j++) {
                const double dx = sx - anchorX[j];
                const double dy = sy - anchorY[j];
                const double d  = std::sqrt(dx * dx + dy * dy) + 1e-10;
                const double r  = d - belt[j];
                const double jx = dx / d;
                const double jy = dy / d;
                hxx += jx * jx;
                hyy += jy * jy;
                hxy += jx * jy;
                gx += r * jx;
                gy += r * jy;
            }

            const double det = hxx * hyy - hxy * hxy + 1e-12;
            sx -= (hyy * gx - hxy * gy) / det;
            sy -= (hxx * gy - hxy * gx) / det;

            if (std::abs(gx) + std::abs(gy) < 1e-8) {
                break;
            }
        }
    }

    void measurementJacobiansAndResiduals(const CalibrationMeasurement& measurement,
                                          double                        tlX,
                                          double                        tlY,
                                          double                        trX,
                                          double                        trY,
                                          double                        brX,
                                          double                        sx,
                                          double                        sy,
                                          double (&jia)[4][5],
                                          double (&jis)[4][2],
                                          double (&ri)[4]) {
        for (size_t row = 0; row < 4; row++) {
            for (size_t col = 0; col < 5; col++) {
                jia[row][col] = 0.0;
            }
            jis[row][0] = 0.0;
            jis[row][1] = 0.0;
        }

        const double dxTl = sx - tlX;
        const double dyTl = sy - tlY;
        const double dTl  = std::sqrt(dxTl * dxTl + dyTl * dyTl) + 1e-12;

        const double dxTr = sx - trX;
        const double dyTr = sy - trY;
        const double dTr  = std::sqrt(dxTr * dxTr + dyTr * dyTr) + 1e-12;

        const double dBl = std::sqrt(sx * sx + sy * sy) + 1e-12;

        const double dxBr = sx - brX;
        const double dBr  = std::sqrt(dxBr * dxBr + sy * sy) + 1e-12;

        ri[0] = dTl - measurement.tl;
        ri[1] = dTr - measurement.tr;
        ri[2] = dBl - measurement.bl;
        ri[3] = dBr - measurement.br;

        jia[0][0] = -dxTl / dTl;
        jia[0][1] = -dyTl / dTl;
        jis[0][0] = dxTl / dTl;
        jis[0][1] = dyTl / dTl;

        jia[1][2] = -dxTr / dTr;
        jia[1][3] = -dyTr / dTr;
        jis[1][0] = dxTr / dTr;
        jis[1][1] = dyTr / dTr;

        jis[2][0] = sx / dBl;
        jis[2][1] = sy / dBl;

        jia[3][4] = -dxBr / dBr;
        jis[3][0] = dxBr / dBr;
        jis[3][1] = sy / dBr;
    }

    bool invertDamped2x2(double v00, double v01, double v11, double lambda, double (&inverse)[2][2]) {
        const double d00 = v00 + lambda * std::max(v00, 1e-10);
        const double d11 = v11 + lambda * std::max(v11, 1e-10);
        const double det = d00 * d11 - v01 * v01;
        if (std::abs(det) < 1e-12) {
            return false;
        }

        const double invDet = 1.0 / det;
        inverse[0][0]       = d11 * invDet;
        inverse[0][1]       = -v01 * invDet;
        inverse[1][0]       = -v01 * invDet;
        inverse[1][1]       = d00 * invDet;
        return true;
    }

    bool solve5x5(double matrix[5][5], const double rhs[5], double solution[5]) {
        double b[5];
        for (size_t i = 0; i < 5; i++) {
            b[i]        = rhs[i];
            solution[i] = 0.0;
        }

        for (size_t col = 0; col < 5; col++) {
            size_t pivot = col;
            for (size_t row = col + 1; row < 5; row++) {
                if (std::abs(matrix[row][col]) > std::abs(matrix[pivot][col])) {
                    pivot = row;
                }
            }
            if (std::abs(matrix[pivot][col]) < 1e-12) {
                return false;
            }
            if (pivot != col) {
                for (size_t k = col; k < 5; k++) {
                    std::swap(matrix[col][k], matrix[pivot][k]);
                }
                std::swap(b[col], b[pivot]);
            }

            const double pivotValue = matrix[col][col];
            for (size_t row = col + 1; row < 5; row++) {
                const double factor = matrix[row][col] / pivotValue;
                matrix[row][col]    = 0.0;
                for (size_t k = col + 1; k < 5; k++) {
                    matrix[row][k] -= factor * matrix[col][k];
                }
                b[row] -= factor * b[col];
            }
        }

        for (int row = 4; row >= 0; row--) {
            double sum = b[row];
            for (size_t col = row + 1; col < 5; col++) {
                sum -= matrix[row][col] * solution[col];
            }
            solution[row] = sum / matrix[row][row];
        }
        return true;
    }

    void accumulatePointBlocks(const CalibrationMeasurement& measurement,
                               double                        tlX,
                               double                        tlY,
                               double                        trX,
                               double                        trY,
                               double                        brX,
                               double                        sx,
                               double                        sy,
                               double (&u)[5][5],
                               double (&ga)[5],
                               double (&w)[5][2],
                               double (&gi)[2],
                               double& v00,
                               double& v01,
                               double& v11) {
        double jia[4][5];
        double jis[4][2];
        double ri[4];
        measurementJacobiansAndResiduals(measurement, tlX, tlY, trX, trY, brX, sx, sy, jia, jis, ri);

        v00 = 0.0;
        v01 = 0.0;
        v11 = 0.0;
        gi[0] = 0.0;
        gi[1] = 0.0;
        for (size_t a = 0; a < 5; a++) {
            w[a][0] = 0.0;
            w[a][1] = 0.0;
        }

        for (size_t row = 0; row < 4; row++) {
            const double js0 = jis[row][0];
            const double js1 = jis[row][1];
            v00 += js0 * js0;
            v01 += js0 * js1;
            v11 += js1 * js1;
            gi[0] += js0 * ri[row];
            gi[1] += js1 * ri[row];

            for (size_t a = 0; a < 5; a++) {
                const double ja = jia[row][a];
                ga[a] += ja * ri[row];
                w[a][0] += ja * js0;
                w[a][1] += ja * js1;
                for (size_t b = a; b < 5; b++) {
                    u[a][b] += ja * jia[row][b];
                }
            }
        }
    }
}  // namespace

// State of take_measurement_avg_with_check() and move_with_slack() that outlives one call. A Find Anchors run that
// ends early ($STOP, a failure) must not hand it to the next run: a move resumed with the last run's direction, step
// sizes and target would never reach its end point, and a measurement would mix in the readings taken before the stop.
static int  measurementRun = 0;     // the run within the waypoint's measurement
static bool moveStarting   = true;  // the next call of move_with_slack() begins a move
static void endMeasurementRuns();   // forgets a measurement that was in progress

// Helper function to get MaslowKinematics instance
static Kinematics::MaslowKinematics* getKinematics() {
    using namespace Kinematics;
    MaslowKinematics* kinematics = getMaslowKinematics();
    if (!kinematics) {
        log_error("MaslowKinematics not available");
    }
    return kinematics;
}

// #define UNKNOWN 0
// #define RETRACTING 1
// #define RETRACTED 2
// #define EXTENDING 3
// #define EXTENDEDOUT 4 //Extended is a reserved word
// #define TAKING_SLACK 5
// #define CALIBRATION_IN_PROGRESS 6
// #define READY_TO_CUT 7
// #define RELEASE_TENSION 8
// #define TENSIONED 10

// Constructor
Calibration::Calibration() {
    currentState = UNKNOWN;
    // Initialize calibration loop state variables
    calibrationDirection  = UP;
    measurementInProgress = true;
}

//------------------------------------------------------
//------------------------------------------------------ State Machine Functions
//------------------------------------------------------
int Calibration::getCurrentState() {
    return currentState;
}

//Prints the machine's current state
void Calibration::printCurrentState() {
    log_info("Current state: " << currentState);
}

// $STOP during Find Anchors: the measuring only runs while Grbl is in Homing, so $STOP's Idle stops it, but
// nothing else leaves CALIBRATION_IN_PROGRESS, and Find Anchors, Apply Tension and Release Tension are all
// refused from there. Go where a failed run goes: the belts are still attached at known lengths, so
// EXTENDEDOUT, from where the user can run Find Anchors again, apply tension or retract.
void Calibration::stopFindingAnchors() {
    if (currentState != CALIBRATION_IN_PROGRESS) {
        return;
    }
    for (int arm = _TL; arm < ARM_COUNT; arm++) {
        Maslow.axis[arm].setTarget(Maslow.axis[arm].getPosition());
        Maslow.axis[arm].stop();
    }
    log_info("Find Anchors stopped: belt lengths kept, anchors not changed");
    resetCalibrationState();
    requestStateChange(EXTENDEDOUT);
}

// $STOP during Release Tension: the release only runs while Grbl is in Homing, so $STOP's Idle stops it
// partway, and nothing else leaves RELEASE_TENSION (Apply Tension is refused from there). End it as a
// finished release does: EXTENDEDOUT from a tensioned or extended machine, otherwise UNKNOWN.
void Calibration::stopReleasingTension() {
    if (currentState != RELEASE_TENSION) {
        return;
    }
    for (int arm = _TL; arm < ARM_COUNT; arm++) {
        Maslow.axis[arm].stop();
    }
    log_info("Release Tension stopped");
    if (previousState == READY_TO_CUT || previousState == EXTENDEDOUT || previousState == TENSIONED) {
        requestStateChange(EXTENDEDOUT);
    } else {
        requestStateChange(UNKNOWN);
    }
}

// After an e-stop is cleared the belts may not be where the machine thinks (the 15 mm position
// error that stops it usually means a belt is off).  Make Apply Tension, which measures the belts
// against the anchors, the next step instead of going straight back to cutting.  Set directly:
// no belt operation runs here, so none of the requestStateChange() transitions fit.
void Calibration::requireApplyTension() {
    if (currentState != READY_TO_CUT) {
        return;
    }
    currentState = EXTENDEDOUT;
    log_warn("Belt positions need checking after the emergency stop: Apply Tension before cutting");
    printCurrentState();
}

// $STOP during Apply Tension: nothing else leaves TAKING_SLACK once the update loop stops
// running it, and $TKSLK is refused from there. Go where a failed run would go, so the user
// can apply tension again: EXTENDEDOUT for a normal run, UNKNOWN when recovering belts.
void Calibration::stopTakingSlack() {
    if (currentState != TAKING_SLACK) {
        return;
    }
    bool recovering = recoveringBelts;
    takeSlack       = false;
    recoveringBelts = false;
    endMeasurementRuns();  // the next measurement starts from its first run
    if (recovering) {
        requestStateChange(UNKNOWN);
    } else {
        if (calibration_data) {
            deallocateCalibrationMemory();
        }
        requestStateChange(EXTENDEDOUT);
    }
}

// $STOP during Retract: the retract only runs while Grbl is in Homing, so $STOP's Idle stops the motors,
// but nothing else leaves RETRACTING, Extend and Apply Tension are refused from there, and the UI keeps
// showing the retract. The belts were reset when it started, so their lengths are unknown: go to UNKNOWN.
void Calibration::stopRetracting() {
    if (currentState != RETRACTING) {
        return;
    }
    for (int arm = _TL; arm < ARM_COUNT; arm++) {
        retracting[arm] = false;
    }
    log_info("Retract stopped: belt lengths unknown");
    requestStateChange(UNKNOWN);
}

static const char* const beltNames[ARM_COUNT] = { "TL", "TR", "BL", "BR" };

// The longest a belt may pay out while extending until $EXTDONE: its axis's max_travel_mm
// (A = TL, B = TR, C = BL, D = BR), or Maslow_Extend_Dist's own limit without one.
static float beltMaxLength(int arm) {
    if (config && config->_axes && arm < config->_axes->_numberAxis && config->_axes->_axis[arm]) {
        return config->_axes->_axis[arm]->_maxTravel;
    }
    return 4250.0f;
}

// $STOP during Extend: $STOP's Idle stops the motors, but nothing else leaves EXTENDING, and Extend and
// Apply Tension are refused from there. The belts were measured from the retract, so their lengths are
// still known: go to EXTENDEDOUT, from where the user can extend again, retract or apply tension.
void Calibration::stopExtending() {
    if (currentState != EXTENDING) {
        return;
    }
    for (int arm = _TL; arm < ARM_COUNT; arm++) {
        Maslow.axis[arm].setTarget(Maslow.axis[arm].getPosition());
        Maslow.axis[arm].stop();
    }
    log_info("Extend stopped: belt lengths kept");
    requestStateChange(EXTENDEDOUT);
}

// $EXTDONE: the user says all four belts are attached. End Extend where the belts are, as reaching
// extendDist does: EXTENDEDOUT saves the belt positions and goes Idle. With extendDist 0 this is the
// only way Extend ends (or $STOP); with a set distance it finishes early.
bool Calibration::finishExtending() {
    if (currentState == EXTENDEDOUT) {
        return true;  // Extend already reached extendDist: nothing left to do
    }
    if (currentState != EXTENDING) {
        log_info("Done extending ignored: the belts aren't extending");
        return false;
    }
    if (!extendCanBeDone(
            Maslow.axis[_TL].getPosition(), Maslow.axis[_TR].getPosition(), Maslow.axis[_BL].getPosition(), Maslow.axis[_BR].getPosition())) {
        log_info("Done extending ignored: no belt has been pulled out yet");
        return false;
    }
    for (int arm = _TL; arm < ARM_COUNT; arm++) {
        Maslow.axis[arm].setTarget(Maslow.axis[arm].getPosition());
        Maslow.axis[arm].stop();
        extended[arm] = true;
    }
    log_info("Done extending: belts at TL:" << Maslow.axis[_TL].getPosition() << " TR:" << Maslow.axis[_TR].getPosition()
                                           << " BL:" << Maslow.axis[_BL].getPosition() << " BR:" << Maslow.axis[_BR].getPosition());
    requestStateChange(EXTENDEDOUT);
    return true;
}

// Set extended state variables (used when restoring from NVS)
void Calibration::setExtendedState(bool tl, bool tr, bool bl, bool br) {
    extended[_TL] = tl;
    extended[_TR] = tr;
    extended[_BL] = bl;
    extended[_BR] = br;
}

// The UI's name for the belt operation a state runs, for messages
static const char* operationName(int state) {
    switch (state) {
        case RETRACTING:
            return "Retract";
        case EXTENDING:
            return "Extend";
        case TAKING_SLACK:
            return "Apply Tension";
        case CALIBRATION_IN_PROGRESS:
            return "Find Anchors";
        default:
            return "Belt operation";
    }
}

//Request a state change to a new state. Returns true on success and false on failure (although return value is never used atm)
bool Calibration::requestStateChange(int newState) {
    log_info("Requesting state change from " << stateNames[currentState].name << " to " << stateNames[newState].name);

    bool success = false;

    // Extend, Apply Tension and Find Anchors all trust the encoders' belt lengths, so none starts
    // while one is failing reads.  Retract still does: it re-measures the belts, and refuses to
    // zero one whose encoder fails during it.
    if (newState == EXTENDING || newState == TAKING_SLACK || newState == CALIBRATION_IN_PROGRESS) {
        std::string why;
        if (Maslow.failingEncoder(why) >= 0) {
            log_error("Cannot start " << operationName(newState) << ": " << why.c_str());
            printCurrentState();
            return false;
        }
    }

    switch (newState) {
        case UNKNOWN:  //We can enter unknown from any stable state (the machine is not currently performing an action)
            currentState = UNKNOWN;
            success      = true;
            break;
        case RETRACTING:  //We can enter retracting from any state
            currentState = RETRACTING;
            // A retract re-measures every belt: a belt restored at boot is no longer known until it ends.
            for (int arm = _TL; arm < ARM_COUNT; arm++) {
                Maslow.beltRestored[arm] = false;
            }

            retracting[_TL] = true;
            retracting[_TR] = true;
            retracting[_BL] = true;
            retracting[_BR] = true;
            for (int arm = _TL; arm < ARM_COUNT; arm++) {
                Maslow.axis[arm].reset();
            }

            success = true;
            break;
        case RETRACTED:  //We can enter retracted from retracting only
            if (currentState == RETRACTING) {
                currentState = RETRACTED;
                for (int axis = 0; axis < ARM_COUNT; axis++) {
                    set_steps(static_cast<axis_t>(axis), motor_pos_to_steps(0.0f, axis));
                }
                gc_sync_position();
                plan_sync_position();
                sys.set_state(State::Idle);
                // Explicitly save belt positions now that belts are retracted and tight
                Maslow.saveBeltPositions();
                success = true;
                break;
            } else {
                break;
            }
        case EXTENDING:  //We can enter extending from retracted or extended out
            if (currentState == RETRACTED || currentState == EXTENDEDOUT) {
                currentState = EXTENDING;
                Maslow.stop();
                sys.set_state(State::Homing);

                extended[_TL] = false;
                extended[_TR] = false;
                extended[_BL] = false;
                extended[_BR] = false;

                updateCenterXY();  //Why is this needed here?
                success = true;
                break;
            } else {
                log_info("Cannot extend the belts until they have been retracted");
                break;
            }
        case EXTENDEDOUT:  //We can enter extended from extending or in the event of a failure from taking slack, release tension, or Find Anchors
            if (currentState == EXTENDING || currentState == TAKING_SLACK || currentState == RELEASE_TENSION ||
                currentState == CALIBRATION_IN_PROGRESS) {
                currentState = EXTENDEDOUT;
                sys.set_state(State::Idle);
                // Save belt positions now that belts are extended and at a known position
                Maslow.saveBeltPositions();
                success = true;
                break;
            } else {
                break;
            }
        case TENSIONED:  // Apply Tension measured the belts but they don't fit the saved anchors
            if (currentState == TAKING_SLACK) {
                currentState = TENSIONED;
                sys.set_state(State::Idle);
                Maslow.saveBeltPositions();  // the belts are tight at measured lengths
                success = true;
            }
            break;
        case TAKING_SLACK:  //We can enter taking slack from extended, tensioned or ready to cut, or from unknown to recover belts
            if (currentState == UNKNOWN) {
                // Some belts were restored at boot and others weren't (their spools turned while
                // the power was off).  Hold the restored ones and pull the others tight, which
                // should bring them back to their saved lengths; recoverBeltsFunc() checks.
                std::string why;
                if (!Maslow.beltRecoveryPossible(why)) {
                    log_error(why);
                    break;
                }
                currentState       = TAKING_SLACK;
                recoveringBelts    = true;
                takeSlack          = true;
                recoverArm         = _TL;
                recoverSettleStart = 0;
                for (int arm = _TL; arm < ARM_COUNT; arm++) {
                    Maslow.axis[arm].reset();
                    Maslow.axis[arm].setTarget(Maslow.axis[arm].getPosition());
                    recoverStartPos[arm] = Maslow.axis[arm].getPosition();
                    recoverPulling[arm]  = false;
                }
                log_info("Apply Tension: holding the known belts and pulling the unknown ones tight");
                success = true;
                break;
            }
            if (currentState == EXTENDEDOUT || currentState == TENSIONED || currentState == READY_TO_CUT) {
                currentState = TAKING_SLACK;
                recoveringBelts = false;

                //Reset the axis targets at the beginning of taking slack
                Maslow.axis[_TL].setTarget(Maslow.axis[_TL].getPosition());
                Maslow.axis[_TR].setTarget(Maslow.axis[_TR].getPosition());

                retracting[_TL] = false;  //Should be replaced by state now
                retracting[_TR] = false;
                retracting[_BL] = false;
                retracting[_BR] = false;

                for (int arm = _TL; arm < ARM_COUNT; arm++) {
                    Maslow.axis[arm].reset();
                }

                Maslow.x  = 0;
                Maslow.y  = 0;
                takeSlack = true;

                //Alocate the memory to store the measurements in. This is used here because take slack will use the same memory as the calibration
                allocateCalibrationMemory();
                success = true;
                break;
            } else {
                log_info("Cannot take slack until the belts have been extended");
                break;
            }
        case CALIBRATION_IN_PROGRESS:  //We can enter calibration in progress from EXTENDEDOUT, TENSIONED or READY_TO_CUT
            if (currentState == EXTENDEDOUT || currentState == TENSIONED || currentState == READY_TO_CUT) {
                // When entering from EXTENDEDOUT or TENSIONED this is always a fresh calibration start
                // (either the first run or a re-run after a failure).  Reset waypoint counters and fitness
                // tracking so stale data from any previous run cannot affect this run.
                if (currentState == EXTENDEDOUT || currentState == TENSIONED) {
                    waypoint            = 0;
                    recomputeCountIndex = 0;
                    previousFitnessRms  = -1.0;
                    lastRecomputePassed = false;
                    releaseSpiral();
                    spiralThisRun = true;
                    endMeasurementRuns();
                    moveStarting = true;
                }

                currentState = CALIBRATION_IN_PROGRESS;

                //Reset the axis targets at the beginning of calibration
                Maslow.axis[_TL].setTarget(Maslow.axis[_TL].getPosition());
                Maslow.axis[_TR].setTarget(Maslow.axis[_TR].getPosition());

                sys.set_state(State::Homing);

                //If we are at the first point we need to generate the grid before we can start
                if (waypoint == 0) {
                    // Initialize calibration loop state for fresh start
                    calibrationDirection     = UP;
                    measurementInProgress    = true;
                    orientationDetectionDone = false;  // Reset orientation detection flag for new calibration
                    orientationDetectTimer   = 0;      // Reset timer so detection starts fresh

                    if (!generate_calibration_grid()) {  //Fail out if the grid cannot be generated
                        return false;
                    }
                }
                Maslow.stop();

                //Save the z-axis 'stop' position (not on a Mini: its spindle board homes Z on the beam)
                if (!Maslow.zHomedBySpindleBoard()) {
                    Maslow.targetZ = 0;
                    Maslow.setZStop();
                }

                //Recalculate the center position because the machine dimensions may have been updated
                updateCenterXY();

                //At this point it's likely that we have just sent the machine new cordinates for the anchor points so we need to figure out our new XY
                //cordinates by looking at the current lengths of the top two belts.
                //If we can't load the position, that's OK, we can still go ahead with the calibration and the first point will make a guess for it
                float x          = 0;
                float y          = 0;
                auto  kinematics = getKinematics();

                // Get current Z position to accurately convert measurements to XY plane
                float* mpos     = get_mpos();
                float  currentZ = mpos[2];

                // Compute total vertical distances for TL and TR
                float tlTotalZ = kinematics->armToAnchorHeight(_TL, currentZ);
                float trTotalZ = kinematics->armToAnchorHeight(_TR, currentZ);

                if (kinematics && computeXYfromLengths(measurementToXYPlane(Maslow.axis[_TL].getPosition(), tlTotalZ),
                                                       measurementToXYPlane(Maslow.axis[_TR].getPosition(), trTotalZ),
                                                       x,
                                                       y)) {
                    //We reset the last waypoint to where it actually is so that we can move from the updated position to the next waypoint
                    if (waypoint > 0) {
                        calibrationGrid[waypoint - 1][0] = x;
                        calibrationGrid[waypoint - 1][1] = y;
                    }

                    log_info("Machine Position found as X: " << x << " Y: " << y);

                    //Set the internal machine position using actual belt positions to avoid synchronization issues
                    // Get current belt positions from hardware and set motor steps directly
                    float beltLength[ARM_COUNT];
                    for (int arm = _TL; arm < ARM_COUNT; arm++) {
                        beltLength[arm] = Maslow.axis[arm].getPosition();  // Actual belt position from hardware
                    }

                    log_info("Setting motor positions from hardware readings:");
                    log_info("TL: " << beltLength[_TL] << " TR: " << beltLength[_TR] << " BL: " << beltLength[_BL]
                                    << " BR: " << beltLength[_BR]);

                    // Set motor positions directly from hardware readings
                    // Axis mapping: A=TL(0), B=TR(1), C=BL(2), D=BR(3), Z=router(4)
                    set_steps(static_cast<axis_t>(0), motor_pos_to_steps(beltLength[_TL], 0));  // A axis = TL belt
                    set_steps(static_cast<axis_t>(1), motor_pos_to_steps(beltLength[_TR], 1));  // B axis = TR belt
                    set_steps(static_cast<axis_t>(2), motor_pos_to_steps(beltLength[_BL], 2));  // C axis = BL belt
                    set_steps(static_cast<axis_t>(3), motor_pos_to_steps(beltLength[_BR], 3));  // D axis = BR belt
                    set_steps(static_cast<axis_t>(4), motor_pos_to_steps(0.0, 4));              // Z axis = 0 (surface level) during calibration

                    gc_sync_position();  //This updates the Gcode engine with the new position from the stepping engine that we set with set_motor_steps
                    plan_sync_position();
                }

                sys.set_state(State::Homing);

                calibrationInProgress = true;  //Should be replaced by state machine
                success               = true;
                break;
            } else {
                log_info("Cannot start Find Anchors until the belts have been extended");
                break;
            }
        case READY_TO_CUT:  //We can enter ready to cut from calibration in progress or taking slack
            if (currentState == CALIBRATION_IN_PROGRESS || currentState == TAKING_SLACK) {
                currentState = READY_TO_CUT;
                
                // Synchronize motor positions with actual belt positions to prevent jogging issues
                float beltLength[ARM_COUNT];
                for (int arm = _TL; arm < ARM_COUNT; arm++) {
                    beltLength[arm] = Maslow.axis[arm].getPosition();  // Actual belt position from hardware
                }

                log_info("Synchronizing motor positions for READY_TO_CUT:");
                log_info("TL: " << beltLength[_TL] << " TR: " << beltLength[_TR] << " BL: " << beltLength[_BL]
                                << " BR: " << beltLength[_BR]);

                // Set motor positions directly from hardware readings to ensure motion system accuracy
                // Axis mapping: A=TL(0), B=TR(1), C=BL(2), D=BR(3), Z=router(4)
                set_steps(static_cast<axis_t>(0), motor_pos_to_steps(beltLength[_TL], 0));  // A axis = TL belt
                set_steps(static_cast<axis_t>(1), motor_pos_to_steps(beltLength[_TR], 1));  // B axis = TR belt
                set_steps(static_cast<axis_t>(2), motor_pos_to_steps(beltLength[_BL], 2));  // C axis = BL belt
                set_steps(static_cast<axis_t>(3), motor_pos_to_steps(beltLength[_BR], 3));  // D axis = BR belt
                // Z axis position is preserved during transition to READY_TO_CUT

                // Calibration and take-slack moves load the belts differently from a job (on a vertical
                // frame the top belts lift the sled alone), so don't start jobs with what the I terms learned
                for (int arm = _TL; arm < ARM_COUNT; arm++) {
                    Maslow.axis[arm].resetPID();
                }

                gc_sync_position();   // Update GCode engine with synchronized position
                plan_sync_position(); // Update motion planner with synchronized position
                
                sys.set_state(State::Idle);
                // Explicitly save belt positions now that calibration/take-slack is complete and belts are tight
                Maslow.saveBeltPositions();
                success = true;
                break;
            } else {
                break;
            }
        case RELEASE_TENSION:  //We can enter release tension from any stable state (the machine is not currently performing an action)
            if (currentState == READY_TO_CUT || currentState == UNKNOWN || currentState == EXTENDEDOUT || currentState == TENSIONED ||
                currentState == RELEASE_TENSION) {
                previousState   = (currentState != RELEASE_TENSION) ? currentState : previousState;
                currentState    = RELEASE_TENSION;
                complyCallTimer = millis();
                retracting[_TL] = false;
                retracting[_TR] = false;
                retracting[_BL] = false;
                retracting[_BR] = false;
                for (int arm = _TL; arm < ARM_COUNT; arm++) {
                    Maslow.axis[arm].reset();  //This just resets the thresholds for pull tight
                }
                success = true;
                break;
            } else {
                log_info("Cannot release tension from state " << stateNames[currentState].name);
                break;
            }
        default:
            return false;
    }

    if (success) {
        log_info("Succeeded");
        if (currentState != TAKING_SLACK) {
            recoveringBelts = false;
        }
    }

    printCurrentState();

    return success;
}

// -Maslow homing loop. This is used whenver any of the homing funcitons are active (belts extending or retracting)
void Calibration::printDiagnostics() {
    log_info("  calibration.currentState = " << currentState << " (" << stateNames[currentState].name << ")");
    log_info("  holding = " << (holding ? "YES" : "no") << "  holdTime = " << holdTime
                            << "  since holdTimer = " << (millis() - holdTimer));
    log_info("  retracting TL/TR/BL/BR = " << retracting[_TL] << retracting[_TR] << retracting[_BL] << retracting[_BR]);
    log_info("  extended   TL/TR/BL/BR = " << extended[_TL] << extended[_TR] << extended[_BL] << extended[_BR]);
    log_info("  axisHomed  TL/TR/BL/BR = " << axisHomed[_TL] << axisHomed[_TR] << axisHomed[_BL] << axisHomed[_BR]);
}

// A belt operation can't go on once a belt's length is in doubt: a retract would zero the belt
// in the wrong place, and Extend, Apply Tension or Find Anchors would build the error into the
// lengths or the anchors.  Stop it, say why, and leave the belts UNKNOWN so the next step is a
// retract.  Returns true if it stopped the operation.
bool Calibration::stopOnEncoderFailure() {
    std::string why;
    int         failingArm = -1;
    if (currentState == RETRACTING) {
        for (int arm = _TL; arm < ARM_COUNT && failingArm < 0; arm++) {
            if (retracting[arm] && Maslow.axis[arm].retractRefusal().length()) {
                failingArm = arm;
                why        = std::string("the ") + Maslow.axis[arm].label().c_str() + " belt was not zeroed because " +
                      Maslow.axis[arm].retractRefusal().c_str() + ". Check its encoder cable, then Retract All again";
            }
        }
    } else if (currentState == EXTENDING || currentState == TAKING_SLACK || currentState == CALIBRATION_IN_PROGRESS) {
        failingArm = Maslow.failingEncoder(why);
        if (failingArm >= 0) {
            why += ". The belt lengths are no longer known: once it is fixed, unhook the belts and Retract All";
        }
    }
    if (failingArm < 0) {
        return false;
    }

    log_error(operationName(currentState) << " stopped: " << why.c_str());
    Maslow.stopMotors();
    for (int arm = _TL; arm < ARM_COUNT; arm++) {
        retracting[arm] = false;
        Maslow.axis[arm].reset();
    }
    if (currentState == CALIBRATION_IN_PROGRESS) {
        resetCalibrationState();
    }
    if (currentState == TAKING_SLACK) {
        takeSlack       = false;
        recoveringBelts = false;
        endMeasurementRuns();
        if (calibration_data) {
            deallocateCalibrationMemory();
        }
    }
    requestStateChange(UNKNOWN);
    sys.set_state(State::Idle);
    return true;
}

void Calibration::home() {
    if (stopOnEncoderFailure()) {
        return;
    }

    switch (currentState) {
        case RETRACTING:
            //run all the retract functions untill we hit the current limit
            if (retracting[_TL]) {
                if (Maslow.axis[_TL].retract()) {
                    retracting[_TL] = false;
                    axis_homed[0]   = true;
                    extended[_TL]   = false;
                }
            }
            if (retracting[_TR]) {
                if (Maslow.axis[_TR].retract()) {
                    retracting[_TR] = false;
                    axis_homed[1]   = true;
                    extended[_TR]   = false;
                }
            }
            if (retracting[_BL]) {
                if (Maslow.axis[_BL].retract()) {
                    retracting[_BL] = false;
                    axis_homed[2]   = true;
                    extended[_BL]   = false;
                }
            }
            if (retracting[_BR]) {
                if (Maslow.axis[_BR].retract()) {
                    retracting[_BR] = false;
                    axis_homed[3]   = true;
                    extended[_BR]   = false;
                }
            }

            //Once the limits are hit switch to the next state
            if (!retracting[_TL] && !retracting[_BL] && !retracting[_BR] && !retracting[_TR]) {
                log_info("Belts pulled tight with offsets TL:" << Maslow.axis[_TL].getLastRetractOffset()
                                                               << " TR:" << Maslow.axis[_TR].getLastRetractOffset()
                                                               << " BL:" << Maslow.axis[_BL].getLastRetractOffset()
                                                               << " BR:" << Maslow.axis[_BR].getLastRetractOffset());
                requestStateChange(RETRACTED);
            }

            break;
        case EXTENDING:
            //decompress belts for the first half second
            if (millis() - extendCallTimer < 700) {
                if (millis() - extendCallTimer > 0)
                    Maslow.axis[_BR].decompressBelt();
                if (millis() - extendCallTimer > 150)
                    Maslow.axis[_BL].decompressBelt();
                if (millis() - extendCallTimer > 250)
                    Maslow.axis[_TR].decompressBelt();
                if (millis() - extendCallTimer > 350)
                    Maslow.axis[_TL].decompressBelt();
            }
            //Extend distance 0: pay each belt out as it's pulled, for as long as it takes, until the user
            //says the belts are attached ($EXTDONE) or stops ($STOP). A belt stops paying out at its axis's
            //max_travel_mm; the others carry on.
            else if (extendDist <= 0) {
                for (int arm = _TL; arm < ARM_COUNT; arm++) {
                    if (!extended[arm] && Maslow.axis[arm].extend(beltMaxLength(arm))) {
                        extended[arm] = true;
                        log_warn("The " << beltNames[arm] << " belt reached its longest (" << beltMaxLength(arm)
                                        << "mm) and pays out no further");
                    }
                }
            }
            //then make all the belts comply until they are extended fully, or user terminates it
            else {
                if (!extended[_TL])
                    extended[_TL] = Maslow.axis[_TL].extend(extendDist);
                if (!extended[_TR])
                    extended[_TR] = Maslow.axis[_TR].extend(extendDist);
                if (!extended[_BL])
                    extended[_BL] = Maslow.axis[_BL].extend(extendDist);
                if (!extended[_BR])
                    extended[_BR] = Maslow.axis[_BR].extend(extendDist);
                if (extended[_TL] && extended[_TR] && extended[_BL] && extended[_BR]) {
                    log_info("All belts extended to " << extendDist << "mm");
                    requestStateChange(EXTENDEDOUT);
                }
            }
            break;
        case TAKING_SLACK:
            if (recoveringBelts) {
                if (recoverBeltsFunc()) {  // Returns true when done; it requests the next state itself
                    takeSlack = false;
                }
            } else if (takeSlackFunc()) {  //Returns true. Requests correct state transition within function
                takeSlack = false;
                deallocateCalibrationMemory();
            }
            break;
        case RELEASE_TENSION:
            {
                unsigned long elapsed = millis() - complyCallTimer;
                //decompress belts for the first 40ms
                if (elapsed < 40) {
                    Maslow.axis[_BR].decompressBelt();
                    Maslow.axis[_BL].decompressBelt();
                    Maslow.axis[_TR].decompressBelt();
                    Maslow.axis[_TL].decompressBelt();
                }
                //comply for 760ms (40-800ms)
                else if (elapsed < 800) {
                    for (int arm = _TL; arm < ARM_COUNT; arm++) {
                        Maslow.axis[arm].comply();
                    }
                }
                //stop motors and wait for settling (800-1300ms)
                else if (elapsed < 1300) {
                    for (int arm = _TL; arm < ARM_COUNT; arm++) {
                        Maslow.axis[arm].stop();
                    }
                }
                //transition to next state after settling period
                else {
                    for (int arm = _TL; arm < ARM_COUNT; arm++) {
                        Maslow.axis[arm].stop();
                    }
                    // Don't call sys.set_state here - it will be called by requestStateChange

                    // If the machine was in READY_TO_CUT or EXTENDEDOUT state before releasing tension,
                    // return to EXTENDEDOUT state, otherwise go to UNKNOWN
                    if (previousState == READY_TO_CUT || previousState == EXTENDEDOUT || previousState == TENSIONED) {
                        requestStateChange(EXTENDEDOUT);
                    } else {
                        requestStateChange(UNKNOWN);
                    }
                }
            }
            break;
        case CALIBRATION_IN_PROGRESS:
            calibration_loop();
            break;
        case READY_TO_CUT:
            // When calibration is complete and we're ready to cut, ensure we're in Idle state
            // and stop any residual motor activity
            sys.set_state(State::Idle);
            for (int arm = _TL; arm < ARM_COUNT; arm++) {
                Maslow.axis[arm].stop();
            }
            break;
    }

    handleMotorOverides();

    //if we are done with all the homing moves, switch system state back to Idle?
    if (currentState != RETRACTING && currentState != EXTENDING && currentState != RELEASE_TENSION && !calibrationInProgress &&
        !takeSlack && !checkOverides()) {
        sys.set_state(State::Idle);
    }
}

//------------------------------------------------------
//------------------------------------------------------ Homing and calibration functions
//------------------------------------------------------

bool Calibration::recomputeAnchorsWithLevenbergMarquardt(int measurementCount) {
    try {
        serviceCalibrationWatchdogs(true);

        if (measurementCount <= 0) {
            log_error("Find Anchors recompute failed: no measurements available");
            return false;
        }

        auto kinematics = getKinematics();
        if (!kinematics) {
            log_error("Find Anchors recompute failed: MaslowKinematics unavailable");
            return false;
        }

        std::vector<CalibrationMeasurement> measurements;
        measurements.reserve(measurementCount);
        for (int i = 0; i < measurementCount; i++) {
            measurements.push_back({ calibration_data[i][0], calibration_data[i][1], calibration_data[i][2], calibration_data[i][3] });
        }

        // Capture initial anchor estimates for retry perturbations
        const double tlX0 = kinematics->getTlX();
        const double tlY0 = kinematics->getTlY();
        const double trX0 = kinematics->getTrX();
        const double trY0 = kinematics->getTrY();
        const double brX0 = kinematics->getBrX();

        // Perturbation offsets applied to anchor starting positions on each retry.
        // tl and tr are perturbed symmetrically (opposite X) to preserve rough frame symmetry.
        // There are LM_MAX_RETRIES entries — one per retry after the initial attempt (attempt 0).
        // Each retry is cheap (LM converges in tens of iterations) and the watchdog is serviced
        // inside the loop, so a larger retry count does not cause problems on the ESP32.
        constexpr int    LM_MAX_RETRIES     = 10;
        constexpr double LM_PERTURB_SMALL   = 25.0;  // mm — first pass of perturbations
        constexpr double LM_PERTURB_LARGE   = 50.0;  // mm — second pass with larger offsets
        constexpr double LM_LAMBDA_OVERFLOW = 1e12;  // lambda threshold above which LM is considered stalled
        // clang-format off
        const double perturbX[LM_MAX_RETRIES] = {
             LM_PERTURB_SMALL, -LM_PERTURB_SMALL,  0.0,               0.0,
             LM_PERTURB_SMALL, -LM_PERTURB_SMALL,
             LM_PERTURB_LARGE, -LM_PERTURB_LARGE,  0.0,               0.0 };
        const double perturbY[LM_MAX_RETRIES] = {
             0.0,               0.0,               LM_PERTURB_SMALL, -LM_PERTURB_SMALL,
             LM_PERTURB_SMALL, -LM_PERTURB_SMALL,
             0.0,               0.0,               LM_PERTURB_LARGE, -LM_PERTURB_LARGE };
        // clang-format on

        std::vector<double> globalBestParams;
        double              globalBestSSR = std::numeric_limits<double>::infinity();
        bool                anyConverged  = false;

        for (int attempt = 0; attempt <= LM_MAX_RETRIES; attempt++) {
            if (attempt > 0) {
                log_info("Find Anchors LM retry " << attempt << "/" << LM_MAX_RETRIES << " with perturbed anchors");
            }

            const double px = (attempt > 0) ? perturbX[attempt - 1] : 0.0;
            const double py = (attempt > 0) ? perturbY[attempt - 1] : 0.0;

            std::vector<double> params;
            params.reserve(5 + 2 * measurementCount);
            params.push_back(tlX0 + px);
            params.push_back(tlY0 + py);
            params.push_back(trX0 - px);  // symmetric: tr perturbed opposite to tl in X
            params.push_back(trY0 + py);
            params.push_back(brX0);

            for (const auto& measurement : measurements) {
                serviceCalibrationWatchdogs(true);
                double sx = 0.0;
                double sy = 0.0;
                estimateSledPosition(measurement, params[0], params[1], params[2], params[3], params[4], sx, sy);
                params.push_back(sx);
                params.push_back(sy);
            }

            std::vector<double> residuals;
            bundleResiduals(measurements, params, residuals);
            double currentSSR = sumSquaredResiduals(residuals);

            std::vector<double> bestParams = params;
            double              bestSSR    = currentSSR;
            double              lambda     = LM_INITIAL_LAMBDA;
            int                 rejections = 0;
            std::vector<double> nextParams;
            std::vector<double> nextResiduals;
            int                 iterationCount = 0;

        for (int iteration = 0; iteration < LM_MAX_ITERATIONS; iteration++) {
            iterationCount = iteration + 1;
            serviceCalibrationWatchdogs(true);

            const double tlX = params[0], tlY = params[1];
            const double trX = params[2], trY = params[3];
            const double brX = params[4];

            double u[5][5]      = {};
            double ga[5]        = {};
            double schurSub[5][5] = {};
            double schurGain[5] = {};

            for (size_t i = 0; i < measurements.size(); i++) {
                const size_t sxIndex = 5 + 2 * i;
                const size_t syIndex = sxIndex + 1;

                double w[5][2];
                double gi[2];
                double v00 = 0.0, v01 = 0.0, v11 = 0.0;
                accumulatePointBlocks(
                    measurements[i], tlX, tlY, trX, trY, brX, params[sxIndex], params[syIndex], u, ga, w, gi, v00, v01, v11);

                double invV[2][2];
                if (!invertDamped2x2(v00, v01, v11, lambda, invV)) {
                    log_error("Find Anchors recompute failed: singular 2x2 block at iteration " << iteration);
                    return false;
                }

                for (size_t a = 0; a < 5; a++) {
                    const double winv0 = w[a][0] * invV[0][0] + w[a][1] * invV[1][0];
                    const double winv1 = w[a][0] * invV[0][1] + w[a][1] * invV[1][1];
                    schurGain[a] += winv0 * gi[0] + winv1 * gi[1];
                    for (size_t b = a; b < 5; b++) {
                        schurSub[a][b] += winv0 * w[b][0] + winv1 * w[b][1];
                    }
                }
            }

            for (size_t a = 0; a < 5; a++) {
                for (size_t b = 0; b < a; b++) {
                    u[a][b]        = u[b][a];
                    schurSub[a][b] = schurSub[b][a];
                }
            }

            double schurMatrix[5][5];
            double schurRhs[5];
            for (size_t a = 0; a < 5; a++) {
                for (size_t b = 0; b < 5; b++) {
                    schurMatrix[a][b] = u[a][b] - schurSub[a][b];
                }
                schurMatrix[a][a] += lambda * std::max(u[a][a], 1e-10);
                schurRhs[a] = -ga[a] + schurGain[a];
            }

            double anchorStep[5];
            if (!solve5x5(schurMatrix, schurRhs, anchorStep)) {
                log_error("Find Anchors recompute failed: reduced linear solver did not converge at iteration " << iteration);
                return false;
            }

            nextParams = params;
            for (size_t i = 0; i < 5; i++) {
                nextParams[i] += anchorStep[i];
            }

            for (size_t i = 0; i < measurements.size(); i++) {
                const size_t sxIndex = 5 + 2 * i;
                const size_t syIndex = sxIndex + 1;
                const double sx      = params[sxIndex];
                const double sy      = params[syIndex];

                double jia[4][5];
                double jis[4][2];
                double ri[4];
                measurementJacobiansAndResiduals(measurements[i], tlX, tlY, trX, trY, brX, sx, sy, jia, jis, ri);

                double v00 = 0.0, v01 = 0.0, v11 = 0.0;
                double gi[2] = {};
                double w[5][2] = {};
                for (size_t row = 0; row < 4; row++) {
                    const double js0 = jis[row][0];
                    const double js1 = jis[row][1];
                    v00 += js0 * js0;
                    v01 += js0 * js1;
                    v11 += js1 * js1;
                    gi[0] += js0 * ri[row];
                    gi[1] += js1 * ri[row];
                    for (size_t a = 0; a < 5; a++) {
                        w[a][0] += jia[row][a] * js0;
                        w[a][1] += jia[row][a] * js1;
                    }
                }

                double invV[2][2];
                if (!invertDamped2x2(v00, v01, v11, lambda, invV)) {
                    log_error("Find Anchors recompute failed: singular 2x2 block at iteration " << iteration);
                    return false;
                }

                double pointRhs0 = -gi[0];
                double pointRhs1 = -gi[1];
                for (size_t a = 0; a < 5; a++) {
                    pointRhs0 -= w[a][0] * anchorStep[a];
                    pointRhs1 -= w[a][1] * anchorStep[a];
                }

                const double sxStep = invV[0][0] * pointRhs0 + invV[0][1] * pointRhs1;
                const double syStep = invV[1][0] * pointRhs0 + invV[1][1] * pointRhs1;
                nextParams[sxIndex] += sxStep;
                nextParams[syIndex] += syStep;
            }

            bundleResiduals(measurements, nextParams, nextResiduals);
            const double nextSSR = sumSquaredResiduals(nextResiduals);

            if (nextSSR < currentSSR) {
                params = std::move(nextParams);
                residuals = std::move(nextResiduals);
                currentSSR = nextSSR;
                lambda = std::max(lambda * LM_LAMBDA_DECREASE, 1e-12);
                rejections = 0;

                if (currentSSR < bestSSR) {
                    bestSSR = currentSSR;
                    bestParams = params;
                }

                double anchorStepNorm = 0.0;
                for (int i = 0; i < 5; i++) {
                    anchorStepNorm += anchorStep[i] * anchorStep[i];
                }
                if (std::sqrt(anchorStepNorm) < LM_CONVERGENCE_THRESHOLD) {
                    break;
                }
            } else {
                lambda *= LM_LAMBDA_INCREASE;
                rejections++;
                if (rejections > LM_MAX_REJECTIONS || lambda > LM_LAMBDA_OVERFLOW) {
                    break;
                }
            }
            // end of LM loop
            }
            const bool thisConverged = (rejections <= LM_MAX_REJECTIONS) && (lambda < LM_LAMBDA_OVERFLOW);
            log_debug("Find Anchors LM attempt=" << attempt << " iterations=" << iterationCount
                                                 << " bestSSR=" << bestSSR << " converged=" << thisConverged);

            if (bestSSR < globalBestSSR) {
                globalBestSSR    = bestSSR;
                globalBestParams = bestParams;
            }

            if (thisConverged) {
                anyConverged = true;
                break;
            }
        }  // end retry loop

        serviceCalibrationWatchdogs(true);

        // ── Fitness computation ────────────────────────────────────────────────
        std::vector<double> finalRes;
        bundleResiduals(measurements, globalBestParams, finalRes);

        CalibrationFitness fit;
        fit.rms       = std::sqrt(globalBestSSR / (4.0 * measurementCount));
        fit.converged = anyConverged;

        fit.maxResidual = 0.0;
        for (const double r : finalRes) {
            const double ar = std::abs(r);
            if (ar > fit.maxResidual) {
                fit.maxResidual = ar;
            }
        }

        for (int j = 0; j < 4; j++) {
            double sumSq = 0.0;
            for (int i = 0; i < measurementCount; i++) {
                const double r = finalRes[4 * i + j];
                sumSq += r * r;
            }
            fit.rmsPerAnchor[j] = std::sqrt(sumSq / measurementCount);
        }

        // ── Fitness gates ──────────────────────────────────────────────────────

        // Gate 1: convergence
        if (!fit.converged) {
            log_error("Find Anchors fit failed: LM did not converge after retries - the math solver stalled; try calibrating again");
            return false;
        }

        // Gate 2: overall RMS
        if (fit.rms > FITNESS_RMS_FAIL_MM) {
            log_error("Find Anchors fit failed: rms=" << fit.rms << "mm exceeds limit " << FITNESS_RMS_FAIL_MM << "mm");
            return false;
        }

        // Gate 3: max residual — find worst anchor/measurement index for the log
        if (fit.maxResidual > FITNESS_MAX_RES_FAIL_MM) {
            int    worstI = 0, worstJ = 0;
            double worstVal = 0.0;
            for (int i = 0; i < measurementCount; i++) {
                for (int j = 0; j < 4; j++) {
                    const double ar = std::abs(finalRes[4 * i + j]);
                    if (ar > worstVal) {
                        worstVal = ar;
                        worstI   = i;
                        worstJ   = j;
                    }
                }
            }
            log_error("Find Anchors fit failed: maxResidual=" << fit.maxResidual << "mm at anchor=" << worstJ
                                                              << " measurement=" << worstI << " (limit " << FITNESS_MAX_RES_FAIL_MM << "mm)");
            return false;
        }

        // ── All gates passed: log fitness and persist ─────────────────────────
        log_info("Find Anchors fit: rms=" << fit.rms << "mm max=" << fit.maxResidual << "mm"
                                          << " perAnchor=[" << fit.rmsPerAnchor[0] << "," << fit.rmsPerAnchor[1] << ","
                                          << fit.rmsPerAnchor[2] << "," << fit.rmsPerAnchor[3] << "]mm"
                                          << " converged=" << fit.converged);

        previousFitnessRms  = fit.rms;
        lastRecomputePassed = true;

        kinematics->setCalibrationAnchors(globalBestParams[0], globalBestParams[1], globalBestParams[2], globalBestParams[3], globalBestParams[4]);
        log_info("Find Anchors recompute complete: tl=(" << globalBestParams[0] << "," << globalBestParams[1] << ") tr=(" << globalBestParams[2] << ","
                                                        << globalBestParams[3] << ") brX=" << globalBestParams[4]
                                                        << " SSR=" << globalBestSSR << " points=" << measurementCount);
        return true;
    } catch (const std::bad_alloc&) {
        log_error("Find Anchors recompute failed: out of memory at points=" << measurementCount);
        return false;
    } catch (...) {
        log_error("Find Anchors recompute failed: unexpected exception at points=" << measurementCount);
        return false;
    }
}

void Calibration::logClbmMeasurements(int measurementCount) const {
    if (measurementCount <= 0 || calibration_data == nullptr) {
        return;
    }

    std::string clbm = "CLBM:[";
    clbm.reserve(16 + static_cast<size_t>(measurementCount) * 48);

    char item[64];
    for (int i = 0; i < measurementCount; i++) {
        snprintf(item,
                 sizeof(item),
                 "{bl:%g, br:%g, tr:%g, tl:%g}",
                 calibration_data[i][_BL],
                 calibration_data[i][_BR],
                 calibration_data[i][_TR],
                 calibration_data[i][_TL]);
        clbm += item;
        if (i + 1 < measurementCount) {
            clbm += ",";
        }
    }
    clbm += "]";

    log_info(clbm.c_str());
}

bool Calibration::updateExtendDistanceFromAnchors() {
    auto kinematics = getKinematics();
    if (!kinematics) {
        log_error("Find Anchors completed, but MaslowKinematics is unavailable for updating " << M << "_Extend_Dist");
        return false;
    }

    constexpr float safetyMargin = 100.0f;
    const float     extension    = kinematics->getBeltEndExtension() + kinematics->getArmLength();
    const float     xPos         = Maslow.x;
    const float     yPos         = Maslow.y;
    const float     zPos         = get_mpos()[2];

    const float zTotal[ARM_COUNT] = { kinematics->armToAnchorHeight(_TL, zPos),
                                      kinematics->armToAnchorHeight(_TR, zPos),
                                      kinematics->armToAnchorHeight(_BL, zPos),
                                      kinematics->armToAnchorHeight(_BR, zPos) };

    const float beltLength[ARM_COUNT] = { kinematics->computeTL(xPos, yPos, zPos),
                                          kinematics->computeTR(xPos, yPos, zPos),
                                          kinematics->computeBL(xPos, yPos, zPos),
                                          kinematics->computeBR(xPos, yPos, zPos) };

    float distanceToAnchor[ARM_COUNT] = {};
    for (int arm = 0; arm < ARM_COUNT; arm++) {
        distanceToAnchor[arm] = measurementToXYPlane(beltLength[arm], fabsf(zTotal[arm]));
        if (!std::isfinite(distanceToAnchor[arm])) {
            log_error("Find Anchors completed, but invalid anchor distance prevented updating " << M << "_Extend_Dist");
            return false;
        }
    }

    const float trBlDiagonalAverage   = 0.5f * (distanceToAnchor[_TR] + distanceToAnchor[_BL]);
    const float tlBrDiagonalAverage   = 0.5f * (distanceToAnchor[_TL] + distanceToAnchor[_BR]);
    const float longestDiagonalAverage = std::max(trBlDiagonalAverage, tlBrDiagonalAverage);

    const float computedExtendDistance = longestDiagonalAverage + safetyMargin - extension;
    if (!std::isfinite(computedExtendDistance)) {
        log_error("Find Anchors completed, but computed " << M << "_Extend_Dist is invalid");
        return false;
    }

    // 0 means "extend until Done extending", which the user chose: a computed length would quietly switch
    // Extend back to stopping by itself, so keep 0.
    if (extendDist <= 0) {
        log_info("Find Anchors kept " << M << "_Extend_Dist=0 (extend until Done extending); computed " << computedExtendDistance
                                      << "mm");
        return true;
    }
    extendDist = std::max(0.0f, computedExtendDistance);
    log_info("Find Anchors set " << M << "_Extend_Dist=" << extendDist << " (TR-BL avg=" << trBlDiagonalAverage
                                 << ", TL-BR avg=" << tlBrDiagonalAverage << ", extension=" << extension << ")");
    return true;
}

//------------------------------------------------------
//------------------------------------------------------ Spiral Find Anchors (Maslow_Spiral)
//------------------------------------------------------

namespace {
    constexpr float  BELT_EA_N          = 100000;  // belt stiffness: ~19 kg/mm on the Mini's ~0.55 m belts (BeltPull.h)
    constexpr float  SPIRAL_FRICTION_KG = 2.0f;    // sliding friction of a ~8 kg sled
    constexpr float  SPIRAL_FRAME_FRACTION = 0.2f; // the outer ring: this much of the frame's width and height each way
    constexpr int    SPIRAL_CAPACITY    = 3000;    // samples, one per ~10 mm of path (~1,500 on a 4340 x 3230 frame)
    constexpr int    SPIRAL_FINAL_SLICE = 128;     // final-fit samples per loop, while the belts hold still
    constexpr float  SPIRAL_TRACE_MM    = 50;      // one "Waypoint N coordinates" line (the WebUI's trace) per this much path
    constexpr double SPIRAL_WARN_RMS_MM = 0.5;     // a fit this rough is saved, with a warning
    constexpr double SPIRAL_WARN_LONG   = 0.2;     // and so is one that set aside this share of a belt's readings as too long
    // The arms are in another order than the config says if the belts fit that one for less than this part of the cost. In six
    // recordings of two Minis the right heights cost at most 1.05 times what the best of the others did, and in the three
    // runs that got far enough to be saved, wrong ones cost at least 1.26 times what the right ones did.
    constexpr double SPIRAL_OTHER_ARMS = 0.87;
    constexpr unsigned long SPIRAL_PROGRESS_MS = 5000;    // one progress line this often while it moves
    constexpr int           SPIRAL_LOSSES      = int(SpiralSweep::Loss::COUNT);
    // Char arrays, not pointers: a table of pointers lands in RAM on this build
    constexpr char SPIRAL_ARM_NAMES[ARM_COUNT][3]       = { "TL", "TR", "BL", "BR" };
    constexpr char          SPIRAL_LOSS_NAMES[SPIRAL_LOSSES][12] = { "",        "three held", "no plan", "ramp", "take-up",
                                                                     "current", "lag",        "waiting", "slack" };
    constexpr int  SPIRAL_TRACE_ROWS                    = 8000;  // 50 rows a second: the last 2 min 40 s of a run
    constexpr unsigned long SPIRAL_TRACE_MS             = 20;
    constexpr int           SPIRAL_TRACE_CHUNK          = 32;  // rows written to the file per pass of the update loop
    constexpr char          SPIRAL_TRACE_FILE[]         = "/spiral_trace.bin";
    constexpr int           SPIRAL_TRACE_ESTIMATES      = 160;  // anchor estimates kept in the file's header: the first of a run
}

// A trace of every belt through the spiral, for working out afterwards what the belts really did (the status report
// comes twice a second, the current loops act 50 times). It lives in PSRAM, as a ring that keeps the latest rows, and
// is written to the local filesystem once the run is over and the machine is idle; then the memory is freed.
// tools: little-endian, header then rows, oldest first.
struct SpiralTraceRow {
    uint32_t ms;            // since the spiral started
    float    pos[4];        // belt lengths as the encoders read them (mm), TL TR BL BR
    int16_t  cur[4];        // motor current, ADC (the 50 ms average the current loops use)
    int16_t  pwm[4];        // motor command: < 0 reeling in
    int16_t  aux[4];        // held: reading minus the path's target, 0.01 mm; pulling: target current, ADC
    int16_t  pathX, pathY;  // the path point from the ring's centre, 0.1 mm, in the frame of the estimate in use
    uint8_t  pulling;       // bit i: belt i is pulling
    uint8_t  feed;          // path speed, percent of the set speed
    uint8_t  boost[4];      // tension added to a held belt's plan, 0.1 kg; pulling: planned tension, 0.1 kg
    uint8_t  estimate;      // how many of the header's estimates had been put to use (0: the anchors at the start)
    uint8_t  direct;        // 1: pwm is what the motor gets; 0 (up to 2026-12-22): a held belt's was before the loop's 75 floor
};
static_assert(sizeof(SpiralTraceRow) == 56, "the trace reader expects 56-byte rows");

struct SpiralTraceEstimate {
    uint32_t ms;          // since the spiral started
    float    anchors[5];  // tlX tlY trX trY brX
};

struct SpiralTraceHeader {
    char     magic[4];             // "SPT1"
    uint16_t headerSize, rowSize;  // the rows begin headerSize bytes into the file
    uint32_t rows;
    float    periodMs, mmPerRev, armExt, speed, tensionKg;
    float    anchors[5];  // tlX tlY trX trY brX at the start
    float    centerX, centerY;
    float    z[4];  // arm to anchor height, with the spoilboard and work thickness
    // Since 2026-12-22: the anchor estimates the path was moved to, as they came
    uint32_t            estimates;
    SpiralTraceEstimate estimate[SPIRAL_TRACE_ESTIMATES];
};

struct SpiralTrace {
    SpiralTraceHeader head;
    uint32_t          count = 0;  // rows recorded so far (may exceed the ring)
    unsigned long     start = 0, last = 0;
    bool              saving    = false;
    uint32_t          written   = 0;
    unsigned long     lastWrite = 0;
    FileStream*       file      = nullptr;
    SpiralTraceRow    rows[SPIRAL_TRACE_ROWS];
};
static SpiralTrace* spiralTrace = nullptr;

static void freeSpiralTrace() {
    if (!spiralTrace) {
        return;
    }
    delete spiralTrace->file;
#if __has_include(<esp_heap_caps.h>)
    heap_caps_free(spiralTrace);
#else
    free(spiralTrace);
#endif
    spiralTrace = nullptr;
}

// Called from the update loop. Writes the finished trace a little at a time, and only at rest with the step timer
// stopped: a flash write while stepping crashes the step ISR (SpindleBoard::flashWriteSafe()). Each write is a
// deliberate stall, ~65 ms for a 4 KB erase and up to ~1 s for closing a file (SpindleBoard::closeTripFile()), so the
// update watchdog, which stops the machine after 500 ms at rest, is refreshed after it.
void Calibration::serviceSpiralTrace() {
    SpiralTrace* t = spiralTrace;
    if (!t || !t->saving || spiral || sys.state() != State::Idle || Stepper::isAwake() || millis() - t->lastWrite < 25) {
        return;
    }
    const uint32_t total  = std::min<uint32_t>(t->count, SPIRAL_TRACE_ROWS);
    bool           failed = false;
    try {
        if (!t->file) {
            t->file      = new FileStream(SPIRAL_TRACE_FILE, "w", LocalFS);
            t->head.rows = total;
            failed       = t->file->write(reinterpret_cast<const uint8_t*>(&t->head), sizeof(t->head)) != sizeof(t->head);
        } else {
            const uint32_t first = t->count > SPIRAL_TRACE_ROWS ? t->count % SPIRAL_TRACE_ROWS : 0;
            for (int k = 0; k < SPIRAL_TRACE_CHUNK && t->written < total && !failed; k++, t->written++) {
                const SpiralTraceRow& row = t->rows[(first + t->written) % SPIRAL_TRACE_ROWS];
                failed                    = t->file->write(reinterpret_cast<const uint8_t*>(&row), sizeof(row)) != sizeof(row);
            }
        }
    } catch (...) { failed = true; }
    if (failed || t->written >= total) {
        const bool created = t->file != nullptr;
        freeSpiralTrace();  // closes the file
        if (failed) {
            if (created) {  // a full filesystem: leave room for the next configuration save
                std::error_code ec;
                stdfs::remove(FluidPath { SPIRAL_TRACE_FILE, LocalFS, ec }, ec);
            }
            log_warn("Spiral trace: could not write " << SPIRAL_TRACE_FILE);
        } else {
            log_info("Spiral trace: " << total << " rows (" << total * SPIRAL_TRACE_MS / 1000 << " s) saved to " << SPIRAL_TRACE_FILE);
        }
    } else {
        t->lastWrite = millis();
    }
    Maslow.resetUpdateWatchdog();
}

// The whole spiral run in one block: the samples (~140 KB) and the run's state, solver included. It is allocated in
// PSRAM explicitly: a plain allocation that PSRAM can't serve falls back to internal RAM (the framework keeps none in
// reserve, CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL=0), and internal RAM is what this board is short of.
struct SpiralRun {
    SpiralFindAnchors fa;
    SpiralSample      samples[SPIRAL_CAPACITY];
    float             loggedLaps = 0;
    float             tracedMm   = 0;
    int               traceCount = 0;
    int               frameStage = 0;      // of a frame that wasn't known at the start: 0 a guess, 1 a first estimate, 2 known
    int               usedCount  = 0;      // anchor estimates put to use so far, for the trace
    bool              holding    = false;  // the sweep is over: the belts hold still while the final fit runs
    SpiralOutput      lastOut;             // the belts' last commands, for the line logged when a run stops
    unsigned long     lastProgress = 0;
    long              seenMoving = 0, seenKept = 0;  // sweep counters at the last progress line
    long              seenLost[SPIRAL_LOSSES] = {};
    char              line[400];  // the progress line is built here, not on the update loop's stack
};

// "kept 61 % (take-up 9, current 21, lag 4)": how much of the data between two counts was kept, and what the rest
// was lost to (percent of the time moving). Returns the characters written.
static int spiralKeptText(char* buf, size_t size, const SpiralSweep& sweep, long moving0, long kept0, const long* lost0) {
    const long moving = sweep.movingTicks() - moving0;
    auto       pct    = [moving](long n) { return moving > 0 ? int(100.0f * float(n) / float(moving) + 0.5f) : 0; };
    int        n      = snprintf(buf, size, "kept %d %%", pct(sweep.keptTicks() - kept0));
    bool       any    = false;
    for (int i = 1; i < SPIRAL_LOSSES && n < int(size); i++) {
        const int p = pct(sweep.lostTicks(SpiralSweep::Loss(i)) - (lost0 ? lost0[i] : 0));
        if (p > 0) {
            n += snprintf(buf + n, size - n, "%s%s %d", any ? ", " : " (", SPIRAL_LOSS_NAMES[i], p);
            any = true;
        }
    }
    if (any && n < int(size)) {
        n += snprintf(buf + n, size - n, ")");
    }
    return std::min(n, int(size) - 1);
}

// One line on how the sweep is going, for tuning it on a machine: where it is, how much of the data since the last
// line was kept and why the rest wasn't, the latest fit, and each belt (held: reading minus target in mm; pulling:
// planned tension, measured / target current, PWM)
static void logSpiralProgress(SpiralRun& run, const SpiralOutput& out, const float current[ARM_COUNT]) {
    const SpiralFindAnchors& fa    = run.fa;
    const SpiralSweep&       sweep = fa.sweep();
    char*                    buf   = run.line;
    const int                size  = int(sizeof(run.line));
    int n = snprintf(buf, size, "Spiral: lap %.2f at %d %%, %d samples, ", double(sweep.laps()), int(100 * sweep.rho()), sweep.sampleCount());
    n += spiralKeptText(buf + n, size - n, sweep, run.seenMoving, run.seenKept, run.seenLost);
    if (sweep.feed() < 0.995f) {
        n += snprintf(buf + n, size - n, ", path at %d %% speed", int(100 * sweep.feed()));
    }
    if (fa.estimates() > 0) {
        n += snprintf(buf + n, size - n, ", fit %.2f mm", fa.estimateRms());
        if (fa.estimateSetAside() >= 0.005) {
            n += snprintf(buf + n, size - n, " (%.0f %% set aside)", 100 * fa.estimateSetAside());
        }
    } else {
        n += snprintf(buf + n, size - n, ", no estimate yet");
    }
    if (!fa.frameKnown()) {
        n += snprintf(buf + n, size - n, ", frame not known yet");
    }
    for (int arm = 0; arm < ARM_COUNT && n < size - 1; arm++) {
        if (out.mode[arm] == SpiralBeltMode::Pull) {
            n += snprintf(buf + n,
                          size - n,
                          " | %s pull %.1fkg %d/%d pwm %d",
                          SPIRAL_ARM_NAMES[arm],
                          double(out.pullKg[arm]),
                          int(lroundf(current[arm])),
                          int(lroundf(out.pullAdc[arm])),
                          -out.pwm[arm]);
        } else {
            n += snprintf(
                buf + n, size - n, " | %s hold %+.1f %d", SPIRAL_ARM_NAMES[arm], double(sweep.holdError(arm)), int(lroundf(current[arm])));
            if (sweep.boost(arm) > 0.05f) {
                n += snprintf(buf + n, size - n, " +%.1fkg", double(sweep.boost(arm)));
            }
        }
    }
    log_info(buf);

    run.seenMoving = sweep.movingTicks();
    run.seenKept   = sweep.keptTicks();
    for (int i = 0; i < SPIRAL_LOSSES; i++) {
        run.seenLost[i] = sweep.lostTicks(SpiralSweep::Loss(i));
    }
}

// What the final fit came to, and how often each belt read too long for the others: it hung slack, or its arm stuck and
// didn't point at the anchor
static void logSpiralFit(SpiralRun& run) {
    const SpiralFindAnchors& fa = run.fa;
    const double*            p  = fa.params();
    log_info("Spiral Find Anchors fit: rms=" << fa.finalRms() << "mm max=" << fa.finalMaxResidual()
                                             << "mm samples=" << fa.sweep().sampleCount() << " converged=" << fa.finalConverged()
                                             << " arm tension errors (kg): TL " << p[5] << " TR " << p[6] << " BL " << p[7] << " BR "
                                             << p[8]);
    int worst = 0;
    int n     = snprintf(run.line, sizeof(run.line), "Spiral Find Anchors: readings set aside as too long:");
    for (int arm = 0; arm < ARM_COUNT; arm++) {
        worst = fa.finalTooLong(arm) > fa.finalTooLong(worst) ? arm : worst;
        n += snprintf(run.line + n, sizeof(run.line) - n, "%s %s %.0f %%", arm ? "," : "", SPIRAL_ARM_NAMES[arm], 100 * fa.finalTooLong(arm));
    }
    if (fa.finalTooLong(worst) >= SPIRAL_WARN_LONG) {
        log_warn(run.line << ". The " << SPIRAL_ARM_NAMES[worst]
                          << " arm may be sticking, its belt may hang slack at times, or the arm heights (tlZ, trZ, blZ, brZ) are wrong");
    } else {
        log_info(run.line);
    }
}

void Calibration::releaseSpiral() {
    if (!spiral) {
        return;
    }
    spiral->~SpiralRun();
#if __has_include(<esp_heap_caps.h>)
    heap_caps_free(spiral);
#else
    free(spiral);
#endif
    spiral = nullptr;
    if (spiralTrace && spiralTrace->count > 0 && !spiralTrace->file) {
        spiralTrace->saving = true;  // serviceSpiralTrace() writes it once the machine is idle
    }
}

bool Calibration::spiralStart() {
    auto kinematics = getKinematics();
    if (!kinematics) {
        return false;
    }
#if __has_include(<esp_heap_caps.h>)
    void* mem = heap_caps_malloc(sizeof(SpiralRun), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    void* mem = malloc(sizeof(SpiralRun));
#endif
    if (!mem) {
        log_warn("Spiral Find Anchors needs " << unsigned(sizeof(SpiralRun) / 1024) << " KB of PSRAM, which isn't free: using the grid");
        return false;
    }
    spiral = new (mem) SpiralRun();

    // The same area as the grid: 40 % of the frame (or the grid size the user set), inside a work area the user set
    float frameWidth = 0, frameHeight = 0;
    kinematics->getFrameSize(frameWidth, frameHeight);
    float      halfW = SPIRAL_FRAME_FRACTION * frameWidth, halfH = SPIRAL_FRAME_FRACTION * frameHeight;
    float      mostW = 0, mostH = 0;  // 0: no limit
    const bool sizeSet = calibration_grid_width_mm_X > 0 && calibration_grid_height_mm_Y > 0;
    if (sizeSet) {
        halfW = 0.5f * calibration_grid_width_mm_X;
        halfH = 0.5f * calibration_grid_height_mm_Y;
    }
    const float workAreaMarginMm = 100.0;
    if (Maslow.workAreaX > 0) {
        mostW = 0.5f * (Maslow.workAreaX - 2 * (fabsf(Maslow.workAreaCenterOffsetX) + workAreaMarginMm));
        halfW = std::min(halfW, mostW);
    }
    if (Maslow.workAreaY > 0) {
        mostH = 0.5f * (Maslow.workAreaY - 2 * (fabsf(Maslow.workAreaCenterOffsetY) + workAreaMarginMm));
        halfH = std::min(halfH, mostH);
    }
    if (halfW < 50 || halfH < 50) {
        log_warn("No room for a spiral (" << 2 * halfW << " x " << 2 * halfH << " mm): using the grid");
        releaseSpiral();
        return false;
    }

    const float armExt  = kinematics->getArmLength() + kinematics->getBeltEndExtension();
    const float stretch = 9.81f / BELT_EA_N;
    float       cx = 0, cy = 0;
    for (int arm = 0; arm < ARM_COUNT; arm++) {
        cx += 0.25f * kinematics->getAnchorCoord(arm, Coord_X);
        cy += 0.25f * kinematics->getAnchorCoord(arm, Coord_Y);
    }

    SpiralFindAnchorsConfig cfg;
    cfg.sweep.centerX            = cx;
    cfg.sweep.centerY            = cy;
    cfg.sweep.halfWidth          = halfW;
    cfg.sweep.halfHeight         = halfH;
    cfg.sweep.frameFraction      = sizeSet ? 0 : SPIRAL_FRAME_FRACTION;  // the ring's size follows the anchor estimates
    cfg.sweep.maxHalfWidth       = mostW;
    cfg.sweep.maxHalfHeight      = mostH;
    cfg.sweep.firstRing          = BoardId::board() == BoardId::Board::Maslow41 ? 150 : 50;  // the grid's first ring
    cfg.sweep.speed              = spiralSpeed;
    cfg.sweep.turns              = spiralTurns;
    cfg.sweep.tensionKg          = measureTensionKg > 0 ? measureTensionKg : 9.0f;
    cfg.sweep.frictionKg         = SPIRAL_FRICTION_KG;
    cfg.sweep.armExtMm           = armExt;
    cfg.sweep.stretchPerKgPerMm  = stretch;
    cfg.solver.armExtMm          = armExt;
    cfg.solver.stretchPerKgPerMm = stretch;
    cfg.solver.tensionTerms      = 8;
    cfg.beltPerRevMm             = float(Maslow.axis[_TL].getMmPerRevolution());

    // When the belts at the start don't fit the saved anchors, the frame is made a square that they do fit (see
    // adjustFrameSizeToMatchFirstMeasurement()): the right distance from the middle to the corners, but only a guess of the
    // shape. It stays in use until a run succeeds, so go by the anchors themselves: no measured frame is exactly square.
    const double anchors[5] = { kinematics->getTlX(), kinematics->getTlY(), kinematics->getTrX(), kinematics->getTrY(), kinematics->getBrX() };
    cfg.frameKnown     = !(anchors[0] == 0 && anchors[1] == anchors[4] && anchors[2] == anchors[4] && anchors[3] == anchors[4]);
    spiral->frameStage = cfg.frameKnown ? 2 : 0;
    spiral->fa.configure(cfg);

    float d[ARM_COUNT], pos[ARM_COUNT];
    if (!readBeltDistances(d)) {
        releaseSpiral();
        return false;
    }
    for (int arm = 0; arm < ARM_COUNT; arm++) {
        pos[arm] = Maslow.axis[arm].getPosition();
    }
    spiral->fa.begin(millis(), d, pos, anchors, spiral->samples, SPIRAL_CAPACITY);
    spiral->lastProgress = millis();

    // The trace: a second PSRAM block. Without it the run goes ahead all the same.
    freeSpiralTrace();
#if __has_include(<esp_heap_caps.h>)
    void* traceMem = heap_caps_malloc(sizeof(SpiralTrace), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (traceMem) {
        SpiralTrace* t = static_cast<SpiralTrace*>(traceMem);
        memset(t, 0, offsetof(SpiralTrace, rows));
        memcpy(t->head.magic, "SPT1", 4);
        t->head.headerSize = sizeof(SpiralTraceHeader);
        t->head.rowSize    = sizeof(SpiralTraceRow);
        t->head.periodMs   = SPIRAL_TRACE_MS;
        t->head.mmPerRev   = cfg.beltPerRevMm;
        t->head.armExt     = armExt;
        t->head.speed      = cfg.sweep.speed;
        t->head.tensionKg  = cfg.sweep.tensionKg;
        for (int i = 0; i < 5; i++) {
            t->head.anchors[i] = float(anchors[i]);
        }
        t->head.centerX    = cx;
        t->head.centerY    = cy;
        const float zPos   = get_mpos()[2];
        for (int arm = 0; arm < ARM_COUNT; arm++) {
            t->head.z[arm] = kinematics->armToAnchorHeight(arm, zPos);
        }
        t->start    = millis();
        t->last     = t->start;
        spiralTrace = t;
    }
#endif

    log_info("Spiral Find Anchors: " << 2 * halfW << " x " << 2 * halfH << " mm, " << spiralTurns << " laps at " << spiralSpeed << " mm/s, "
                                     << cfg.sweep.tensionKg << " kg, " << unsigned(sizeof(SpiralRun) / 1024) << " KB of PSRAM");
    if (!cfg.frameKnown) {
        log_info("Spiral Find Anchors: the shape of the frame isn't known yet: small circles around the middle until the belts show it");
    }
    return true;
}

// Runs from calibration_loop() every loop while the spiral is on
void Calibration::spiral_loop() {
    if (!spiral && !spiralStart()) {
        spiralThisRun = false;  // carry on with the grid from here
        return;
    }
    auto kinematics = getKinematics();
    if (!kinematics) {
        return;
    }
    SpiralFindAnchors&  fa  = spiral->fa;
    const unsigned long now = millis();

    // The sweep works out what pays a held belt out at the path's speed, and the loop only corrects that. So the belts get
    // this loop whatever preset the user has chosen (Maslow_Belt_PID)
    MotorUnit::Control holdGains;
    holdGains.p     = fa.holdGain();
    holdGains.i     = 0;
    holdGains.d     = 0;
    holdGains.v     = 0;
    holdGains.floor = 0;
    holdGains.lead  = 0;  // the sweep limits it itself, through the target (leadMarginMmS)

    float d[ARM_COUNT], pos[ARM_COUNT], current[ARM_COUNT], z[ARM_COUNT];
    if (!readBeltDistances(d)) {
        return;
    }
    const float zPos = get_mpos()[2];
    for (int arm = 0; arm < ARM_COUNT; arm++) {
        pos[arm]     = Maslow.axis[arm].getPosition();
        current[arm] = Maslow.axis[arm].getMotorCurrent();
        z[arm]       = kinematics->armToAnchorHeight(arm, zPos);
    }

    if (fa.status() == SpiralFindAnchors::Status::Running) {
        const SpiralOutput& out = fa.update(now, d, pos, current);
        if (fa.status() == SpiralFindAnchors::Status::Failed) {
            logSpiralProgress(*spiral, spiral->lastOut, current);  // the belts as they were when it stopped
            spiralFail(fa.failure());
            return;
        }
        if (fa.status() == SpiralFindAnchors::Status::Running) {
            spiral->lastOut = out;
            for (int arm = 0; arm < ARM_COUNT; arm++) {
                if (out.mode[arm] == SpiralBeltMode::Pull) {
                    if (out.pwm[arm] < 0) {
                        Maslow.axis[arm].pullIn(-out.pwm[arm]);
                    } else if (out.pwm[arm] > 0) {
                        Maslow.axis[arm].driveOut(out.pwm[arm]);
                    } else {
                        Maslow.axis[arm].stop();
                    }
                } else {
                    Maslow.axis[arm].setTarget(measurementFromXYPlane(out.holdMm[arm], z[arm]));
                    holdGains.bias = -out.holdPwm[arm];  // (a bias reels in)
                    Maslow.axis[arm].recomputePID(holdGains);
                }
            }

            const SpiralSweep& sweep = fa.sweep();
            const double*      p     = fa.params();
            if (fa.usedEstimates() != spiral->usedCount) {
                spiral->usedCount = fa.usedEstimates();
                if (spiralTrace && spiralTrace->head.estimates < SPIRAL_TRACE_ESTIMATES) {
                    SpiralTraceEstimate& e = spiralTrace->head.estimate[spiralTrace->head.estimates++];
                    e.ms                   = uint32_t(now - spiralTrace->start);
                    for (int i = 0; i < 5; i++) {
                        e.anchors[i] = float(p[i]);
                    }
                }
                const int stage = fa.frameKnown() ? 2 : 1;
                if (stage > spiral->frameStage) {
                    spiral->frameStage = stage;
                    log_info("Spiral Find Anchors: the frame is about "
                             << int((p[2] - p[0] + p[4]) / 2 + 0.5) << " x " << int((p[1] + p[3]) / 2 + 0.5) << " mm (" << sweep.sampleCount()
                             << " samples, fit rms " << fa.estimateRms() << " mm)" << (stage == 2 ? ": spiralling out" : ""));
                }
            }
            if (spiralTrace && now - spiralTrace->last >= SPIRAL_TRACE_MS) {
                SpiralTrace*    t   = spiralTrace;
                SpiralTraceRow& row = t->rows[t->count++ % SPIRAL_TRACE_ROWS];
                t->last             = now;
                row.ms              = uint32_t(now - t->start);
                row.pulling         = 0;
                for (int arm = 0; arm < ARM_COUNT; arm++) {
                    const bool pull = out.mode[arm] == SpiralBeltMode::Pull;
                    row.pos[arm]    = pos[arm];
                    row.cur[arm]    = int16_t(current[arm]);
                    row.pwm[arm]    = int16_t(pull ? out.pwm[arm] : lround(Maslow.axis[arm].getMotorPower()));
                    row.aux[arm] =
                        int16_t(pull ? lroundf(out.pullAdc[arm]) : lroundf(std::max(-320.0f, std::min(320.0f, sweep.holdError(arm))) * 100));
                    row.boost[arm] = uint8_t(std::max(0.0f, std::min(25.0f, pull ? out.pullKg[arm] : sweep.boost(arm))) * 10);
                    row.pulling |= uint8_t(pull ? 1 << arm : 0);
                }
                row.pathX    = int16_t(lroundf((sweep.targetX() - sweep.centerX()) * 10));
                row.pathY    = int16_t(lroundf((sweep.targetY() - sweep.centerY()) * 10));
                row.feed     = uint8_t(100 * sweep.speedNow() / std::max(t->head.speed, 1.0f));
                row.estimate = uint8_t(t->head.estimates);
                row.direct   = 1;
            }
            Maslow.x = sweep.targetX() - sweep.centerX();
            Maslow.y = sweep.targetY() - sweep.centerY();
            if (sweep.pathMm() - spiral->tracedMm >= SPIRAL_TRACE_MM) {
                spiral->tracedMm = sweep.pathMm();
                log_info("Waypoint " << ++spiral->traceCount << " coordinates: X=" << Maslow.x << " Y=" << Maslow.y);
            }
            if (now - spiral->lastProgress >= SPIRAL_PROGRESS_MS) {
                spiral->lastProgress = now;
                logSpiralProgress(*spiral, out, current);
            }
            if (fa.usedEstimates() > 0 && sweep.laps() >= spiral->loggedLaps + 0.5f) {
                spiral->loggedLaps = sweep.laps();
                log_info("Spiral Find Anchors: lap " << sweep.laps() << ", " << sweep.sampleCount() << " samples, fit rms "
                                                     << fa.estimateRms() << " mm, spiral at " << int(100 * sweep.rho()) << " %, tl=("
                                                     << p[0] << "," << p[1] << ") tr=(" << p[2] << "," << p[3] << ") brX=" << p[4]);
            }
            return;
        }
    }

    // The sweep is over: hold all four belts where they are while the final fit runs a slice per loop
    if (!spiral->holding) {
        spiral->holding = true;
        for (int arm = 0; arm < ARM_COUNT; arm++) {
            Maslow.axis[arm].setTarget(Maslow.axis[arm].getPosition());
        }
        spiralKeptText(spiral->line, sizeof(spiral->line), fa.sweep(), 0, 0, nullptr);
        log_info("Spiral Find Anchors: fitting " << fa.sweep().sampleCount() << " samples from " << fa.sweep().pathMm() / 1000
                                                 << " m of path, " << spiral->line);
    }
    for (int arm = 0; arm < ARM_COUNT; arm++) {
        Maslow.axis[arm].recomputePID(holdGains);
    }
    fa.finalSolve(SPIRAL_FINAL_SLICE);
    if (fa.status() == SpiralFindAnchors::Status::Done) {
        if (spiralArmsChecked()) {
            spiralFinish();
        }
    } else if (fa.status() == SpiralFindAnchors::Status::Failed) {
        if (fa.finalPlainRms() > 0) {
            logSpiralFit(*spiral);
        }
        spiralFail(fa.failure());
    }
}

// The belts can't show that an arm height in the config is wrong while the fit only has the ones set: it finds the anchors
// that go best with them. So the same lengths are fitted again with the arms in each of the four orders they can be in (the
// sled can sit in the frame turned by quarters). Takes a few seconds, a slice per loop. True once it is done.
bool Calibration::spiralArmsChecked() {
    SpiralFindAnchors& fa         = spiral->fa;
    auto               kinematics = getKinematics();
    if (!kinematics || !fa.finalConverged()) {
        return true;
    }
    const bool  mini = fa.config().beltPerRevMm > 55;  // 70 mm a turn on a Mini, 44 on a full-size Maslow
    const float zPos = get_mpos()[2];
    float       now[ARM_COUNT], sets[SpiralFindAnchors::MAX_HEIGHT_SETS][ARM_COUNT];
    for (int arm = 0; arm < ARM_COUNT; arm++) {
        now[arm] = kinematics->armToAnchorHeight(arm, zPos);
    }
    for (int turn = 0; turn < SpiralFindAnchors::MAX_HEIGHT_SETS; turn++) {
        BeltGeometry::turnedArms(mini ? BeltGeometry::MINI_ARMS : BeltGeometry::FULL_SIZE_ARMS, turn, sets[turn]);
        for (int arm = 0; arm < ARM_COUNT; arm++) {
            sets[turn][arm] += now[arm] - kinematics->getAnchorCoord(arm, Coord_Z);  // the spoilboard and the work
        }
    }
    if (!fa.tryHeights(now, sets, SpiralFindAnchors::MAX_HEIGHT_SETS, SPIRAL_FINAL_SLICE)) {
        return false;
    }

    // Each order by its arms from the lowest to the highest
    int  n = snprintf(spiral->line, sizeof(spiral->line), "Spiral Find Anchors: arm heights: with the lowest arm first, the order");
    char bestOrder[16] = "";
    for (int turn = 0; turn < SpiralFindAnchors::MAX_HEIGHT_SETS; turn++) {
        int order[ARM_COUNT] = { 0, 1, 2, 3 };
        std::sort(order, order + ARM_COUNT, [&](int a, int b) { return sets[turn][a] < sets[turn][b]; });
        char text[16];
        snprintf(text,
                 sizeof(text),
                 "%s %s %s %s",
                 SPIRAL_ARM_NAMES[order[0]],
                 SPIRAL_ARM_NAMES[order[1]],
                 SPIRAL_ARM_NAMES[order[2]],
                 SPIRAL_ARM_NAMES[order[3]]);
        if (turn == fa.bestHeights()) {
            strcpy(bestOrder, text);
        }
        n += snprintf(spiral->line + n, sizeof(spiral->line) - n, "%s %s x%.2f", turn ? "," : "", text, fa.heightsCost(turn));
    }
    log_info(spiral->line << " of what the fit costs with the heights set");
    const int best = fa.bestHeights();
    if (fa.heightsCost(best) < SPIRAL_OTHER_ARMS) {
        float arms[ARM_COUNT];
        BeltGeometry::turnedArms(mini ? BeltGeometry::MINI_ARMS : BeltGeometry::FULL_SIZE_ARMS, best, arms);
        log_warn("Spiral Find Anchors: the arm heights look wrong. The belts fit much better with the arms in the order "
                 << bestOrder << ", from the lowest to the highest. Check which arm is where, set tlZ, trZ, blZ and brZ to about "
                 << arms[_TL] << ", " << arms[_TR] << ", " << arms[_BL] << " and " << arms[_BR] << ", then find the anchors again");
    }
    return true;
}

void Calibration::spiralFinish() {
    SpiralFindAnchors& fa         = spiral->fa;
    auto               kinematics = getKinematics();
    const double*      p          = fa.params();
    const int          n          = fa.sweep().sampleCount();
    logSpiralFit(*spiral);
    logSpiralClbm();

    // Lengths that fit no anchors have failed the run already (SpiralFindAnchors::misfit())
    if (!kinematics || !fa.finalConverged()) {
        log_error("Find Anchors completed but final fit failed quality gates; anchors NOT saved");
        Maslow.stopMotors();
        resetCalibrationState();  // frees the spiral too
        requestStateChange(EXTENDEDOUT);
        return;
    }
    if (fa.finalRms() > SPIRAL_WARN_RMS_MM) {
        log_warn("Spiral Find Anchors fit rms " << fa.finalRms() << " mm is high: check encoderTeeth, the arm length and the anchor heights");
    }

    kinematics->setCalibrationAnchors(p[0], p[1], p[2], p[3], p[4]);
    log_info("Find Anchors recompute complete: tl=(" << p[0] << "," << p[1] << ") tr=(" << p[2] << "," << p[3] << ") brX=" << p[4]
                                                     << " points=" << n);

    // Where the sled is in the new coordinates (updateExtendDistanceFromAnchors() works from it)
    float d[ARM_COUNT];
    if (readBeltDistances(d)) {
        const float ax[4] = { float(p[0]), float(p[2]), 0, float(p[4]) }, ay[4] = { float(p[1]), float(p[3]), 0, 0 };
        float       x = (ax[0] + ax[1] + ax[3]) / 4, y = (ay[0] + ay[1]) / 4;
        SpiralSolver::fitPosition(d, ax, ay, x, y);
        Maslow.x = x - kinematics->getCenterX();
        Maslow.y = y - kinematics->getCenterY();
    }

    lastRecomputePassed = true;
    releaseSpiral();
    waypoint = pointCount + 1;  // the completion at the top of calibration_loop() saves and finishes
}

void Calibration::spiralFail(const char* why) {
    Maslow.stopMotors();
    log_error("Spiral Find Anchors stopped: " << why);
    resetCalibrationState();  // frees the spiral too
    requestStateChange(EXTENDEDOUT);
}

// The same CLBM line the grid logs, thinned to at most 100 samples, for checking a run offline
void Calibration::logSpiralClbm() const {
    const int n = spiral ? spiral->fa.sweep().sampleCount() : 0;
    if (n <= 0) {
        return;
    }
    const int   step = std::max(1, (n + 99) / 100);
    std::string clbm = "CLBM:[";
    char        item[64];
    for (int k = 0; k < n; k += step) {
        const SpiralSample& s = spiral->samples[k];
        snprintf(item, sizeof(item), "{bl:%g, br:%g, tr:%g, tl:%g}", s.d[_BL], s.d[_BR], s.d[_TR], s.d[_TL]);
        if (k > 0) {
            clbm += ",";
        }
        clbm += item;
    }
    clbm += "]";
    log_info(clbm.c_str());
}

// --Maslow calibration loop
void Calibration::calibration_loop() {
    serviceCalibrationWatchdogs(false);

    if (waypoint >
        pointCount) {  //Point count is the total number of points to measure so if waypoint > pointcount then the overall measurement process is complete
        // lastRecomputePassed is set to true only inside recomputeAnchorsWithLevenbergMarquardt()
        // after all fitness gates pass; it is reset to false by resetCalibrationState().
        // Calibration always performs at least one recompute before reaching waypoint > pointCount.
        if (lastRecomputePassed) {
            if (!updateExtendDistanceFromAnchors()) {
                log_error("Find Anchors completed, but failed to update " << M << "_Extend_Dist");
            }

            char saveCommand[] = "$CO";
            Error saveResult   = execute_line(saveCommand, allChannels, AuthenticationLevel::LEVEL_ADMIN, false);
            // Deferred: handed to the protocol task, which saves it a moment later (that is not a failure)
            if (saveResult != Error::Ok && saveResult != Error::Deferred) {
                log_error("Find Anchors completed, but saving configuration failed: " << static_cast<int>(saveResult));
            }

            //Reset all of the calibration variables to the defaults so that calibration can be run again
            resetCalibrationState();
            requestStateChange(READY_TO_CUT);
            log_info("Find Anchors complete");
        } else {
            log_error("Find Anchors completed but final fit failed quality gates; anchors NOT saved");
            resetCalibrationState();
            requestStateChange(EXTENDEDOUT);
        }
        return;
    }

    // Run orientation detection at the start of calibration (waypoint == 0)
    // Continue calling detectOrientation() until it returns true (all phases complete).
    // Not with the balanced measurement: the test drives the top belts out at 70 % PWM for 1.5 s, and on a
    // horizontal machine, where the sled can't move, nearly all of that unwinds off the spools inside the arms
    // (2026-11-20: TL then paid out 4 mm under load from the loose wraps). Maslow_vertical is used instead.
    if (waypoint == 0 && measureTensionKg <= 0 && !detectOrientation()) {
        return;  // Exit early while detection is in progress
    }

    // Spiral Find Anchors: once the centre has been measured, measure while moving instead of visiting the grid
    if (spiralFindAnchors && spiralThisRun && waypoint >= 1) {
        if (orientation == VERTICAL) {
            log_warn(M << "_Spiral works on horizontal machines only: using the grid");
            spiralThisRun = false;
        } else {
            spiral_loop();
            if (spiralThisRun) {
                return;
            }
        }
    }

    //Taking measurment once we've reached the point
    if (measurementInProgress) {
        if (take_measurement_avg_with_check(waypoint, calibrationDirection)) {  //Takes a measurement and returns true if it's done
            measurementInProgress = false;

            waypoint++;  //Increment the waypoint counter

            if (waypoint > recomputePoints[recomputeCountIndex]) {  //If we have reached the end of this stage of the calibration process
                logClbmMeasurements(waypoint);
                if (!recomputeAnchorsWithLevenbergMarquardt(waypoint)) {
                    log_error("Find Anchors recompute failed");
                    resetCalibrationState();
                    requestStateChange(EXTENDEDOUT);
                    return;
                }
                //The first six points have given us a rough estimate of the anchor locations, so size the rest of the grid from them
                //(unless the user has set a fixed grid size). Points 0-6 are kept, everything after is replaced.
                if (recomputeCountIndex == 0 && calibration_grid_width_mm_X == 0 && calibration_grid_height_mm_Y == 0) {
                    if (!generate_calibration_grid()) {
                        log_error("Find Anchors could not size the calibration grid from the first estimate");
                        resetCalibrationState();
                        requestStateChange(EXTENDEDOUT);
                        return;
                    }
                }
                recomputeCountIndex++;
            } else {
                hold(150);  // Reduced from 250ms to 150ms for faster calibration
            }
        }
    }

    //Move to the next point in the grid
    else {
        if (move_with_slack(calibrationGrid[waypoint - 1][0],
                            calibrationGrid[waypoint - 1][1],
                            calibrationGrid[waypoint][0],
                            calibrationGrid[waypoint][1])) {
            measurementInProgress = true;
            calibrationDirection  = get_direction(
                calibrationGrid[waypoint - 1][0],
                calibrationGrid[waypoint - 1][1],
                calibrationGrid[waypoint][0],
                calibrationGrid[waypoint][1]);  //This is used to set the order that the belts are pulled tight in the following measurement
            Maslow.x = calibrationGrid[waypoint][0];  //Are these ever used anywhere?
            Maslow.y = calibrationGrid[waypoint][1];
            hold(150);  // Reduced from 250ms to 150ms for faster calibration
        }
    }
}

/*
* This function is used to take up the slack in the belts and confirm that the calibration values are resonable
* It is run when the "Apply Tension" button is pressed in the UI
* It does this by retracting the two lower belts and taking a measurement. The machine's position is then calculated 
* from the lenghts of the two upper belts. The lengths of the two lower belts are then compared to their expected calculated lengths
* If the difference is beyond a threshold we know that the stored anchor point locations do not match the real dimensons and and error is thrown
* Returns true when it is finished regardless of result. Otherwise returns false. 
*/
bool Calibration::takeSlackFunc() {
    static int takeSlackState = 0;  //0 -> Starting, 1-> Moving to (0,0), 2-> Taking a measurement. Where should this be defined correctly?
    static unsigned long holdTimer = millis();
    static bool          retractionMonitorInitialized = false;
    static float         startBeltPosition[ARM_COUNT] = { 0 };

    if (!retractionMonitorInitialized) {
        for (int arm = _TL; arm < ARM_COUNT; arm++) {
            startBeltPosition[arm] = Maslow.axis[arm].getPosition();
        }
        retractionMonitorInitialized = true;
    }

    for (int arm = _TL; arm < ARM_COUNT; arm++) {
        const float retractedAmount = startBeltPosition[arm] - Maslow.axis[arm].getPosition();
        if (applyTensionAllowLimiting && retractedAmount > applyTensionBeltRetractionLimitMm) {
            for (int stopArm = _TL; stopArm < ARM_COUNT; stopArm++) {
                Maslow.axis[stopArm].setTarget(Maslow.axis[stopArm].getPosition());
                Maslow.axis[stopArm].stop();
            }

            log_warn("Maslow Apply Tension retraction warning: Belt "
                     << Maslow.arm_label(arm).c_str() << " retracted " << retractedAmount
                     << "mm while applying tension (limit " << applyTensionBeltRetractionLimitMm
                     << "mm). A belt may not be anchored. Continue to keep retracting or Cancel to stop. Reduce Extend Dist or extend Belt Retraction Limit (Options) if Belts Attached to Anchors. Release Tension will allow Approx. 10mm of belt to be released.");

            takeSlackState                = 0;
            retractionMonitorInitialized  = false;
            requestStateChange(EXTENDEDOUT);
            return true;
        }
    }

    //Take a measurement
    if (takeSlackState == 0) {
        if (take_measurement_avg_with_check(
                0, UP)) {  //We really shouldn't be using the first position to store the data, it should have it's own array

            float x = 0;
            float y = 0;
            // Returning true alone would leave the state stuck in TAKING_SLACK, so fall back to EXTENDEDOUT
            if (!computeXYfromLengths(calibration_data[0][0], calibration_data[0][1], x, y)) {
                log_error("Apply Tension failed: the measured belt lengths (TL: " << calibration_data[0][0] << " TR: " << calibration_data[0][1]
                                                                                 << ") do not fit the anchor locations, maybe try running Find Anchors again?");
                takeSlackState               = 0;
                retractionMonitorInitialized = false;
                requestStateChange(TENSIONED);  // belts are tight; Find Anchors is the next step
                return true;
            }

            auto kinematics = getKinematics();
            if (!kinematics) {
                log_error("Apply Tension failed: no Maslow kinematics");
                takeSlackState               = 0;
                retractionMonitorInitialized = false;
                requestStateChange(EXTENDEDOUT);
                return true;
            }

            // Get current Z position to accurately compute expected belt lengths
            float* mpos     = get_mpos();
            float  currentZ = mpos[2];  // Z position from motor position array

            float extension = kinematics->getBeltEndExtension() + kinematics->getArmLength();

            // Compute total vertical distances from each anchor to router (including current Z position)
            float tlTotalZ = kinematics->armToAnchorHeight(_TL, currentZ);
            float trTotalZ = kinematics->armToAnchorHeight(_TR, currentZ);
            float blTotalZ = kinematics->armToAnchorHeight(_BL, currentZ);
            float brTotalZ = kinematics->armToAnchorHeight(_BR, currentZ);

            //This should use it's own array, this is not calibration data
            float diff[ARM_COUNT];
            diff[_TL] = calibration_data[0][0] - measurementToXYPlane(kinematics->computeTL(x, y, currentZ), tlTotalZ);
            diff[_TR] = calibration_data[0][1] - measurementToXYPlane(kinematics->computeTR(x, y, currentZ), trTotalZ);
            diff[_BL] = calibration_data[0][2] - measurementToXYPlane(kinematics->computeBL(x, y, currentZ), blTotalZ);
            diff[_BR] = calibration_data[0][3] - measurementToXYPlane(kinematics->computeBR(x, y, currentZ), brTotalZ);
            log_info("Center point deviation: TL: " << diff[_TL] << " TR: " << diff[_TR] << " BL: " << diff[_BL] << " BR: " << diff[_BR]);
            constexpr double accurateThreshold = 12.0;
            constexpr double warningThreshold  = 25.0;
            const double      maxDeviation =
                std::max(std::max(std::abs(diff[_TL]), std::abs(diff[_TR])), std::max(std::abs(diff[_BL]), std::abs(diff[_BR])));
            if (maxDeviation > warningThreshold) {
                log_error("Center point deviation over "
                          << warningThreshold << "mm, your coordinate system is not accurate, maybe try running Find Anchors again?");
                //Should we enter an alarm state here to prevent things from going wrong?

                //Reset
                takeSlackState = 0;
                retractionMonitorInitialized = false;
                requestStateChange(TENSIONED);  // belts are tight; Find Anchors is the next step
                return true;
            } else {
                if (maxDeviation > accurateThreshold) {
                    log_warn("Maslow Apply Tension deviation warning: Anchor point locations are inaccurate and the resulting cuts may not be precise. "
                             "The tension in the belts may also be too high or too low, which can damage the belts. "
                             "Measured center point deviation was " << maxDeviation << "mm.");
                } else {
                    log_info("Center point deviation within " << accurateThreshold << "mm, your coordinate system is accurate");
                }
                takeSlackState = 0;
                holdTimer      = millis();
                retractionMonitorInitialized = false;

                // Instead of setting cartesian position and letting kinematics recalculate motor positions,
                // we need to set the motor positions directly from the measured belt lengths to avoid
                // position synchronization issues between hardware and FluidNC's motion planning system

                // Get current motor position array
                float* mpos     = get_mpos();
                float  currentZ = mpos[2];

                // Compute total vertical distances from each anchor to router (including current Z position)
                float tlTotalZ = kinematics->armToAnchorHeight(_TL, currentZ);
                float trTotalZ = kinematics->armToAnchorHeight(_TR, currentZ);
                float blTotalZ = kinematics->armToAnchorHeight(_BL, currentZ);
                float brTotalZ = kinematics->armToAnchorHeight(_BR, currentZ);

                // Convert measured XY plane distances to actual belt lengths for motor positions
                // calibration_data[0] contains measured XY plane distances: [TL, TR, BL, BR]
                float beltLength[ARM_COUNT];
                beltLength[_TL] = measurementFromXYPlane(calibration_data[0][0], tlTotalZ);
                beltLength[_TR] = measurementFromXYPlane(calibration_data[0][1], trTotalZ);
                beltLength[_BL] = measurementFromXYPlane(calibration_data[0][2], blTotalZ);
                beltLength[_BR] = measurementFromXYPlane(calibration_data[0][3], brTotalZ);

                // Set motor positions directly from measured belt lengths
                // Axis mapping: A=TL(0), B=TR(1), C=BL(2), D=BR(3), Z=router(4)
                set_steps(static_cast<axis_t>(0), motor_pos_to_steps(beltLength[_TL], 0));  // A axis = TL belt
                set_steps(static_cast<axis_t>(1), motor_pos_to_steps(beltLength[_TR], 1));  // B axis = TR belt
                set_steps(static_cast<axis_t>(2), motor_pos_to_steps(beltLength[_BL], 2));  // C axis = BL belt
                set_steps(static_cast<axis_t>(3), motor_pos_to_steps(beltLength[_BR], 3));  // D axis = BR belt
                // Z axis is left unchanged during Apply Tension process

                // Verify that the position was set correctly by reading back from motors
                float* verify_mpos = get_mpos();

                gc_sync_position();  //This updates the Gcode engine with the new position from the stepping engine that we set with set_motor_steps
                plan_sync_position();

                sys.set_state(State::Idle);
                requestStateChange(READY_TO_CUT);
            }
        }
    }

    //Position hold for 2 seconds
    if (takeSlackState == 1) {
        if (millis() - holdTimer > 2000) {
            takeSlackState = 0;
            retractionMonitorInitialized = false;
            return true;
        }
    }

    return false;
}

/*
* Apply Tension from UNKNOWN, when some belts were restored at boot and others weren't.
* Holds the restored belts at their lengths and pulls each unknown belt tight in turn (TL, TR, BL,
* BR), holding it once tight.  Then every belt's encoder is checked against its saved angle
* (restoreBeltFromSaved): if all are within 1/4 turn, the belts are back at their saved lengths and
* the machine is READY_TO_CUT; otherwise the ones that don't match are unknown and it goes back
* to UNKNOWN.  The encoder only measures within one turn, so a belt that is a whole number of
* turns off would pass; the same holds for the restore at boot.
* Returns true when it is finished, whatever the result.
*/
bool Calibration::recoverBeltsFunc() {
    constexpr unsigned long settleMs = 500;  // hold everything this long before checking the encoders

    // Hold the restored belts and the ones already pulled tight; leave the rest alone for now.
    for (int arm = _TL; arm < ARM_COUNT; arm++) {
        if (Maslow.beltRestored[arm] || (recoverPulling[arm] && arm < recoverArm)) {
            Maslow.axis[arm].recomputePID();
        } else if (arm != recoverArm) {
            Maslow.axis[arm].stop();
        }
    }

    // Pull the current unknown belt tight
    while (recoverArm < ARM_COUNT && Maslow.beltRestored[recoverArm]) {
        recoverArm++;
    }
    if (recoverArm < ARM_COUNT) {
        const int arm = recoverArm;
        if (!recoverPulling[arm]) {
            recoverPulling[arm]  = true;
            recoverStartPos[arm] = Maslow.axis[arm].getPosition();
            log_info("Apply Tension: pulling the " << Maslow.arm_label(arm).c_str() << " belt tight");
        }
        const float retractedAmount = recoverStartPos[arm] - Maslow.axis[arm].getPosition();
        if (applyTensionAllowLimiting && retractedAmount > applyTensionBeltRetractionLimitMm) {
            Maslow.stopMotors();
            log_warn("Maslow Apply Tension retraction warning: Belt "
                     << Maslow.arm_label(arm).c_str() << " retracted " << retractedAmount
                     << "mm while applying tension (limit " << applyTensionBeltRetractionLimitMm
                     << "mm). A belt may not be anchored. Continue to keep retracting or Cancel to stop.");
            requestStateChange(UNKNOWN);
            sys.set_state(State::Idle);
            return true;
        }
        if (Maslow.axis[arm].pull_tight(retractCurrentThreshold)) {
            Maslow.axis[arm].setTarget(Maslow.axis[arm].getPosition());
            recoverArm++;
        }
        return false;
    }

    // All belts tight: let them settle, then check every encoder against its saved angle.
    if (recoverSettleStart == 0) {
        recoverSettleStart = millis();
        return false;
    }
    if (millis() - recoverSettleStart < settleMs) {
        return false;
    }

    bool allKnown = true;
    for (int arm = _TL; arm < ARM_COUNT; arm++) {
        Maslow.beltRestored[arm] = Maslow.restoreBeltFromSaved(arm);
        allKnown                 = allKnown && Maslow.beltRestored[arm];
    }
    gc_sync_position();
    plan_sync_position();

    if (allKnown) {
        log_info("Apply Tension: all belt lengths recovered");
        setExtendedState(true, true, true, true);
        sys.set_state(State::Idle);
        requestStateChange(READY_TO_CUT);
    } else {
        Maslow.stopMotors();
        log_error("Apply Tension: unexpected encoder position after tension applied, full retract required");
        requestStateChange(UNKNOWN);
        sys.set_state(State::Idle);
    }
    return true;
}

/*
*Computes the current xy cordinates of the sled based on the lengths of the upper two belts
*/
bool Calibration::computeXYfromLengths(double TL, double TR, float& x, float& y) {
    auto kinematics = getKinematics();
    if (!kinematics)
        return false;

    double tlLength = TL;  //measurementToXYPlane(TL, tlZ);
    double trLength = TR;  //measurementToXYPlane(TR, trZ);

    //Find the intersection of the two circles centered at tlX, tlY and trX, trY with radii tlLength and trLength
    double tlX = kinematics->getTlX();
    double tlY = kinematics->getTlY();
    double trX = kinematics->getTrX();
    double trY = kinematics->getTrY();

    double d = sqrt((tlX - trX) * (tlX - trX) + (tlY - trY) * (tlY - trY));
    if (d > tlLength + trLength || d < abs(tlLength - trLength)) {
        return false;
    }

    double a    = (tlLength * tlLength - trLength * trLength + d * d) / (2 * d);
    double h    = sqrt(tlLength * tlLength - a * a);
    double x0   = tlX + a * (trX - tlX) / d;
    double y0   = tlY + a * (trY - tlY) / d;
    double rawX = x0 + h * (trY - tlY) / d;
    double rawY = y0 - h * (trX - tlX) / d;

    // Adjust to the centered coordinates
    x = rawX - kinematics->getCenterX();
    y = rawY - kinematics->getCenterY();

    return true;
}

/**
 * Takes one measurement and returns true when it's done. The result is stored in the passed array.
 * Each measurement is the raw belt length processed into XY plane coordinates.
 * 
 * The function handles two orientations: VERTICAL and HORIZONTAL.
 * 
 * In VERTICAL orientation:
 * - Pulls two bottom belts tight one after another based on the x-coordinate.
 * - Takes a measurement once both belts are tight and stores it in the calibration data array.
 * 
 * In HORIZONTAL orientation:
 * - For the first waypoint (waypoint == 0), pulls all 4 belts tight to ensure proper initial tension
 * - For subsequent waypoints, pulls belts tight based on the direction of the last move.
 * - Takes a measurement once both belts are tight and stores it in the calibration data array.
 * 
 * @param result The array to store the measurement result.
 * @param dir The direction of the last move (UP, DOWN, LEFT, RIGHT). This is used to decide which belts to tighten first
 * @param run The measurement run number at current waypoint (0-3, with first 2 discarded).
 * @param current The current threshold for pulling belts tight.
 * @param waypoint The waypoint number being measured (0 = first waypoint).
 * @return True when the measurement is done, false otherwise.
 */
bool Calibration::take_measurement(float result[4], int dir, int run, int current, int waypoint) {
    serviceCalibrationWatchdogs(false);

    // Balanced measurement: the first run at each point (thrown away) is the classic one. Moves leave belt loose
    // on the spools inside the arms, and only a hard pull tightens those wraps again; a belt with loose wraps
    // can't hold, and the balanced pull would wind the slack on loosely (2026-11-20: TL, BR and BL each paid out
    // 4+ mm). The kept runs are balanced.
    if (measureTensionKg > 0 && run > 0) {
        return take_measurement_balanced(result);
    }

    //Shouldn't this be handled with the same code as below but with the direction set to UP?
    if (orientation == VERTICAL) {
        //first we pull two bottom belts tight one after another, if x<0 we pull left belt first, if x>0 we pull right belt first
        static bool BL_tight = false;
        static bool BR_tight = false;
        Maslow.axis[_TL].recomputePID();
        Maslow.axis[_TR].recomputePID();

        // For the first six measurement points (waypoints 0-5), pull belts sequentially
        // After that, pull belts simultaneously for speed
        if (waypoint <= 5) {
            //On the left side of the sheet we want to pull the left belt tight first
            if (Maslow.x < 0) {
                if (!BL_tight) {
                    if (Maslow.axis[_BL].pull_tight(current)) {
                        BL_tight = true;
                        //log_info("Pulled BL tight");
                    }
                    return false;
                }
                if (!BR_tight) {
                    if (Maslow.axis[_BR].pull_tight(current)) {
                        BR_tight = true;
                        //log_info("Pulled BR tight");
                    }
                    return false;
                }
            }

            //On the right side of the sheet we want to pull the right belt tight first
            else {
                if (!BR_tight) {
                    if (Maslow.axis[_BR].pull_tight(current)) {
                        BR_tight = true;
                        //log_info("Pulled BR tight");
                    }
                    return false;
                }
                if (!BL_tight) {
                    if (Maslow.axis[_BL].pull_tight(current)) {
                        BL_tight = true;
                        //log_info("Pulled BL tight");
                    }
                    return false;
                }
            }
        }
        // For subsequent waypoints (6+), pull both belts simultaneously
        else {
            if (Maslow.axis[_BL].pull_tight(current)) {
                BL_tight = true;
            }
            if (Maslow.axis[_BR].pull_tight(current)) {
                BR_tight = true;
            }
        }

        //once both belts are pulled, take a measurement
        if (BR_tight && BL_tight) {
            auto kinematics = getKinematics();
            if (!kinematics)
                return false;

            // Get current Z position to accurately convert measurements to XY plane
            float* mpos     = get_mpos();
            float  currentZ = mpos[2];

            // Compute total vertical distances from each anchor to router (including current Z position)
            float tlTotalZ = kinematics->armToAnchorHeight(_TL, currentZ);
            float trTotalZ = kinematics->armToAnchorHeight(_TR, currentZ);
            float blTotalZ = kinematics->armToAnchorHeight(_BL, currentZ);
            float brTotalZ = kinematics->armToAnchorHeight(_BR, currentZ);

            //take measurement and record it to the calibration data array.
            result[0] = measurementToXYPlane(Maslow.axis[_TL].getPosition(), tlTotalZ);
            result[1] = measurementToXYPlane(Maslow.axis[_TR].getPosition(), trTotalZ);
            result[2] = measurementToXYPlane(Maslow.axis[_BL].getPosition(), blTotalZ);
            result[3] = measurementToXYPlane(Maslow.axis[_BR].getPosition(), brTotalZ);
            BR_tight  = false;
            BL_tight  = false;
            return true;
        }
        return false;
    }
    // in HoRIZONTAL orientation we pull on the belts depending on the direction of the last move. This is important because the other two belts are likely slack
    else if (orientation == HORIZONTAL) {
        // For the first six waypoints (waypoints 0-5), use sequential pulling to handle slack belts properly
        if (waypoint <= 5) {
            static bool tight[ARM_COUNT]         = { false, false, false, false };
            static bool initial_tension_complete = false;

            // Phase 1: Pull all four belts tight simultaneously to eliminate slack
            if (!initial_tension_complete) {
                if (Maslow.axis[_TL].pull_tight(current)) {
                    tight[_TL] = true;
                }
                if (Maslow.axis[_TR].pull_tight(current)) {
                    tight[_TR] = true;
                }
                if (Maslow.axis[_BL].pull_tight(current)) {
                    tight[_BL] = true;
                }
                if (Maslow.axis[_BR].pull_tight(current)) {
                    tight[_BR] = true;
                }

                // Once all belts are tight, move to phase 2
                if (tight[_TL] && tight[_TR] && tight[_BL] && tight[_BR]) {
                    initial_tension_complete = true;
                    // Set TL and TR targets to their current positions to prevent unwanted movement
                    Maslow.axis[_TL].setTarget(Maslow.axis[_TL].getPosition());
                    Maslow.axis[_TR].setTarget(Maslow.axis[_TR].getPosition());
                    // Reset belt tight flags for the actual measurement phase
                    tight[_BL] = false;
                    tight[_BR] = false;
                }
                return false;
            }

            // Phase 2: Hold TL and TR in position, then pull BL and BR based on x-coordinate
            // This ensures TL and TR remain as stable reference points for position calculation
            Maslow.axis[_TL].recomputePID();
            Maslow.axis[_TR].recomputePID();

            // Pull bottom belts based on x-coordinate (same logic as vertical mode)
            if (Maslow.x < 0) {
                // On the left side, pull BL first, then BR
                if (!tight[_BL]) {
                    if (Maslow.axis[_BL].pull_tight(current)) {
                        tight[_BL] = true;
                    }
                    return false;
                }
                if (!tight[_BR]) {
                    if (Maslow.axis[_BR].pull_tight(current)) {
                        tight[_BR] = true;
                    }
                    return false;
                }
            } else {
                // On the right side, pull BR first, then BL
                if (!tight[_BR]) {
                    if (Maslow.axis[_BR].pull_tight(current)) {
                        tight[_BR] = true;
                    }
                    return false;
                }
                if (!tight[_BL]) {
                    if (Maslow.axis[_BL].pull_tight(current)) {
                        tight[_BL] = true;
                    }
                    return false;
                }
            }

            // Once both bottom belts are tight, take the measurement
            if (tight[_BL] && tight[_BR]) {
                auto kinematics = getKinematics();
                if (!kinematics)
                    return false;

                // Get current Z position to accurately convert measurements to XY plane
                float* mpos     = get_mpos();
                float  currentZ = mpos[2];

                // Compute total vertical distances from each anchor to router (including current Z position)
                float tlTotalZ = kinematics->armToAnchorHeight(_TL, currentZ);
                float trTotalZ = kinematics->armToAnchorHeight(_TR, currentZ);
                float blTotalZ = kinematics->armToAnchorHeight(_BL, currentZ);
                float brTotalZ = kinematics->armToAnchorHeight(_BR, currentZ);

                //take measurement and record it to the calibration data array.
                result[0] = measurementToXYPlane(Maslow.axis[_TL].getPosition(), tlTotalZ);
                result[1] = measurementToXYPlane(Maslow.axis[_TR].getPosition(), trTotalZ);
                result[2] = measurementToXYPlane(Maslow.axis[_BL].getPosition(), blTotalZ);
                result[3] = measurementToXYPlane(Maslow.axis[_BR].getPosition(), brTotalZ);
                // Reset all flags for next measurement
                tight[_TL]               = false;
                tight[_TR]               = false;
                tight[_BL]               = false;
                tight[_BR]               = false;
                initial_tension_complete = false;
                return true;
            }
            return false;
        }
        // For subsequent waypoints (6+), pull belts simultaneously for faster measurements
        else {
            static MotorUnit* pullAxis1;
            static MotorUnit* pullAxis2;
            static MotorUnit* holdAxis1;
            static MotorUnit* holdAxis2;
            static bool       pull1_tight = false;
            static bool       pull2_tight = false;
            switch (dir) {
                case UP:
                    holdAxis1 = &Maslow.axis[_TL];
                    holdAxis2 = &Maslow.axis[_TR];
                    if (Maslow.x < 0) {
                        pullAxis1 = &Maslow.axis[_BL];
                        pullAxis2 = &Maslow.axis[_BR];
                    } else {
                        pullAxis1 = &Maslow.axis[_BR];
                        pullAxis2 = &Maslow.axis[_BL];
                    }
                    break;
                case DOWN:
                    holdAxis1 = &Maslow.axis[_BL];
                    holdAxis2 = &Maslow.axis[_BR];
                    if (Maslow.x < 0) {
                        pullAxis1 = &Maslow.axis[_TL];
                        pullAxis2 = &Maslow.axis[_TR];
                    } else {
                        pullAxis1 = &Maslow.axis[_TR];
                        pullAxis2 = &Maslow.axis[_TL];
                    }
                    break;
                case LEFT:
                    holdAxis1 = &Maslow.axis[_TL];
                    holdAxis2 = &Maslow.axis[_BL];
                    if (Maslow.y < 0) {
                        pullAxis1 = &Maslow.axis[_BR];
                        pullAxis2 = &Maslow.axis[_TR];
                    } else {
                        pullAxis1 = &Maslow.axis[_TR];
                        pullAxis2 = &Maslow.axis[_BR];
                    }
                    break;
                case RIGHT:
                    holdAxis1 = &Maslow.axis[_TR];
                    holdAxis2 = &Maslow.axis[_BR];
                    if (Maslow.y < 0) {
                        pullAxis1 = &Maslow.axis[_BL];
                        pullAxis2 = &Maslow.axis[_TL];
                    } else {
                        pullAxis1 = &Maslow.axis[_TL];
                        pullAxis2 = &Maslow.axis[_BL];
                    }
                    break;
            }
            holdAxis1->recomputePID();
            holdAxis2->recomputePID();

            if (pullAxis1->pull_tight(current)) {
                pull1_tight = true;
            }
            if (pullAxis2->pull_tight(current)) {
                pull2_tight = true;
            }

            if (pull1_tight && pull2_tight) {
                auto kinematics = getKinematics();
                if (!kinematics)
                    return false;

                // Get current Z position to accurately convert measurements to XY plane
                float* mpos     = get_mpos();
                float  currentZ = mpos[2];

                // Compute total vertical distances from each anchor to router (including current Z position)
                float tlTotalZ = kinematics->armToAnchorHeight(_TL, currentZ);
                float trTotalZ = kinematics->armToAnchorHeight(_TR, currentZ);
                float blTotalZ = kinematics->armToAnchorHeight(_BL, currentZ);
                float brTotalZ = kinematics->armToAnchorHeight(_BR, currentZ);

                //take measurement and record it to the calibration data array.
                result[0]   = measurementToXYPlane(Maslow.axis[_TL].getPosition(), tlTotalZ);
                result[1]   = measurementToXYPlane(Maslow.axis[_TR].getPosition(), trTotalZ);
                result[2]   = measurementToXYPlane(Maslow.axis[_BL].getPosition(), blTotalZ);
                result[3]   = measurementToXYPlane(Maslow.axis[_BR].getPosition(), brTotalZ);
                pull1_tight = false;
                pull2_tight = false;
                return true;
            }
        }
    }

    return false;
}

namespace {
    // Motor current for a belt tension, approached from below: the force-current table in
    // docs/arm-behavior.md (bench, reeling in to a stop against a load), shared with the spiral's current loop
    float adcForTensionKg(float kg) {
        return MovingPull::adcForKg(kg);
    }

    constexpr unsigned long BAL_STALE_MS = 500;  // not called for this long: the measurement was interrupted
    // A move can leave a belt far tighter than the pull (~4000 ADC was seen), and relaxing it to the pull
    // lengthens it by up to ~1.6 mm, so the first run may end this much longer than the waypoint started.
    // After that the reference is the first run's settled length.
    // While some belts are still taking up slack the others can drag the sled a few mm (2026-11-20: ~3 mm),
    // which doesn't matter for the measurement, so the first run is allowed this much more.
    // (True mm: tuned as 3.0 while the Mini's encoder read 22/35 of the true length, see BeltPull.h.)
    constexpr float FIRST_RUN_EXTRA_MM = 4.8f;
}

// The measurement at one waypoint (all its runs). Allocated when it starts and freed with the waypoint's
// measurements, so it costs no memory the rest of the time.
struct BalancedMeasure {
    float         refPos[ARM_COUNT] = {};  // belt lengths when the waypoint's measurement began, then after its first run
    bool          settledOnce       = false;
    unsigned long lastCall          = 0;
    bool          running           = false;  // a run (release, pull, read) is in progress
    unsigned long runStart          = 0;
    bool          pull[ARM_COUNT]   = {};
    float         kg[ARM_COUNT]     = {};
    float         target[ARM_COUNT] = {};  // motor current, ADC
    BeltPullGroup group;                   // take-up, then all belts to their targets together
};
static BalancedMeasure* balanced        = nullptr;
static const char*      balancedFailure = nullptr;  // set when a run fails: the caller stops the measurement

// Reads the four encoders and turns them into XY-plane distances from each anchor to the router centre,
// the form the anchor solver takes
bool Calibration::readBeltDistances(float result[4]) {
    auto kinematics = getKinematics();
    if (!kinematics) {
        return false;
    }
    const float zPos = get_mpos()[2];
    for (int arm = 0; arm < ARM_COUNT; arm++) {
        result[arm] = measurementToXYPlane(Maslow.axis[arm].getPosition(), kinematics->armToAnchorHeight(arm, zPos));
    }
    return true;
}

// Decides which belts are pulled and how hard, so that the pulls cancel out and the sled is not dragged.
// Horizontal: all four belts, tensions as close to measureTensionKg as possible with zero net force.
// Vertical: the top belts hold position (they carry the sled), the bottom two pull with zero net sideways force,
// so neither top belt is unloaded whichever side of the centre line the sled is on.
void Calibration::planBalancedPull(BalancedMeasure& plan) {
    auto kinematics = getKinematics();
    if (!kinematics) {
        return;
    }

    // Anchors in frame coordinates, and the sled position that best fits the current belt lengths
    float ax[ARM_COUNT], ay[ARM_COUNT], d[ARM_COUNT];
    readBeltDistances(d);
    float px = 0, py = 0;
    for (int arm = 0; arm < ARM_COUNT; arm++) {
        ax[arm] = kinematics->getAnchorCoord(arm, Coord_X);
        ay[arm] = kinematics->getAnchorCoord(arm, Coord_Y);
        px += 0.25f * ax[arm];  // start from the middle of the four anchors
        py += 0.25f * ay[arm];
    }
    for (int iter = 0; iter < 10; iter++) {  // Gauss-Newton on the four distances
        float a = 0, b = 0, c = 0, gx = 0, gy = 0;
        for (int arm = 0; arm < ARM_COUNT; arm++) {
            float dx = px - ax[arm], dy = py - ay[arm];
            float r = sqrtf(dx * dx + dy * dy);
            if (r < 1) {
                continue;
            }
            float jx = dx / r, jy = dy / r, e = r - d[arm];
            a += jx * jx;
            b += jx * jy;
            c += jy * jy;
            gx += jx * e;
            gy += jy * e;
        }
        float det = a * c - b * b;
        if (fabsf(det) < 1e-6f) {
            break;
        }
        px -= (c * gx - b * gy) / det;
        py -= (a * gy - b * gx) / det;
    }

    // Unit vectors from the sled toward each anchor: the direction each belt pulls the sled
    float ux[ARM_COUNT], uy[ARM_COUNT];
    for (int arm = 0; arm < ARM_COUNT; arm++) {
        float dx = ax[arm] - px, dy = ay[arm] - py;
        float r = std::max(sqrtf(dx * dx + dy * dy), 1.0f);
        ux[arm] = dx / r;
        uy[arm] = dy / r;
    }

    const float t0 = std::max(measureTensionKg, 3.0f);
    if (orientation == HORIZONTAL) {
        // T = t0 * (1 - u.v) with (sum u u^T) v = sum u gives sum T u = 0 and the T nearest to t0
        float a = 0, b = 0, c = 0, sx = 0, sy = 0;
        for (int arm = 0; arm < ARM_COUNT; arm++) {
            a += ux[arm] * ux[arm];
            b += ux[arm] * uy[arm];
            c += uy[arm] * uy[arm];
            sx += ux[arm];
            sy += uy[arm];
        }
        float det = a * c - b * b;
        float vx = 0, vy = 0;
        if (fabsf(det) > 1e-6f) {
            vx = (c * sx - b * sy) / det;
            vy = (a * sy - b * sx) / det;
        }
        for (int arm = 0; arm < ARM_COUNT; arm++) {
            plan.pull[arm] = true;
            plan.kg[arm]   = std::clamp(t0 * (1 - (ux[arm] * vx + uy[arm] * vy)), 0.5f * t0, 1.6f * t0);
        }
    } else {
        plan.pull[_TL] = plan.pull[_TR] = false;
        plan.pull[_BL] = plan.pull[_BR] = true;
        float l = fabsf(ux[_BL]), r = fabsf(ux[_BR]);
        if (l + r > 0.05f) {
            plan.kg[_BL] = std::clamp(2 * t0 * r / (l + r), 0.4f * t0, 1.6f * t0);
            plan.kg[_BR] = std::clamp(2 * t0 * l / (l + r), 0.4f * t0, 1.6f * t0);
        } else {
            plan.kg[_BL] = plan.kg[_BR] = t0;
        }
        plan.kg[_TL] = plan.kg[_TR] = 0;
        Maslow.axis[_TL].setTarget(Maslow.axis[_TL].getPosition());
        Maslow.axis[_TR].setTarget(Maslow.axis[_TR].getPosition());
    }
    for (int arm = 0; arm < ARM_COUNT; arm++) {
        plan.target[arm] = plan.pull[arm] ? adcForTensionKg(plan.kg[arm]) : 0;
    }
}

/**
 * One run of a balanced measurement (Maslow_Measure_Tension > 0, experimental). Returns true when result
 * holds the four XY-plane distances; false while it is working, or when it failed (balancedFailure is set).
 *
 * Every belt that is pulled (horizontal: all four; vertical: the bottom two, while the top two hold their
 * position) is driven by a BeltPullGroup: each belt is released, reeled in to a low current and stopped,
 * and once all of them are tight they are pulled together to the force-balanced targets from
 * planBalancedPull(). The four encoders are read, while still pulling, once every pulled belt has come in,
 * is on its target current and has stopped moving for BeltPullGroup::STILL_MS.
 * Any belt that pays out more than BeltPull::PAYOUT_LIMIT_MM over the waypoint's starting length, does not
 * come in, has no current reading, or does not settle fails the run, and the measurement stops.
 */
bool Calibration::take_measurement_balanced(float result[4]) {
    unsigned long now = millis();

    // A measurement that stopped being called ($STOP, an error, a restart) is never resumed with its old plan
    if (balanced && now - balanced->lastCall > BAL_STALE_MS) {
        delete balanced;
        balanced = nullptr;
    }
    if (!balanced) {
        balanced = new (std::nothrow) BalancedMeasure();
        if (!balanced) {
            balancedFailure = "out of memory";
            return false;
        }
        for (int arm = 0; arm < ARM_COUNT; arm++) {
            balanced->refPos[arm] = Maslow.axis[arm].getPosition();
        }
    }
    BalancedMeasure& b = *balanced;
    b.lastCall         = now;

    float current[ARM_COUNT], pos[ARM_COUNT];
    for (int arm = 0; arm < ARM_COUNT; arm++) {
        current[arm] = Maslow.axis[arm].getMotorCurrent();
        pos[arm]     = Maslow.axis[arm].getPosition();
    }

    if (!b.running) {
        planBalancedPull(b);
        float target[ARM_COUNT], ref[ARM_COUNT];
        for (int arm = 0; arm < ARM_COUNT; arm++) {
            target[arm] = b.pull[arm] ? b.target[arm] : 0;
            ref[arm]    = b.refPos[arm] + (b.settledOnce ? 0 : FIRST_RUN_EXTRA_MM);
        }
        b.group.start(now, target, pos, ref);
        b.running  = true;
        b.runStart = now;
    }

    int  cmd[ARM_COUNT] = { 0, 0, 0, 0 };
    bool done           = b.group.update(now, current, pos, cmd);
    for (int arm = 0; arm < ARM_COUNT; arm++) {
        if (!b.pull[arm]) {
            Maslow.axis[arm].recomputePID();  // vertical: the top belts hold their position
        }
    }
    if (b.group.failed()) {
        for (int arm = 0; arm < ARM_COUNT; arm++) {
            if (b.pull[arm]) {
                Maslow.axis[arm].stop();
            }
        }
        static const char* const ARM_NAMES[ARM_COUNT] = { "TL", "TR", "BL", "BR" };
        int                      arm                  = b.group.failedBelt();
        log_error("Balanced measure failed on " << ARM_NAMES[arm] << ": " << b.group.failure() << " (stage " << b.group.stage() << ", length "
                                                << pos[arm] << ", started at " << b.refPos[arm] << ", current " << current[arm]
                                                << ", target " << b.group.belt(arm).target() << ", pwm " << b.group.belt(arm).pwm() << ")");
        balancedFailure = b.group.failure();
        b.running       = false;
        return false;
    }
    for (int arm = 0; arm < ARM_COUNT; arm++) {
        if (!b.pull[arm]) {
            continue;
        }
        if (cmd[arm] > 0) {
            Maslow.axis[arm].driveOut(cmd[arm]);
        } else if (cmd[arm] < 0) {
            Maslow.axis[arm].pullIn(-cmd[arm]);
        } else {
            Maslow.axis[arm].stop();
        }
    }
    if (!done) {
        return false;
    }

    // Read while the belts are still pulling, then let go (the next run or the next move takes over)
    if (!readBeltDistances(result)) {
        return false;
    }
    for (int arm = 0; arm < ARM_COUNT; arm++) {
        b.refPos[arm] = pos[arm];  // later runs may not walk the belt out from here
        if (b.pull[arm]) {
            Maslow.axis[arm].stop();
        }
    }
    b.running     = false;
    b.settledOnce = true;

    log_info("Balanced measure: TL " << result[0] << " TR " << result[1] << " BL " << result[2] << " BR " << result[3] << " kg " << b.kg[0]
                                     << "," << b.kg[1] << "," << b.kg[2] << "," << b.kg[3] << " target " << lround(b.target[0]) << ","
                                     << lround(b.target[1]) << "," << lround(b.target[2]) << "," << lround(b.target[3]) << " adc "
                                     << lround(current[0]) << "," << lround(current[1]) << "," << lround(current[2]) << ","
                                     << lround(current[3]) << " pwm " << lround(b.group.belt(0).pwm()) << ","
                                     << lround(b.group.belt(1).pwm()) << "," << lround(b.group.belt(2).pwm()) << ","
                                     << lround(b.group.belt(3).pwm()) << " took " << (now - b.runStart) << "ms");
    return true;
}

static float** measurements = nullptr;

void allocateMeasurements() {
    measurements = new float*[4];
    for (int i = 0; i < 4; ++i) {
        measurements[i] = new float[4];
    }
}

void freeMeasurements() {
    if (measurements) {  // may already be freed: resetCalibrationState() ends a measurement in progress too
        for (int i = 0; i < 4; ++i) {
            delete[] measurements[i];
        }
        delete[] measurements;
        measurements = nullptr;
    }
    delete balanced;  // the waypoint's measurement is over
    balanced = nullptr;
}

static void endMeasurementRuns() {
    measurementRun = 0;
    freeMeasurements();
}

// Takes a series of measurements, calculates average and records calibration data;  Returns true when it's done and the result has been stored
// There is way too much being done in this function. It needs to be split apart and cleaned up
bool Calibration::take_measurement_avg_with_check(int waypoint, int dir) {
    //take 5 measurements in a row, (ignoring the first one), if they are all within 1mm of each other, take the average and record it to the calibration data array
    int&         run         = measurementRun;  // file scope, so a run that ends early can reset it
    static float avg         = 0;
    static float sum         = 0;
    static bool  measureFlex = false;

    if (measurements == nullptr) {
        allocateMeasurements();  //This is structured [[tl],[tr],[bl],[br]],[[tl],[tr],[bl],[br]],[[tl],[tr],[bl],[br]],[[tl],[tr],[bl],[br]]
    }

    int howHardToPull = retractCurrentThreshold;
    if (measureFlex) {
        howHardToPull = retractCurrentThreshold + 500;
    }

    // The classic method throws away two runs and keeps four. With the balanced measurement the run thrown away is a
    // classic one (it pulls hard, taking up slack the move left, wraps on the spools included), and the three kept runs
    // are balanced: each starts from released belts, so they are independent and must agree closely.
    const bool  isBalanced = measureTensionKg > 0;
    const int   discard    = isBalanced ? 1 : 2;
    const int   keep       = isBalanced ? 3 : 4;  // at most 4: the rows of measurements
    const float tolerance  = isBalanced ? 1.0f : 2.5f;

    bool measured = take_measurement(measurements[max(run - discard, 0)], dir, run, howHardToPull, waypoint);
    if (balancedFailure) {  // a balanced run failed: stop rather than try again (a retry pays the belts out again)
        log_error("Belt measurement stopped: " << balancedFailure);
        balancedFailure = nullptr;
        run             = 0;
        Maslow.stopMotors();
        resetCalibrationState();
        freeMeasurements();
        requestStateChange(EXTENDEDOUT);
        return false;
    }
    if (measured) {  //Throw away measurements are stored in [0]
        if (run < discard) {
            run++;
            return false;  //discard the first measurements
        }

        run++;

        static int criticalCounter = 0;
        if (run >= discard + keep) {
            run = 0;

            //check if all measurements are within tolerance of each other
            float maxDeviation[4] = { 0 };
            float maxDeviationAbs = 0;
            for (int i = 0; i < 4; i++) {
                for (int j = 0; j < keep - 1; j++) {
                    //find max deviation between measurements
                    maxDeviation[i] = max(maxDeviation[i], abs(measurements[j][i] - measurements[j + 1][i]));
                }
            }

            for (int i = 0; i < 4; i++) {
                maxDeviationAbs = max(maxDeviationAbs, maxDeviation[i]);
            }
            if (maxDeviationAbs > tolerance) {
                log_error("Measurement error, measurements are not within " << tolerance << " mm of each other, "
                                                                            << (isBalanced ? "stopping" : "trying again"));
                log_info("Max deviation: " << maxDeviationAbs);

                //print all the measurements in readable form:
                for (int i = 0; i < 4; i++) {
                    for (int j = 0; j < keep; j++) {
                        log_info(Maslow.arm_label(i).c_str() << " " << measurements[j][i]);
                    }
                }
                if (isBalanced) {  // balanced runs start from released belts: if they disagree, something is wrong
                    criticalCounter = 0;
                    Maslow.stopMotors();
                    resetCalibrationState();
                    freeMeasurements();
                    requestStateChange(EXTENDEDOUT);
                    return false;
                }
                //reset the run counter to run the measurements again
                if (criticalCounter++ > 8) {  //This updates the counter and checks
                    log_error("Critical error, measurements are not within 1.5mm of each other 8 times in a row, stopping Find Anchors");
                    resetCalibrationState();
                    criticalCounter = 0;
                    freeMeasurements();
                    requestStateChange(EXTENDEDOUT);
                    return false;
                }
                freeMeasurements();
                return false;
            }

            //If we are measurring the flex we don't want to save the result and instead we want to compare it to the last result
            // COMMENTED OUT: Frame flex measurement calculation disabled
            /*
            if (measureFlex) {
                float newLenTLBR = measurements[0][0] + measurements[0][3];
                float newLenTRBL = measurements[0][1] + measurements[0][2];

                float origLenTLBR = calibration_data[0][0] + calibration_data[0][3];
                float origLenTRBL = calibration_data[0][1] + calibration_data[0][2];

                float diffTLBR = abs(newLenTLBR - origLenTLBR);
                float diffTRBL = abs(newLenTRBL - origLenTRBL);

                log_info("Flex measurement: TLBR: " << diffTLBR << " TRBL: " << diffTRBL);

                measureFlex = false;

                freeMeasurements();  //We have completed this measurement, but we don't want to store anything this time
                return true;
            }
            */

            //If the measurements seem valid, take the average and record it to the calibration data array. This is the only place we should be writing to the calibration_data array
            for (int i = 0; i < 4; i++) {  //For each axis
                sum = 0;
                for (int j = 0; j < keep; j++) {
                    sum += measurements[j][i];
                }
                avg                           = sum / keep;
                calibration_data[waypoint][i] = avg;  //This is the only time we should be writing to the calibration data array
                sum                           = 0;
                criticalCounter               = 0;
            }
            log_info("Measured waypoint " << waypoint);
            log_info("Measurement spread at waypoint " << waypoint << ": TL " << maxDeviation[0] << " TR " << maxDeviation[1] << " BL "
                                                       << maxDeviation[2] << " BR " << maxDeviation[3] << " mm");
            log_info("Waypoint " << waypoint << " coordinates: X=" << calibrationGrid[waypoint][0] << " Y=" << calibrationGrid[waypoint][1]);

            //A check to see if the results on the first point are within the expected range
            //This logic should only run during calibration, not during Apply Tension
            if (waypoint == 0 && currentState == CALIBRATION_IN_PROGRESS) {
                //Recompute the machine position with the belt lenths and compare the results to that
                float x = 0;
                float y = 0;
                computeXYfromLengths(measurements[0][0], measurements[0][1], x, y);

                //If the frame size is way off, we will compute a rough (assumed to be a square) frame size from the first measurmeent
                auto kinematics = getKinematics();
                if (!kinematics)
                    return false;

                double      threshold = 100;
                float       diff[ARM_COUNT];
                diff[_TL] = measurements[0][0] - measurementToXYPlane(kinematics->computeTL(x, y, 0), kinematics->armToAnchorHeight(_TL, 0));
                diff[_TR] = measurements[0][1] - measurementToXYPlane(kinematics->computeTR(x, y, 0), kinematics->armToAnchorHeight(_TR, 0));
                diff[_BL] = measurements[0][2] - measurementToXYPlane(kinematics->computeBL(x, y, 0), kinematics->armToAnchorHeight(_BL, 0));
                diff[_BR] = measurements[0][3] - measurementToXYPlane(kinematics->computeBR(x, y, 0), kinematics->armToAnchorHeight(_BR, 0));
                log_info("Center point off by: TL: " << diff[_TL] << " TR: " << diff[_TR] << " BL: " << diff[_BL] << " BR: " << diff[_BR]);

                if (abs(diff[_TL]) > threshold || abs(diff[_TR]) > threshold || abs(diff[_BL]) > threshold || abs(diff[_BR]) > threshold) {
                    log_error("Center point off by over " << threshold << "mm");

                    if (!adjustFrameSizeToMatchFirstMeasurement()) {
                        Maslow.eStop("Unable to find a valid frame size to match the first measurement");
                        resetCalibrationState();
                        criticalCounter = 0;
                        freeMeasurements();
                        requestStateChange(EXTENDEDOUT);
                        return false;
                    }
                }

                //Compute the current XY position from the top two belt measurements...needs to be redone because we've adjusted the frame size by here
                if (!computeXYfromLengths(calibration_data[0][0], calibration_data[0][1], x, y)) {
                    Maslow.eStop("Unable to find machine position from measurements");
                    resetCalibrationState();
                    criticalCounter = 0;
                    freeMeasurements();
                    requestStateChange(EXTENDEDOUT);
                    return false;
                }

                log_info("Machine Position computed as X: " << x << " Y: " << y);

                //Recompute the first four waypoint locations based on the current position.  The
                //Mini's frame (Unified Control Board) is too small for the Maslow 4's 150 mm ring.
                const float ring = BoardId::board() == BoardId::Board::Maslow41 ? 150 : 50;
                calibrationGrid[0][0] =
                    x;  //This first point is never really used because we've already measured here, but it shouldn't be left undefined
                calibrationGrid[0][1] = y;
                calibrationGrid[1][0] = x + ring;
                calibrationGrid[1][1] = y;
                calibrationGrid[2][0] = x + ring;
                calibrationGrid[2][1] = y + ring;
                calibrationGrid[3][0] = x;
                calibrationGrid[3][1] = y + ring;
                calibrationGrid[4][0] = x - ring;
                calibrationGrid[4][1] = y + ring;
                calibrationGrid[5][0] = x - ring;
                calibrationGrid[5][1] = y;
            }

            //This is the exit to indicate that the measurement was successful
            freeMeasurements();

            //Special case where we have a good measurement but we need to take another at this point to measure the flex of the frame
            //Frame flex should only be measured during calibration process, not during "Apply Tension"
            // COMMENTED OUT: Frame flex measurement disabled
            /*
            if (waypoint == 0 && currentState == CALIBRATION_IN_PROGRESS) {
                measureFlex = true;
                log_info("Measuring Frame Flex");
                return false;
            }
            */

            return true;
        }
    }
    //We don't free memory alocated here because we will cycle through again and need it
    return false;
}

// Move pulling just two belts depending in the direction of the movement
bool Calibration::move_with_slack(double fromX, double fromY, double toX, double toY) {
    serviceCalibrationWatchdogs(false);

    //This is where we want to introduce some slack so the system
    static unsigned long moveBeginTimer = millis();
    bool&                decompress     = moveStarting;  // file scope, so a run that ends early can reset it
    float                stepSize       = 0.09;  // Increased by 50% from 0.06 for faster calibration movement

    static int direction = UP;

    static float xStepSize = 1;
    static float yStepSize = 1;

    static bool tlExtending = false;
    static bool trExtending = false;
    static bool blExtending = false;
    static bool brExtending = false;

    bool withSlack = true;
    if (waypoint > recomputePoints[0]) {  //If we have completed the first round of calibraiton
        withSlack = false;
    }

    //This runs once at the beginning of the move
    if (decompress) {
        moveBeginTimer = millis();
        decompress     = false;
        direction      = get_direction(fromX, fromY, toX, toY);

        //Compute the X and Y step Size
        if (abs(toX - fromX) > abs(toY - fromY)) {
            xStepSize = (toX - fromX) > 0 ? stepSize : -stepSize;
            yStepSize = ((toY - fromY) > 0 ? stepSize : -stepSize) * abs(toY - fromY) / abs(toX - fromX);
        } else {
            yStepSize = (toY - fromY) > 0 ? stepSize : -stepSize;
            xStepSize = ((toX - fromX) > 0 ? stepSize : -stepSize) * abs(toX - fromX) / abs(toY - fromY);
        }

        //Compute which belts will be getting longer. If the current length is less than the final length the belt needs to get longer
        auto kinematics = getKinematics();
        if (!kinematics)
            return false;

        if (kinematics->computeTL(fromX, fromY, 0) < kinematics->computeTL(toX, toY, 0)) {
            tlExtending = true;
        } else {
            tlExtending = false;
        }
        if (kinematics->computeTR(fromX, fromY, 0) < kinematics->computeTR(toX, toY, 0)) {
            trExtending = true;
        } else {
            trExtending = false;
        }
        if (kinematics->computeBL(fromX, fromY, 0) < kinematics->computeBL(toX, toY, 0)) {
            blExtending = true;
        } else {
            blExtending = false;
        }
        if (kinematics->computeBR(fromX, fromY, 0) < kinematics->computeBR(toX, toY, 0)) {
            brExtending = true;
        } else {
            brExtending = false;
        }

        //Set the target to the starting position
        Maslow.setTargets(fromX, fromY, 0);
    }

    // Decompressing drives the trailing belts out at 800 PWM for 750 ms. A belt that goes slack meanwhile
    // keeps unwinding off its spool inside the arm, where the encoder can't see it (2026-11-20: ~54 mm on BR
    // after three such moves). The balanced measurement winds that back at low tension, leaving loose wraps
    // that let the belt pay out under load, so with it the decompress is short and gentle: 300 PWM for
    // 150 ms relaxes a belt at measuring tension (~0.3 mm) but can unwind at most ~1.6 mm of a slack one.
    const bool          gentle         = measureTensionKg > 0;
    const unsigned long decompressMs   = gentle ? 150 : 750;
    auto                decompressBelt = [gentle](MotorUnit& axis) {
        if (gentle) {
            axis.driveOut(300);
        } else {
            axis.decompressBelt();
        }
    };

    //Decompress belts...this happens by returning right away before running any of the rest of the code
    if (millis() - moveBeginTimer < decompressMs && withSlack) {
        if (orientation == VERTICAL) {
            Maslow.axis[_TL].recomputePID();
            Maslow.axis[_TR].recomputePID();
            decompressBelt(Maslow.axis[_BL]);
            decompressBelt(Maslow.axis[_BR]);
        } else {
            switch (direction) {
                case UP:
                    decompressBelt(Maslow.axis[_BL]);
                    decompressBelt(Maslow.axis[_BR]);
                    break;
                case DOWN:
                    decompressBelt(Maslow.axis[_TL]);
                    decompressBelt(Maslow.axis[_TR]);
                    break;
                case LEFT:
                    decompressBelt(Maslow.axis[_TR]);
                    decompressBelt(Maslow.axis[_BR]);
                    break;
                case RIGHT:
                    decompressBelt(Maslow.axis[_TL]);
                    decompressBelt(Maslow.axis[_BL]);
                    break;
            }
        }

        return false;
    }

    //Stop for 50ms
    //we need to stop motors after decompression was finished once
    else if (millis() - moveBeginTimer < decompressMs + 50) {
        Maslow.stopMotors();
        return false;
    }

    //Set the targets
    Maslow.setTargets(Maslow.getTargetX() + xStepSize, Maslow.getTargetY() + yStepSize, 0);

    //Check to see if we have reached our target position
    if (abs(Maslow.getTargetX() - toX) < 5 && abs(Maslow.getTargetY() - toY) < 5) {
        // First, set ALL belt targets to their current position to prevent unwinding
        for (int arm = _TL; arm < ARM_COUNT; arm++) {
            Maslow.axis[arm].setTarget(Maslow.axis[arm].getPosition());
        }

        // Stabilize all belts at their new target positions to prevent unwinding
        for (int arm = _TL; arm < ARM_COUNT; arm++) {
            Maslow.axis[arm].recomputePID();
        }

        // Small delay to allow stabilization
        static unsigned long stabilizeTimer = 0;
        if (stabilizeTimer == 0) {
            stabilizeTimer = millis();
            return false;  // Continue stabilizing
        }
        if (millis() - stabilizeTimer < 30) {  // 30ms stabilization period (reduced from 50ms)
            return false;                      // Continue stabilizing
        }
        stabilizeTimer = 0;  // Reset for next waypoint

        // Now stop and reset only the belts that should be slack for the upcoming measurement
        if (orientation == VERTICAL) {
            // In vertical mode, maintain top belt tension, allow bottom belts to slack
            Maslow.axis[_BL].stop();
            Maslow.axis[_BR].stop();
            // Reset only the stopped axes
            Maslow.axis[_BL].reset();
            Maslow.axis[_BR].reset();
        } else {
            // In horizontal mode, stop belts based on measurement direction
            int measurementDirection = get_direction(fromX, fromY, toX, toY);
            switch (measurementDirection) {
                case UP:
                    // TL and TR will be hold belts, stop BL and BR
                    Maslow.axis[_BL].stop();
                    Maslow.axis[_BR].stop();
                    // Reset only the stopped axes
                    Maslow.axis[_BL].reset();
                    Maslow.axis[_BR].reset();
                    break;
                case DOWN:
                    // BL and BR will be hold belts, stop TL and TR
                    Maslow.axis[_TL].stop();
                    Maslow.axis[_TR].stop();
                    // Reset only the stopped axes
                    Maslow.axis[_TL].reset();
                    Maslow.axis[_TR].reset();
                    break;
                case LEFT:
                    // TL and BL will be hold belts, stop TR and BR
                    Maslow.axis[_TR].stop();
                    Maslow.axis[_BR].stop();
                    // Reset only the stopped axes
                    Maslow.axis[_TR].reset();
                    Maslow.axis[_BR].reset();
                    break;
                case RIGHT:
                    // TR and BR will be hold belts, stop TL and BL
                    Maslow.axis[_TL].stop();
                    Maslow.axis[_BL].stop();
                    // Reset only the stopped axes
                    Maslow.axis[_TL].reset();
                    Maslow.axis[_BL].reset();
                    break;
            }
        }

        decompress = true;  //Reset for the next pass
        return true;
    }

    //In vertical orientation we want to move with the top two belts and always have the lower ones be slack
    if (orientation == VERTICAL) {
        Maslow.axis[_TL].recomputePID();
        Maslow.axis[_TR].recomputePID();
        if (withSlack) {
            Maslow.axis[_BL].comply();
            Maslow.axis[_BR].comply();
        } else {
            Maslow.axis[_BL].recomputePID();
            Maslow.axis[_BR].recomputePID();
        }
    } else {
        //For each belt we check to see if it should be slack
        if (withSlack && tlExtending) {
            Maslow.axis[_TL].comply();
        } else {
            Maslow.axis[_TL].recomputePID();
        }

        if (withSlack && trExtending) {
            Maslow.axis[_TR].comply();
        } else {
            Maslow.axis[_TR].recomputePID();
        }

        if (withSlack && blExtending) {
            Maslow.axis[_BL].comply();
        } else {
            Maslow.axis[_BL].recomputePID();
        }

        if (withSlack && brExtending) {
            Maslow.axis[_BR].comply();
        } else {
            Maslow.axis[_BR].recomputePID();
        }
    }

    return false;  //We have not yet reached our target position
}

//The number of points high and wide  must be an odd number
bool Calibration::generate_calibration_grid() {
    //Allocate memory for the calibration grid
    allocateCalibrationMemory();

    float xSpacing = calibration_grid_width_mm_X / (calibrationGridSize - 1);
    float ySpacing = calibration_grid_height_mm_Y / (calibrationGridSize - 1);

    //If either dimension is set to zero we automatically size the grid from the current anchor locations. This runs once at the
    //start with the configured anchors (only points 0-6 of that grid are used) and again once the first six points have been
    //fitted. The grid is centered on (0,0), the center of the anchors. A work area the user has set (non-zero) is respected so
    //the sled stays on the workpiece; one left at 0 (auto) plays no part in calibration.
    if (calibration_grid_height_mm_Y == 0 || calibration_grid_width_mm_X == 0) {
        auto kinematics = getKinematics();
        if (!kinematics) {
            log_error("generate_calibration_grid: MaslowKinematics not available");
            return false;
        }

        float frameWidth, frameHeight;
        kinematics->getFrameSize(frameWidth, frameHeight);

        if (frameWidth <= 0 || frameHeight <= 0) {
            log_error("Cannot size the calibration grid: anchors give a " << frameWidth << " x " << frameHeight << " mm frame");
            return false;
        }

        // Calculate grid size based on frame dimensions
        float gridWidth  = frameWidth * 0.4;
        float gridHeight = frameHeight * 0.4;

        // Keep every point at least 100mm inside a work area the user has set. The grid is centered on (0,0), so the
        // work area's center offset eats into the room on one side.
        const float workAreaMarginMm = 100.0;
        if (Maslow.workAreaX > 0) {
            float maxGridWidth = Maslow.workAreaX - 2 * (fabsf(Maslow.workAreaCenterOffsetX) + workAreaMarginMm);
            if (gridWidth > maxGridWidth) {
                gridWidth = maxGridWidth;
                log_info("Grid width constrained to work area: " << gridWidth << " mm (work area X: " << Maslow.workAreaX << " mm)");
            }
        }
        if (Maslow.workAreaY > 0) {
            float maxGridHeight = Maslow.workAreaY - 2 * (fabsf(Maslow.workAreaCenterOffsetY) + workAreaMarginMm);
            if (gridHeight > maxGridHeight) {
                gridHeight = maxGridHeight;
                log_info("Grid height constrained to work area: " << gridHeight << " mm (work area Y: " << Maslow.workAreaY << " mm)");
            }
        }
        if (gridWidth <= 0 || gridHeight <= 0) {
            log_error("Cannot fit a calibration grid inside the " << Maslow.workAreaX << " x " << Maslow.workAreaY
                                                               << " mm work area. Check the work area, or set it to 0 for automatic");
            return false;
        }

        // Automatically select the grid spacing (3x3, 5x5, 7x7, or 9x9) such that
        // the smallest grid is used which will not leave more than 260mm between each point
        const int availableGridSizes[] = { 3, 5, 7, 9 };
        const int numGridSizes         = sizeof(availableGridSizes) / sizeof(availableGridSizes[0]);
        int       selectedGridSize     = availableGridSizes[numGridSizes - 1];  // Default to largest grid size

        // Try each grid size from smallest to largest
        for (int i = 0; i < numGridSizes; i++) {
            int   trySize       = availableGridSizes[i];
            float tryXSpacing   = gridWidth / (trySize - 1);
            float tryYSpacing   = gridHeight / (trySize - 1);
            float maxTrySpacing = max(tryXSpacing, tryYSpacing);

            if (maxTrySpacing <= calibrationMaxSpacingMm) {
                selectedGridSize = trySize;
                break;  // Found the smallest grid that satisfies the constraint
            }
        }

        calibrationGridSize = selectedGridSize;

        xSpacing = gridWidth / (calibrationGridSize - 1);
        ySpacing = gridHeight / (calibrationGridSize - 1);

        log_info("Calibration grid: " << calibrationGridSize << "x" << calibrationGridSize << ", " << gridWidth << " x " << gridHeight
                                      << " mm from a " << frameWidth << " x " << frameHeight << " mm frame");
    }

    int numberOfCycles = 0;

    switch (calibrationGridSize) {
        case 3:
            numberOfCycles = 1;  // 3x3 grid
            break;
        case 5:
            numberOfCycles = 2;  // 5x5 grid
            break;
        case 7:
            numberOfCycles = 3;  // 7x7 grid
            break;
        case 9:
            numberOfCycles = 4;  // 9x9 grid
            break;
        default:
            log_error("Invalid " + M + "_calibration_grid_size: " << calibrationGridSize);
            return false;  // return false or handle error appropriately
    }

    pointCount         = 6;  //The first four points are computed dynamically
    recomputePoints[0] = 5;

    //The point in the center
    calibrationGrid[pointCount][0] = 0;
    calibrationGrid[pointCount][1] = 0;

    pointCount++;

    int maxX = 1;
    int maxY = 1;

    int currentX = 0;
    int currentY = -1;

    recomputeCount = 1;

    while (maxX <= numberOfCycles) {  //4 produces a 9x9 grid
        while (currentX > -1 * maxX) {
            calibrationGrid[pointCount][0] = currentX * xSpacing;
            calibrationGrid[pointCount][1] = currentY * ySpacing;
            pointCount++;
            currentX--;
        }
        while (currentY < maxY) {
            calibrationGrid[pointCount][0] = currentX * xSpacing;
            calibrationGrid[pointCount][1] = currentY * ySpacing;
            pointCount++;
            currentY++;
        }
        while (currentX < maxX) {
            calibrationGrid[pointCount][0] = currentX * xSpacing;
            calibrationGrid[pointCount][1] = currentY * ySpacing;
            pointCount++;
            currentX++;
        }
        while (currentY > -1 * maxY) {
            calibrationGrid[pointCount][0] = currentX * xSpacing;
            calibrationGrid[pointCount][1] = currentY * ySpacing;
            pointCount++;
            currentY--;
        }

        //Add the last point to the recompute list
        calibrationGrid[pointCount][0] = currentX * xSpacing;
        calibrationGrid[pointCount][1] = currentY * ySpacing;
        pointCount++;

        recomputePoints[recomputeCount] = pointCount - 1;  //Minus one because we increment after each point is generated
        recomputeCount++;

        maxX = maxX + 1;
        maxY = maxY + 1;

        currentY = currentY + -1;
    }

    //Move back to the center
    calibrationGrid[pointCount][0] = 0;
    calibrationGrid[pointCount][1] = (currentY + 1) * ySpacing;  //The last loop added an nunecessary -1 to the y position
    pointCount++;

    calibrationGrid[pointCount][0] = 0;
    calibrationGrid[pointCount][1] = 0;

    recomputePoints[recomputeCount] = pointCount;

    return true;
}

/*
* This function takes a single measurement and adjusts the frame dimensions to find a valid frame size that matches the measurement
* Uses the algorithm described in https://math.stackexchange.com/questions/5013127/find-square-size-from-inscribed-triangles?noredirect=1#comment10752043_5013127 for calculating square size from distances to vertices
*/
bool Calibration::adjustFrameSizeToMatchFirstMeasurement() {
    //Get the last measurements
    double tlLen = measurements[0][0];  // distance to A (top-left)
    double trLen = measurements[0][1];  // distance to B (top-right)
    double blLen = measurements[0][2];  // distance to C (bottom-left)
    double brLen = measurements[0][3];  // distance to D (bottom-right)

    // Use the Stack Exchange algorithm to compute the square side length
    // The algorithm works for any interior point E inside the square
    double L = SquareCalculation::calculateSquareSideLength(tlLen, trLen, blLen, brLen);

    if (L < 400.0 || L > 5500.0) {  // Sanity check on square size
        log_error("Unable to adjust frame size. Calculated size " << L << "mm is outside reasonable range");
        return false;
    }

    //Adjust the frame size to match the computed size
    auto kinematics = getKinematics();
    if (!kinematics) {
        log_error("adjustFrameSizeToMatchFirstMeasurement: MaslowKinematics not available");
        return false;
    }

    // Update the frame size in the MaslowKinematics system
    kinematics->setFrameSize(L);

    log_info("Frame size successfully adjusted to: " << L << " x " << L);
    return true;
}

//non-blocking delay, just pauses everything for specified time
void Calibration::hold(unsigned long time) {
    holdTime  = time;
    holding   = true;
    holdTimer = millis();
}

//Print calibration grid
// void Calibration::printCalibrationGrid() {
//     for (int i = 0; i <= pointCount; i++) {
//         log_info("Point " << i << ": " << calibrationGrid[i][0] << ", " << calibrationGrid[i][1]);
//     }
//     log_info("Max value for pointCount: " << pointCount);

//     for(int i = 0; i < recomputeCount; i++){
//         log_info("Recompute point: " << recomputePoints[i]);
//     }

//     log_info("Times to recompute: " << recomputeCount);

// }

//------------------------------------------------------
//------------------------------------------------------ Utility Functions
//------------------------------------------------------

//This function is used for release tension...is this function still needed?
void Calibration::comply() {
    complyCallTimer = millis();
    retracting[_TL] = false;
    retracting[_TR] = false;
    retracting[_BL] = false;
    retracting[_BR] = false;
    for (int arm = _TL; arm < ARM_COUNT; arm++) {
        Maslow.axis[arm].reset();  //This just resets the thresholds for pull tight
    }
}

// Direction from maslow current coordinates to the target coordinates
int Calibration::get_direction(double x, double y, double targetX, double targetY) {
    int direction = UP;

    if (targetX - x > 1) {
        direction = RIGHT;
    } else if (targetX - x < -1) {
        direction = LEFT;
    } else if (targetY - y > 1) {
        direction = UP;
    } else if (targetY - y < -1) {
        direction = DOWN;
    }

    return direction;
}

// Function to allocate memory for calibration arrays
void Calibration::allocateCalibrationMemory() {
    if (calibrationGrid == nullptr) {  //Check to prevent realocating
        calibrationGrid = new float[CALIBRATION_GRID_SIZE_MAX][2];
    }
    if (calibration_data == nullptr) {
        calibration_data = new float*[CALIBRATION_GRID_SIZE_MAX];
        for (int i = 0; i < CALIBRATION_GRID_SIZE_MAX; ++i) {
            calibration_data[i] = new float[4];
        }
    }
}

// Function to deallocate memory for calibration arrays
void Calibration::deallocateCalibrationMemory() {
    delete[] calibrationGrid;
    calibrationGrid = nullptr;
    if (calibration_data) {  // resetCalibrationState() can run when nothing was allocated
        for (int i = 0; i < CALIBRATION_GRID_SIZE_MAX; ++i) {
            delete[] calibration_data[i];
        }
        delete[] calibration_data;
        calibration_data = nullptr;
    }
}

// Function to reset all calibration state variables to initial values
void Calibration::resetCalibrationState() {
    // Reset calibration progress variables
    waypoint               = 0;
    pointCount             = 0;
    recomputeCountIndex    = 0;
    calibrationInProgress  = false;

    // Reset calibration loop state variables
    calibrationDirection  = UP;    // Default direction
    measurementInProgress = true;  // Start by taking a measurement
    delete balanced;               // A balanced measurement starts over with a fresh plan
    balanced        = nullptr;
    balancedFailure = nullptr;

    // Reset orientation detection variables so it runs on next calibration
    orientationDetectionDone = false;
    orientationDetectTimer   = 0;

    // Reset fitness tracking so a fresh calibration run starts clean
    previousFitnessRms  = -1.0;
    lastRecomputePassed = false;

    // Deallocate memory if allocated
    deallocateCalibrationMemory();
    releaseSpiral();
    spiralThisRun = true;
    endMeasurementRuns();
    moveStarting = true;

    log_info("Find Anchors state reset");
}

//Takes a raw measurement, projects it into the XY plane, then adds the belt end extension and arm length to get the actual distance.
float Calibration::measurementToXYPlane(float measurement, float zHeight) {
    auto kinematics = getKinematics();
    if (!kinematics)
        return 0.0f;

    // zHeight is the whole vertical offset between the arm and the anchor: anchor Z + spoilboard + work
    // thickness (+ router Z), exactly as MaslowKinematics::compute() uses it. Callers include the
    // spoilboard and work thickness, so they must not be added again here: counting them twice made
    // Find Anchors fit the anchors with a different belt angle than the one used for cutting.
    float totalZHeight = zHeight;

    // Validate that measurement is sufficient to reach the XY plane at this Z height
    // If totalZHeight >= measurement, the belt would be too short to reach the anchor point
    if (totalZHeight * totalZHeight >= measurement * measurement) {
        log_error("Invalid geometry: belt length " << measurement << " too short for Z height " << totalZHeight);
        return 0.0f;
    }

    float lengthInXY = sqrt(measurement * measurement - totalZHeight * totalZHeight);
    return lengthInXY + kinematics->getBeltEndExtension() +
           kinematics->getArmLength();  //Add the belt end extension and arm length to get the actual distance
}

//Takes an XY plane distance, subtracts the belt end extension and arm length, then calculates the angled belt measurement.
float Calibration::measurementFromXYPlane(float xyPlaneDistance, float zHeight) {
    auto kinematics = getKinematics();
    if (!kinematics)
        return 0.0f;

    // zHeight already includes the spoilboard and work thickness (see measurementToXYPlane)
    float totalZHeight = zHeight;
    float lengthInXY =
        xyPlaneDistance - kinematics->getBeltEndExtension() - kinematics->getArmLength();  //Subtract the belt end extension and arm length

    // Validate that the XY plane distance is sufficient after subtracting mechanical offsets
    // Negative lengthInXY indicates an invalid configuration (router position too close to anchor)
    if (lengthInXY < 0.0f) {
        log_error("Invalid geometry: XY distance " << xyPlaneDistance << " too short for belt end extension + arm length");
        return 0.0f;
    }

    return sqrt(lengthInXY * lengthInXY + totalZHeight * totalZHeight);  //Calculate the angled belt length
}

/* Calculates and updates the center (X, Y) position based on the coordinates of the four corners
* (top-left, top-right, bottom-left, bottom-right) of a rectangular area. The center is determined
* by finding the intersection of the diagonals of the rectangle.
*/
void Calibration::updateCenterXY() {
    // The MaslowKinematics system handles center calculation automatically
    // We no longer maintain separate center coordinates in the Maslow class
    auto kinematics = getKinematics();
    if (kinematics) {
        // The center is already calculated in MaslowKinematics and accessible via getters
    }
}

// True if all axis were zeroed
bool Calibration::all_axis_homed() {
    return axis_homed[0] && axis_homed[1] && axis_homed[2] && axis_homed[3];
}

// True if all axis were extended
bool Calibration::allAxisExtended() {
    return extended[_TL] && extended[_TR] && extended[_BL] && extended[_BR];
}

bool Calibration::checkOverides() {
    if (TLIOveride || TRIOveride || BLIOveride || BRIOveride || TLOOveride || TROOveride || BLOOveride || BROOveride) {
        return true;
    }
    return false;
}

void Calibration::clearMotorOverrides() {
    TLIOveride = false;
    TRIOveride = false;
    BLIOveride = false;
    BRIOveride = false;
    TLOOveride = false;
    TROOveride = false;
    BLOOveride = false;
    BROOveride = false;
}

void Calibration::setSafety(bool state) {
    safetyOn = state;
}

//------------------------------------------------------
//------------------------------------------------------ Motor Overides
//------------------------------------------------------

//These are used to force one motor to rotate
void Calibration::TLI() {
    TLIOveride   = true;
    overideTimer = millis();
}
void Calibration::TRI() {
    TRIOveride   = true;
    overideTimer = millis();
}
void Calibration::BLI() {
    BLIOveride   = true;
    overideTimer = millis();
}
void Calibration::BRI() {
    BRIOveride   = true;
    overideTimer = millis();
}
void Calibration::TLO() {
    TLOOveride   = true;
    overideTimer = millis();
}
void Calibration::TRO() {
    TROOveride   = true;
    overideTimer = millis();
}
void Calibration::BLO() {
    BLOOveride   = true;
    overideTimer = millis();
}
void Calibration::BRO() {
    BROOveride   = true;
    overideTimer = millis();
}

/*
* This function is used to manuall force the motors to move for a fraction of a second to clear jams
*/
void Calibration::handleMotorOverides() {
    if (TLIOveride) {
        log_info(int(millis() - overideTimer));
        if (millis() - overideTimer < 200) {
            Maslow.axis[_TL].fullIn();
        } else {
            TLIOveride = false;
            Maslow.axis[_TL].stop();
        }
    }
    if (BRIOveride) {
        log_info(int(millis() - overideTimer));
        if (millis() - overideTimer < 200) {
            Maslow.axis[_BR].fullIn();
        } else {
            BRIOveride = false;
            Maslow.axis[_BR].stop();
        }
    }
    if (TRIOveride) {
        log_info(int(millis() - overideTimer));
        if (millis() - overideTimer < 200) {
            Maslow.axis[_TR].fullIn();
        } else {
            TRIOveride = false;
            Maslow.axis[_TR].stop();
        }
    }
    if (BLIOveride) {
        log_info(int(millis() - overideTimer));
        if (millis() - overideTimer < 200) {
            Maslow.axis[_BL].fullIn();
        } else {
            BLIOveride = false;
            Maslow.axis[_BL].stop();
        }
    }
    if (TLOOveride) {
        log_info(int(millis() - overideTimer));
        if (millis() - overideTimer < 200) {
            Maslow.axis[_TL].fullOut();
        } else {
            TLOOveride = false;
            Maslow.axis[_TL].stop();
        }
    }
    if (BROOveride) {
        log_info(int(millis() - overideTimer));
        if (millis() - overideTimer < 200) {
            Maslow.axis[_BR].fullOut();
        } else {
            BROOveride = false;
            Maslow.axis[_BR].stop();
        }
    }
    if (TROOveride) {
        log_info(int(millis() - overideTimer));
        if (millis() - overideTimer < 200) {
            Maslow.axis[_TR].fullOut();
        } else {
            TROOveride = false;
            Maslow.axis[_TR].stop();
        }
    }
    if (BLOOveride) {
        log_info(int(millis() - overideTimer));
        if (millis() - overideTimer < 200) {
            Maslow.axis[_BL].fullOut();
        } else {
            BLOOveride = false;
            Maslow.axis[_BL].stop();
        }
    }
}

/*
 * Detects the orientation (horizontal vs vertical) of the machine
 * by measuring TL and TR belt extension under gravity.
 * Returns true when detection is complete.
 */
bool Calibration::detectOrientation() {
    const unsigned long STARTUP_DELAY_MS                = 50;    // Delay before starting test to ensure stable starting position
    const unsigned long ORIENTATION_DETECT_DURATION_MS  = 1500;  // Duration in ms to run orientation detection test (1.5 seconds)
    const float         ORIENTATION_DETECT_THRESHOLD_MM = 35.0;  // Minimum extension in mm to detect vertical orientation
    const int           ORIENTATION_DETECT_SPEED        = 716;   // PWM speed for motors (70% of max 1023)
    const unsigned long MOTOR_SETTLING_PAUSE_MS         = 500;   // Pause duration after retraction to allow motors to settle

    // Track whether the settling pause has completed
    static bool settlingCompleted = false;

    // If settling has already completed, return true immediately on subsequent calls
    // This prevents re-running detection on subsequent calibration_loop iterations
    if (settlingCompleted) {
        return true;
    }

    // Initialize timer on first call
    if (orientationDetectTimer == 0) {
        orientationDetectTimer = millis();
        settlingCompleted      = false;  // Reset the flag when starting new detection
    }

    unsigned long elapsedTime = millis() - orientationDetectTimer;

    // Phase 1: Record starting positions (once at beginning)
    if (!orientationDetectionDone && elapsedTime < STARTUP_DELAY_MS) {
        // Only record and log on first cycle (elapsedTime will be very small)
        if (elapsedTime < 10) {  // First few milliseconds only
            tlStartPosition = Maslow.axis[_TL].getPosition();
            trStartPosition = Maslow.axis[_TR].getPosition();
        }
        return false;
    }

    // Phase 2: Actively drive TL and TR motors outward at 70% speed for 1.5 seconds
    // BL and BR motors are kept stopped (not powered)
    // In vertical orientation, gravity assists and belts extend significantly
    // In horizontal orientation, belts extend minimally despite motor drive
    if (!orientationDetectionDone && elapsedTime >= STARTUP_DELAY_MS && elapsedTime < (STARTUP_DELAY_MS + ORIENTATION_DETECT_DURATION_MS)) {
        // Drive TL and TR motors at 70% speed in extend direction
        Maslow.axis[_TL].driveOut(ORIENTATION_DETECT_SPEED);
        Maslow.axis[_TR].driveOut(ORIENTATION_DETECT_SPEED);
        // Ensure BL and BR are stopped
        Maslow.axis[_BL].stop();
        Maslow.axis[_BR].stop();
        return false;
    }

    // Phase 3: Measure extension and return to starting positions
    if (!orientationDetectionDone && elapsedTime >= (STARTUP_DELAY_MS + ORIENTATION_DETECT_DURATION_MS)) {
        double tlCurrentPosition = Maslow.axis[_TL].getPosition();
        double trCurrentPosition = Maslow.axis[_TR].getPosition();

        double tlExtension  = tlCurrentPosition - tlStartPosition;
        double trExtension  = trCurrentPosition - trStartPosition;
        double avgExtension = (tlExtension + trExtension) / 2.0;

        // Determine orientation based on extension amount
        bool detectedOrientation = HORIZONTAL;
        if (avgExtension > ORIENTATION_DETECT_THRESHOLD_MM) {
            detectedOrientation = VERTICAL;
            log_info("Detected VERTICAL orientation (extension > " << ORIENTATION_DETECT_THRESHOLD_MM << " mm)");
        } else {
            detectedOrientation = HORIZONTAL;
            log_info("Detected HORIZONTAL orientation (extension <= " << ORIENTATION_DETECT_THRESHOLD_MM << " mm)");
        }

        // Update the calibration object's orientation
        // This will be reflected in the Maslow_vertical configuration parameter
        orientation = detectedOrientation;
        log_info("Orientation set to: " << (orientation == VERTICAL ? "VERTICAL" : "HORIZONTAL")
                                        << " (Maslow_vertical=" << (orientation ? "true" : "false") << ")");

        // Set targets to return to starting positions
        Maslow.axis[_TL].setTarget(tlStartPosition);
        Maslow.axis[_TR].setTarget(trStartPosition);

        orientationDetectionDone = true;
        return false;
    }

    // Phase 4: Return to starting positions
    if (orientationDetectionDone) {
        // Use PID to return to starting positions
        Maslow.axis[_TL].recomputePID();
        Maslow.axis[_TR].recomputePID();

        double tlCurrentPosition = Maslow.axis[_TL].getPosition();
        double trCurrentPosition = Maslow.axis[_TR].getPosition();

        // Check if we've returned to starting positions (within 5mm tolerance)
        if (fabs(tlCurrentPosition - tlStartPosition) < 5.0 && fabs(trCurrentPosition - trStartPosition) < 5.0) {
            // Phase 5: Power down all motors and pause to allow settling
            // This prevents current spikes when immediately trying to pull belts tight in horizontal orientation
            static unsigned long settlingStartTime = 0;

            // Initialize settling timer on first entry to this phase
            if (settlingStartTime == 0) {
                settlingStartTime = millis();
            }

            // Power down all four motors during the settling pause
            for (int arm = _TL; arm < ARM_COUNT; arm++) {
                Maslow.axis[arm].stop();
            }

            // Check if settling pause is complete
            if (millis() - settlingStartTime >= MOTOR_SETTLING_PAUSE_MS) {
                settlingStartTime = 0;     // Reset for next calibration run
                settlingCompleted = true;  // Mark settling as complete to prevent re-running detection
                return true;
            }

            return false;  // Continue settling pause
        }
    }

    return false;
}
