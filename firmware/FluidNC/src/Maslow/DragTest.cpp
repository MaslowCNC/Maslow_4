// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#include "DragTest.h"
#include "Maslow.h"
#include "../Kinematics/MaslowKinematics.h"
#include "../Logging.h"
#include "../System.h"
#include "../GCode.h"
#include "../Planner.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <vector>

static constexpr unsigned long CTL_MS      = 5;    // control and safety tick
static constexpr double        EFF_TAU_S   = 0.05; // low-pass on the pullers' current
static constexpr unsigned long FERR_MS     = 100;  // following error must last this long to halt
static constexpr int           OVER_TICKS  = 3;
static constexpr unsigned long SETTLE_MS   = 300;  // motors off, before reading the resting lengths
static constexpr unsigned long DUMP_MS     = 40;   // one sample line per 40 ms ($TRV: faster starves the polling task)
static constexpr unsigned long PROGRESS_MS = 1000;
static constexpr double        MIN_LEN_MM  = 300;  // refuse a path that ends this close to an anchor
static constexpr double        GRAD_MM     = 0.5;  // step for the length gradient along the path

static const char* const ARM_NAMES[4] = { "TL", "TR", "BL", "BR" };
static const char* const DIR_NAMES[4] = { "L", "R", "U", "D" };

bool DragTest::parse(const char* value, Params& p, std::string& why) {
    std::vector<std::string> toks;
    std::string              s(value ? value : "");
    size_t                   pos = 0;
    while (pos <= s.size() && !s.empty()) {
        size_t      comma = s.find(',', pos);
        std::string tok   = s.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
        tok.erase(0, tok.find_first_not_of(' '));
        tok.erase(tok.find_last_not_of(' ') + 1);
        toks.push_back(tok);
        pos = comma == std::string::npos ? s.size() + 1 : comma + 1;
    }
    if (toks.size() < 2) {
        why = "use $TDRAG=<dist mm>,<tension adc>[,dir=L|R|U|D][,speed=mm/s][,span=adc][,rmax=][,couple=diag|mean][,hold=s][,max=adc]"
              "[,ferr=mm][,time=s]";
        return false;
    }
    for (size_t i = 0; i < toks.size(); i++) {
        std::string key, val = toks[i];
        size_t      eq = val.find('=');
        if (eq != std::string::npos) {
            key = val.substr(0, eq);
            val = val.substr(eq + 1);
        } else if (i > 1) {
            why = "expected key=value after the first two values, got '" + toks[i] + "'";
            return false;
        }
        // Keys with a word value
        if (key == "dir") {
            static const char* const names[] = { "L", "R", "U", "D" };
            p.dir = -1;
            for (int d = 0; d < 4; d++) {
                if (val == names[d] || (val.size() == 1 && tolower(val[0]) == tolower(names[d][0]))) {
                    p.dir = d;
                }
            }
            if (p.dir < 0) {
                why = "dir must be L, R, U or D";
                return false;
            }
            continue;
        }
        if (key == "couple") {
            if (val != "diag" && val != "mean") {
                why = "couple must be diag or mean";
                return false;
            }
            p.diag = val == "diag";
            continue;
        }
        char* end = nullptr;
        float v   = strtof(val.c_str(), &end);
        if (val.empty() || *end != '\0' || !std::isfinite(v)) {
            why = "bad number '" + val + "'";
            return false;
        }
        if (key.empty()) {
            (i == 0 ? p.distMm : p.tension) = v;
        } else if (key == "speed") {
            p.speed = v;
        } else if (key == "span") {
            p.span = v;
        } else if (key == "rmax") {
            p.rmax = v;
        } else if (key == "hold") {
            p.holdS = v;
        } else if (key == "max") {
            p.maxAdc = v;
        } else if (key == "ferr") {
            p.ferrMm = v;
        } else if (key == "time") {
            p.maxS = v;
        } else {
            why = "unknown key '" + key + "' (dir, speed, span, rmax, couple, hold, max, ferr, time)";
            return false;
        }
    }
    if (p.maxAdc < 0) {
        p.maxAdc = std::min(p.tension + 1000, 3500.0f);
    }
    if (p.distMm < 5 || p.distMm > 300 || p.speed < 0.5 || p.speed > 30) {
        why = "dist must be 5-300 mm and speed 0.5-30 mm/s";
        return false;
    }
    if (p.tension < 500 || p.tension > 2500) {
        why = "tension must be 500-2500 ADC (pullers' current)";
        return false;
    }
    if (p.span < 50 || p.span > 5000 || p.rmax < 1 || p.rmax > 10) {
        why = "span must be 50-5000 ADC and rmax 1-10";
        return false;
    }
    if (p.holdS < 0 || p.holdS > 10 || p.maxS < 5 || p.maxS > 300) {
        why = "hold must be 0-10 s and time 5-300 s";
        return false;
    }
    if (p.maxAdc < p.tension + 200 || p.maxAdc > 3500 || p.ferrMm < 0.5 || p.ferrMm > 20) {
        why = "max must be 200 ADC above tension and at most 3500, ferr 0.5-20 mm";
        return false;
    }
    return true;
}

