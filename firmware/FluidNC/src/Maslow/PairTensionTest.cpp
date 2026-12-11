// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#include "PairTensionTest.h"
#include "Maslow.h"
#include "../Logging.h"
#include "../System.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

// Hard limits that the command arguments can't raise
static constexpr float MAX_ADC_CAP   = 3000;  // the safety check warns at 4000
static constexpr float MAX_TIME_CAP  = 900;
static constexpr float MAX_MOVE_CAP  = 60;
static constexpr float MAX_SLACK_CAP = 30;

static constexpr unsigned long TICK_MS     = 20;   // controller period
static constexpr unsigned long BASELINE_MS = 500;  // motors off, to record the zero-current readings
static constexpr unsigned long PAYOUT_MS   = 15000;  // a pay-out that takes longer than this is stuck
static constexpr unsigned long REST_MS     = 1000;   // motors off after each pay-out, so the belts unwind before the pull
// A paying-out belt has stopped once its encoder hasn't moved STALL_MM in STALL_MS.  A stopped slack
// belt that goes RESTART_MM further out is paid out again.
static constexpr double        STALL_MM   = 0.05;
static constexpr unsigned long STALL_MS   = 500;
static constexpr double        RESTART_MM = 0.5;
static constexpr float         HOLD_CROSS_ADC = 700;  // cross=hold's default current
static constexpr double        PWM_MAX     = 1023;
// The current loop is $TCT's (TensionTest.cpp): the PWM rises slowly and not at all while the belt
// moves, since a moving motor draws less current and a loop that kept raising the PWM would
// overshoot when the belt took the load.
static constexpr double GAIN        = 0.04;  // PWM per ADC count of error, per tick
static constexpr double PWM_RISE    = 2;     // most the PWM rises in one tick (100/s)
static constexpr double PWM_FALL    = 20;    // most the PWM falls in one tick
static constexpr double MOVING_MM_S = 2.0;   // belt speed above which the PWM isn't raised
static constexpr double SPEED_ALPHA = 0.3;   // smoothing of the belt speed, per tick

// A level's hold starts once the settle time has passed and both currents have been on target with
// the belts still for STILL_MS, or after SETTLE_EXTRA_S more if that never happens
static constexpr unsigned long STILL_MS       = 500;
static constexpr float         SETTLE_EXTRA_S = 15;

// A dead current sense must not ramp a motor to full power
static constexpr double        DEAD_PWM   = 300;
static constexpr double        DEAD_ADC   = 25;
static constexpr unsigned long DEAD_MS    = 1000;
static constexpr unsigned long SAT_MS     = 1000;  // at full PWM and still short of the target
static constexpr int           OVER_TICKS = 3;     // ticks over the current cap before halting

static const char* const ARM_NAMES[ARM_COUNT] = { "TL", "TR", "BL", "BR" };

