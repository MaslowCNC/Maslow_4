// Copyright (c) 2024 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

/***************************************************
 *   This is a library to interact with A DC Motor
 *
 *  By Bar Smith for Maslow CNC
 ****************************************************/

#include "DCMotor.h"
#include "BoardId.h"

#include <algorithm>
#include <cmath>

#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali_scheme.h"


// ADC access via the IDF oneshot driver.  Arduino core 3's analogRead() can
// wedge on ADC2 pins (the TL current sense is GPIO18 = ADC2_CH7) while WiFi
// holds the ADC2 arbitration lock.  Reading through adc_oneshot with an
// explicit error path degrades to "no reading" instead of blocking.
#ifndef ADC_ATTEN_DB_12
#    define ADC_ATTEN_DB_12 ADC_ATTEN_DB_11
#endif
static adc_oneshot_unit_handle_t adcUnits[2] = { nullptr, nullptr };

static adc_oneshot_unit_handle_t adcUnitHandle(adc_unit_t unit) {
    if (adcUnits[unit] == nullptr) {
        adc_oneshot_unit_init_cfg_t cfg = {};
        cfg.unit_id                     = unit;
        cfg.ulp_mode                    = ADC_ULP_MODE_DISABLE;
        if (adc_oneshot_new_unit(&cfg, &adcUnits[unit]) != ESP_OK) {
            adcUnits[unit] = nullptr;
        }
    }
    return adcUnits[unit];
}


#define motorPWMFreq 16000
#define motorPWMRes 10

/*!
 *  @brief  Instantiates a new DCMotor class for generic two-wire control
 *  @param  forwardPin Output pin number for the motr. If this pin is at max
 *          output and the other pin is at 0 the motor turns forward
 *  @param  backwardPin Output pin number for the motor. If this pin is at
 *          max output and the other pin is at 0 the motor turns backward
 *  @param  readbackPin ESP32 adc_channel_t pin number for current read-back
 */
DCMotor::DCMotor() {}

void DCMotor::begin(uint8_t forwardPin, uint8_t backwardPin, int readbackPin, int channel1, int channel2) {
    _forward  = forwardPin;
    _back     = backwardPin;
    _readback = readbackPin;
    _channel1 = channel1;
    _channel2 = channel2;

    // The 36 V board drives the same belt motors from 36 V instead of 24 V, and senses current
    // with a DRV8251A (1575 uA/A into 680 ohm = 1.071 V/A) instead of a DRV8876 (1000 uA/A into
    // 1.5 kohm = 1.5 V/A).  Scale the duty by 24/36 so a command gives the motor the voltage it
    // gets on a 24 V board, and scale the current counts by 1.5/1.071 so every threshold (retract,
    // stall, self-test, over-current) means the same amps.
    if (BoardId::board() == BoardId::Board::Unified36V) {
        _dutyScale    = 24.0f / 36.0f;
        _currentScale = 1.5f / (680.0f * 1575e-6f);
    }

    //Setup the motor controllers.  Arduino core 3 auto-assigns LEDC channels
    //per pin; ledcWrite now takes the pin rather than the channel number.
    ledcAttach(_forward, motorPWMFreq, motorPWMRes);
    ledcWrite(_forward, 0);  //Turn the motor off

    ledcAttach(_back, motorPWMFreq, motorPWMRes);
    ledcWrite(_back, 0);

    //Set up the current-sense ADC channel through the oneshot driver
    _adcValid = false;
    if (adc_oneshot_io_to_channel(_readback, &_adcUnit, &_adcChannel) == ESP_OK) {
        if (auto handle = adcUnitHandle(_adcUnit)) {
            adc_oneshot_chan_cfg_t ch_cfg = {};
            ch_cfg.atten                  = ADC_ATTEN_DB_12;
            ch_cfg.bitwidth               = ADC_BITWIDTH_12;
            if (adc_oneshot_config_channel(handle, _adcChannel, &ch_cfg) == ESP_OK) {
                _adcValid = true;
            }
        }
    }
}

/*!
 *  @brief  Run the motors forward at the given speed
 *  @param speed The speed the motor should spin (0-1023)
 */
void DCMotor::forward(uint16_t speed) {
    runAtSpeed(FORWARD, speed);
}

/*!
 *  @brief  Run the motors forward at max speed
 */
void DCMotor::fullOut() {
    runAtSpeed(FORWARD, _maxSpeed);
}

/*!
 *  @brief  Run the motors backward at the given speed
 *  @param speed The speed the motor should spin (0-1023)
 */
void DCMotor::backward(uint16_t speed) {
    runAtSpeed(BACKWARD, speed);
}

/*!
 *  @brief  Run the motors backward at max speed
 */
void DCMotor::fullIn() {
    runAtSpeed(BACKWARD, _maxSpeed);
}

/*!
 *  @brief  Run the motors backward at half max speed
 */
void DCMotor::halfIn() {
    runAtPWM(_maxSpeed / -2);
}