const char* DragTest::phaseName(Phase ph) const {
    switch (ph) {
        case Phase::Move:
            return "move";
        case Phase::Hold:
            return "hold";
        case Phase::Settle:
            return "settle";
        case Phase::Dump:
            return "dump";
        default:
            return "off";
    }
}

double DragTest::geom(int arm, double s) const {
    auto kinematics = Kinematics::getMaslowKinematics();
    return kinematics->compute(arm, float(_x0 + s * _ux), float(_y0 + s * _uy), float(_z0));
}

double DragTest::pullerSetpoint(int i, double s) const {
    int arm = _pullers[i];
    return _len0[arm] + geom(arm, s) - _geom0[arm];
}

// Where along the path the sled is, from the pullers' encoders: each puller's length error divided
// by how fast its length changes along the path, averaged over the two.
double DragTest::estimateProgress() const {
    double sum = 0;
    int    n   = 0;
    for (int i = 0; i < 2; i++) {
        int    arm  = _pullers[i];
        double grad = (geom(arm, _s + GRAD_MM) - geom(arm, _s - GRAD_MM)) / (2 * GRAD_MM);
        if (std::fabs(grad) < 0.2) {
            continue;  // this belt barely changes along the path here
        }
        double err = Maslow.axis[arm].getPosition() - pullerSetpoint(i, _s);
        sum += _s + err / grad;
        n++;
    }
    return n ? sum / n : _s;
}

bool DragTest::start(const Params& p) {
    auto kinematics = Kinematics::getMaslowKinematics();
    if (!kinematics) {
        log_error("TDRAG refused: MaslowKinematics unavailable");
        return false;
    }
    _p = p;

    // Pullers are the belts toward which the sled moves; outfeeds the other two
    static const int pullers[4][2] = { { _TL, _BL }, { _TR, _BR }, { _TL, _TR }, { _BL, _BR } };
    static const int dirs[4][2]    = { { -1, 0 }, { 1, 0 }, { 0, 1 }, { 0, -1 } };
    _pullers[0] = pullers[_p.dir][0];
    _pullers[1] = pullers[_p.dir][1];
    // Outfeed i sits in the corner opposite puller i (TL-BR, TR-BL), so couple=diag pairs index i with i
    _outfeeds[0] = ARM_COUNT - 1 - _pullers[0];
    _outfeeds[1] = ARM_COUNT - 1 - _pullers[1];
    _ux          = dirs[_p.dir][0];
    _uy          = dirs[_p.dir][1];

    float* mpos = get_mpos();
    _x0         = mpos[0] * Maslow.scaleX;
    _y0         = mpos[1] * Maslow.scaleY;
    _z0         = mpos[2];
    for (int arm = 0; arm < ARM_COUNT; arm++) {
        _len0[arm]  = Maslow.axis[arm].getPosition();
        _geom0[arm] = geom(arm, 0);
        if (geom(arm, _p.distMm) < MIN_LEN_MM) {
            log_error("TDRAG refused: the path ends " << geom(arm, _p.distMm) << " mm from the " << ARM_NAMES[arm] << " anchor");
            return false;
        }
    }

    freeSamples();
    _samples = (Sample*)malloc(sizeof(Sample) * MAX_SAMPLES);
    if (!_samples) {
        log_error("TDRAG refused: no memory for the sample buffer");
        return false;
    }
    _n = _dumpIdx = 0;

    _s = _sEst = 0;
    for (int i = 0; i < 2; i++) {
        _eff[i] = _reeled[i] = _ratio[i] = _dev[i] = 0;
        _target[i]                                 = _len0[_outfeeds[i]];
    }
    _halted    = false;
    _ferrSince = 0;
    _overCount = 0;

    double expectS = _p.distMm / _p.speed + _p.holdS + 1;
    _sampleMs      = std::max<unsigned long>(20, (unsigned long)std::ceil(expectS * 1000 / MAX_SAMPLES));

    for (int arm = 0; arm < ARM_COUNT; arm++) {
        Maslow.axis[arm].stop();
        Maslow.axis[arm].resetPID();
        Maslow.axis[arm].setTarget(_len0[arm]);
    }
    _testStart = _lastCtl = _lastSample = _lastProgress = millis();

    char buf[250];
    snprintf(buf,
             sizeof(buf),
             "TDRAG start dir=%s dist=%.1f tension=%.0f speed=%.1f span=%.0f rmax=%.2f couple=%s hold_s=%.1f max=%.0f ferr=%.1f "
             "sample_ms=%lu",
             DIR_NAMES[_p.dir],
             _p.distMm,
             _p.tension,
             _p.speed,
             _p.span,
             _p.rmax,
             _p.diag ? "diag" : "mean",
             _p.holdS,
             _p.maxAdc,
             _p.ferrMm,
             _sampleMs);
    log_info(buf);
    snprintf(buf,
             sizeof(buf),
             "TDRAG geometry pullers=%s,%s outfeeds=%s,%s x0=%.2f y0=%.2f z0=%.2f len0=%.3f/%.3f/%.3f/%.3f delta=%.3f/%.3f/%.3f/%.3f",
             ARM_NAMES[_pullers[0]],
             ARM_NAMES[_pullers[1]],
             ARM_NAMES[_outfeeds[0]],
             ARM_NAMES[_outfeeds[1]],
             _x0,
             _y0,
             _z0,
             _len0[_TL],
             _len0[_TR],
             _len0[_BL],
             _len0[_BR],
             geom(_TL, _p.distMm) - _geom0[_TL],
             geom(_TR, _p.distMm) - _geom0[_TR],
             geom(_BL, _p.distMm) - _geom0[_BL],
             geom(_BR, _p.distMm) - _geom0[_BR]);
    log_info(buf);

    beginPhase(Phase::Move);
    return true;
}

