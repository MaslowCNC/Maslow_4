// Copyright (c) 2024 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#include "MotorUnit.h"

// TEMPORARY bring-up diagnostics

#include "../Report.h"
#include "Maslow.h"
#include "BeltPayOut.h"
#include "BoardId.h"
#include <algorithm>
#include <cmath>

// MASLOW_DISABLE_BOOT_SELFTEST is defined in Maslow.h. When 1, missing hardware is
// logged as a warning instead of latching Maslow.error and blocking startup, so the
// controller can run without motors and encoders attached for bench testing.

MotorUnit::Control MotorUnit::control;

// A target velocity above this is a jump of the target, not motion (the belt axes' max_rate is
// 2000 mm/min, 33 mm/s), so the feed-forward and D terms don't kick on one
constexpr double MAX_TRACKED_VELOCITY = 60;  // mm/s

//------------------------------------------------------
//------------------------------------------------------ Core utility functions
//------------------------------------------------------

void MotorUnit::begin(int forwardPin, int backwardPin, int readbackPin, int encoderAddress, int channel1, int channel2) {
    _encoderAddress = encoderAddress;

    String encAddrLabel = Maslow.axis_id_to_label(_encoderAddress);

    Maslow.I2CMux.setPort(_encoderAddress);
    if (!encoder.begin()) {
#if MASLOW_DISABLE_BOOT_SELFTEST
        log_warn("Encoder not found on " << encAddrLabel.c_str() << " (boot self-test disabled)");
#else
        log_error("Encoder not found on " << encAddrLabel.c_str());
        Maslow.error        = true;
        Maslow.errorMessage = "Encoder not found on " + encAddrLabel;
#endif
    } else {
        encoder.setDirection(BoardId::reversedBeltMotors() ? AS5600_COUNTERCLOCK_WISE : AS5600_CLOCK_WISE);
        log_info("Encoder connected on " << encAddrLabel.c_str());
    }
    zero();

    // On a reversed board the forward/backward pins and their PWM channels are swapped, so that
    // commanded FORWARD/BACKWARD turn the belt the same way as on a Maslow 4.1.
    if (BoardId::reversedBeltMotors()) {
        motor.begin(backwardPin, forwardPin, readbackPin, channel2, channel1);
    } else {
        motor.begin(forwardPin, backwardPin, readbackPin, channel1, channel2);
    }

#if MASLOW_DISABLE_BOOT_SELFTEST
    log_warn("Motor self-test skipped on " << encAddrLabel.c_str() << " (boot self-test disabled)");
#else
    // Without a known board the motor direction is a guess, so leave the motors still
    if (BoardId::board() == BoardId::Board::Unknown) {
        log_warn("Motor self-test skipped on " << encAddrLabel.c_str() << " (control board not recognised)");
    } else if (!motor_test()) {
        log_error("Motor not found on " << encAddrLabel.c_str());
        Maslow.error        = true;
        Maslow.errorMessage = "Motor not found on " + encAddrLabel;
    } else {
        log_info("Motor detected on " << encAddrLabel.c_str());
    }
#endif
}

//Test the motor unit by testing the motor and checking the encoder
bool MotorUnit::test() {
    bool allTestsPassed = true;

    String encAddrLabel = Maslow.axis_id_to_label(_encoderAddress);

    //Check if the motor / motor driver are connected
    if (!motor_test()) {
        log_warn("Motor not found on " << encAddrLabel.c_str());
        Maslow.error        = true;
        Maslow.errorMessage = "Motor not found on " + encAddrLabel;
        allTestsPassed      = false;
    }

    //Check if the encoder is connected
    if (!updateEncoderPosition()) {
        log_warn("Encoder not found on " << encAddrLabel.c_str());
        Maslow.error        = true;
        Maslow.errorMessage = "Encoder not found on " + encAddrLabel;
        allTestsPassed      = false;
    }

    //Check for the presence of the magnet
    if (!encoder.detectMagnet()) {
        log_warn("Magnet not detected on " << encAddrLabel.c_str());
        allTestsPassed = false;
    }

    if (allTestsPassed) {
        log_info("All tests passed on " << encAddrLabel.c_str());
    }

    return !Maslow.error;
}

