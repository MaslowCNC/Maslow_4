// Copyright (c) 2020 Mitch Bradley
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file.

#include "Settings.h"
#include "Parameters.h"  // global_named_params

#define CRASH_TEST

#include "Machine/MachineConfig.h"
#include "Configuration/RuntimeSetting.h"
#include "Configuration/AfterParse.h"
#include "Configuration/Validator.h"
#include "Machine/Axes.h"
#include "Regexpr.h"
#include "WebUI/Authentication.h"
#include "Report.h"
#include "MotionControl.h"
#include "System.h"
#include "Limit.h"                // homingAxes
#include "SettingsDefinitions.h"  // build_info
#include "Protocol.h"             // LINE_BUFFER_SIZE
#include "Driver/heap.h"          // platform_max_free_block()
#include "UartChannel.h"          // UartChannel
#include "FileStream.h"           // FileStream()
#include "StartupLog.h"           // startupLog
#include "Driver/gpio_dump.h"     // gpio_dump()
#include <algorithm>              // std::sort
#include <esp_system.h>           // esp_reset_reason()
#include "Driver/backtrace.h"     // backtrace_get(), etc.
#include "FileCommands.h"         // make_file_commands()
#include "Job.h"                  // Job::active()
#include "Maslow/JobResume.h"  // JobResume::noteStop
#include "Maslow/Maslow.h"
#include "Maslow/Calibration.h"
#include "Maslow/BoardId.h"
#include "Maslow/BeltLog.h"

#include "FluidPath.h"
#include "HashFS.h"
#ifdef HEAPDIFF
#    include "HeapDiff.h"
#endif

#include <cstring>
#include <string_view>
#include <map>
#include <filesystem>

#include <Arduino.h>  // PIN_LED

// WG Readable and writable as guest
// WU Readable and writable as user and admin
// WA Readable as user and admin, writable as admin

static Error switchInchMM(const char* value, AuthenticationLevel auth_level, Channel& out);
static Error report_init_message_cmd(const char* value, AuthenticationLevel auth_level, Channel& out);

#ifdef ENABLE_AUTHENTICATION
// If authentication is disabled, auth_level will be LEVEL_ADMIN
static bool auth_failed(Word* w, std::string_view value, AuthenticationLevel auth_level) {
    permissions_t permissions = w->getPermissions();
    switch (auth_level) {
        case AuthenticationLevel::LEVEL_ADMIN:  // Admin can do anything
            return false;                       // Nothing is an Admin auth fail
        case AuthenticationLevel::LEVEL_GUEST:  // Guest can only access open settings
            return permissions != WG;           // Anything other than RG is Guest auth fail
        case AuthenticationLevel::LEVEL_USER:   // User is complicated...
            if (value.empty()) {                // User can read anything
                return false;                   // No read is a User auth fail
            }
            return permissions == WA;  // User cannot write WA
        default:
            return true;
    }
}
#else
static bool auth_failed(Word* w, std::string_view value, AuthenticationLevel auth_level) {
    return false;
}
#endif

// Replace GRBL realtime characters with the corresponding URI-style
// escape sequence.
static std::string uriEncodeGrblCharacters(const char* clear) {
    std::string escaped;
    char        c;
    while ((c = *clear++) != '\0') {
        switch (c) {
            case '%':  // The escape character itself
                escaped += "%25";
                break;
            case '!':  // Cmd::FeedHold
                escaped += "%21";
                break;
            case '?':  // Cmd::StatusReport
                escaped += "%3F";
                break;
            case '~':  // Cmd::CycleStart
                escaped += "%7E";
                break;
            default:
                escaped += c;
                break;
        }
    }
    return escaped;
}

// Replace URI-style escape sequences like %HH with the character
// corresponding to the hex number HH.  This works with any escaped
// characters, not only those that are special to Grbl
static std::string uriDecode(std::string_view s) {
    static std::string decoded;
    decoded.clear();
    char c;
    while (!s.empty()) {
        c = s.front();
        s.remove_prefix(1);
        if (c == '%') {
            if (s.length() < 2) {
                log_error("Bad % encoding - too short");
                goto done;
            }
            uint8_t esc;
            if (!string_util::from_hex(s.substr(0, 2), esc)) {
                log_error("Bad % encoding - not hex");
                goto done;
            }
            s.remove_prefix(2);
            c = (char)esc;
        }
        decoded += c;
    }
done:
    return decoded;
}

static void show_setting(const char* name, const char* value, const char* description, Channel& out) {
    LogStream s(out, "$");
    s << name << "=" << uriEncodeGrblCharacters(value);
    if (description) {
        s << "    ";
        s << description;
    }
}

void settings_restore(uint8_t restore_flag) {
    if (restore_flag & SettingsRestore::Wifi) {
        for (Setting* s : Setting::List) {
            if (s->getType() != WEBSET) {
                s->setDefault();
            }
        }
    }

    if (restore_flag & SettingsRestore::Defaults) {
        bool restore_startup = restore_flag & SettingsRestore::StartupLines;
        for (Setting* s : Setting::List) {
            if (!s->getDescription()) {
                const char* name = s->getName();
                if (restore_startup) {  // all settings get restored
                    s->setDefault();
                } else if ((strcmp(name, "Line0") != 0) && (strcmp(name, "Line1") != 0)) {  // non startup settings get restored
                    s->setDefault();
                }
            }
        }
        log_info("Settings reset done");
    }
    if (restore_flag & SettingsRestore::Parameters) {
        for (auto idx = CoordIndex::Begin; idx < CoordIndex::End; ++idx) {
            coords[idx]->setDefault();
        }
        coords[gc_state.modal.coord_select]->get(gc_state.coord_system);
        report_wco_counter = 0;  // force next report to include WCO
    }
    log_info("Position offsets reset done");
}

extern void make_settings();
extern void make_user_commands();

void settings_init() {
    // Initialize NVS - detects and recovers from corruption
    nvs.init();

    make_settings();
    make_file_commands();
}

static Error show_help(const char* value, AuthenticationLevel auth_level, Channel& out) {
    log_string(out, "HLP:$$ $+ $# $S $L $G $I $N $x=val $Nx=line $J=line $SLP $C $X $H $F $E=err ~ ! ? ctrl-x");
    return Error::Ok;
}

static Error report_gcode(const char* value, AuthenticationLevel auth_level, Channel& out) {
    report_gcode_modes(out);
    return Error::Ok;
}

static void show_settings(Channel& out, type_t type) {
    switchInchMM(NULL, AuthenticationLevel::LEVEL_ADMIN, out);  // Print Report/Inches

    for (Setting* s : Setting::List) {
        if (s->getType() == type && s->getGrblName()) {
            show_setting(s->getGrblName(), s->getCompatibleValue(), NULL, out);
        }
    }
}

static Error report_normal_settings(const char* value, AuthenticationLevel auth_level, Channel& out) {
    show_settings(out, GRBL);  // GRBL non-axis settings
    return Error::Ok;
}
static Error list_grbl_names(const char* value, AuthenticationLevel auth_level, Channel& out) {
    log_stream(out, "$13 => $Report/Inches");

    for (Setting* setting : Setting::List) {
        const char* gn = setting->getGrblName();
        if (gn) {
            log_stream(out, "$" << gn << " => $" << setting->getName());
        }
    }
    return Error::Ok;
}
static Error list_settings(const char* value, AuthenticationLevel auth_level, Channel& out) {
    for (Setting* s : Setting::List) {
        const char* displayValue = auth_failed(s, value, auth_level) ? "<Authentication required>" : s->getStringValue();
        if (s->getType() != PIN) {
            show_setting(s->getName(), displayValue, NULL, out);
        }
    }
    return Error::Ok;
}
static Error list_changed_settings(const char* value, AuthenticationLevel auth_level, Channel& out) {
    for (Setting* s : Setting::List) {
        const char* value = s->getStringValue();
        if (!auth_failed(s, value, auth_level) && strcmp(value, s->getDefaultString())) {
            if (s->getType() != PIN) {
                show_setting(s->getName(), value, NULL, out);
            }
        }
    }
    log_string(out, "(Passwords not shown)");
    return Error::Ok;
}
static Error list_commands(const char* value, AuthenticationLevel auth_level, Channel& out) {
    for (Command* cp : Command::List) {
        const char* name    = cp->getName();
        const char* oldName = cp->getGrblName();
        LogStream   s(out, "$");
        s << name;
        if (oldName) {
            s << " or $" << oldName;
        }
        const char* description = cp->getDescription();
        if (description) {
            s << " =" << description;
        }
    }
    return Error::Ok;
}
static Error toggle_check_mode(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (state_is(State::ConfigAlarm)) {
        return Error::ConfigurationInvalid;
    }

    // Perform reset when toggling off. Check g-code mode should only work when
    // idle and ready, regardless of alarm locks. This is mainly to keep things
    // simple and consistent.
    if (state_is(State::CheckMode)) {
        report_feedback_message(Message::Disabled);
        sys.set_abort(true);
        protocol_send_event(&rtResetEvent);
    } else {
        if (!state_is(State::Idle)) {
            return Error::IdleError;  // Requires no alarm mode.
        }
        set_state(State::CheckMode);
        report_feedback_message(Message::Enabled);
    }
    return Error::Ok;
}