void DragTest::beginPhase(Phase ph) {
    _phase      = ph;
    _phaseStart = millis();
    _st         = Stats {};
    for (int i = 0; i < 2; i++) {
        _st.devMin[i] = 1e9;
        _st.devMax[i] = -1e9;
    }
}

void DragTest::endPhase() {
    int  n = std::max(_st.n, 1);
    char buf[250];
    snprintf(buf,
             sizeof(buf),
             "TDRAG phase name=%s t_s=%.2f s=%.2f s_est=%.2f eff_mean=%.0f/%.0f eff_max=%.0f/%.0f ratio_mean=%.2f/%.2f "
             "adc_mean=%.0f/%.0f/%.0f/%.0f adc_max=%.0f/%.0f/%.0f/%.0f ferr_max=%.3f dev=%.2f..%.2f/%.2f..%.2f",
             phaseName(_phase),
             (millis() - _phaseStart) / 1000.0,
             _s,
             _sEst,
             _st.effSum[0] / n,
             _st.effSum[1] / n,
             _st.effMax[0],
             _st.effMax[1],
             _st.ratioSum[0] / n,
             _st.ratioSum[1] / n,
             _st.adcSum[0] / n,
             _st.adcSum[1] / n,
             _st.adcSum[2] / n,
             _st.adcSum[3] / n,
             _st.adcMax[0],
             _st.adcMax[1],
             _st.adcMax[2],
             _st.adcMax[3],
             _st.ferrMax,
             _st.n ? _st.devMin[0] : 0.0,
             _st.n ? _st.devMax[0] : 0.0,
             _st.n ? _st.devMin[1] : 0.0,
             _st.n ? _st.devMax[1] : 0.0);
    log_info(buf);
}