bool MotorUnit::motor_test() {
    //run motor for 100ms and check if the current gets above zero
    motor.readCurrent();
    unsigned long time        = millis();
    unsigned long elapsedTime = millis() - time;
    while (elapsedTime < 100) {
        elapsedTime = millis() - time;
        motor.forward(1023);
        if (motor.readCurrent() > 30) {
            motor.stop();
            return true;
        }
    }
    motor.stop();
    return false;
}
// Bench test for $MBENCH: drive the motor open loop at a fixed PWM (sign = direction, no
// start-up offset) for a fixed time, sampling the current sense every millisecond, then log
// the trace in 20 windows.  Blocks the update task, so it keeps the update watchdog fed.
void MotorUnit::benchRun(int pwm, int ms, bool scaled) {
    // IPROPI volts per motor amp: 36 V board = DRV8251A (1575 uA/A) into 680 ohm,
    // 24 V board = DRV8876 (1000 uA/A) into 1.5 kohm.  0 = unknown (4.1 board).
    double vPerA = 0;
    if (BoardId::board() == BoardId::Board::Unified36V) {
        vPerA = 680.0 * 1575e-6;
    } else if (BoardId::board() == BoardId::Board::Unified) {
        vPerA = 1500.0 * 1000e-6;
    }
    const int     windows = 20;
    int           winMs   = ms / windows;
    long          sumMv[windows] = {};
    double        sumCounts[windows] = {};
    int           peakMv[windows] = {};
    int           n[windows] = {};
    int           angle[windows + 1];
    unsigned long start = millis();
    angle[0]            = getRawEncoderAngle();
    if (scaled) {
        motor.runAtSpeed(pwm < 0 ? BACKWARD : FORWARD, abs(pwm));  // the path every motion command takes
    } else {
        motor.runAtDuty(pwm < 0 ? BACKWARD : FORWARD, abs(pwm));
    }
    for (unsigned long t = 0; (t = millis() - start) < (unsigned long)ms;) {
        int w  = std::min<int>(t / winMs, windows - 1);
        int mv = motor.readMilliVolts();
        sumMv[w] += mv;
        sumCounts[w] += motor.readCurrent();
        peakMv[w] = std::max(peakMv[w], mv);
        n[w]++;
        if (n[w] == 1 && w > 0) {
            angle[w] = getRawEncoderAngle();
        }
        Maslow.resetUpdateWatchdog();
        delayMicroseconds(1000);
    }
    motor.stop();
    unsigned long stopAt = millis();
    angle[windows]       = getRawEncoderAngle();
    // Sample the run-down for 300 ms after the stop as well, for the braking current
    int  peakAfter = 0;
    long sumAfter = 0, nAfter = 0;
    while (millis() - stopAt < 300) {
        int mv    = motor.readMilliVolts();
        peakAfter = std::max(peakAfter, mv);
        sumAfter += mv;
        nAfter++;
        Maslow.resetUpdateWatchdog();
        delayMicroseconds(1000);
    }
    String label = Maslow.axis_id_to_label(_encoderAddress);
    log_info("MBENCH " << label.c_str() << " pwm " << pwm << (scaled ? " (supply-scaled)" : " (raw duty)") << " for " << ms << " ms, V/A " << vPerA);
    for (int w = 0; w < windows; w++) {
        double mean = n[w] ? double(sumMv[w]) / n[w] : 0;
        log_info("MBENCH t " << w * winMs << "-" << (w + 1) * winMs << " ms  mean " << int(mean) << " mV peak " << peakMv[w]
                             << " mV  = " << int(vPerA > 0 ? mean / vPerA : 0) << " mA (peak "
                             << int(vPerA > 0 ? peakMv[w] / vPerA : 0) << ")  counts " << int(n[w] ? sumCounts[w] / n[w] : 0) << "  n " << n[w] << "  enc " << angle[w]);
    }
    log_info("MBENCH after stop 0-300 ms: mean " << int(nAfter ? double(sumAfter) / nAfter : 0) << " mV peak " << peakAfter
                                                 << " mV  enc " << angle[windows] << " -> " << getRawEncoderAngle());
}