static Error disable_alarm_lock(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (state_is(State::ConfigAlarm)) {
        return Error::ConfigurationInvalid;
    }

    // Clear any latched Maslow error or update-watchdog condition and turn the red LED off.
    // Those latches outlive the alarm state that raised them, so this runs before the
    // not-in-Alarm early return below: $X clears the red LED whether or not we are alarmed.
    Maslow.clearError();

    if (!state_is(State::Alarm)) {
        // Nothing is locked, so $X is a no-op.  In particular it must not run
        // the after_unlock macro while a job is running - that would nest a
        // macro job into the middle of the program.
        return Error::Ok;
    }
    if (config->_control->safety_door_ajar()) {
        send_alarm(ExecAlarm::StartupPin);
        return Error::CheckDoor;
    }
    Homing::set_all_axes_homed();
    config->_kinematics->releaseMotors(Axes::motorMask, Axes::hardLimitMask());
    report_feedback_message(Message::AlarmUnlock);
    set_state(State::Idle);

    config->_macros->_after_unlock.run(&out);
    return Error::Ok;
}
static Error report_ngc(const char* value, AuthenticationLevel auth_level, Channel& out) {
    report_ngc_parameters(out);
    return Error::Ok;
}
static Error msg_to_uart0(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (value && *value) {
        Channel* dest = allChannels.find("uart_channel0");
        if (dest) {
            log_msg_to(*dest, value);
        }
    }
    return Error::Ok;
}
static Error msg_to_uart1(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (value && config->_uart_channels[1] && config->_uart_channels[1]->uart() && config->_uart_channels[1]->uart()->configured()) {
        log_msg_to(*(config->_uart_channels[1]), value);
    } else if (value) {
        log_error_to(out, "uart_channel1 is not configured");
    }
    return Error::Ok;
}
static Error msg_to_channel(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (value && *value) {
        std::string_view rest(value);
        std::string_view first;
        if (string_util::split_prefix(rest, first, ',')) {
            auto channel = allChannels.find(first);
            if (channel) {
                log_msg_to(*channel, rest);
                return Error::Ok;
            } else {
                log_error("Invalid channel name " << first);
            }
        }
    } else {
        log_error("Missing channel name");
    }

    return Error::InvalidValue;
}
static Error cmd_log_msg(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (value && *value) {
        if (*value == '*') {
            log_msg(value + 1);
        } else {
            log_msg_to(out, value);
        }
    }
    return Error::Ok;
}
static Error cmd_log_error(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (value && *value) {
        if (*value == '*') {
            log_error(value + 1);
        } else {
            log_error_to(out, value);
        }
    }
    return Error::Ok;
}
static Error cmd_log_warn(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (value && *value) {
        if (*value == '*') {
            log_warn(value + 1);
        } else {
            log_warn_to(out, value);
        }
    }
    return Error::Ok;
}
static Error cmd_log_info(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (value && *value) {
        if (*value == '*') {
            log_info(value + 1);
        } else {
            log_info_to(out, value);
        }
    }
    return Error::Ok;
}
static Error cmd_log_debug(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (value && *value) {
        if (*value == '*') {
            log_debug(value + 1);
        } else {
            log_debug_to(out, value);
        }
    }
    return Error::Ok;
}
static Error cmd_log_verbose(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (value && *value) {
        if (*value == '*') {
            log_verbose(value + 1);
        } else {
            log_verbose_to(out, value);
        }
    }
    return Error::Ok;
}
static Error home(AxisMask axisMask, Channel& out) {
    // see if blocking control switches are active
    if (config->_control->pins_block_unlock()) {
        return Error::CheckStartupPins;
    }
    if (axisMask != Machine::Homing::AllCycles) {  // if not AllCycles we need to make sure the cycle is not prohibited
        // if there is a cycle it is the axis from $H<axis>
        auto n_axis = Axes::_numberAxis;
        for (axis_t axis = X_AXIS; axis < n_axis; axis++) {
            if (bitnum_is_true(axisMask, axis)) {
                auto axisConfig     = Axes::_axis[axis];
                auto homing         = axisConfig->_homing;
                auto homing_allowed = homing && homing->_allow_single_axis;
                if (!homing_allowed)
                    return Error::SingleAxisHoming;
            }
        }
    }

    if (state_is(State::ConfigAlarm)) {
        return Error::ConfigurationInvalid;
    }
    if (!Machine::Axes::homingMask) {
        return Error::SettingDisabled;
    }

    if (config->_control->safety_door_ajar()) {
        return Error::CheckDoor;  // Block if safety door is ajar.
    }

    Machine::Homing::run_cycles(axisMask);

    do {
        protocol_execute_realtime();
    } while (state_is(State::Homing));

    return Error::Ok;
}
static Error home_all(const char* value, AuthenticationLevel auth_level, Channel& out) {
    AxisMask requestedAxes = Machine::Homing::AllCycles;
    auto     retval        = Error::Ok;

    // value can be a list of cycle numbers like "21", which will run homing cycle 2 then cycle 1,
    // or a list of axis names like "XZ", which will home the X and Z axes simultaneously
    if (value && *value) {
        uint8_t    ndigits  = 0;
        const auto lenValue = strlen(value);
        for (int i = 0; i < lenValue; i++) {
            char cycleName = value[i];
            if (isdigit(cycleName)) {
                if (!Machine::Homing::axis_mask_from_cycle(cycleName - '0')) {
                    log_error("No axes for homing cycle " << cycleName);
                    return Error::InvalidValue;
                }
                ++ndigits;
            }
        }
        if (ndigits) {
            if (ndigits != lenValue) {
                log_error("Invalid homing cycle list");
                return Error::InvalidValue;
            } else {
                for (int i = 0; i < lenValue; i++) {
                    char cycleName = value[i];
                    requestedAxes  = Machine::Homing::axis_mask_from_cycle(cycleName - '0');
                    retval         = home(requestedAxes, out);
                    if (retval != Error::Ok) {
                        return retval;
                    }
                }
                return retval;
            }
        }
        if (!Axes::namesToMask(value, requestedAxes)) {
            return Error::InvalidValue;
        }
    }

    return home(requestedAxes, out);
}

static Error home_x(const char* value, AuthenticationLevel auth_level, Channel& out) {
    return home(bitnum_to_mask(X_AXIS), out);
}
static Error home_y(const char* value, AuthenticationLevel auth_level, Channel& out) {
    return home(bitnum_to_mask(Y_AXIS), out);
}
static Error home_z(const char* value, AuthenticationLevel auth_level, Channel& out) {
    return home(bitnum_to_mask(Z_AXIS), out);
}
static Error home_a(const char* value, AuthenticationLevel auth_level, Channel& out) {
    return home(bitnum_to_mask(A_AXIS), out);
}
static Error home_b(const char* value, AuthenticationLevel auth_level, Channel& out) {
    return home(bitnum_to_mask(B_AXIS), out);
}
static Error home_c(const char* value, AuthenticationLevel auth_level, Channel& out) {
    return home(bitnum_to_mask(C_AXIS), out);
}
static Error home_u(const char* value, AuthenticationLevel auth_level, Channel& out) {
    return home(bitnum_to_mask(U_AXIS), out);
}
static Error home_v(const char* value, AuthenticationLevel auth_level, Channel& out) {
    return home(bitnum_to_mask(V_AXIS), out);
}
static Error home_w(const char* value, AuthenticationLevel auth_level, Channel& out) {
    return home(bitnum_to_mask(W_AXIS), out);
}
static std::string limit_set(uint32_t mask) {
    std::string s;
    for (axis_t axis = X_AXIS; axis < MAX_N_AXIS; axis++) {
        s += bitnum_is_true(mask, Machine::Axes::motor_bit(axis, 0)) ? ::tolower(Machine::Axes::axisName(axis)[0]) : ' ';
    }
    for (axis_t axis = X_AXIS; axis < MAX_N_AXIS; axis++) {
        s += bitnum_is_true(mask, Machine::Axes::motor_bit(axis, 1)) ? toupper(Machine::Axes::axisName(axis)[0]) : ' ';
    }
    return s;
}
static Error show_limits(const char* value, AuthenticationLevel auth_level, Channel& out) {
    log_string(out, "Send ! to exit");
    log_stream(out, "Homing Axes : " << limit_set(Machine::Axes::homingMask));
    log_stream(out, "Limit Axes : " << limit_set(Machine::Axes::limitMask));
    log_string(out, "  PosLimitPins NegLimitPins Probe Toolsetter");

    const TickType_t interval = 500;
    TickType_t       limit    = xTaskGetTickCount();
    runLimitLoop              = true;
    do {
        TickType_t thisTime = xTaskGetTickCount();
        if (((long)(thisTime - limit)) > 0) {
            log_stream(out,
                       ": " << limit_set(Machine::Axes::posLimitMask) << " " << limit_set(Machine::Axes::negLimitMask)
                            << (config->_probe->probePin().get() ? " P" : "") << (config->_probe->toolsetterPin().get() ? " T" : ""));
            limit = thisTime + interval;
        }
        delay_ms(1);
        protocol_handle_events();
    } while (runLimitLoop);
    log_string(out, "");
    return Error::Ok;
}
static Error go_to_sleep(const char* value, AuthenticationLevel auth_level, Channel& out) {
    protocol_send_event(&sleepEvent);
    return Error::Ok;
}
static Error get_report_build_info(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (value && *value) {
        return Error::InvalidStatement;
    }
    report_build_info(build_info->get(), out);
    return Error::Ok;
}

const std::map<const char*, uint8_t, cmp_str> restoreCommands = {
    { "$", SettingsRestore::Defaults },   { "settings", SettingsRestore::Defaults },
    { "#", SettingsRestore::Parameters }, { "gcode", SettingsRestore::Parameters },
    { "*", SettingsRestore::All },        { "all", SettingsRestore::All },
    { "@", SettingsRestore::Wifi },       { "wifi", SettingsRestore::Wifi },
};
static Error restore_settings(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (value && *value) {
        auto it = restoreCommands.find(value);
        if (it == restoreCommands.end()) {
            return Error::InvalidStatement;
        }
        settings_restore(it->second);
        return Error::Ok;
    }
    return Error::InvalidStatement;
}

static Error showState(const char* value, AuthenticationLevel auth_level, Channel& out) {
    const char* name;
    const State state = sys.state();
    auto        it    = StateName.find(state);
    name              = it == StateName.end() ? "<invalid>" : it->second;

    log_stream(out, "State " << int(state) << " (" << name << ")");
    return Error::Ok;
}

static Error doJog(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (state_is(State::ConfigAlarm)) {
        return Error::ConfigurationInvalid;
    }

    // For jogging, you must give gc_execute_line() a line that
    // begins with $J=.  There are several ways we can get here,
    // including  $J, $J=xxx, [J]xxx.  For any form other than
    // $J without =, we reconstruct a $J= line for gc_execute_line().
    if (value && *value) {
        char jogLine[LINE_BUFFER_SIZE];
        strcpy(jogLine, "$J=");
        strcat(jogLine, value);
        return gc_execute_line(jogLine);
    } else {
        return Error::InvalidStatement;
    }
}