bool PairTensionTest::parse(const char* value, Params& p, std::string& why) {
    if (!value || !*value) {
        why = "give the diagonal to pull: $TPR=TLBR or $TPR=TRBL";
        return false;
    }
    std::string s(value);
    size_t      pos   = 0;
    bool        first = true;
    while (pos <= s.size()) {
        size_t      comma = s.find(',', pos);
        std::string tok   = s.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
        pos               = comma == std::string::npos ? s.size() + 1 : comma + 1;
        while (!tok.empty() && tok.front() == ' ') {
            tok.erase(0, 1);
        }
        while (!tok.empty() && tok.back() == ' ') {
            tok.pop_back();
        }
        if (first) {
            first = false;
            if (strcasecmp(tok.c_str(), "TLBR") == 0 || strcasecmp(tok.c_str(), "BRTL") == 0) {
                p.ramp[0] = _TL;
                p.ramp[1] = _BR;
            } else if (strcasecmp(tok.c_str(), "TRBL") == 0 || strcasecmp(tok.c_str(), "BLTR") == 0) {
                p.ramp[0] = _TR;
                p.ramp[1] = _BL;
            } else {
                why = "unknown diagonal '" + tok + "', use TLBR or TRBL";
                return false;
            }
            continue;
        }
        if (tok.empty()) {
            continue;
        }
        size_t eq = tok.find('=');
        if (eq == std::string::npos) {
            why = "expected key=value, got '" + tok + "'";
            return false;
        }
        std::string key = tok.substr(0, eq);
        std::string val = tok.substr(eq + 1);
        if (key == "cross") {
            if (strcasecmp(val.c_str(), "slack") == 0) {
                p.cross = Cross::Slack;
            } else if (strcasecmp(val.c_str(), "hold") == 0) {
                p.cross = Cross::Hold;
            } else if (strcasecmp(val.c_str(), "probe") == 0) {
                p.cross = Cross::Probe;
            } else {
                why = "cross must be slack, hold or probe";
                return false;
            }
            continue;
        }
        char* end = nullptr;
        float       v   = strtof(val.c_str(), &end);
        if (val.empty() || *end != '\0' || !std::isfinite(v)) {
            why = "bad number for " + key + ": '" + val + "'";
            return false;
        }
        if (key == "cross_adc") {
            p.crossAdc = v;
        } else if (key == "slack") {
            p.slackMm = v;
        } else if (key == "back") {
            p.backMm = v;
        } else if (key == "passes") {
            p.passes = int(v);
        } else if (key == "from") {
            p.from = v;
        } else if (key == "to") {
            p.to = v;
        } else if (key == "step") {
            p.step = v;
        } else if (key == "hold") {
            p.holdS = v;
        } else if (key == "settle") {
            p.settleS = v;
        } else if (key == "move") {
            p.moveMm = v;
        } else if (key == "max") {
            p.maxAdc = v;
        } else if (key == "time") {
            p.maxS = v;
        } else if (key == "pwm") {
            p.outPwm = int(v);
        } else {
            why = "unknown key '" + key + "' (cross, cross_adc, slack, back, passes, from, to, step, hold, settle, move, max, time, pwm)";
            return false;
        }
    }

    if (p.maxAdc <= 0 || p.maxAdc > MAX_ADC_CAP) {
        why = "max must be 1-" + std::to_string(int(MAX_ADC_CAP));
        return false;
    }
    if (p.from < 50 || p.to < p.from || p.to > p.maxAdc) {
        why = "need 50 <= from <= to <= max (max=" + std::to_string(int(p.maxAdc)) + ")";
        return false;
    }
    if (p.step <= 0 || (p.to - p.from) / p.step > 31) {
        why = "step must be > 0 and give at most 32 levels";
        return false;
    }
    if (p.holdS < 0.5 || p.holdS > 60 || p.settleS < 0.5 || p.settleS > 30) {
        why = "hold must be 0.5-60 s and settle 0.5-30 s";
        return false;
    }
    if (p.slackMm < 1 || p.slackMm > MAX_SLACK_CAP || p.backMm < 0 || p.backMm > MAX_SLACK_CAP) {
        why = "slack must be 1-" + std::to_string(int(MAX_SLACK_CAP)) + " mm and back 0-" + std::to_string(int(MAX_SLACK_CAP)) + " mm";
        return false;
    }
    if (p.crossAdc != 0 && (p.crossAdc < 300 || p.crossAdc > p.maxAdc)) {
        why = "cross_adc must be 300 to max (max=" + std::to_string(int(p.maxAdc)) + ")";
        return false;
    }
    if (p.passes < 1 || p.passes > 5) {
        why = "passes must be 1-5";
        return false;
    }
    if (p.moveMm < 1 || p.moveMm > MAX_MOVE_CAP) {
        why = "move must be 1-" + std::to_string(int(MAX_MOVE_CAP)) + " mm";
        return false;
    }
    if (p.outPwm < 200 || p.outPwm > 1023) {
        why = "pwm must be 200-1023";
        return false;
    }
    if (p.maxS < 10 || p.maxS > MAX_TIME_CAP) {
        why = "time must be 10-" + std::to_string(int(MAX_TIME_CAP)) + " s";
        return false;
    }
    int   levels = int((p.to - p.from) / p.step + 1e-3) + 1;
    float probe  = p.cross == Cross::Probe ? p.settleS + 1 : 0;  // reeling the cross pair in and out again
    float needed = BASELINE_MS / 1000.0f + p.passes * levels * (REST_MS / 1000.0f + p.settleS + p.holdS + probe);
    if (needed > p.maxS) {
        why = std::to_string(p.passes * levels) + " readings need " + std::to_string(int(needed + 1)) + " s, more than time=" +
              std::to_string(int(p.maxS)) + "; raise time or use fewer levels";
        return false;
    }
    return true;
}