// update the motor current buffer and belts speed every >5 ms
void MotorUnit::update() {
    //updating belt speed and motor cutrrent
    //update belt speed every 50ms or so:
    if (millis() - beltSpeedTimer > 50) {
        beltSpeed             = (getPosition() - beltSpeedLastPosition) / ((millis() - beltSpeedTimer) / 1000.0);  // mm/s
        beltSpeedTimer        = millis();
        beltSpeedLastPosition = getPosition();
    }

    if (millis() - motorCurrentTimer > 5) {
        motorCurrentTimer = millis();
        for (int i = 0; i < 9; i++) {
            motorCurrentBuffer[i] = motorCurrentBuffer[i + 1];
        }
        motorCurrentBuffer[9] = motor.readCurrent();
    }
}

// Reads the encoder value and updates it's position
bool MotorUnit::updateEncoderPosition() {
    _encoderReads++;
    if (!Maslow.I2CMux.setPort(_encoderAddress)) {
        _encoderReadFailures++;
        return false;
    }

    String encAddrLabel = Maslow.axis_id_to_label(_encoderAddress);
#if MASLOW_DISABLE_BOOT_SELFTEST
    (void)encAddrLabel;  // unused when bench-test logging is suppressed
#endif

    if (encoder.isConnected()) {                                               //this func has 50ms timeout (or worse?, hard to tell)
        mostRecentCumulativeEncoderReading = encoder.getCumulativePosition();  //This updates and returns the encoder value

        // Check for I2C communication errors using new AS5600 error handling
        int error = encoder.lastError();
        if (error != 0) {  // AS5600_OK = 0
#if !MASLOW_DISABLE_BOOT_SELFTEST
            if (millis() - encoderReadFailurePrintTime > 5000) {
                encoderReadFailurePrintTime = millis();
                log_warn("Encoder I2C error " << error << " on " << encAddrLabel.c_str());
            }
#endif
            _encoderReadFailures++;
            return false;
        }
        trackVelocity();
        return true;
    } else if (millis() - encoderReadFailurePrintTime > 5000) {
        encoderReadFailurePrintTime = millis();
#if !MASLOW_DISABLE_BOOT_SELFTEST
        log_warn("Encoder read failure on " << encAddrLabel.c_str());
#endif
        //Maslow.panic();
    }
    _encoderReadFailures++;
    return false;
}

/*!
 *  @brief  Gets the current error in the axis position
 */
double MotorUnit::getPositionError() {
    return getPosition() - setpoint;
}

// Updates the filtered target and belt velocities after a good encoder read.  Each belt is read
// only every few update() calls (~2 ms), so this, not recomputePID(), is where velocities change.
void MotorUnit::trackVelocity() {
    unsigned long now      = micros();
    double        position = getPosition();
    double        dt       = (now - _velMicros) / 1e6;
    if (_velMicros != 0 && dt > 0.0002 && dt < 0.1) {
        double a          = dt / (control.tauMs / 1000.0 + dt);
        double beltVel    = std::clamp((position - _velPosition) / dt, -MAX_TRACKED_VELOCITY, MAX_TRACKED_VELOCITY);
        double targetVel  = std::clamp((setpoint - _velTarget) / dt, -MAX_TRACKED_VELOCITY, MAX_TRACKED_VELOCITY);
        _beltVelocity    += a * (beltVel - _beltVelocity);
        _targetVelocity  += a * (targetVel - _targetVelocity);
    } else {
        _beltVelocity   = 0;
        _targetVelocity = 0;
    }
    _velMicros   = now;
    _velPosition = position;
    _velTarget   = setpoint;
    _freshRead   = true;
}

bool MotorUnit::takeFreshRead() {
    bool fresh = _freshRead;
    _freshRead = false;
    return fresh;
}