static Error listAlarms(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (state_is(State::ConfigAlarm)) {
        log_string(out, "Configuration alarm is active. Check the boot messages for 'ERR'.");
    } else if (state_is(State::Alarm)) {
        log_stream(out, "Active alarm: " << int(lastAlarm) << " (" << alarmString(lastAlarm) << ")");
    }
    if (value && *value) {
        uint32_t alarmNumber;
        if (!string_util::from_decimal(value, alarmNumber)) {
            log_stream(out, "Malformed alarm number: " << value);
            return Error::InvalidValue;
        }
        const char* alarmName = alarmString(static_cast<ExecAlarm>(alarmNumber));
        if (alarmName) {
            log_stream(out, alarmNumber << ": " << alarmName);
            return Error::Ok;
        } else {
            log_stream(out, "Unknown alarm number: " << alarmNumber);
            return Error::InvalidValue;
        }
    }

    for (auto it = AlarmNames.begin(); it != AlarmNames.end(); it++) {
        log_stream(out, static_cast<int>(it->first) << ": " << it->second);
    }
    return Error::Ok;
}

const char* errorString(Error errorNumber) {
    auto it = ErrorNames.find(errorNumber);
    return it == ErrorNames.end() ? NULL : it->second;
}

static Error listErrors(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (value && *value) {
        uint32_t errorNumber;
        if (!string_util::from_decimal(value, errorNumber)) {
            log_stream(out, "Malformed error number: " << value);
            return Error::InvalidValue;
        }
        const char* errorName = errorString(static_cast<Error>(errorNumber));
        if (errorName) {
            log_stream(out, errorNumber << ": " << errorName);
            return Error::Ok;
        } else {
            log_stream(out, "Unknown error number: " << errorNumber);
            return Error::InvalidValue;
        }
    }

    for (auto it = ErrorNames.begin(); it != ErrorNames.end(); it++) {
        log_stream(out, static_cast<int>(it->first) << ": " << it->second);
    }
    return Error::Ok;
}

static Error motor_control(const char* value, bool disable) {
    if (state_is(State::ConfigAlarm)) {
        return Error::ConfigurationInvalid;
    }

    while (value && isspace(*value)) {
        ++value;
    }
    if (!value || *value == '\0') {
        log_info((disable ? "Dis" : "En") << "abling all motors");
        Axes::set_disable(disable, true);
        return Error::Ok;
    }

    auto axes = config->_axes;

    if (axes->_sharedStepperDisable.defined()) {
        log_error("Cannot " << (disable ? "dis" : "en") << "able individual axes with a shared disable pin");
        return Error::InvalidStatement;
    }

    axis_t axis = Machine::Axes::axisNum(value);
    if (axis == INVALID_AXIS) {
        return Error::InvalidValue;
    }
    log_info((disable ? "Dis" : "En") << "abling " << value << " motors");

    if (axis == INVALID_AXIS || axis >= axes->_numberAxis || axes->_axis[axis] == nullptr) {
        return Error::InvalidValue;
    }
    axes->set_disable(axis, disable, true);
    return Error::Ok;
}
static Error motor_disable(const char* value, AuthenticationLevel auth_level, Channel& out) {
    return motor_control(value, true);
}

static Error motor_enable(const char* value, AuthenticationLevel auth_level, Channel& out) {
    return motor_control(value, false);
}

static Error motors_init(const char* value, AuthenticationLevel auth_level, Channel& out) {
    Axes::config_motors();
    return Error::Ok;
}

static Error macros_run(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (value && *value) {
        size_t macro_num = (*value) - '0';

        auto ok = config->_macros->_macro[macro_num].run(&out);
        return ok ? Error::Ok : Error::NumberRange;
    }
    log_error("$Macros/Run requires a macro number argument");
    return Error::InvalidStatement;
}

static Error dump_config(const char* value, AuthenticationLevel auth_level, Channel& out) {
    Channel* ss;
    if (value && *value) {
        // Use a file on the local file system unless there is an explicit prefix like /sd/
        std::error_code ec;

        try {
            //            ss = new FileStream(std::string(value), "", "w");
            ss = new FileStream(value, "w", LocalFS);
        } catch (Error err) { return err; }
    } else {
        ss = &out;
    }
    try {
        Configuration::Generator generator(*ss);
        config->group(generator);
    } catch (std::exception& ex) { log_info("Config dump error: " << ex.what()); }
    if (value && *value) {
        drain_messages();
        delete ss;
    }
    return Error::Ok;
}

static Error report_init_message_cmd(const char* value, AuthenticationLevel auth_level, Channel& out) {
    report_init_message(out);

    return Error::Ok;
}

static Error switchInchMM(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (value && *value) {
        config->_reportInches = ((value[0] == '1') ? true : false);
    } else {
        log_stream(out, "$13=" << (config->_reportInches ? "1" : "0"));
    }

    return Error::Ok;
}

static Error showChannelInfo(const char* value, AuthenticationLevel auth_level, Channel& out) {
    allChannels.listChannels(out);
    return Error::Ok;
}

static Error showStartupLog(const char* value, AuthenticationLevel auth_level, Channel& out) {
    StartupLog::dump(out);
    return Error::Ok;
}

static Error showBacktrace(const char* value, AuthenticationLevel auth_level, Channel& out) {
    backtrace_t bt;
    if (!backtrace_get(&bt)) {
        log_stream(out, "No saved backtrace from a previous crash");
        return Error::Ok;
    }
    log_stream(out, "Backtrace from previous crash:");
    log_stream(out, "  PC:       0x" << String(bt.pc, HEX).c_str());
    log_stream(out, "  ExcCause: " << bt.exccause);
    if (bt.excvaddr) {
        log_stream(out, "  ExcVAddr: 0x" << String(bt.excvaddr, HEX).c_str());
    }
    // Output in the standard ESP32 Backtrace format for the stack trace decoder
    String btLine = "Backtrace:";
    for (size_t i = 0; i < bt.num_addresses; i++) {
        btLine += " 0x" + String(bt.addresses[i], HEX) + ":0x00000000";
    }
    log_stream(out, btLine.c_str());
    return Error::Ok;
}

#if __has_include("esp_core_dump.h")
#    include "esp_core_dump.h"
#endif

// The framework writes an ELF core dump to the coredump partition on a panic, and OTA flashing
// leaves it in place.  Print its summary so a panic can be decoded without USB access:
// xtensa-esp32s3-elf-addr2line -e firmware.elf <PCs> against the build that crashed.
static Error showCoredump(const char* value, AuthenticationLevel auth_level, Channel& out) {
#if CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH && CONFIG_ESP_COREDUMP_DATA_FORMAT_ELF
    if (esp_core_dump_image_check() != ESP_OK) {
        log_stream(out, "No valid core dump in flash");
        return Error::Ok;
    }
    auto* summary = new esp_core_dump_summary_t;
    if (esp_core_dump_get_summary(summary) != ESP_OK) {
        delete summary;
        log_stream(out, "Core dump summary could not be read");
        return Error::Ok;
    }
    log_stream(out, "Core dump from previous panic:");
    log_stream(out, "  Task:     " << summary->exc_task);
    log_stream(out, "  PC:       0x" << String(summary->exc_pc, HEX).c_str());
    log_stream(out, "  ExcCause: " << summary->ex_info.exc_cause);
    log_stream(out, "  ExcVAddr: 0x" << String(summary->ex_info.exc_vaddr, HEX).c_str());
    log_stream(out, "  ELF SHA:  " << reinterpret_cast<const char*>(summary->app_elf_sha256));
    String btLine = "Backtrace:";
    for (uint32_t i = 0; i < summary->exc_bt_info.depth && i < 16; i++) {
        btLine += " 0x" + String(summary->exc_bt_info.bt[i], HEX);
    }
    if (summary->exc_bt_info.corrupted) {
        btLine += " (corrupted)";
    }
    log_stream(out, btLine.c_str());
    String regs = "Registers:";
    for (int i = 0; i < 16; i++) {
        regs += " a" + String(i) + "=0x" + String(summary->ex_info.exc_a[i], HEX);
    }
    log_stream(out, regs.c_str());
    delete summary;
#else
    log_stream(out, "Core dumps to flash are not enabled in this build");
#endif
    return Error::Ok;
}

#ifdef CRASH_TEST
static Error forceCrash(const char* value, AuthenticationLevel auth_level, Channel& out) {
    log_stream(out, "Forcing crash by writing to address 0");
    delay_ms(100);  // Let the message flush
    *(volatile int*)0 = 0;
    return Error::Ok;  // Never reached
}
#endif

static Error showGPIOs(const char* value, AuthenticationLevel auth_level, Channel& out) {
    gpio_dump(out);
    return Error::Ok;
}

#include "UartTypes.h"