/*!
 *  @brief  Run the motors at the given speed. Interpret sign as backward for
 *  negative and forward for positive
 *  @param speed The speed the motor should spin (-1023 to 1023)
 *  @param motorStartsToMovePWM The PWM that 0 maps to
 */
void DCMotor::runAtPWM(long signed_speed, int motorStartsToMovePWM) {
    //Motor driver accepts -maxPWMvalue to maxPWMvalue but doesn't begin moving until motorStartsToMovePWM so we scale

    int  maxPWMvalue          = 1023;
    long scaledSpeed          = map(abs(signed_speed), 0, maxPWMvalue, motorStartsToMovePWM, _maxSpeed);

    if (signed_speed < 0) {
        runAtSpeed(BACKWARD, scaledSpeed);
    } else {
        runAtSpeed(FORWARD, scaledSpeed);
    }
}

/*!
 *  @brief  Run the motors in the given direction at the given speed. All other
 *  speed setting functions use this to actually write to the outputs
 *  @param  direction Direction backward (0) or forward (1, or ~0)
 *  @param speed The pwm frequency sent to the motor (0-1023)
 */
void DCMotor::runAtSpeed(uint8_t direction, uint16_t speed) {
    runAtDuty(direction, uint16_t(lroundf(std::min<int>(speed, _maxSpeed) * _dutyScale)));
}

/*!
 *  @brief  Write a raw duty (0-1023) with no supply-voltage scaling
 */
void DCMotor::runAtDuty(uint8_t direction, uint16_t duty) {
    duty = std::min<int>(duty, _maxSpeed);
    if (direction == 0) {
        ledcWrite(_forward, _maxSpeed);
        ledcWrite(_back, _maxSpeed - duty);

    } else {
        ledcWrite(_back, _maxSpeed);
        ledcWrite(_forward, _maxSpeed - duty);
    }
}

/*!
 *  @brief  Stop the motors in a braking state
 */
void DCMotor::stop() {
    //These could be set to 1023 to allow coasting
    ledcWrite(_forward, 0);  //Stop
    ledcWrite(_back, 0);
}

/*!
 *  @brief  Stop the motors in a high-z state
 */
void DCMotor::highZ() {
    ledcWrite(_forward, 0);  //Stop
    ledcWrite(_back, 0);
}

/*!
 *  @brief  Read the value from an ADC and calculate the current. Allows
 *  multisampling to smooth signal
 *  NOTE: ESP32 adcs are non-linear and have deadzones at top and bottom.
 *        This value bottoms out above 0mA!
 *  @return Reading of current is in arbitrary units. 0 is no current, 4095 is max. TODO: Compute max in mA based on resistor choices.
 *
 */
void DCMotor::probeADC(int& unit, int& channel, bool& valid, int& raw, int& err, int& viaArduino) {
    unit    = (int)_adcUnit;
    channel = (int)_adcChannel;
    valid   = _adcValid;
    raw     = -1;
    err     = ESP_FAIL;
    if (_adcValid) {
        if (auto handle = adcUnitHandle(_adcUnit)) {
            err = adc_oneshot_read(handle, _adcChannel, &raw);
        }
    }
    viaArduino = analogRead(_readback);
}

double DCMotor::readCurrent() {
    return readRaw() * _currentScale;
}

int DCMotor::readRaw() {
    if (!_adcValid) {
        return 0;
    }
    // ADC2 is read here too.  It was skipped for a while on the assumption that the WiFi
    // radio owns the ADC2 arbitration on the ESP32-S3, but $MADC shows adc_oneshot_read()
    // on ADC2_CH7 returning ESP_OK with WiFi up, and skipping it is not harmless: the TL
    // current sense is the only one of the four on ADC2 (GPIO18), so returning a stale 0
    // made motor_test() run its full 100 ms pulse - the belt twitch at every boot - and
    // then declare "Motor not found on Top Left".
    int raw = 0;
    if (adc_oneshot_read(adcUnits[_adcUnit], _adcChannel, &raw) == ESP_OK) {
        _lastCurrentReading = raw;
    }
    return _lastCurrentReading;
}

// Current-sense voltage in mV through the chip's eFuse calibration (curve fitting on the S3).
// Only $MBENCH uses it, so the calibration handle is made on first use.
int DCMotor::readMilliVolts() {
    static adc_cali_handle_t cali[2] = { nullptr, nullptr };
    int                      raw     = readRaw();
    if (cali[_adcUnit] == nullptr) {
        adc_cali_curve_fitting_config_t cfg = {};
        cfg.unit_id                         = _adcUnit;
        cfg.atten                           = ADC_ATTEN_DB_12;
        cfg.bitwidth                        = ADC_BITWIDTH_12;
        if (adc_cali_create_scheme_curve_fitting(&cfg, &cali[_adcUnit]) != ESP_OK) {
            cali[_adcUnit] = nullptr;
        }
    }
    int mv = raw * 3100 / 4095;  // rough fallback without calibration
    if (cali[_adcUnit]) {
        adc_cali_raw_to_voltage(cali[_adcUnit], raw, &mv);
    }
    return mv;
}