// Recomputes the PID and drives the output.  Runs on every update() while the belts are under
// control, with the gains in MotorUnit::control unless the caller has its own.  With the defaults
// (P only) this is 300 * error, outwards never more than the belt can use (BeltPayOut.h).
double MotorUnit::recomputePID(const Control& gains) {
    unsigned long now = micros();
    double        dt  = (now - _pidMicros) / 1e6;
    _pidMicros        = now;
    if (dt > 0.05) {  // the belts were not under control until now: start the I term afresh
        _iTerm = 0;
        dt     = 0;
    }

    double error  = setpoint - getPosition();
    double output = gains.p * error;
    if (gains.d != 0) {
        output += gains.d * (_targetVelocity - _beltVelocity);
    }
    if (gains.v != 0) {
        output += gains.v * _targetVelocity;
    }
    output -= gains.bias;  // negative output reels in
    const double outMax = BeltPayOut::limit(gains.lead, _targetVelocity, _beltVelocity, _mmPerRevolution, gains.floor);
    const auto   within = [outMax](double out) { return out > -1023 && out < outMax; };
    if (gains.i != 0 && gains.split > 0) {
        // One I term per belt direction, picked by the target velocity.  At a reversal the belt
        // takes up what it learned the last time it moved that way instead of unwinding the other
        // direction's.  Faded out toward standstill, where neither applies.  Kept between moves:
        // it is the drive this belt needs against its load and friction, not a leftover error.
        double& learned = _iDirection[_targetVelocity > 0 ? 0 : 1];
        double  weight  = std::min(std::abs(_targetVelocity) / gains.split, 1.0);
        double  iTerm   = std::clamp(learned + gains.i * error * dt * weight, -gains.iMax, gains.iMax);
        if (within(output + weight * iTerm) || std::abs(iTerm) < std::abs(learned)) {
            learned = iTerm;
        }
        output += weight * learned;
    } else if (gains.i != 0) {
        double iTerm = std::clamp(_iTerm + gains.i * error * dt, -gains.iMax, gains.iMax);
        // Don't wind it up while the output is saturated
        if (within(output + iTerm) || std::abs(iTerm) < std::abs(_iTerm)) {
            _iTerm = iTerm;
        }
        output += _iTerm;
    }
    _commandPWM = std::clamp(output, -1023.0, outMax);

    motor.runAtPWM(_commandPWM, gains.floor);

    return _commandPWM;
}

//------------------------------------------------------
//------------------------------------------------------ Homing/calibration functions
//------------------------------------------------------

// Sets the motor to comply with how it is being pulled, non-blocking.
bool MotorUnit::comply() {
    //Call it every 25 ms
    if (millis() - lastCallToComply < 25) {
        return true;
    }

    //If we've moved any, then drive the motor outwards to extend the belt
    float positionNow = getPosition();
    float distMoved   = positionNow - lastPosition;

    //If the belt is moving out, let's keep it moving out
    if (distMoved > .1) {  //EXPERIMENTAL

        motor.forward(amtToMove);

        if (amtToMove < 100)
            amtToMove = 100;
        amtToMove = amtToMove * 1.4;

        amtToMove = min(amtToMove, 1023.0);
    }

    //Finally if the belt is not moving we want to spool things down
    else {
        amtToMove = amtToMove / 1.25;
        motor.forward(amtToMove);
    }

    _commandPWM  = amtToMove;  //update actual motor power, so the get motor power isn't lying to us
    lastPosition = positionNow;

    lastCallToComply = millis();
    return true;
}

// Retract limits.  A healthy encoder fails no reads at all (none in a whole Find Anchors run or
// cut on 2026-11-19), so a few failures already mean a bad connection.
constexpr uint32_t RETRACT_MAX_READ_FAILURES = 3;    // failed reads allowed while pulling the belt in
constexpr int      ZERO_MAX_ATTEMPTS         = 3;    // tries at a zero that reads back as 0
constexpr int      ZERO_CHECK_READS          = 5;    // good reads of the new zero needed to accept it
constexpr int      ZERO_CHECK_MAX_READS      = 20;   // reads allowed to get them
constexpr double   ZERO_TOLERANCE_MM         = 0.5;  // how far from 0 a read of the new zero may be