void PairTensionTest::start(const Params& p) {
    _p          = p;
    _levelCount = int((p.to - p.from) / p.step + 1e-3) + 1;
    for (int i = 0; i < _levelCount; i++) {
        _levels[i] = p.from + i * p.step;
    }
    _crossAdc = p.crossAdc;
    if (_crossAdc == 0) {
        _crossAdc = p.cross == Cross::Hold ? HOLD_CROSS_ADC : float(Maslow.calibration.retractCurrentThreshold);
    }
    if (_crossAdc > p.maxAdc) {
        _crossAdc = p.maxAdc;
    }
    int k = 0;
    for (int arm = 0; arm < ARM_COUNT; arm++) {
        if (arm != p.ramp[0] && arm != p.ramp[1]) {
            _cross[k]     = Belt {};
            _cross[k].arm = arm;
            k++;
        }
    }

    Maslow.stopMotors();
    for (int arm = 0; arm < ARM_COUNT; arm++) {
        _testStartPos[arm] = Maslow.axis[arm].getPosition();
    }
    for (int i = 0; i < 2; i++) {
        _belt[i]     = Belt {};
        _belt[i].arm = p.ramp[i];
    }
    _startCalState = Maslow.calibration.getCurrentState();
    _level         = 0;
    _pass          = 0;
    _testStart     = millis();
    _phaseStart    = _testStart;
    _lastTick      = _testStart;
    _phase         = Phase::Baseline;

    static const char* const CROSS_NAMES[] = { "slack", "hold", "probe" };
    char                     buf[340];
    snprintf(buf,
             sizeof(buf),
             "TPR start ramp=%s,%s cross=%s,%s cross_mode=%s cross_adc=%.0f slack_mm=%.1f back_mm=%.1f passes=%d from=%.0f to=%.0f "
             "step=%.0f levels=%d hold_s=%.1f settle_s=%.1f move_mm=%.1f max_adc=%.0f max_s=%.0f",
             ARM_NAMES[p.ramp[0]],
             ARM_NAMES[p.ramp[1]],
             ARM_NAMES[_cross[0].arm],
             ARM_NAMES[_cross[1].arm],
             CROSS_NAMES[int(p.cross)],
             p.cross == Cross::Slack ? 0.0f : _crossAdc,
             p.slackMm,
             p.backMm,
             p.passes,
             p.from,
             p.to,
             p.step,
             _levelCount,
             p.holdS,
             p.settleS,
             p.moveMm,
             p.maxAdc,
             p.maxS);
    log_info(buf);
    snprintf(buf,
             sizeof(buf),
             "TPR pos TL=%.3f TR=%.3f BL=%.3f BR=%.3f",
             _testStartPos[_TL],
             _testStartPos[_TR],
             _testStartPos[_BL],
             _testStartPos[_BR]);
    log_info(buf);
}

