// Copyright (c) 2024 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#ifndef MotorUnit_h
#define MotorUnit_h

#include "Arduino.h"
#include "Wire.h"
#include "AS5600.h"
#include "DCMotor.h"
#include "memory"
#include "SparkFun_I2C_Mux_Arduino_Library.h"

class MotorUnit {
public:
    // Belt position control, shared by all four arms.  At start-up P, I and V come from the config file
    // (Maslow_Belt_PID_*, defaults P only).  $BPID changes any of them until the next start.
    struct Control {
        double p     = 300;  // PWM per mm of error
        double i     = 0;    // PWM per mm*s of error, built up only while the belts are under control
        double d     = 0;    // PWM per mm/s of velocity error (target velocity minus belt velocity)
        double v     = 0;    // feed-forward, PWM per mm/s of target velocity
        double bias  = 0;    // constant output toward reeling in: belt tension helps paying out and resists reeling in
        double iMax  = 300;  // limit on the I term's PWM
        int    floor = 75;   // PWM that an output of 0 maps to (runAtPWM scales 0..1023 onto floor..1023)
        double tauMs = 10;   // time constant of the filters on the target and belt velocities
        double split = 2;    // > 0: a separate I term for each belt direction, fully on above this target speed (mm/s); 0: one I term
        double lead  = 4;    // pay a belt out at most this much faster (mm/s) than it should or does move (BeltPayOut.h); 0: no limit
    };
    static Control control;

    void     begin(int forwardPin, int backwardPin, int readbackPin, int encoderAddress, int channel1, int channel2);
    bool     zero();
    void     setTarget(double newTarget);
    double   getTarget();
    double   getPosition();
    void     setPosition(double position);  // Set encoder position from saved value
    uint16_t getRawEncoderAngle();          // Get current raw encoder angle (0-4095)
    // Set belt geometry used for encoder counts <-> mm conversion.
    void     setEncoderGeometry(double beltToothSpacing, double encoderTeeth);
    // Returns the configured belt movement in mm per full encoder revolution.
    double   getMmPerRevolution() const;
    double   getCurrent();
    double   getPositionError();
    void     stop();
    bool     updateEncoderPosition();
    double   recomputePID() { return recomputePID(control); }
    double   recomputePID(const Control& gains);  // with these gains instead of the shared ones
    // True once after each successful encoder read, for the $BLOG capture
    bool     takeFreshRead();
    void     decompressBelt();
    void     driveOut(int speed);  // Drive motor outward at specified PWM speed (0-1023)
    void     pullIn(int speed);    // Drive motor inward at specified PWM speed (0-1023); stalled, this is a set pull
    bool     comply();
    bool     retract();
    double   getLastRetractOffset() const;
    // Why the last retract stopped without zeroing the belt; empty if it didn't
    const String& retractRefusal() const { return _retractRefusal; }
    // The belt's name for messages, e.g. "Bottom Left"
    String   label() const;
    // Encoder reads attempted and failed since boot, for the read-failure checks in Maslow.cpp
    uint32_t encoderReads() const { return _encoderReads; }
    uint32_t encoderReadFailures() const { return _encoderReadFailures; }
    bool     extend(double targetLength);
    bool     pull_tight(int currentThreshold);
    bool     motor_test();
    void     benchRun(int pwm, int ms, bool scaled = false);  // $MBENCH: open-loop drive at a fixed PWM, log the current
    void     fullOut();
    void     fullIn();
    bool     test();
    void     reset();     //resetting variables here, because of non-blocking, maybe there's a better way to do this
    void     resetPID();  // Reset PID state (clears integral accumulator) to prevent I-term residual motion after stop
    double   learnedI(int direction) const { return _iDirection[direction]; }  // split I term: 0 paying out, 1 reeling in

    double getMotorCurrent();  //averaged value of the last 10 measurements
    double getBeltSpeed();
    double getMotorPower();
    void   update();
    bool   onTarget(double precision);

    /** Passthrough to DCMotor::probeADC for the $MADC diagnostic. */
    void probeADC(int& unit, int& channel, bool& valid, int& raw, int& err, int& viaArduino) {
        motor.probeADC(unit, channel, valid, raw, err, viaArduino);
    }

private:
    int     _encoderAddress;
    AS5600  encoder;
    DCMotor motor;
    double  setpoint                           = 0.0;
    double  _mmPerRevolution                   = 43.975;  //If the amount of belt extended is too long, this number needs to be bigger
    int     _stallThreshold                    = 25;      //The number of times in a row needed to trigger a warning
    int     _stallCurrent                      = 27;      //The current threshold needed to count
    int     _stallCount                        = 0;
    int     _numPosErrors                      = 0;  //Keeps track of the number of position errors in a row to detect a stall
    double  _lastPosition                      = 0.0;
    double  _commandPWM                        = 0;  //The last PWM duty cycle sent to the motor
    double  mostRecentCumulativeEncoderReading = 0;
    double  encoderReadFailurePrintTime        = millis();
    uint32_t _encoderReads                     = 0;
    uint32_t _encoderReadFailures              = 0;
    // Position control state (see recomputePID): target and belt velocities, filtered, from
    // successive encoder reads; the I term's PWM; when the PID last ran
    unsigned long _velMicros      = 0;
    double        _velPosition    = 0;
    double        _velTarget      = 0;
    double        _beltVelocity   = 0;
    double        _targetVelocity = 0;
    double        _iTerm          = 0;
    double        _iDirection[2]  = { 0, 0 };  // split I terms (control.split): paying out, reeling in
    unsigned long _pidMicros      = 0;
    bool          _freshRead      = false;
    void          trackVelocity();
    //unsigned long lastCallGetPos = millis();

    //variables to keep track of the motor current and belt speed
    double        beltSpeed             = 0;
    unsigned long beltSpeedTimer        = millis();
    double        beltSpeedLastPosition = 0;
    double        motorCurrentBuffer[10];
    unsigned long motorCurrentTimer = millis();

    //These are used when retracting the belts for storage
    int      absoluteCurrentThreshold = 1300;
    int      incrementalThreshold     = 125;
    int      incrementalThresholdHits = 0;
    float    alpha                    = .2;
    uint16_t retract_speed            = 0;
    float    retract_baseline         = 700;
    bool     retractPendingZero       = false;
    double   lastRetractOffset        = 0.0;
    // A retract counts the encoder's failed reads from the start of the pull, then zeroes the
    // belt and reads the zero back before it trusts it
    bool     retractCounting          = false;
    uint32_t retractStartFailures     = 0;
    uint32_t retractStartReads        = 0;
    int      zeroAttempts             = 0;
    int      zeroCheckReads           = 0;
    int      zeroGoodReads            = 0;
    bool     zeroSet                  = false;
    String   _retractRefusal;

    //comply variables
    unsigned long lastCallToComply  = millis();
    unsigned long lastCallToRetract = millis();
    double        lastPosition      = getPosition();
    double        amtToMove         = 0.1;

    int beltSpeedCounter = 0;
};

#endif