void DragTest::update() {
    if (!driving()) {
        return;
    }
    unsigned long now = millis();
    if (now - _lastCtl < CTL_MS) {
        return;
    }
    double dt = (now - _lastCtl) / 1000.0;
    _lastCtl  = now;
    if (dt > 0.1) {
        dt = 0.1;  // a stall: don't jump the setpoint
    }

    // Safety
    if (Maslow.calibration.getCurrentState() != READY_TO_CUT) {
        abort("state_changed");
        return;
    }
    if (now - _testStart > (unsigned long)(_p.maxS * 1000)) {
        abort("time_limit");
        return;
    }
    double adc[4];
    bool   over = false;
    for (int arm = 0; arm < ARM_COUNT; arm++) {
        adc[arm] = Maslow.axis[arm].getMotorCurrent();
        over     = over || adc[arm] > _p.maxAdc;
    }
    if (over) {
        if (++_overCount >= OVER_TICKS) {
            abort("over_current");
            return;
        }
    } else {
        _overCount = 0;
    }

    // Path setpoint
    bool phaseDone = false;
    if (_phase == Phase::Move) {
        _s        = std::min<double>(_s + _p.speed * dt, _p.distMm);
        phaseDone = _s >= _p.distMm;
    } else {
        phaseDone = now - _phaseStart >= (unsigned long)(_p.holdS * 1000);
    }

    // Pullers: the machine's position loop on the path setpoint.  `in` is how far each has reeled in
    // past its high-water mark this tick (never negative, so jitter and slips back out pay nothing out).
    double cmd[4] = {};
    double in[2];
    for (int i = 0; i < 2; i++) {
        int        arm  = _pullers[i];
        MotorUnit& axis = Maslow.axis[arm];
        axis.setTarget(pullerSetpoint(i, _s));
        cmd[arm] = axis.recomputePID();
        _eff[i] += (adc[arm] - _eff[i]) * dt / (EFF_TAU_S + dt);
        double reeled = _len0[arm] - axis.getPosition();
        in[i]         = std::max(0.0, reeled - _reeled[i]);
        _reeled[i] += in[i];
    }

    // Outfeeds: the target moves out by ratio x the partner's reel-in, and the position loop holds it there
    for (int i = 0; i < 2; i++) {
        double eff     = _p.diag ? _eff[i] : 0.5 * (_eff[0] + _eff[1]);
        double partner = _p.diag ? in[i] : 0.5 * (in[0] + in[1]);
        double e       = eff - _p.tension;
        _ratio[i]      = std::max(0.0, std::min(1 + e / _p.span, double(_p.rmax)));
        _target[i] += _ratio[i] * partner;
        MotorUnit& axis = Maslow.axis[_outfeeds[i]];
        axis.setTarget(_target[i]);
        cmd[_outfeeds[i]] = axis.recomputePID();
    }

    // Any motor off its target
    double ferrMax = 0;
    int    ferrArm = 0;
    for (int arm = 0; arm < ARM_COUNT; arm++) {
        double err = std::fabs(Maslow.axis[arm].getPositionError());
        if (err > ferrMax) {
            ferrMax = err;
            ferrArm = arm;
        }
    }
    if (ferrMax > _p.ferrMm) {
        if (_ferrSince == 0) {
            _ferrSince = now;
        } else if (now - _ferrSince > FERR_MS) {
            log_warn("TDRAG following error " << ARM_NAMES[ferrArm] << " " << Maslow.axis[ferrArm].getPositionError() << " mm");
            abort("following_error");
            return;
        }
    } else {
        _ferrSince = 0;
    }

    // Outfeeds against the geometry, for the log: + is longer than the path says (slack, or anchors off)
    _sEst = estimateProgress();
    for (int i = 0; i < 2; i++) {
        int arm = _outfeeds[i];
        _dev[i] = Maslow.axis[arm].getPosition() - (_len0[arm] + geom(arm, _sEst) - _geom0[arm]);
    }

    // Stats
    _st.n++;
    for (int i = 0; i < 2; i++) {
        _st.effSum[i] += _eff[i];
        _st.effMax[i] = std::max(_st.effMax[i], _eff[i]);
        _st.ratioSum[i] += _ratio[i];
        _st.devMin[i] = std::min(_st.devMin[i], _dev[i]);
        _st.devMax[i] = std::max(_st.devMax[i], _dev[i]);
    }
    for (int arm = 0; arm < ARM_COUNT; arm++) {
        _st.adcSum[arm] += adc[arm];
        _st.adcMax[arm] = std::max(_st.adcMax[arm], adc[arm]);
    }
    _st.ferrMax = std::max(_st.ferrMax, ferrMax);

    // Sample
    if (now - _lastSample >= _sampleMs && _n < MAX_SAMPLES) {
        _lastSample = now;
        Sample& smp = _samples[_n++];
        smp.t       = now - _testStart;
        smp.s       = int16_t(std::lround(_s * 100));
        smp.sEst    = int16_t(std::lround(_sEst * 100));
        for (int arm = 0; arm < ARM_COUNT; arm++) {
            smp.pos[arm] = int16_t(constrain(std::lround((Maslow.axis[arm].getPosition() - _len0[arm]) * 100), -32767L, 32767L));
            smp.cmd[arm] = int16_t(std::lround(cmd[arm]));
            smp.adc[arm] = uint16_t(std::lround(adc[arm]));
        }
        for (int i = 0; i < 2; i++) {
            smp.tgt[i]   = int16_t(constrain(std::lround((_target[i] - _len0[_outfeeds[i]]) * 100), -32767L, 32767L));
            smp.ratio[i] = int16_t(std::lround(_ratio[i] * 100));
            smp.dev[i]   = int16_t(constrain(std::lround(_dev[i] * 100), -32767L, 32767L));
        }
        smp.phase = uint8_t(_phase);
    }

    // A live line once a second, so a watcher sees it working before the printout
    if (now - _lastProgress >= PROGRESS_MS) {
        _lastProgress = now;
        char buf[260];
        snprintf(buf,
                 sizeof(buf),
                 "TDRAG p t=%.1f phase=%s s=%.1f s_est=%.1f eff=%.0f/%.0f ratio=%.2f/%.2f dev=%.2f/%.2f adc=%.0f/%.0f/%.0f/%.0f "
                 "len=%.2f/%.2f/%.2f/%.2f",
                 (now - _testStart) / 1000.0,
                 phaseName(_phase),
                 _s,
                 _sEst,
                 _eff[0],
                 _eff[1],
                 _ratio[0],
                 _ratio[1],
                 _dev[0],
                 _dev[1],
                 adc[_TL],
                 adc[_TR],
                 adc[_BL],
                 adc[_BR],
                 Maslow.axis[_TL].getPosition(),
                 Maslow.axis[_TR].getPosition(),
                 Maslow.axis[_BL].getPosition(),
                 Maslow.axis[_BR].getPosition());
        log_info(buf);
    }

    if (phaseDone) {
        endPhase();
        if (_phase == Phase::Move && _p.holdS > 0) {
            beginPhase(Phase::Hold);
        } else {
            haltDrive();
        }
    }
}