void PairTensionTest::update() {
    if (_phase == Phase::Off) {
        return;
    }
    unsigned long now = millis();
    if (now - _lastTick < TICK_MS) {
        return;
    }
    _lastTick = now;

    if (Maslow.calibration.getCurrentState() != _startCalState) {
        halt("state_changed");
        return;
    }
    if (now - _testStart > (unsigned long)(_p.maxS * 1000)) {
        halt("time_limit");
        return;
    }
    // A slack cross belt can be out by up to `slack` mm on top of how far the sled may move
    double crossMove = _p.cross == Cross::Hold ? _p.moveMm : _p.moveMm + _p.slackMm;
    for (int i = 0; i < 2; i++) {
        if (!checkSafety(_belt[i], now, _p.moveMm) || !checkSafety(_cross[i], now, crossMove)) {
            return;
        }
    }

    // The cross pair: held at its current, or kept slack (except while baselining and probing)
    if (_phase != Phase::Baseline) {
        if (_p.cross == Cross::Hold) {
            for (int i = 0; i < 2; i++) {
                if (!drive(_cross[i], _crossAdc, now)) {
                    return;
                }
            }
        } else if (_phase != Phase::Probe) {
            bool stopped = crossSlack(now);
            if (_phase == Phase::Off) {
                return;  // halted
            }
            if (_phase == Phase::Slack || _phase == Phase::Unprobe) {
                if (!stopped) {
                    if (now - _phaseStart > PAYOUT_MS) {
                        halt("payout_timeout");
                    } else if (_phase == Phase::Unprobe) {
                        for (int i = 0; i < 2; i++) {
                            if (!drive(_belt[i], _levels[_level], now)) {
                                return;
                            }
                        }
                    }
                    return;
                }
            }
        }
    }

    switch (_phase) {
        case Phase::Baseline:
            Maslow.stopMotors();
            // skip the first 100 ms so the averaging buffers hold only motor-off readings
            if (now - _phaseStart > 100) {
                for (int i = 0; i < 2; i++) {
                    _belt[i].n++;
                    _belt[i].sumI += Maslow.axis[_belt[i].arm].getMotorCurrent();
                }
            }
            if (now - _phaseStart >= BASELINE_MS) {
                for (int i = 0; i < 2; i++) {
                    _belt[i].baseline = _belt[i].n ? _belt[i].sumI / _belt[i].n : 0;
                }
                char buf[120];
                snprintf(buf,
                         sizeof(buf),
                         "TPR baseline %s=%.1f %s=%.1f",
                         ARM_NAMES[_belt[0].arm],
                         _belt[0].baseline,
                         ARM_NAMES[_belt[1].arm],
                         _belt[1].baseline);
                log_info(buf);
                if (_p.cross == Cross::Hold) {
                    for (int i = 0; i < 2; i++) {
                        beginDrive(_cross[i]);
                    }
                    _phase      = Phase::Slack;
                    _phaseStart = now;
                } else {
                    beginCrossSlack(Phase::Slack);
                }
            }
            return;

        case Phase::Slack: {
            // Slack and probe modes only get here once the cross pair has stopped; hold mode waits
            // for it to settle at its current
            char buf[200];
            if (_p.cross == Cross::Hold) {
                bool ok = settled(_cross, now);
                if (!ok && now - _phaseStart < (unsigned long)((_p.settleS + SETTLE_EXTRA_S) * 1000)) {
                    return;
                }
                snprintf(buf,
                         sizeof(buf),
                         "TPR cross_hold settled=%d %s_in=%.3f %s_adc=%.1f %s_in=%.3f %s_adc=%.1f",
                         ok ? 1 : 0,
                         ARM_NAMES[_cross[0].arm],
                         _testStartPos[_cross[0].arm] - Maslow.axis[_cross[0].arm].getPosition(),
                         ARM_NAMES[_cross[0].arm],
                         Maslow.axis[_cross[0].arm].getMotorCurrent(),
                         ARM_NAMES[_cross[1].arm],
                         _testStartPos[_cross[1].arm] - Maslow.axis[_cross[1].arm].getPosition(),
                         ARM_NAMES[_cross[1].arm],
                         Maslow.axis[_cross[1].arm].getMotorCurrent());
            } else {
                snprintf(buf,
                         sizeof(buf),
                         "TPR slack %s_out=%.3f %s_out=%.3f",
                         ARM_NAMES[_cross[0].arm],
                         Maslow.axis[_cross[0].arm].getPosition() - _slackOut[0].from,
                         ARM_NAMES[_cross[1].arm],
                         Maslow.axis[_cross[1].arm].getPosition() - _slackOut[1].from);
            }
            log_info(buf);
            _pass  = 0;
            _level = 0;
            beginBack();
            return;
        }

        case Phase::Back: {
            bool a = payOut(_back[0], now);
            bool b = payOut(_back[1], now);
            if (!(a && b)) {
                if (now - _phaseStart > PAYOUT_MS) {
                    halt("payout_timeout");
                }
                return;
            }
            _phase      = Phase::Rest;
            _phaseStart = now;
            return;
        }

        case Phase::Rest:
            for (int i = 0; i < 2; i++) {
                Maslow.axis[_belt[i].arm].stop();
            }
            if (now - _phaseStart >= REST_MS) {
                beginReading();
            }
            return;

        case Phase::Settle:
        case Phase::Hold: {
            double target = _levels[_level];
            for (int i = 0; i < 2; i++) {
                if (!drive(_belt[i], target, now)) {
                    return;
                }
            }
            if (_phase == Phase::Settle) {
                unsigned long waited = now - _phaseStart;
                bool          ready  = waited >= (unsigned long)(_p.settleS * 1000) && settled(_belt, now);
                if (ready || waited >= (unsigned long)((_p.settleS + SETTLE_EXTRA_S) * 1000)) {
                    _phase      = Phase::Hold;
                    _phaseStart = now;
                    for (int i = 0; i < 2; i++) {
                        _belt[i].n    = 0;
                        _belt[i].sumI = _belt[i].sumI2 = _belt[i].sumPwm = 0;
                    }
                }
                return;
            }
            // Hold: average the currents
            for (int i = 0; i < 2; i++) {
                double current = Maslow.axis[_belt[i].arm].getMotorCurrent();
                _belt[i].n++;
                _belt[i].sumI += current;
                _belt[i].sumI2 += current * current;
                _belt[i].sumPwm += _belt[i].pwm;
            }
            if (now - _phaseStart < (unsigned long)(_p.holdS * 1000)) {
                return;
            }
            logStep();
            if (_p.cross == Cross::Probe) {
                // reel the cross pair in, the ramp pair still holding its level
                for (int i = 0; i < 2; i++) {
                    _probeStartPos[i] = Maslow.axis[_cross[i].arm].getPosition();
                    beginDrive(_cross[i]);
                }
                _phase      = Phase::Probe;
                _phaseStart = now;
            } else {
                nextReading();
            }
            return;
        }

        case Phase::Probe: {
            for (int i = 0; i < 2; i++) {
                if (!drive(_belt[i], _levels[_level], now) || !drive(_cross[i], _crossAdc, now)) {
                    return;
                }
            }
            unsigned long waited = now - _phaseStart;
            bool          ok     = waited >= (unsigned long)(_p.settleS * 1000) && settled(_cross, now);
            if (ok || waited >= (unsigned long)((_p.settleS + SETTLE_EXTRA_S) * 1000)) {
                logProbe(ok);
                beginCrossSlack(Phase::Unprobe);
            }
            return;
        }

        case Phase::Unprobe:
            // only reached once the cross pair has stopped (above)
            nextReading();
            return;

        default:
            return;
    }
}

