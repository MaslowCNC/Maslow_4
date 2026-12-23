#pragma once
#include <Arduino.h>
#include "MaslowEnums.h"

struct BalancedMeasure;  // Calibration.cpp: state of a balanced belt measurement
struct SpiralRun;        // Calibration.cpp: the spiral Find Anchors, one PSRAM block while it runs

class Calibration {
public:
    // Constructor
    Calibration();

    // Public method
    void home();
    void updateCenterXY();

    bool all_axis_homed();
    bool allAxisExtended();
    void safety_control();
    void update_frame_xyz();

    //Used to override and drive the motors directly
    void TLI();
    void TRI();
    void BLI();
    void BRI();
    void TLO();
    void TRO();
    void BLO();
    void BRO();
    void handleMotorOverides();
    bool checkOverides();
    void clearMotorOverrides();

    bool generate_calibration_grid();
    //void   printCalibrationGrid();
    bool  move_with_slack(double fromX, double fromY, double toX, double toY);
    int   get_direction(double x, double y, double targetX, double targetY);
    bool  take_measurement_avg_with_check(int waypoint, int dir);
    bool  take_measurement(float result[4], int dir, int run, int current, int waypoint);
    float measurementToXYPlane(float measurement, float zHeight);
    float measurementFromXYPlane(float xyPlaneDistance, float zHeight);
    bool  takeSlackFunc();
    bool  recoverBeltsFunc();
    bool  adjustFrameSizeToMatchFirstMeasurement();
    bool  computeXYfromLengths(double TL, double TR, float& x, float& y);
    void  calibration_loop();
    void allocateCalibrationMemory();
    void deallocateCalibrationMemory();
    void resetCalibrationState();

    void comply();
    bool detectOrientation();

    void hold(unsigned long time);

    void setSafety(bool state);

    //State machine functions
    int  getCurrentState();
    bool isRecoveringBelts() const { return recoveringBelts; }  // Apply Tension recovering belts from UNKNOWN
    void printCurrentState();
    void requireApplyTension();  // READY_TO_CUT -> EXTENDEDOUT at an e-stop (and again when one is cleared)
    bool requestStateChange(int newState);
    void stopFindingAnchors();    // $STOP during Find Anchors
    void stopReleasingTension();  // $STOP during Release Tension
    void stopTakingSlack();  // $STOP during Apply Tension
    void stopRetracting();   // $STOP during Retract
    void stopExtending();    // $STOP during Extend
    bool finishExtending();  // $EXTDONE: the belts are attached, end Extend where they are
    bool stopOnEncoderFailure();  // ends a belt operation whose belt length can't be trusted

    // Set extended state variables (used when restoring from NVS)
    void setExtendedState(bool tl, bool tr, bool bl, bool br);

    //Public Variables
    //hold
    unsigned long holdTimer = millis();
    bool          holding   = false;
    unsigned long holdTime  = 0;

    //Public calibration state variables. These need to be public since they are accessed externally.
    //They probably shouldn't be.

    //Variables used by retraction
    int32_t retractCurrentThreshold = 1300;

    //How Find Anchors and Apply Tension measure the belts (Maslow_Measure_Tension, experimental). 0 pulls the belts
    //tight one or two at a time and stops each when its current spikes. A tension in kg pulls every free belt at once
    //with a force-balanced pull averaging that tension, and reads them while pulling (see take_measurement_balanced()).
    float measureTensionKg        = 0;

    //Spiral Find Anchors (Maslow_Spiral, experimental). After the measurement at the centre, the sled spirals out and
    //back in while all four belts stay tight, and the anchors are estimated as it goes, instead of stopping at grid
    //points (SpiralFindAnchors.h). Horizontal machines only.
    bool    spiralFindAnchors = true;  // on by default on this branch; never saved (MachineConfig.cpp)
    float   spiralSpeed       = 15;    // mm/s along the path (Maslow_Spiral_Speed). 25 finishes sooner but still needs work
    int32_t spiralTurns       = 4;     // laps, out and back together (Maslow_Spiral_Turns)
    void    releaseSpiral();           // frees the spiral's memory; safe when there is none
    void    serviceSpiralTrace();      // writes a finished run's trace to /spiral_trace.bin, a little per call

    bool axisHomed[ARM_COUNT]    = { false, false, false, false };

    //Variables used by extension. 0: pay the belts out until $EXTDONE (the user says they're attached)
    float extendDist = 0;

    //Variables used by calibration
    bool  orientation;
    float applyTensionBeltRetractionLimitMm = 300.0;
    bool  applyTensionAllowLimiting         = true;
    int32_t calibrationGridSize            = 9;
    float calibration_grid_width_mm_X    = 0;      // mm grid width (0 = auto-calculate as 50% of frame width)
    float calibration_grid_height_mm_Y   = 0;      // mm grid height (0 = auto-calculate as 20% of frame height)
    float calibrationMaxSpacingMm        = 260.0;  // Maximum allowed spacing between calibration points when auto-selecting grid size
    bool  calibrationInProgress;                   //Used to turn off regular movements during calibration