void DragTest::haltDrive() {
    for (int arm = 0; arm < ARM_COUNT; arm++) {
        Maslow.axis[arm].stop();
    }
    if (sys.state() == State::Homing) {
        sys.set_state(State::Idle);
    }
    char buf[160];
    snprintf(buf,
             sizeof(buf),
             "TDRAG %s s=%.2f s_est=%.2f pos=%.3f/%.3f/%.3f/%.3f",
             _halted ? "halted" : "finished",
             _s,
             _sEst,
             Maslow.axis[_TL].getPosition() - _len0[_TL],
             Maslow.axis[_TR].getPosition() - _len0[_TR],
             Maslow.axis[_BL].getPosition() - _len0[_BL],
             Maslow.axis[_BR].getPosition() - _len0[_BR]);
    log_info(buf);
    _phase      = Phase::Settle;
    _phaseStart = millis();
}

// The sled has moved, so set the planner to where the pullers say it got to along the path, with
// each belt at its geometric length there.  Without this the next jog would first pull the sled back
// to where the test started.  Not from all four encoders: stretch and frame flex make them disagree
// (run 1 put the planner 4 mm off that way).
void DragTest::resyncPlanner() {
    if (Maslow.calibration.getCurrentState() != READY_TO_CUT) {
        log_warn("TDRAG planner not resynced: Maslow state is no longer Ready To Cut");
        return;
    }
    double len[4];
    for (int arm = 0; arm < ARM_COUNT; arm++) {
        len[arm] = geom(arm, _sEst);
        Maslow.axis[arm].setTarget(len[arm]);
        set_steps(static_cast<axis_t>(arm), motor_pos_to_steps(len[arm], arm));  // A=TL, B=TR, C=BL, D=BR
    }
    gc_sync_position();
    plan_sync_position();
    float* mpos = get_mpos();
    char   buf[220];
    snprintf(buf,
             sizeof(buf),
             "TDRAG settled s_est=%.2f x=%.2f y=%.2f pos=%.3f/%.3f/%.3f/%.3f enc_minus_geom=%.3f/%.3f/%.3f/%.3f",
             _sEst,
             mpos[0],
             mpos[1],
             Maslow.axis[_TL].getPosition() - _len0[_TL],
             Maslow.axis[_TR].getPosition() - _len0[_TR],
             Maslow.axis[_BL].getPosition() - _len0[_BL],
             Maslow.axis[_BR].getPosition() - _len0[_BR],
             Maslow.axis[_TL].getPosition() - len[_TL],
             Maslow.axis[_TR].getPosition() - len[_TR],
             Maslow.axis[_BL].getPosition() - len[_BL],
             Maslow.axis[_BR].getPosition() - len[_BR]);
    log_info(buf);
}

