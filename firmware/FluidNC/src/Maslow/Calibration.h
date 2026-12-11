#pragma once
#include <Arduino.h>
#include "MaslowEnums.h"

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
    void stopTakingSlack();  // $STOP during Apply Tension
    bool stopOnEncoderFailure();  // ends a belt operation whose belt length can't be trusted

    // Set extended state variables (used when restoring from NVS)
    void setExtendedState(bool tl, bool tr, bool bl, bool br);

    // Apply Tension found this belt's length count wrong (blameBeltCount): its length is reported
    // unknown until a retract measures it again.
    bool beltCountWrong(int arm) const { return (wrongCountBelts >> arm) & 1; }
    void beltCountsZeroed() { countsFromRetract = true; }      // the belts were restored retracted at boot
    void beltCountsDisturbed() { countsFromRetract = false; }  // an e-stop: a belt may have lost count

    //Public Variables
    //hold
    unsigned long holdTimer = millis();
    bool          holding   = false;
    unsigned long holdTime  = 0;

    //Public calibration state variables. These need to be public since they are accessed externally.
    //They probably shouldn't be.

    //Variables used by retraction
    int32_t retractCurrentThreshold = 1300;
    bool axisHomed[ARM_COUNT]    = { false, false, false, false };

    //Variables used by extension
    float extendDist = 1700;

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

    // Telling a belt with a wrong length count from anchors that are off (blameBeltCount).
    // countsFromRetract: a retract has set every belt's length since the machine was last Ready to
    // Cut or e-stopped, so the counts can be trusted. wrongCountBelts: a bit per arm.
    bool    countsFromRetract = false;
    uint8_t wrongCountBelts   = 0;
    bool    blameBeltCount(float x, float y);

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