// Integral control of one belt's PWM on its measured current, pulling the belt in.  False if it halted.
bool PairTensionTest::drive(Belt& b, double target, unsigned long now) {
    MotorUnit& axis    = Maslow.axis[b.arm];
    double     current = axis.getMotorCurrent();
    double     pos     = axis.getPosition();
    b.speed            = SPEED_ALPHA * (pos - b.lastPos) / (TICK_MS / 1000.0) + (1 - SPEED_ALPHA) * b.speed;
    b.lastPos          = pos;
    bool   moving      = std::fabs(b.speed) > MOVING_MM_S;
    double delta       = GAIN * (target - current);
    delta              = constrain(delta, -PWM_FALL, moving ? 0.0 : PWM_RISE);
    b.pwm              = constrain(b.pwm + delta, 0.0, PWM_MAX);
    axis.driveIn(int(b.pwm + 0.5));

    if (!moving && onTarget(current, target)) {
        if (b.stableSince == 0) {
            b.stableSince = now;
        }
    } else {
        b.stableSince = 0;
    }

    // Full PWM and still short of the target: a stuck sense, a bad driver, or a level too high
    if (b.pwm >= PWM_MAX && current < 0.9 * target) {
        if (b.saturatedSince == 0) {
            b.saturatedSince = now;
        } else if (now - b.saturatedSince > SAT_MS) {
            halt("target_unreachable");
            return false;
        }
    } else {
        b.saturatedSince = 0;
    }
    return true;
}