void DragTest::service() {
    unsigned long now = millis();
    if (_phase == Phase::Settle) {
        if (now - _phaseStart < SETTLE_MS) {
            return;
        }
        resyncPlanner();
        log_info("TDRAG printing " << _n << " samples");
        _phase        = Phase::Dump;
        _dumpIdx      = 0;
        _lastDumpLine = now;
        return;
    }
    if (_phase != Phase::Dump || now - _lastDumpLine < DUMP_MS) {
        return;
    }
    _lastDumpLine = now;
    if (_dumpIdx >= _n) {
        log_info("TDRAG done samples=" << _n);
        freeSamples();
        _phase = Phase::Off;
        return;
    }
    // ltl..lbr are the belts' encoder lengths, so a sample's lengths and currents can be fitted
    // against anchor positions without the start line
    const Sample& smp = _samples[_dumpIdx++];
    char          buf[360];
    snprintf(buf,
             sizeof(buf),
             "TDRAG s t=%.3f ph=%s s=%.2f se=%.2f tl=%.2f tr=%.2f bl=%.2f br=%.2f ltl=%.2f ltr=%.2f lbl=%.2f lbr=%.2f "
             "ctl=%d ctr=%d cbl=%d cbr=%d atl=%u atr=%u abl=%u abr=%u o%s=%.2f o%s=%.2f r%s=%.2f r%s=%.2f d%s=%.2f d%s=%.2f",
             smp.t / 1000.0,
             phaseName(Phase(smp.phase)),
             smp.s / 100.0,
             smp.sEst / 100.0,
             smp.pos[_TL] / 100.0,
             smp.pos[_TR] / 100.0,
             smp.pos[_BL] / 100.0,
             smp.pos[_BR] / 100.0,
             _len0[_TL] + smp.pos[_TL] / 100.0,
             _len0[_TR] + smp.pos[_TR] / 100.0,
             _len0[_BL] + smp.pos[_BL] / 100.0,
             _len0[_BR] + smp.pos[_BR] / 100.0,
             smp.cmd[_TL],
             smp.cmd[_TR],
             smp.cmd[_BL],
             smp.cmd[_BR],
             smp.adc[_TL],
             smp.adc[_TR],
             smp.adc[_BL],
             smp.adc[_BR],
             ARM_NAMES[_outfeeds[0]],
             smp.tgt[0] / 100.0,
             ARM_NAMES[_outfeeds[1]],
             smp.tgt[1] / 100.0,
             ARM_NAMES[_outfeeds[0]],
             smp.ratio[0] / 100.0,
             ARM_NAMES[_outfeeds[1]],
             smp.ratio[1] / 100.0,
             ARM_NAMES[_outfeeds[0]],
             smp.dev[0] / 100.0,
             ARM_NAMES[_outfeeds[1]],
             smp.dev[1] / 100.0);
    log_info(buf);
}

void DragTest::freeSamples() {
    free(_samples);
    _samples = nullptr;
    _n       = 0;
}

void DragTest::abort(const char* reason) {
    if (!driving()) {
        return;  // the motors are already off; let the settle and printout finish
    }
    _halted = true;
    char buf[200];
    snprintf(buf,
             sizeof(buf),
             "TDRAG halt reason=%s phase=%s t_s=%.2f s=%.2f s_est=%.2f dev=%.2f/%.2f eff=%.0f/%.0f ratio=%.2f/%.2f",
             reason,
             phaseName(_phase),
             (millis() - _testStart) / 1000.0,
             _s,
             _sEst,
             _dev[0],
             _dev[1],
             _eff[0],
             _eff[1],
             _ratio[0],
             _ratio[1]);
    log_warn(buf);
    endPhase();
    haltDrive();
}