static Error uartPassthrough(const char* value, AuthenticationLevel auth_level, Channel& out) {
    uint32_t    timeout = 2000;
    std::string uart_name("auto");
    objnum_t    uart_num;

    if (value && *value) {
        std::string_view rest(value);
        std::string_view first;
        while (string_util::split_prefix(rest, first, ',')) {
            if (string_util::equal_ignore_case(first, "auto")) {
                uart_name = "auto";
            } else if (!first.empty() && ::tolower(first.back()) == 's') {
                first.remove_suffix(1);
                if (!string_util::from_decimal(first, timeout)) {
                    log_error_to(out, "Invalid timeout number");
                    return Error::InvalidValue;
                }
                timeout *= 1000;
            } else {
                uart_name = first;
            }
        }
    }
    Uart* downstream_uart = nullptr;
    if (uart_name == "auto") {
        // Find a UART device with a non-empty passthrough_baud config item
        for (uart_num = 1; uart_num < MAX_N_UARTS; ++uart_num) {
            downstream_uart = config->_uarts[uart_num];
            if (downstream_uart) {
                if (downstream_uart->_passthrough_baud != 0) {
                    break;
                }
            }
        }
        if (uart_num == MAX_N_UARTS) {
            log_error_to(out, "No uart has passthrough_baud configured");
            return Error::InvalidValue;
        }
    } else {
        // Find a UART device that matches the name
        for (uart_num = 1; uart_num < MAX_N_UARTS; ++uart_num) {
            downstream_uart = config->_uarts[uart_num];
            if (downstream_uart) {
                if (downstream_uart->name() == uart_name) {
                    if (downstream_uart->_passthrough_baud == 0) {
                        log_error_to(out, uart_name << " does not have passthrough_baud configured");
                        return Error::InvalidValue;
                    } else {
                        break;
                    }
                }
            }
        }
        if (uart_num == MAX_N_UARTS) {
            log_error_to(out, uart_name << " does not exist");
            return Error::InvalidValue;
        }
    }

    if (!downstream_uart || !downstream_uart->configured()) {
        log_error_to(out, "Selected UART is not configured");
        return Error::InvalidValue;
    }

    out.pause();  // Stop input polling on the upstream channel

    UartChannel* channel = nullptr;
    for (size_t n = 0; (channel = config->_uart_channels[n]) != nullptr; ++n) {
        if (channel->uart_num() == uart_num) {
            break;
        }
        channel = nullptr;  // Leave channel null if not found
    }

    if (channel) {
        channel->pause();
    }
    downstream_uart->enterPassthrough();

    const int buflen = 256;
    uint8_t   buffer[buflen];

    TickType_t last_ticks = xTaskGetTickCount();

    while (xTaskGetTickCount() - last_ticks < timeout) {
        size_t len;
        len = out.timedReadBytes((char*)buffer, buflen, 10);
        if (len > 0) {
            last_ticks = xTaskGetTickCount();
            downstream_uart->write(buffer, len);
        }
        len = downstream_uart->timedReadBytes((char*)buffer, buflen, 10);
        if (len > 0) {
            last_ticks = xTaskGetTickCount();
            out.write(buffer, len);
        }
    }

    downstream_uart->exitPassthrough();
    if (channel) {
        channel->resume();
    }
    out.resume();
    return Error::Ok;
}

std::map<std::string, Pin*> pins;

static Error setGPIOInput(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (pins.find(value) == pins.end()) {
        Pin* thePin = new Pin(Pin::create(value));
        pins[value] = thePin;
    }

    pins[value]->setAttr(Pin::Attr::Input);
    log_info("Pin " << value << " set to input");

    return Error::Ok;
}

static Error setGPIOOutput(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (pins.find(value) == pins.end()) {
        Pin* thePin = new Pin(Pin::create(value));
        pins[value] = thePin;
    }

    pins[value]->setAttr(Pin::Attr::Output);
    log_info("Pin " << value << " set to output");

    return Error::Ok;
}

static Error readGPIO(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (pins.find(value) == pins.end()) {
        Pin* thePin = new Pin(Pin::create(value));
        pins[value] = thePin;
        thePin->setAttr(Pin::Attr::Input);
    }

    const auto v = pins[value]->read() ? "on" : "off";
    log_info("Pin " << value << " reads " << v);

    return Error::Ok;
}

static Error writeGPIOOn(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (pins.find(value) == pins.end()) {
        Pin* thePin = new Pin(Pin::create(value));
        pins[value] = thePin;
        thePin->setAttr(Pin::Attr::Output);
    }

    pins[value]->synchronousWrite(true);
    log_info("Pin " << value << " is on");

    return Error::Ok;
}

static Error writeGPIOOff(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (pins.find(value) == pins.end()) {
        Pin* thePin = new Pin(Pin::create(value));
        pins[value] = thePin;
        thePin->setAttr(Pin::Attr::Output);
    }

    pins[value]->synchronousWrite(0);
    log_info("Pin " << value << " is off");

    return Error::Ok;
}

static Error setReportInterval(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (value && *value) {
        uint32_t intValue;

        if (!string_util::from_decimal(value, intValue)) {
            return Error::BadNumberFormat;
        }

        uint32_t actual = out.setReportInterval(intValue);
        if (actual) {
            log_info(out.name() << " auto report interval set to " << actual << " ms");
        } else {
            log_info(out.name() << " auto reporting turned off");
        }

        // Send a full status report immediately so the client has all the data
        out.notifyWco();
        out.notifyOvr();

        return Error::Ok;
    }

    uint32_t actual = out.getReportInterval();
    if (actual) {
        log_info_to(out, out.name() << " auto report interval is " << actual << " ms");
    } else {
        log_info_to(out, out.name() << " auto reporting is off");
    }
    return Error::Ok;
}

static Error sendAlarm(const char* value, AuthenticationLevel auth_level, Channel& out) {
    int32_t   intValue = value ? atoi(value) : 0;
    ExecAlarm alarm    = static_cast<ExecAlarm>(intValue);
    log_debug("Sending alarm " << intValue << " " << alarmString(alarm));
    send_alarm(alarm);
    return Error::Ok;
}

static Error showHeap(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (size_t maxBlock = platform_max_free_block()) {
        log_info("Heap free: " << xPortGetFreeHeapSize() << " min: " << heapLowWater << " max block: " << (unsigned)maxBlock
                               << " min max block: " << maxBlockLowWater);
    } else {
        log_info("Heap free: " << xPortGetFreeHeapSize() << " min: " << heapLowWater);
    }
    return Error::Ok;
}

// Report the smallest amount of stack each task has ever had left.  The point
// is sizing: a task that has never dropped below, say, 7 KB free is carrying
// 7 KB it does not need, and on this board internal DRAM is the scarce
// resource.  Run the machine through everything that matters - retract, home,
// a real cut, WebUI under load - before trusting the numbers, because these
// are high-water marks and a code path you have not exercised will not appear.
static const char* resetReasonName(esp_reset_reason_t r) {
    switch (r) {
        case ESP_RST_POWERON:  return "power-on";
        case ESP_RST_EXT:      return "external pin";
        case ESP_RST_SW:       return "software restart";
        case ESP_RST_PANIC:    return "PANIC (exception or abort)";
        case ESP_RST_INT_WDT:  return "INTERRUPT WATCHDOG";
        case ESP_RST_TASK_WDT: return "TASK WATCHDOG";
        case ESP_RST_WDT:      return "other watchdog";
        case ESP_RST_DEEPSLEEP: return "deep sleep wake";
        case ESP_RST_BROWNOUT: return "BROWNOUT (supply voltage sagged)";
        case ESP_RST_SDIO:     return "SDIO";
        default:               return "unknown";
    }
}

static Error showTasks(const char* value, AuthenticationLevel auth_level, Channel& out) {
    // Why the board last restarted.  A panic leaves a core dump; a brownout or
    // watchdog does not, so without this a reset with an empty coredump
    // partition is indistinguishable from "it never reset at all".
    log_info("Last reset: " << resetReasonName(esp_reset_reason()) << ", up " << (millis() / 1000) << " s");

    UBaseType_t count = uxTaskGetNumberOfTasks();

    // Deliberately not on the caller's stack: this runs from a channel task and
    // the array is ~1 KB.  With the PSRAM threshold lowered this lands in PSRAM.
    TaskStatus_t* tasks = static_cast<TaskStatus_t*>(malloc(count * sizeof(TaskStatus_t)));
    if (!tasks) {
        log_error("Not enough memory to list tasks");
        return Error::Ok;
    }
    count = uxTaskGetSystemState(tasks, count, nullptr);

    // Biggest reclaim opportunity first
    std::sort(tasks, tasks + count, [](const TaskStatus_t& a, const TaskStatus_t& b) {
        return a.usStackHighWaterMark > b.usStackHighWaterMark;
    });

    log_info("Task stack headroom (min free bytes ever, high-water):");
    uint32_t total = 0;
    for (UBaseType_t i = 0; i < count; i++) {
        const TaskStatus_t& ts = tasks[i];
        total += ts.usStackHighWaterMark;
        std::string core;
#if ( configTASKLIST_INCLUDE_COREID == 1 )
        core = ts.xCoreID == tskNO_AFFINITY ? "any" : std::to_string(ts.xCoreID);
#else
        core = "?";
#endif
        log_info("  " << ts.pcTaskName << " prio " << (unsigned)ts.uxCurrentPriority << " core " << core
                      << " min free " << (unsigned)ts.usStackHighWaterMark);
    }
    log_info("  " << (unsigned)count << " tasks, " << total << " bytes of stack never used");
    free(tasks);
    return Error::Ok;
}

static Error list_parameters(const char* value, AuthenticationLevel auth_level, Channel& out) {
    list_global_params(out);
    list_local_params(out);
    return Error::Ok;
}

// Maslow: fake responses for the classic Grbl $30/$32 queries that some senders issue
static Error fakeMaxSpindleSpeed(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (!value) {
        log_stream(out, "$30=" << spindle->maxSpeed());
    }
    return Error::Ok;
}

static Error fakeLaserMode(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (!value) {
        log_stream(out, "$32=" << (spindle->isRateAdjusted() ? "1" : "0"));
    }
    return Error::Ok;
}

/*
              //////////  Maslow-specific user cmd functions  //////////////
*/

static Error maslow_diag(const char* value, AuthenticationLevel auth_level, Channel& out) {
    log_info("Maslow diagnostics:");
    log_info("  sys.state() = " << (int)sys.state() << "   initialized = " << (Maslow.initialized ? "yes" : "NO")
                                << "   using_default_config = " << (Maslow.using_default_config ? "YES" : "no"));
    log_info("  update() calls = " << Maslow.updateCount << "   home() calls = " << Maslow.homeCallCount);
    log_info("  motion blocked = " << (Maslow.motionBlocked() ? "YES" : "no")
                                   << (Maslow.motionBlocked() ? ("  reason: " + Maslow.motionBlockedReason()).c_str() : ""));
    Maslow.calibration.printDiagnostics();
    for (int arm = 0; arm < 4; arm++) {
        log_info("  axis " << arm << " position " << Maslow.axis[arm].getPosition() << " current "
                           << Maslow.axis[arm].getMotorCurrent());
    }
    return Error::Ok;
}