bool PairTensionTest::settled(const Belt belts[2], unsigned long now) const {
    return belts[0].stableSince && belts[1].stableSince && now - belts[0].stableSince >= STILL_MS &&
           now - belts[1].stableSince >= STILL_MS;
}

bool PairTensionTest::checkSafety(Belt& b, unsigned long now, double moveLimit) {
    MotorUnit& axis    = Maslow.axis[b.arm];
    double     current = axis.getMotorCurrent();
    if (std::fabs(axis.getPosition() - _testStartPos[b.arm]) > moveLimit) {
        halt("move_limit");
        return false;
    }
    if (current > _p.maxAdc) {
        if (++b.overCount >= OVER_TICKS) {
            halt("over_current");
            return false;
        }
    } else {
        b.overCount = 0;
    }
    if (b.pwm >= DEAD_PWM && current < DEAD_ADC) {
        if (b.deadSince == 0) {
            b.deadSince = now;
        } else if (now - b.deadSince > DEAD_MS) {
            halt("dead_current_sense");
            return false;
        }
    } else {
        b.deadSince = 0;
    }
    return true;
}

// After the pay-out and rest: pull both ramp belts in to this level, reel-in measured from here
void PairTensionTest::beginReading() {
    _phase      = Phase::Settle;
    _phaseStart = millis();
    for (int i = 0; i < 2; i++) {
        double pos              = Maslow.axis[_belt[i].arm].getPosition();
        _backMm[i]              = pos - _back[i].from;
        _readStartPos[i]        = pos;
        _crossReadStartPos[i]   = Maslow.axis[_cross[i].arm].getPosition();
        beginDrive(_belt[i]);
    }
}

void PairTensionTest::beginDrive(Belt& b) {
    b.pwm            = 0;
    b.lastPos        = Maslow.axis[b.arm].getPosition();
    b.speed          = 0;
    b.stableSince    = 0;
    b.saturatedSince = 0;
}

void PairTensionTest::nextReading() {
    if (++_level == _levelCount) {
        _level = 0;
        _pass++;
    }
    if (_pass < _p.passes) {
        beginBack();
    } else {
        finish();
    }
}

// Stops the belt's motor and starts paying it out from where it is
static void startPayOut(PairTensionTest::PayOut& o, int arm, float limitMm, bool restart, unsigned long now) {
    Maslow.axis[arm].stop();
    double pos = Maslow.axis[arm].getPosition();
    o          = PairTensionTest::PayOut {};
    o.arm      = arm;
    o.from     = pos;
    o.lastPos  = pos;
    o.stopPos  = pos;
    o.lastMove = now;
    o.limitMm  = limitMm;
    o.restart  = restart;
    o.running  = true;
}