    //State machine variables
    int currentState = UNKNOWN;

    // Diagnostics: dump the retract/extend state machine's internals
    void printDiagnostics();

private:
    //Variables used for retracting state
    bool axis_homed[4]         = { false, false, false, false };
    bool retracting[ARM_COUNT] = { false, false, false, false };

    // Store the previous state before entering RELEASE_TENSION
    int previousState = UNKNOWN;

    //Variables used by extending
    bool extended[ARM_COUNT] = { false, false, false, false };

    //Variables used by take slack
    bool takeSlack = false;

    //Spiral Find Anchors (Maslow_Spiral)
    SpiralRun* spiral        = nullptr;
    bool       spiralThisRun = true;  // false once this run has fallen back to the grid
    void       spiral_loop();
    bool       spiralStart();
    bool       spiralArmsChecked();
    void       spiralFinish();
    void       spiralFail(const char* why);
    void       logSpiralClbm() const;

    //Balanced measurement (Maslow_Measure_Tension > 0). Its state lives on the heap only while a measurement runs.
    bool take_measurement_balanced(float result[4]);
    bool readBeltDistances(float result[4]);
    void planBalancedPull(BalancedMeasure& plan);

    // Apply Tension from UNKNOWN with some belts restored at boot (recoverBeltsFunc): hold the
    // restored belts, pull the others tight one at a time, then check them against their saved
    // lengths.  Runs in the TAKING_SLACK state.
    bool          recoveringBelts                  = false;
    int           recoverArm                       = 0;  // the arm being pulled tight, or ARM_COUNT once all are
    unsigned long recoverSettleStart               = 0;
    float         recoverStartPos[ARM_COUNT]       = { 0, 0, 0, 0 };
    bool          recoverPulling[ARM_COUNT]        = { false, false, false, false };

    //Variables used by calibration
    float** calibration_data      = nullptr;
    int     pointCount            = 0;     //number of actual points in the grid,  < GRID_SIZE_MAX
    int     waypoint              = 0;     //The current waypoint in the calibration process
    int     calibrationDirection  = 0;     //Direction for calibration measurements (replaces static variable)
    bool    measurementInProgress = true;  //Whether currently taking measurement or moving (replaces static variable)
    int     frame_dimention_MIN   = 400;   //Is this used? This should be enforced by the user settings. TODO.
    int     frame_dimention_MAX   = 15000;
    float (*calibrationGrid)[2]   = nullptr;
    int    recomputePoints[10];          // Stores the index of the points where we want to trigger a recompute
    int    recomputeCountIndex    = 0;   // Stores the index of the recompute point we are currently on
    int    recomputeCount         = 0;   // Stores the number of recompute points

    // Fitness tracking across recomputes
    double previousFitnessRms  = -1.0;  // RMS from prior recompute; -1.0 = no prior recompute
    bool   lastRecomputePassed = false;  // Set true only when all fitness gates pass

    //Used to keep track of how often the PID controller is updated
    unsigned long lastCallToPID    = millis();
    unsigned long lastMiss         = millis();
    unsigned long lastCallToUpdate = millis();
    unsigned long extendCallTimer  = millis();
    unsigned long complyCallTimer  = millis();

    //Variables used for orientation detection
    unsigned long orientationDetectTimer   = 0;
    double        tlStartPosition          = 0;
    double        trStartPosition          = 0;
    bool          orientationDetectionDone = false;

    //Used to overide and drive motors directly...dangerous
    bool          TLIOveride   = false;
    bool          TRIOveride   = false;
    bool          BLIOveride   = false;
    bool          BRIOveride   = false;
    bool          TLOOveride   = false;
    bool          TROOveride   = false;
    bool          BLOOveride   = false;
    bool          BROOveride   = false;
    unsigned long overideTimer = millis();

    bool safetyOn         = true;

    bool recomputeAnchorsWithLevenbergMarquardt(int measurementCount);
    void logClbmMeasurements(int measurementCount) const;
    bool updateExtendDistanceFromAnchors();

    //A structure to hold the state names
    struct StateName {
        int         state;
        const char* name;
    };
    // Indexed by state number. 9 was CALIBRATION_COMPUTING (removed, number not reused).
    StateName stateNames[11] = { { UNKNOWN, "Unknown" },
                                 { RETRACTING, "Retracting Belts" },
                                 { RETRACTED, "Belts Retracted" },
                                 { EXTENDING, "Extending Belts" },
                                 { EXTENDEDOUT, "Belts Extended" },
                                 { TAKING_SLACK, "Taking Slack" },
                                 { CALIBRATION_IN_PROGRESS, "Finding Anchor" },
                                 { READY_TO_CUT, "Ready To Cut" },
                                 { RELEASE_TENSION, "Releasing Tension" },
                                 { 9, "Unused" },
                                 { TENSIONED, "Tensioned" } };
};