// GPIO18, the Top Left current sense, is ADC2_CH7 - the only one of the four not on ADC1.
// readCurrent() currently refuses to convert on ADC2 and hands back a stale value, so
// motor_test() never sees current on TL, runs its full 100 ms pulse (the visible belt
// twitch at every boot) and then reports "Motor not found on Top Left".  Report what a
// real conversion does on each channel so that guard can be judged against the hardware.
// $MBENCH=<arm>,<pwm>,<ms>  Bench test of one belt motor, open loop, no encoder needed.
// arm = TL|TR|BL|BR, pwm = -1023..1023 (raw duty, sign = direction), ms = 20..3000.
// An optional 4th field of 1 sends pwm through the normal supply-scaled path instead.
static Error maslow_bench(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (!value) {
        log_info("Usage: $MBENCH=<TL|TR|BL|BR>,<pwm -1023..1023>,<ms 20..3000>");
        return Error::InvalidValue;
    }
    if (sys.state() != State::Idle && sys.state() != State::Alarm) {
        return Error::IdleError;
    }
    char arm[3] = {};
    int  pwm = 0, ms = 0, scaled = 0;
    if (sscanf(value, "%2[A-Za-z],%d,%d,%d", arm, &pwm, &ms, &scaled) < 3 || abs(pwm) > 1023 || ms < 20 || ms > 3000) {
        log_info("Usage: $MBENCH=<TL|TR|BL|BR>,<pwm -1023..1023>,<ms 20..3000>[,1 = supply-scaled]");
        return Error::InvalidValue;
    }
    int idx = strcasecmp(arm, "TL") == 0 ? _TL : strcasecmp(arm, "TR") == 0 ? _TR : strcasecmp(arm, "BL") == 0 ? _BL : strcasecmp(arm, "BR") == 0 ? _BR : -1;
    if (idx < 0) {
        return Error::InvalidValue;
    }
    Maslow.axis[idx].benchRun(pwm, ms, scaled == 1);
    return Error::Ok;
}

static Error maslow_adc_diag(const char* value, AuthenticationLevel auth_level, Channel& out) {
    static const char* names[4] = { "Top Left", "Top Right", "Bottom Left", "Bottom Right" };
    log_info("ADC current-sense probe:");
    for (int arm = 0; arm < 4; arm++) {
        int  unit, channel, raw, err, viaArduino;
        bool valid;
        Maslow.axis[arm].probeADC(unit, channel, valid, raw, err, viaArduino);
        log_info("  " << names[arm] << ": ADC" << (unit + 1) << "_CH" << channel << "  configured = "
                      << (valid ? "yes" : "NO") << "  oneshot = " << esp_err_to_name((esp_err_t)err) << " raw " << raw
                      << "   analogRead = " << viaArduino);
    }
    return Error::Ok;
}

// A latched error or a fired watchdog makes Maslow_::update() return before the motion
// state machine, so a command that only sets the state is accepted and then never acts on.
// That is how a failed motor test at startup turns "Retract All" into a silent hang in
// <Home>.  Refuse the command up front and say what is wrong instead.
static bool maslow_motion_blocked(Channel& out) {
    if (!Maslow.motionBlocked()) {
        return false;
    }
    log_error("Motion is disabled: " << Maslow.motionBlockedReason().c_str());
    return true;
}

static Error maslow_retract_ALL(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (Maslow.using_default_config) {
        return Error::ConfigurationInvalid;
    }
    if (maslow_motion_blocked(out)) {
        return Error::SystemGcLock;
    }
    sys.set_state(State::Homing);
    log_info("Retracting all belts");
    Maslow.calibration.requestStateChange(RETRACTING);
    return Error::Ok;
}
static Error maslow_extend_ALL(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (Maslow.using_default_config) {
        return Error::ConfigurationInvalid;
    }
    if (maslow_motion_blocked(out)) {
        return Error::SystemGcLock;
    }
    sys.set_state(State::Homing);
    log_info("Extending all belts");
    Maslow.calibration.requestStateChange(EXTENDING);
    return Error::Ok;
}
// $EXTDONE: the user has attached all four belts. Ends Extend where the belts are (EXTENDEDOUT), which is
// how Extend ends when Maslow_Extend_Dist is 0, and finishes it early otherwise. Ok if it already ended.
static Error maslow_extend_done(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (Maslow.using_default_config) {
        return Error::ConfigurationInvalid;
    }
    Maslow.resetUpdateWatchdog();
    return Maslow.calibration.finishExtending() ? Error::Ok : Error::InvalidStatement;
}
static Error maslow_stop(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (Maslow.using_default_config) {
        return Error::ConfigurationInvalid;
    }
    // Reset the update watchdog before each operation that can block on the
    // AllChannels mutex (stopJob, Maslow.stop).  The polling task on Core 0
    // may hold that mutex while flushing the WebSocket TX buffer; without
    // these resets the 100 ms watchdog can fire and set State::Alarm.
    Maslow.resetUpdateWatchdog();
    if (!state_is(State::Alarm)) {
        JobResume::noteStop();  // a job still running (no 0x18 before this $STOP) can be resumed
    }
    rtStopFromHold = false;  // this is the stop; a request still pending from a hold is done
    rtMaslowStop   = false;
    Maslow.stopMotors();   // Stop XY belt motors immediately
    Maslow.stopSpindle();  // Stop means everything: a running spindle would carry on into the next job
    Maslow.haltMotion();   // Stop means stop: Z stays where it is (resuming a job raises it first)
    Maslow.resetUpdateWatchdog();
    sys.set_state(State::Idle);
    // Explicitly save current belt and Z positions to NVS before cleanup.
    // The automatic save in Maslow.update() only fires when the belts stop being
    // held (a jog, move or job ends) inside the update() loop, and update() is not called
    // inside maslow_stop(), so the auto-save would only happen on the next
    // protocol_execute_realtime() cycle — after Maslow.stop() has already run.
    // Saving here guarantees positions are always persisted.
    Maslow.saveZPos();
    Maslow.saveBeltPositions();
    Maslow.calibration.stopFindingAnchors();    // leave CALIBRATION_IN_PROGRESS for EXTENDEDOUT (anchors unchanged)
    Maslow.calibration.stopReleasingTension();  // leave RELEASE_TENSION as a finished release would
    Maslow.calibration.stopTakingSlack();  // leave TAKING_SLACK (EXTENDEDOUT saves the belts itself)
    Maslow.calibration.stopRetracting();   // leave RETRACTING (the belt lengths are unknown)
    Maslow.calibration.stopExtending();    // leave EXTENDING for EXTENDEDOUT (the belt lengths are known)
    Maslow.stop();  // Complete cleanup (calibration state, arm reset, etc.)
    return Error::Ok;
}
static Error maslow_telemetry_dump(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (!value || !*value) {
        value = std::string(MASLOW_TELEM_FILE).c_str();
    }
    // TODO: only call if the file exists
    Maslow.dump_telemetry(value);
    return Error::Ok;
}
static Error maslow_telemetry_set(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (!value || !*value) {
        // if no value, then toggle telem
        Maslow.set_telemetry(!Maslow.telemetry_enabled);
    } else {
        Maslow.set_telemetry(*value == '1');
    }
    log_info("M4 telmetry set to " << (Maslow.telemetry_enabled ? "on" : "off"));
    return Error::Ok;
}

// Belt position control gains, for tuning without a reflash.  Not saved: a reboot restores the
// defaults.  $BPID logs them; $BPID=P300 I0 D0 V0 B0 M300 F75 T10 sets any of them (see
// MotorUnit::Control): P, I, D gains, V velocity feed-forward, B bias toward reeling in, M limit on
// the I term, F PWM floor, T velocity filter in ms.  Changes are refused while the belts are moving.
static void log_belt_pid() {
    const auto& c = MotorUnit::control;
    log_info("Belt PID: P" << c.p << " I" << c.i << " D" << c.d << " V" << c.v << " B" << c.bias << " M" << c.iMax << " F" << c.floor << " T" << c.tauMs
                            << " S" << c.split);
    if (c.split > 0 && c.i > 0) {
        auto& a = Maslow.axis;
        log_info("Belt PID learned (PWM paying out / reeling in): TL " << a[_TL].learnedI(0) << " / " << a[_TL].learnedI(1) << ", TR "
                                                                        << a[_TR].learnedI(0) << " / " << a[_TR].learnedI(1) << ", BL "
                                                                        << a[_BL].learnedI(0) << " / " << a[_BL].learnedI(1) << ", BR "
                                                                        << a[_BR].learnedI(0) << " / " << a[_BR].learnedI(1));
    }
}

static bool beltsMoving() {
    return state_is(State::Cycle) || state_is(State::Jog) || state_is(State::Hold) || Job::active();
}

static Error maslow_belt_pid(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (value && *value) {
        if (beltsMoving()) {
            return Error::IdleError;
        }
        MotorUnit::Control c = MotorUnit::control;
        const char*        p = value;
        while (*p) {
            if (*p == ' ' || *p == ',') {
                p++;
                continue;
            }
            char   key = toupper(*p++);
            char*  end;
            double v = strtod(p, &end);
            if (end == p || !std::isfinite(v) || v < 0) {
                return Error::BadNumberFormat;
            }
            p = end;
            switch (key) {
                case 'P':
                    c.p = v;
                    break;
                case 'I':
                    c.i = v;
                    break;
                case 'D':
                    c.d = v;
                    break;
                case 'V':
                    c.v = v;
                    break;
                case 'B':
                    if (v > 300) {
                        return Error::InvalidValue;
                    }
                    c.bias = v;
                    break;
                case 'M':
                    c.iMax = std::min(v, 1023.0);
                    break;
                case 'F':
                    if (v > 300) {
                        return Error::InvalidValue;
                    }
                    c.floor = int(v);
                    break;
                case 'T':
                    if (v < 1 || v > 200) {
                        return Error::InvalidValue;
                    }
                    c.tauMs = v;
                    break;
                case 'S':
                    if (v > 50) {
                        return Error::InvalidValue;
                    }
                    c.split = v;
                    break;
                default:
                    return Error::InvalidValue;
            }
        }
        MotorUnit::control = c;
        for (int arm = _TL; arm < ARM_COUNT; arm++) {
            Maslow.axis[arm].resetPID();
        }
    }
    log_belt_pid();
    return Error::Ok;
}