// Pay the ramp pair out `back` mm (or until their encoders stop) before the next reading
void PairTensionTest::beginBack() {
    unsigned long now = millis();
    for (int i = 0; i < 2; i++) {
        _belt[i].pwm = 0;
        startPayOut(_back[i], _belt[i].arm, _p.backMm, false, now);
        _back[i].running = _p.backMm > 0;
    }
    _phase      = Phase::Back;
    _phaseStart = now;
}

// Pay the cross pair out until their encoders stop, then keep watching them
void PairTensionTest::beginCrossSlack(Phase phase) {
    unsigned long now = millis();
    for (int i = 0; i < 2; i++) {
        _cross[i].pwm = 0;
        startPayOut(_slackOut[i], _cross[i].arm, 0, true, now);
    }
    _phase      = phase;
    _phaseStart = now;
}

bool PairTensionTest::payOut(PayOut& o, unsigned long now) {
    MotorUnit& axis = Maslow.axis[o.arm];
    double     pos  = axis.getPosition();
    if (o.running) {
        if (std::fabs(pos - o.lastPos) > STALL_MM) {
            o.lastPos  = pos;
            o.lastMove = now;
        }
        bool far = o.limitMm > 0 && pos - o.from >= o.limitMm;
        if (far || now - o.lastMove >= STALL_MS) {
            axis.stop();
            o.running = false;
            o.stopPos = pos;
        } else {
            axis.driveOut(_p.outPwm);
        }
    } else if (o.restart && pos - o.stopPos > RESTART_MM) {
        o.running  = true;
        o.lastPos  = pos;
        o.lastMove = now;
        axis.driveOut(_p.outPwm);
    }
    return !o.running;
}

bool PairTensionTest::crossSlack(unsigned long now) {
    bool stopped = true;
    for (int i = 0; i < 2; i++) {
        if (Maslow.axis[_slackOut[i].arm].getPosition() - _slackOut[i].from > _p.slackMm) {
            halt("slack_belt_moved");
            return false;
        }
        stopped = payOut(_slackOut[i], now) && stopped;
    }
    return stopped;
}

bool PairTensionTest::onTarget(double current, double target) {
    return std::fabs(current - target) <= std::max(10.0, 0.05 * target);
}

// One line per reading: for each ramp belt the mean current, how far the pay-out and rest before it
// let the belt out (back_mm), how far it then reeled in (in_mm, + is in) and where it is against the
// start (total_in_mm); then where the slack pair's belts are
void PairTensionTest::logStep() {
    char buf[420];
    int  len = snprintf(buf,
                       sizeof(buf),
                       "TPR step pass=%d level=%d/%d target_adc=%.0f t_s=%.1f",
                       _pass + 1,
                       _level + 1,
                       _levelCount,
                       _levels[_level],
                       (millis() - _testStart) / 1000.0);
    for (int i = 0; i < 2 && len < int(sizeof(buf)); i++) {
        const Belt& b    = _belt[i];
        double      mean = b.n ? b.sumI / b.n : 0;
        double      var  = b.n ? b.sumI2 / b.n - mean * mean : 0;
        double      pos  = Maslow.axis[b.arm].getPosition();
        len += snprintf(buf + len,
                        sizeof(buf) - len,
                        " | %s adc=%.1f sd=%.1f pwm=%.0f settled=%d pos=%.3f back_mm=%.3f in_mm=%.3f total_in_mm=%.3f",
                        ARM_NAMES[b.arm],
                        mean,
                        var > 0 ? std::sqrt(var) : 0,
                        b.n ? b.sumPwm / b.n : b.pwm,
                        onTarget(mean, _levels[_level]) ? 1 : 0,
                        pos,
                        _backMm[i],
                        _readStartPos[i] - pos,
                        _testStartPos[b.arm] - pos);
    }
    for (int i = 0; i < 2 && len < int(sizeof(buf)); i++) {
        MotorUnit& axis = Maslow.axis[_cross[i].arm];
        len += snprintf(buf + len,
                        sizeof(buf) - len,
                        " | %s pos=%.3f in_mm=%.3f adc=%.1f",
                        ARM_NAMES[_cross[i].arm],
                        axis.getPosition(),
                        _crossReadStartPos[i] - axis.getPosition(),
                        axis.getMotorCurrent());
    }
    log_info(buf);
    for (int i = 0; i < 2; i++) {
        _stepEndPos[i] = Maslow.axis[_belt[i].arm].getPosition();
    }
}