// Pulls_tight and zeros axis; returns true when done.  Returns false while it is still working,
// and also when it gives up without zeroing: retractRefusal() then says why.
bool MotorUnit::retract() {
    if (_retractRefusal.length()) {
        return false;
    }

    if (!retractPendingZero) {
        if (!retractCounting) {
            retractCounting      = true;
            retractStartFailures = _encoderReadFailures;
            retractStartReads    = _encoderReads;
        }
        if (!pull_tight(Maslow.calibration.retractCurrentThreshold))
            return false;
        retractPendingZero = true;
        zeroAttempts       = 0;
        zeroSet            = false;

        // Failed reads while the belt moves can lose whole turns of the encoder, and a loose
        // cable that fails reads also corrupts some, so the belt end may not be where the
        // count says.  Zeroing it would build that error into everything after (2026-11-19:
        // BL zeroed ~22 mm off, and Find Anchors then moved the BL anchor to match).
        const uint32_t failed = _encoderReadFailures - retractStartFailures;
        if (failed >= RETRACT_MAX_READ_FAILURES) {
            stop();
            _retractRefusal = "its encoder failed " + String(failed) + " of " + String(_encoderReads - retractStartReads) +
                              " reads while the belt was pulled in";
            return false;
        }
    }

    stop();

    if (!zeroSet) {
        if (++zeroAttempts > ZERO_MAX_ATTEMPTS) {
            _retractRefusal = "its encoder did not read back 0 after zeroing (" + String(ZERO_MAX_ATTEMPTS) + " tries)";
            return false;
        }
        if (!updateEncoderPosition()) {
            return false;
        }
        if (zeroAttempts == 1) {
            lastRetractOffset = getPosition();
        }
        if (!zero()) {
            return false;
        }
        zeroSet        = true;
        zeroCheckReads = 0;
        zeroGoodReads  = 0;
        return false;
    }

    // zero() takes the angle it reads as the reference for every later position.  A read that
    // is corrupted but raises no I2C error can't be caught there; a flipped top bit is exactly
    // half a turn (~22 mm).  So read the new zero back a few times before trusting it.
    if (++zeroCheckReads > ZERO_CHECK_MAX_READS) {
        _retractRefusal = "its encoder failed too many reads while the zero was checked";
        return false;
    }
    if (!updateEncoderPosition()) {
        return false;
    }
    if (std::abs(getPosition()) > ZERO_TOLERANCE_MM) {
        log_warn(label().c_str() << " belt read " << getPosition() << "mm just after zeroing, zeroing again");
        zeroSet = false;
        return false;
    }
    if (++zeroGoodReads < ZERO_CHECK_READS) {
        return false;
    }

    retractPendingZero = false;
    retractCounting    = false;
    return true;
}

String MotorUnit::label() const {
    return Maslow.axis_id_to_label(_encoderAddress);
}

double MotorUnit::getLastRetractOffset() const {
    return lastRetractOffset;
}

// Pulls the belt until we hit a current treshold; returns true when done
bool MotorUnit::pull_tight(int currentThreshold) {
    //call at most every 5ms
    if (millis() - lastCallToRetract < 4) {
        return false;
    }
    lastCallToRetract = millis();

    //Gradually increase the pulling speed
    if (random(0, 2) == 1) {
        retract_speed = min(retract_speed + 1, 1023);
    }

    motor.backward(retract_speed);
    _commandPWM = -retract_speed;  //This is only used for the getPWM function. There's got to be a tidier way to do this.

    //When taught
    int currentMeasurement = motor.readCurrent();

    retract_baseline = alpha * float(currentMeasurement) + (1 - alpha) * retract_baseline;

    if (currentMeasurement - retract_baseline > incrementalThreshold) {
        incrementalThresholdHits = incrementalThresholdHits + 1;
    } else {
        incrementalThresholdHits = 0;
    }

    if (retract_speed > 15) {  //20 is not the actual speed, it is the amount of time so we don't trigger immediately
        if (currentMeasurement > currentThreshold || incrementalThresholdHits > 2) {
            //stop motor, reset variables
            stop();
            retract_speed    = 0;
            retract_baseline = 700;
            return true;
        } else {
            return false;
        }
    }
    return false;
}

// extends the belt to the target length until it hits the target length, returns true when target length is reached
bool MotorUnit::extend(double targetLength) {
    //unsigned long timeLastMoved = millis();

    if (getPosition() < targetLength) {
        comply();  //Comply does the actual moving
        return false;
    }
    //If reached target position, Stop and return
    setTarget(getPosition());
    stop();

    //log_info("Belt positon after extend: ");
    //log_info(getPosition());
    return true;
}

//------------------------------------------------------
//------------------------------------------------------ Utility functions
//------------------------------------------------------

// Sets the target location in mm
void MotorUnit::setTarget(double newTarget) {
    setpoint = newTarget;
}

// Gets the target location in mm
double MotorUnit::getTarget() {
    return setpoint;
}

// Returns the current position of the axis in mm
double MotorUnit::getPosition() {
    double positionNow = (mostRecentCumulativeEncoderReading / 4096.0) * _mmPerRevolution * -1;
    return positionNow;
}