// Debug capture of the belt loop at every encoder read (BeltLog.h).  $BLOG=<seconds> makes room and
// records from the next belt motion until full; $BLOG=save writes it to beltlog.csv on the SD card;
// $BLOG=off frees it; $BLOG logs how far it got.
static Error maslow_belt_log(const char* value, AuthenticationLevel auth_level, Channel& out) {
    std::string why;
    if (value && *value) {
        if (beltsMoving()) {
            return Error::IdleError;
        }
        if (strcasecmp(value, "off") == 0) {
            BeltLog::stop();
        } else if (strcasecmp(value, "save") == 0) {
            if (!BeltLog::save("beltlog.csv", why)) {
                log_warn("Belt log not saved: " << why.c_str());
                return Error::FsFailedCreateFile;
            }
            log_info("Belt log saved: " << BeltLog::count() << " samples in /sd/beltlog.csv");
            return Error::Ok;
        } else {
            char*  end;
            double seconds = strtod(value, &end);
            if (end == value || *end || !(seconds > 0) || seconds > 600) {
                return Error::BadNumberFormat;
            }
            if (!BeltLog::start(seconds, why)) {
                log_warn("Belt log not started: " << why.c_str());
                return Error::InvalidValue;
            }
        }
    }
    log_info("Belt log: " << BeltLog::count() << " of " << BeltLog::capacity() << " samples");
    return Error::Ok;
}

//Get the machine's current state
static Error maslow_get_state(const char* value, AuthenticationLevel auth_level, Channel& out) {
    Maslow.calibration.printCurrentState();
    return Error::Ok;
}

//This is used for release tension
static Error maslow_set_comply(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (Maslow.using_default_config) {
        return Error::ConfigurationInvalid;
    }
    if (Maslow.calibration.requestStateChange(RELEASE_TENSION)) {
        sys.set_state(State::Homing);
    }
    return Error::Ok;
}
static Error maslow_start_calibration(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (Maslow.using_default_config) {
        return Error::ConfigurationInvalid;
    }
    if (maslow_motion_blocked(out)) {
        return Error::SystemGcLock;
    }
    sys.set_state(State::Homing);
    // requestStateChange(CALIBRATION_IN_PROGRESS) performs significant initialization work
    // (memory allocation, grid generation, position computation). Reset the update watchdog
    // before calling it to prevent a false emergency stop.
    Maslow.resetUpdateWatchdog();
    Maslow.calibration.requestStateChange(CALIBRATION_IN_PROGRESS);
    return Error::Ok;
}

// Save the running config to `filename` without going through the output task.
//
// dump_config() queues every line through send_line(), and that queue is drained by the task
// that also writes to the telnet and WebSocket clients.  When a client stalled, the main loop sat
// waiting for queue space, stopped feeding the 5 s task watchdog, and the board reset with the
// config file opened but never written - leaving an empty maslow.yaml (end of Find Anchors,
// 2026-10-19).  Here each line is written straight to a temporary file, which is then renamed
// over the old one, so a save never waits on a network client and a failure leaves the old file
// intact.  Lines go to the file as they are generated: the whole YAML is never held in memory.
static Error save_config_file(const char* filename) {
    std::error_code ec;
    FluidPath       target(filename, LocalFS, ec);
    if (ec) {
        return Error::FsFailedOpenFile;
    }
    FluidPath temp(std::string(filename) + ".tmp", LocalFS, ec);
    if (ec) {
        return Error::FsFailedOpenFile;
    }

    bool ok = true;
    try {
        FileStream                file(temp, "w");
        Configuration::Generator generator(file, 0, true);
        config->group(generator);
        ok = generator.allWritten();
    } catch (Error err) {
        log_error("Config save: cannot create " << temp.c_str());
        return err;
    } catch (std::exception& ex) {
        log_error("Config save: could not generate config: " << ex.what());
        ok = false;
    }
    // The FileStream is closed here, so the size on flash is final
    auto size = stdfs::file_size(temp, ec);
    if (!ok || ec || size == 0) {
        log_error("Config save: writing " << temp.c_str() << " failed; " << filename << " not changed");
        stdfs::remove(temp, ec);
        return Error::FsFailedCreateFile;
    }

    stdfs::rename(temp, target, ec);
    if (ec) {
        // Not every filesystem renames over an existing file.  This leaves a moment with no
        // config file, but the complete new one is already on flash as the .tmp file.
        std::error_code removeEc;
        stdfs::remove(target, removeEc);
        ec.clear();
        stdfs::rename(temp, target, ec);
    }
    if (ec) {
        log_error("Config save: cannot rename " << temp.c_str() << " to " << filename << ": " << ec.message());
        return Error::FsFailedCreateFile;
    }
    return Error::Ok;
}

static Error overwrite_config(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (Maslow.using_default_config) {
        return Error::ConfigurationInvalid;
    }
    // Writing to LittleFS can block the main loop for hundreds of milliseconds.
    // Reset the update watchdog before and after to prevent a false emergency stop.
    Maslow.resetUpdateWatchdog();
    Error result = save_config_file(config_filename->get());
    Maslow.resetUpdateWatchdog();
    return result;
}

static Error maslow_TLO(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (Maslow.using_default_config) {
        return Error::ConfigurationInvalid;
    }
    if (maslow_motion_blocked(out)) {
        return Error::SystemGcLock;
    }
    sys.set_state(State::Homing);
    Maslow.calibration.TLO();
    return Error::Ok;
}
static Error maslow_TRO(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (Maslow.using_default_config) {
        return Error::ConfigurationInvalid;
    }
    if (maslow_motion_blocked(out)) {
        return Error::SystemGcLock;
    }
    sys.set_state(State::Homing);
    Maslow.calibration.TRO();
    return Error::Ok;
}
static Error maslow_BLO(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (Maslow.using_default_config) {
        return Error::ConfigurationInvalid;
    }
    if (maslow_motion_blocked(out)) {
        return Error::SystemGcLock;
    }
    sys.set_state(State::Homing);
    Maslow.calibration.BLO();
    return Error::Ok;
}
static Error maslow_BRO(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (Maslow.using_default_config) {
        return Error::ConfigurationInvalid;
    }
    if (maslow_motion_blocked(out)) {
        return Error::SystemGcLock;
    }
    sys.set_state(State::Homing);
    Maslow.calibration.BRO();
    return Error::Ok;
}
static Error maslow_TLI(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (Maslow.using_default_config) {
        return Error::ConfigurationInvalid;
    }
    if (maslow_motion_blocked(out)) {
        return Error::SystemGcLock;
    }
    sys.set_state(State::Homing);
    Maslow.calibration.TLI();
    return Error::Ok;
}
static Error maslow_TRI(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (Maslow.using_default_config) {
        return Error::ConfigurationInvalid;
    }
    if (maslow_motion_blocked(out)) {
        return Error::SystemGcLock;
    }
    sys.set_state(State::Homing);
    Maslow.calibration.TRI();
    return Error::Ok;
}
static Error maslow_BLI(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (Maslow.using_default_config) {
        return Error::ConfigurationInvalid;
    }
    if (maslow_motion_blocked(out)) {
        return Error::SystemGcLock;
    }
    sys.set_state(State::Homing);
    Maslow.calibration.BLI();
    return Error::Ok;
}
static Error maslow_BRI(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (Maslow.using_default_config) {
        return Error::ConfigurationInvalid;
    }
    if (maslow_motion_blocked(out)) {
        return Error::SystemGcLock;
    }
    sys.set_state(State::Homing);
    Maslow.calibration.BRI();
    return Error::Ok;
}

// $TDRAG=<dist mm>,<tension>[,key=value...]: drag the sled in a straight line with two belts while
// the other two pay out as the pullers' current asks.  See DragTest.h.
static Error maslow_drag_test(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (Maslow.using_default_config) {
        return Error::ConfigurationInvalid;
    }
    if (maslow_motion_blocked(out)) {
        return Error::SystemGcLock;
    }
    if (Maslow.dragTest.active()) {
        log_error("TDRAG refused: a drag test is still running or printing ($STOP ends the run)");
        return Error::IdleError;
    }
    if (sys.state() != State::Idle || Job::active()) {
        log_error("TDRAG refused: the machine must be Idle with no job running");
        return Error::IdleError;
    }
    if (Maslow.calibration.getCurrentState() != READY_TO_CUT) {
        log_error("TDRAG refused: Maslow state must be Ready To Cut (Apply Tension or Find Anchors first)");
        return Error::IdleError;
    }
    DragTest::Params p;
    std::string      why;
    if (!DragTest::parse(value, p, why)) {
        log_error("TDRAG refused: " << why.c_str());
        return Error::InvalidValue;
    }
    Maslow.resetUpdateWatchdog();
    sys.set_state(State::Homing);
    if (!Maslow.dragTest.start(p)) {
        sys.set_state(State::Idle);
        return Error::IdleError;
    }
    return Error::Ok;
}

static Error maslow_safety_off(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (Maslow.using_default_config) {
        return Error::ConfigurationInvalid;
    }
    Maslow.calibration.setSafety(false);
    return Error::Ok;
}

static Error maslow_safety_on(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (Maslow.using_default_config) {
        return Error::ConfigurationInvalid;
    }
    Maslow.calibration.setSafety(true);
    return Error::Ok;
}

static Error maslow_test(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (Maslow.using_default_config) {
        return Error::ConfigurationInvalid;
    }
    Maslow.test_();
    return Error::Ok;
}
static Error maslow_takeSlack(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (Maslow.using_default_config) {
        return Error::ConfigurationInvalid;
    }
    if (maslow_motion_blocked(out)) {
        return Error::SystemGcLock;
    }
    // From UNKNOWN, Apply Tension recovers the belts that weren't restored at boot; refuse it
    // here, with an error reply, when there is nothing to recover from.
    if (Maslow.calibration.getCurrentState() == UNKNOWN) {
        std::string why;
        if (!Maslow.beltRecoveryPossible(why)) {
            log_error(why);
            return Error::SystemGcLock;
        }
    }
    sys.set_state(State::Homing);
    Maslow.calibration.requestStateChange(TAKING_SLACK);
    return Error::Ok;
}

static Error maslow_reset_calibration(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (Maslow.using_default_config) {
        return Error::ConfigurationInvalid;
    }
    Maslow.calibration.resetCalibrationState();
    Maslow.calibration.requestStateChange(EXTENDEDOUT);
    return Error::Ok;
}