// cross=probe: one line per reading after the cross pair has reeled in, with all four belts.  For
// the ramp belts in_mm is how far they went in since the step line; for the cross belts how far
// they reeled in from slack.
void PairTensionTest::logProbe(bool ok) {
    char buf[420];
    int  len = snprintf(buf,
                       sizeof(buf),
                       "TPR probe pass=%d level=%d/%d target_adc=%.0f cross_adc=%.0f settled=%d t_s=%.1f",
                       _pass + 1,
                       _level + 1,
                       _levelCount,
                       _levels[_level],
                       _crossAdc,
                       ok ? 1 : 0,
                       (millis() - _testStart) / 1000.0);
    for (int i = 0; i < 2 && len < int(sizeof(buf)); i++) {
        MotorUnit& axis = Maslow.axis[_belt[i].arm];
        len += snprintf(buf + len,
                        sizeof(buf) - len,
                        " | %s pos=%.3f adc=%.1f in_mm=%.3f",
                        ARM_NAMES[_belt[i].arm],
                        axis.getPosition(),
                        axis.getMotorCurrent(),
                        _stepEndPos[i] - axis.getPosition());
    }
    for (int i = 0; i < 2 && len < int(sizeof(buf)); i++) {
        MotorUnit& axis = Maslow.axis[_cross[i].arm];
        len += snprintf(buf + len,
                        sizeof(buf) - len,
                        " | %s pos=%.3f adc=%.1f in_mm=%.3f",
                        ARM_NAMES[_cross[i].arm],
                        axis.getPosition(),
                        axis.getMotorCurrent(),
                        _probeStartPos[i] - axis.getPosition());
    }
    log_info(buf);
}

void PairTensionTest::finish() {
    Maslow.stopMotors();
    _phase = Phase::Off;
    char buf[200];
    snprintf(buf,
             sizeof(buf),
             "TPR done passes=%d %s_in=%.3f %s_in=%.3f t_s=%.1f; belts are off their targets, run Apply Tension before cutting",
             _p.passes,
             ARM_NAMES[_belt[0].arm],
             _testStartPos[_belt[0].arm] - Maslow.axis[_belt[0].arm].getPosition(),
             ARM_NAMES[_belt[1].arm],
             _testStartPos[_belt[1].arm] - Maslow.axis[_belt[1].arm].getPosition(),
             (millis() - _testStart) / 1000.0);
    log_info(buf);
    sys.set_state(State::Idle);
}

void PairTensionTest::halt(const char* reason) {
    Maslow.stopMotors();
    _phase = Phase::Off;
    char buf[260];
    snprintf(buf,
             sizeof(buf),
             "TPR halt reason=%s pass=%d level=%d %s adc=%.1f in=%.3f %s adc=%.1f in=%.3f t_s=%.1f; run Apply Tension before cutting",
             reason,
             _pass + 1,
             _level + 1,
             ARM_NAMES[_belt[0].arm],
             Maslow.axis[_belt[0].arm].getMotorCurrent(),
             _testStartPos[_belt[0].arm] - Maslow.axis[_belt[0].arm].getPosition(),
             ARM_NAMES[_belt[1].arm],
             Maslow.axis[_belt[1].arm].getMotorCurrent(),
             _testStartPos[_belt[1].arm] - Maslow.axis[_belt[1].arm].getPosition(),
             (millis() - _testStart) / 1000.0);
    log_warn(buf);
    if (sys.state() == State::Homing) {
        sys.set_state(State::Idle);
    }
}

void PairTensionTest::abort(const char* reason) {
    if (_phase != Phase::Off) {
        halt(reason);
    }
}