// Returns the current motor power draw
double MotorUnit::getCurrent() {
    return motor.readCurrent();
}

// Stops the motor
void MotorUnit::stop() {
    motor.stop();
    _commandPWM = 0;
}

// Returns the PWM values set to the motor
double MotorUnit::getMotorPower() {
    return _commandPWM;
}

// Returns current belts speed, remove? (TODO)
double MotorUnit::getBeltSpeed() {
    return beltSpeed;
}

// Returns average motor current over last 10 reads
double MotorUnit::getMotorCurrent() {
    //return average motor current of the last 10 readings:
    double sum = 0;
    for (int i = 0; i < 10; i++) {
        sum += motorCurrentBuffer[i];
    }
    return sum / 10.0;
}

// Checking if we are at the target position within certain precision:
bool MotorUnit::onTarget(double precision) {
    if (abs(getTarget() - getPosition()) < precision)
        return true;
    else
        return false;
}

//Runs the motor to extend at full speed
void MotorUnit::decompressBelt() {
    int decompressSpeed = 800;
    motor.forward(decompressSpeed);
    _commandPWM = decompressSpeed;
}

//Drives the motor outward at a specified PWM speed
void MotorUnit::driveOut(int speed) {
    motor.forward(speed);
    _commandPWM = speed;
}

//Drives the motor inward at a specified PWM speed. Once the belt is tight the motor stalls, and the
//stall current, and so the pull on the belt, is set by the PWM (docs/arm-behavior.md)
void MotorUnit::pullIn(int speed) {
    motor.backward(speed);
    _commandPWM = -speed;
}

//Runs the motor at full speed out
void MotorUnit::fullOut() {
    motor.fullOut();
    _commandPWM = 1023;
}
//Runs the motor at full speed in
void MotorUnit::fullIn() {
    motor.fullIn();
    _commandPWM = 1023;
}

// Reset all the axis variables
void MotorUnit::reset() {
    retract_speed            = 0;
    retract_baseline         = 700;
    incrementalThresholdHits = 0;
    retractPendingZero       = false;
    retractCounting          = false;
    zeroSet                  = false;
    _retractRefusal          = "";
    amtToMove                = 0;
    lastPosition             = getPosition();
    beltSpeedTimer           = millis();
}

// Resets PID state to clear any accumulated integral term.
// Call this after a hard stop to prevent residual I-term motion.
void MotorUnit::resetPID() {
    _iTerm         = 0;
    _iDirection[0] = 0;
    _iDirection[1] = 0;
}

//sets the encoder position to 0
bool MotorUnit::zero() {
    if (!Maslow.I2CMux.setPort(_encoderAddress)) {
        return false;
    }
    encoder.resetCumulativePosition();
    if (encoder.lastError() != 0) {
        return false;
    }
    // Update our cached value to match the reset position
    mostRecentCumulativeEncoderReading = 0;
    return true;
}

//sets the encoder position to a specific value (for restoring from NVS)
void MotorUnit::setPosition(double position) {
    // Convert position in mm to encoder counts
    // Formula: encoderCounts = -(position_mm * 4096.0) / _mmPerRevolution
    int32_t encoderCounts = (int32_t)(-(position * 4096.0) / _mmPerRevolution);

    Maslow.I2CMux.setPort(_encoderAddress);
    encoder.resetCumulativePosition(encoderCounts);

    // Update our cached value
    mostRecentCumulativeEncoderReading = encoderCounts;
}

//Gets the current raw encoder angle (0-4095)
uint16_t MotorUnit::getRawEncoderAngle() {
    Maslow.I2CMux.setPort(_encoderAddress);
    return encoder.readAngle();
}

void MotorUnit::setEncoderGeometry(double beltToothSpacing, double encoderTeeth) {
    if (!std::isfinite(beltToothSpacing) || !std::isfinite(encoderTeeth) || beltToothSpacing <= 0.0 || encoderTeeth <= 0.0) {
        log_warn("Ignoring invalid encoder geometry: beltToothSpacing=" << beltToothSpacing << ", encoderTeeth=" << encoderTeeth);
        return;
    }
    _mmPerRevolution = beltToothSpacing * encoderTeeth;
}

double MotorUnit::getMmPerRevolution() const {
    return _mmPerRevolution;
}