static Error maslow_estop(const char* value, AuthenticationLevel auth_level, Channel& out) {
    sys.set_state(State::Alarm);
    Maslow.eStop();
    return Error::Ok;
}

/** Sets the 'bottom' Z position, this is a 'stop' beyond which travel cannot continue */
static Error maslow_set_zStop(const char* value, AuthenticationLevel auth_level, Channel& out) {
    if (Maslow.zHomedBySpindleBoard()) {
        Maslow.setZStop();  // logs why Z is left alone
        return Error::SettingDisabled;
    }
    sys.set_state(State::Homing);
    Maslow.setZStop();
    sys.set_state(State::Idle);
    return Error::Ok;
}

// The board found from the BoardVersion divider at boot (see BoardId::detect())
static Error maslow_board(const char* value, AuthenticationLevel auth_level, Channel& out) {
    log_string(out, std::string("Board: ") + BoardId::boardName(BoardId::board()) + " (BoardVersion " +
                        std::to_string(BoardId::millivolts()) + " mV)");
    return Error::Ok;
}

static Error maslow_get_info(const char* value, AuthenticationLevel auth_level, Channel& out) {
    Maslow.getInfo();
    Maslow.logLoadZPosDebug();
    return Error::Ok;
}

// Commands use the same syntax as Settings, but instead of setting or
// displaying a persistent value, a command causes some action to occur.
// That action could be anything, from displaying a run-time parameter
// to performing some system state change.  Each command is responsible
// for decoding its own value string, if it needs one.
void make_user_commands() {
    new ReportCommand("GD", "GPIO/Dump", showGPIOs, anyState);
    new UserCommand("GI", "GPIO/Input", setGPIOInput, anyState);
    new UserCommand("GO", "GPIO/Output", setGPIOOutput, anyState);
    new UserCommand("G+", "GPIO/On", writeGPIOOn, anyState);
    new UserCommand("G-", "GPIO/Off", writeGPIOOff, anyState);
    new ReportCommand("GR", "GPIO/Read", readGPIO, anyState);

    new ReportCommand("CI", "Channel/Info", showChannelInfo, anyState);
    new ReportCommand("CD", "Config/Dump", dump_config, anyState);
    new ReportCommand("", "Help", show_help, anyState);
    new ReportCommand("T", "State", showState, anyState);

    new ReportCommand("$", "GrblSettings/List", report_normal_settings, anyState);
    new ReportCommand("L", "GrblNames/List", list_grbl_names, anyState);
    new ReportCommand("Limits", "Limits/Show", show_limits, cycleOrHold);
    new ReportCommand("S", "Settings/List", list_settings, anyState);
    new ReportCommand("SC", "Settings/ListChanged", list_changed_settings, anyState);
    new ReportCommand("CMD", "Commands/List", list_commands, anyState);
    new ReportCommand("A", "Alarms/List", listAlarms, anyState);
    new ReportCommand("E", "Errors/List", listErrors, anyState);
    new UserCommand("C", "GCode/Check", toggle_check_mode, anyState);
    new UserCommand("X", "Alarm/Disable", disable_alarm_lock, anyState);
    new UserCommand("NVX", "Settings/Erase", Setting::eraseNVS, notIdleOrAlarm, WA);
    new ReportCommand("V", "Settings/Stats", Setting::report_nvs_stats, notIdleOrAlarm);
    new ReportCommand("#", "GCode/Offsets", report_ngc, anyState);
    new UserCommand("MD", "Motor/Disable", motor_disable, notIdleOrAlarm);
    new UserCommand("ME", "Motor/Enable", motor_enable, notIdleOrAlarm);
    new UserCommand("MI", "Motors/Init", motors_init, notIdleOrAlarm);

    new UserCommand("RM", "Macros/Run", macros_run, nullptr);
    new ReportCommand("PL", "Parameters/List", list_parameters, nullptr);

    new UserCommand("H", "Home", home_all, allowConfigStates);
    new UserCommand("HX", "Home/X", home_x, allowConfigStates);
    new UserCommand("HY", "Home/Y", home_y, allowConfigStates);
    new UserCommand("HZ", "Home/Z", home_z, allowConfigStates);
    new UserCommand("HA", "Home/A", home_a, allowConfigStates);
    new UserCommand("HB", "Home/B", home_b, allowConfigStates);
    new UserCommand("HC", "Home/C", home_c, allowConfigStates);
    new UserCommand("HU", "Home/U", home_u, allowConfigStates);
    new UserCommand("HV", "Home/V", home_v, allowConfigStates);
    new UserCommand("HW", "Home/W", home_w, allowConfigStates);

    new ReportCommand("MU0", "Msg/Uart0", msg_to_uart0, anyState);
    new ReportCommand("MU1", "Msg/Uart1", msg_to_uart1, anyState);
    new ReportCommand("MC", "Msg/Channel", msg_to_channel, anyState);
    new ReportCommand("LM", "Log/Msg", cmd_log_msg, anyState);
    new ReportCommand("LE", "Log/Error", cmd_log_error, anyState);
    new ReportCommand("LW", "Log/Warn", cmd_log_warn, anyState);
    new ReportCommand("LI", "Log/Info", cmd_log_info, anyState);
    new ReportCommand("LD", "Log/Debug", cmd_log_debug, anyState);
    new ReportCommand("LV", "Log/Verbose", cmd_log_verbose, anyState);

    new UserCommand("SLP", "System/Sleep", go_to_sleep, notIdleOrAlarm);
    new ReportCommand("I", "Build/Info", get_report_build_info, anyState);
    new UserCommand("RST", "Settings/Restore", restore_settings, notIdleOrAlarm, WA);

    new ReportCommand("SA", "Alarm/Send", sendAlarm, anyState);
    new ReportCommand("Heap", "Heap/Show", showHeap, anyState);
    new ReportCommand("Tasks", "Tasks/Show", showTasks, anyState);
#ifdef HEAPDIFF
    new ReportCommand("HS", "Heap/Snapshot", heap_snapshot, anyState);
    new ReportCommand("HD", "Heap/Diff", heap_diff, anyState);
    new ReportCommand("HRef", "Heap/Refs", heap_refs, anyState);
#endif
    new ReportCommand("SS", "Startup/Show", showStartupLog, anyState);
    new ReportCommand("BS", "Backtrace/Show", showBacktrace, anyState);
    new ReportCommand("CDS", "Coredump/Show", showCoredump, anyState);
#ifdef CRASH_TEST
    new UserCommand("CRASH", "Crash/Test", forceCrash, anyState);
#endif
    new UserCommand("UP", "Uart/Passthrough", uartPassthrough, notIdleOrAlarm);

    // Maslow-specific commands
    new UserCommand("30", "FakeMaxSpindleSpeed", fakeMaxSpindleSpeed, notIdleOrAlarm);
    new UserCommand("32", "FakeLaserMode", fakeLaserMode, notIdleOrAlarm);
    new UserCommand("MDIAG", "Maslow/diag", maslow_diag, anyState);
    new UserCommand("MADC", "Maslow/adc", maslow_adc_diag, anyState);
    new UserCommand("MBENCH", "Maslow/bench", maslow_bench, anyState);
    new UserCommand("ALL", "Maslow/retract", maslow_retract_ALL, anyState);
    new UserCommand("EXT", "Maslow/extend", maslow_extend_ALL, anyState);
    new UserCommand("EXTDONE", "Maslow/extendDone", maslow_extend_done, anyState);
    new UserCommand("TELEMDUMP", "Maslow/telemetryDump", maslow_telemetry_dump, anyState);
    new UserCommand("TELEM", "Maslow/setTelemetry", maslow_telemetry_set, anyState);
    new UserCommand("BPID", "Maslow/beltPID", maslow_belt_pid, anyState);
    new UserCommand("BLOG", "Maslow/beltLog", maslow_belt_log, anyState);
    new UserCommand("CMP", "Maslow/comply", maslow_set_comply, anyState);
    new UserCommand("CAL", "Maslow/calibrate", maslow_start_calibration, anyState);

    new UserCommand("TLI", "Maslow/calibrateTLI", maslow_TLI, anyState);
    new UserCommand("TRI", "Maslow/calibrateTRI", maslow_TRI, anyState);
    new UserCommand("BRI", "Maslow/calibrateBRI", maslow_BRI, anyState);
    new UserCommand("BLI", "Maslow/calibrateBLI", maslow_BLI, anyState);

    new UserCommand("TLO", "Maslow/calibrateTLO", maslow_TLO, anyState);
    new UserCommand("TRO", "Maslow/calibrateTRO", maslow_TRO, anyState);
    new UserCommand("BRO", "Maslow/calibrateBRO", maslow_BRO, anyState);
    new UserCommand("BLO", "Maslow/calibrateBLO", maslow_BLO, anyState);

    new UserCommand("CO", "Config/Overwrite", overwrite_config, anyState);

    new UserCommand("STOP", "Maslow/stop", maslow_stop, anyState);  // experimental
    new UserCommand("SFON", "Maslow/safetyON", maslow_safety_on, anyState);
    new UserCommand("SFOFF", "Maslow/safetyOFF", maslow_safety_off, anyState);
    new UserCommand("TEST", "Maslow/test", maslow_test, anyState);
    new UserCommand("TKSLK", "Maslow/takeSlack", maslow_takeSlack, anyState);
    new UserCommand("TDRAG", "Maslow/dragTest", maslow_drag_test, anyState);
    new UserCommand("CALRESET", "Maslow/resetCalibration", maslow_reset_calibration, anyState);
    new UserCommand("ESTOP", "Maslow/estop", maslow_estop, anyState);
    new UserCommand("SETZSTOP", "Maslow/setZStop", maslow_set_zStop, anyState);
    new UserCommand("MINFO", "Maslow/getInfo", maslow_get_info, anyState);
    new UserCommand("MBOARD", "Maslow/board", maslow_board, anyState);
    new UserCommand("GSTATE", "Maslow/gstate", maslow_get_state, anyState);

    new ReportCommand("RI", "Report/Interval", setReportInterval, anyState);

    new ReportCommand("13", "Report/Inches", switchInchMM, notIdleOrAlarm);

    new ReportCommand("GS", "GRBL/Show", report_init_message_cmd, anyState);

    new AsyncUserCommand("J", "Jog", doJog, notIdleOrJog);
    new ReportCommand("G", "GCode/Modes", report_gcode, anyState);
};

// This is the handler for all forms of settings commands,
// $..= and [..], with and without a value.
Error do_command_or_setting(std::string_view key, std::string_view value, AuthenticationLevel auth_level, Channel& out) {
    // If value is empty, it means that there was no value string, i.e.
    // $key without =, or [key] with nothing following.
    // If value is not NULL, but the string is empty, that is the form
    // $key= with nothing following the = .

    // Try to execute a command.  Commands handle values internally;
    // you cannot determine whether to set or display solely based on
    // the presence of a value.
    for (Command* cp : Command::List) {
        bool usedGrblName = cp->getGrblName() && string_util::equal_ignore_case(cp->getGrblName(), key);
        if (usedGrblName || string_util::equal_ignore_case(cp->getName(), key)) {
            if (auth_failed(cp, value, auth_level)) {
                return Error::AuthenticationFailed;
            }
            // Run the state guard before draining the planner, so a command
            // that is going to be rejected does not needlessly wait for
            // motion to finish.  cp->action() re-checks the guard and returns
            // the rejection code.
            if (!cp->disallowed() && cp->drains_buffer()) {
                protocol_buffer_synchronize();
            }
            if (value.empty()) {
                return cp->action("", auth_level, out);
            }
            std::string s(value);
            return cp->action(s.c_str(), auth_level, out);
        }
    }

    // The belt PID config items ($/Maslow_Belt_PID, _P, _I, _V) take effect at once and clear the
    // learned I terms, so like $BPID= they can't be set while the belts are moving
    if (!value.empty() && beltsMoving()) {
        std::string_view name = key;
        if (!name.empty() && name.front() == '/') {
            name.remove_prefix(1);
        }
        if (string_util::starts_with_ignore_case(name, "Maslow_Belt_PID")) {
            return Error::IdleError;
        }
    }

    // First search the yaml settings by name. If found, set a new
    // value if one is given, otherwise display the current value
    try {
        Configuration::RuntimeSetting rts(key, value, out);
        config->group(rts);

        if (rts.isHandled_) {
            if (!value.empty()) {
                // Validate only if something changed, not for display
                // Traversing the full config tree for validation can take significant time.
                // Reset the update watchdog before validation to prevent a false emergency stop.
                Maslow.resetUpdateWatchdog();
                try {
                    Configuration::Validator validator;
                    config->validate();
                    config->group(validator);
                } catch (std::exception& ex) {
                    log_error("Validation error: " << ex.what());
                    return Error::ConfigurationInvalid;
                }

                // Traversing the full config tree for afterParse can take significant time.
                // Reset the update watchdog before and after to prevent a false emergency stop.
                // This also serves as the post-validation watchdog reset.
                Maslow.resetUpdateWatchdog();
                Configuration::AfterParse afterParseHandler;
                config->afterParse();
                config->group(afterParseHandler);
                Maslow.resetUpdateWatchdog();
            }
            return Error::Ok;
        }
    } catch (std::exception& ex) {
        log_error("Configuration change failed: " << ex.what());
        return Error::ConfigurationInvalid;
    }

    // Next search the settings list by text name. If found, set a new
    // value if one is given, otherwise display the current value
    for (Setting* s : Setting::List) {
        if (string_util::equal_ignore_case(s->getName(), key)) {
#if 0
            if (auth_failed(s, value, auth_level)) {
                return Error::AuthenticationFailed;
            }
#endif
            if (value.empty()) {
                show_setting(s->getName(), s->getStringValue(), NULL, out);
                return Error::Ok;
            }
            return s->setStringValue(uriDecode(value));
        }
    }

    // Then search the setting list by compatible name.  If found, set a new
    // value if one is given, otherwise display the current value in compatible mode
    for (Setting* s : Setting::List) {
        if (s->getGrblName() && string_util::equal_ignore_case(s->getGrblName(), key)) {
#if 0
            if (auth_failed(s, value, auth_level)) {
                return Error::AuthenticationFailed;
            }
#endif
            if (value.empty()) {
                show_setting(s->getGrblName(), s->getCompatibleValue(), NULL, out);
                return Error::Ok;
            }
            return s->setStringValue(uriDecode(value));
        }
    }

    // If we did not find an exact match and there is no value,
    // indicating a display operation, we allow partial matches
    // and display every possibility.  This only applies to the
    // text form of the name, not to the nnn and ESPnnn forms.
    if (value.empty()) {
        bool found = false;
        for (Setting* s : Setting::List) {
            auto test = s->getName();
            // The C++ standard regular expression library supports many more
            // regular expression forms than the simple one in Regex.cpp, but
            // consumes a lot of FLASH.  The extra capability is rarely useful
            // especially now that there are only a few NVS settings.
            if (regexMatch(key, test, false)) {
                const char* displayValue = s->getStringValue();
#if 0
                if (auth_failed(s, value, auth_level)) {
                    displayValue = "<Authentication required>";
                }
#endif
                show_setting(test, displayValue, NULL, out);
                found = true;
            }
        }
        if (found) {
            return Error::Ok;
        }
    }
    log_error("Invalid setting or command: " << std::string(key) << (value.empty() ? "" : " with value: ") << std::string(value));
    return Error::InvalidStatement;
}

Error settings_execute_line(const char* line, Channel& out, AuthenticationLevel auth_level) {
    std::string_view key(line + 1);
    std::string_view value;

    string_util::split(key, value, *line == '[' ? ']' : '=');
    key = string_util::trim(key);

    // At this point there are three possibilities for value
    // NULL - $xxx without =
    // NULL - [ESPxxx] with nothing after ]
    // empty string - $xxx= with nothing after
    // non-empty string - [ESPxxx]yyy or $xxx=yyy
    return do_command_or_setting(key, value, auth_level, out);
}

// Does this line have to run on the protocol task?  gcode always does; a '$'
// or '[' command is looked up in Command::List and answers with
// needs_protocol_context() (WebCommand defaults true, WebReportCommand
// false); an unregistered "$name" is a yaml/NVS setting - a write must be
// ordered, a read may run anywhere; an unknown "[name]" is treated
// conservatively.  Called with leading whitespace already skipped, line[0] != 0.
static bool line_needs_protocol_context(const char* line) {
    std::string_view name;
    bool             has_value;
    if (line[0] == '[') {
        // [ESPxxx] or [Full/Name] - the name runs to the ']'.
        const char* rb = strchr(line, ']');
        if (!rb) {
            return true;  // malformed
        }
        name      = std::string_view(line + 1, rb - (line + 1));
        has_value = rb[1] != '\0';
    } else if (line[0] == '$') {
        size_t end = 1;
        while (line[end] && line[end] != '=' && line[end] != ' ' && line[end] != '\t') {
            ++end;
        }
        name      = std::string_view(line + 1, end - 1);
        has_value = line[end] == '=';
    } else {
        return true;  // gcode
    }

    for (Command* cp : Command::List) {
        if ((cp->getGrblName() && string_util::equal_ignore_case(cp->getGrblName(), name)) ||
            string_util::equal_ignore_case(cp->getName(), name)) {
            return cp->needs_protocol_context();
        }
    }
    // Unregistered: a '$' name is a yaml/NVS setting - a write must be
    // ordered; an unknown [ESPxxx] is treated conservatively.
    return line[0] == '[' ? true : has_value;
}

// Run a '$' / '[' command right here (the polling task or the protocol task).
// Never reaches gcode or the planner.
static Error run_command_inline(const char* line, Channel& channel, AuthenticationLevel auth_level) {
    if (gc_state.skip_blocks) {
        return Error::Ok;
    }
    return settings_execute_line(line, channel, auth_level);
}

Error execute_line(const char* line, Channel& channel, AuthenticationLevel auth_level, bool on_protocol_task) {
    // Empty or comment line. For syncing purposes.
    if (line[0] == 0) {
        return Error::Ok;
    }
    // Skip leading whitespace
    while (isspace(*line)) {
        ++line;
    }
    if (line[0] == 0) {
        return Error::Ok;
    }

    bool needs_context = line_needs_protocol_context(line);

    if (!on_protocol_task) {
        // Called from the polling task.  One locked read: jc is nullptr when
        // no job is running, so this classification cannot race a nest/unnest.
        Channel* jc = Job::channel();
        if (jc && &channel != jc) {
            // Interloper while a job runs: reject anything that needs the
            // protocol task; run the side-effect-free rest here so it is not
            // stuck behind a consumer that is blocked in the planner.
            if (needs_context) {
                return Error::AnotherInterfaceBusy;
            }
            return run_command_inline(line, channel, auth_level);
        }
        // The job's own line, or any line when no job is running: hand it to
        // protocol_main_loop so ordering and reply routing are unchanged.
        return cmd_queue_defer(line, channel) ? Error::Deferred : Error::AnotherInterfaceBusy;
    }

    // on_protocol_task: run it for real.
    if (line[0] == '$' || line[0] == '[') {
        return run_command_inline(line, channel, auth_level);
    }
    // Everything else is gcode. Block if in alarm or jog mode.
    if (state_is(State::Alarm) || state_is(State::ConfigAlarm) || state_is(State::Jog)) {
        return Error::SystemGcLock;
    }
    Error result = gc_execute_line(line);
    if (result != Error::Ok && result != Error::Reset) {
        // Maslow: skip unsupported commands rather than stopping the job, as Maslow-Main did and
        // InputFile::ack() intends - CAM posts emit things like G37 (tool setter) that most
        // senders ignore.  Report a skipped line as a warning: [MSG:ERR] makes the WebUI save the
        // serial log as if the job had faulted.  Any other error still alarms and stops the job.
        bool skipped = Job::active() && result == Error::GcodeUnsupportedCommand;
        if (skipped) {
            log_warn_to(channel, "Skipping unsupported GCode: " << line);
        } else {
            log_error_to(channel, "Bad GCode: " << line);
            if (Job::active()) {
                send_alarm(ExecAlarm::GCodeError);
            }
        }
    }
    return result;
}
