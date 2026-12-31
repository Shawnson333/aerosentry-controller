/* ========================================================================
   MODE STATE MACHINE
   Purge / manual: To-Engine 40% hard-stop only.
   Auto: both sensors. Recharge: chamber, To-Engine and vent pressure, 40% ignored.
   Every stop has its own code; the list is docs/ERROR_CODES.md.
   ======================================================================== */

#include "statemachine.h"
#include "relay.h"
#include "logging.h"
#include "system_clock.h"
#include "run_state.h"
#include "probe_care.h"
#include "engine_heat.h"
#include <math.h>

static float vapourKpa(float rh, float celsius);

static float celsiusToFahrenheit(float celsius) {
    return celsius * 9.0f / 5.0f + 32.0f;
}

static void formatDuration(char* buf, size_t size, uint32_t ms) {
    uint32_t totalSeconds = ms / 1000UL;
    uint32_t hours = totalSeconds / 3600UL;
    uint32_t minutes = (totalSeconds % 3600UL) / 60UL;
    uint32_t seconds = totalSeconds % 60UL;
    if (hours > 0) {
        snprintf(buf, size, "%luh %02lum", (unsigned long)hours, (unsigned long)minutes);
    } else if (minutes > 0) {
        snprintf(buf, size, "%lum %02lus", (unsigned long)minutes, (unsigned long)seconds);
    } else {
        snprintf(buf, size, "%lus", (unsigned long)seconds);
    }
}

const char* systemModeName(SystemMode mode) {
    switch (mode) {
        case SystemMode::IDLE:         return "Idle";
        case SystemMode::PURGE:        return "Purge";
        case SystemMode::DRYER_MANUAL: return "Dryer Manual";
        case SystemMode::DRYER_AUTO:   return "Dryer Auto";
        case SystemMode::RECHARGE:     return "Recharge";
        default:                       return "Unknown";
    }
}

/* Stop texts, indexed by the StopReason number. The name is the stable log
   name. The title is the first line on screen and the action says what to
   do next. The second line comes from defaultStopDetail() unless the caller
   passes a more specific one (a temperature, a pressure step). */
struct StopText {
    const char* name;
    const char* title;
    const char* action;
};

static const StopText STOP_TEXTS[] = {
    /*  0 */ {"NONE",               "Cycle stopped.",                          nullptr},
    /*  1 */ {"USER_STOP",          "Stopped.",                                nullptr},
    /*  2 */ {"REMOTE_STOP",        "Stopped from the remote page.",           nullptr},
    /*  3 */ {"SATURATED",          "Desiccant saturated.",                    "Run a Recharge before the next dryer cycle."},
    /*  4 */ {"SENSOR_NODE_SILENT", "Sensor node not responding.",            "Check the sensor node power and its antenna."},
    /*  5 */ {"TO_ENGINE_LOST",     "To-Engine sensor lost.",                  "Check the To-Engine probe and its cable."},
    /*  6 */ {"FROM_ENGINE_LOST",   "From-Engine sensor lost.",                "Check the From-Engine probe and its cable."},
    /*  7 */ {"CHAMBER_LOST",       "Chamber thermistor lost.",                "Check the thermistor and its cable."},
    /*  8 */ {"VENT_SENSOR_LOST",   "Vent pressure sensor lost.",              "Check the pressure module, its cable and its tube."},
    /*  9 */ {"VALVE_SUSPECT",      "Valve position suspect.",                 "Moisture may reach the engine. Check both valves and the vent line."},
    /* 10 */ {"VALVE_NO_CURRENT",   "Valve coil fault.",                       "Check the valve wiring and the 12 V supply."},
    /* 11 */ {"THERMAL_CHAMBER",    "Chamber over temperature.",               "Let it cool. Check the heater control and the thermistor."},
    /* 12 */ {"THERMAL_TO_PROBE",   "To-Engine probe over temperature.",       "Let it cool. Check where the probe is mounted."},
    /* 13 */ {"THERMAL_FROM_PROBE", "From-Engine probe over temperature.",     "Let it cool. Check where the probe is mounted."},
    /* 14 */ {"HEATUP_TIMEOUT",     "Chamber did not reach target temperature.", "Check the heater mat, its fuse and the thermistor."},
    /* 15 */ {"SAFETY_FAILED",      "Safety check failed.",                    "The desiccant is still wet. Run another Recharge."},
    /* 16 */ {"RECHARGE_COMPLETE",  "Recharge complete.",                      nullptr},
    /* 17 */ {"RECHARGE_MAX_TIME",  "Recharge reached its time limit.",        "The desiccant may not be fully dry. Consider another Recharge."},
    /* 18 */ {"CONTROLLER_RESTART", "Controller restarted unexpectedly.",      "All outputs were off at restart. Check the unit before starting again."},
    /* 19 */ {"HEATER_NO_RISE",     "Heater not heating.",                     "Check the heater mat, its fuse, its relay (" HEATER_RELAY_NAME ") and the thermistor."},
    /* 20 */ {"VENT_BLOCKED",       "Vent line blocked.",                      "Check the vent line and outlet for a blockage or a closed valve."},
    /* 21 */ {"VENT_UNSTABLE",      "Vent pressure not steady.",               "Check the pressure module, its tube and cable, and the vent line."},
    /* 22 */ {"ADMIN_STOP",         "Ended from Admin.",                       nullptr},
    /* 23 */ {"RELAY_DRIVER_FAULT", "Relay driver fault.",                     "Outputs may not be what the controller set. Check the controller board; cut the power if a load stays on."},
    /* 24 */ {"SENSOR_BUS_FAILED",  "Sensor bus not responding.",              "Check the sensor bus cable, the mux board and its 3.3 V."},
    /* 25 */ {"PURGE_MAX_TIME",     "Purge reached its time limit.",           nullptr},
    /* 26 */ {"ENGINE_HEAT_SENSOR_LOST", "Engine Heat stopped.",             "The ambient sensor was lost. Check the sensor bus and start Engine Heat again."},
};

static const StopText& stopText(StopReason reason) {
    const size_t index = (size_t)reason;
    if (index >= sizeof(STOP_TEXTS) / sizeof(STOP_TEXTS[0])) return STOP_TEXTS[0];
    return STOP_TEXTS[index];
}

const char* stopReasonName(StopReason reason) {
    return stopText(reason).name;
}

static void defaultStopDetail(StopReason reason, char* buf, size_t size) {
    const unsigned long graceSeconds = SENSOR_LOSS_GRACE_MS / 1000UL;
    switch (reason) {
        case StopReason::USER_REMOTE:
            snprintf(buf, size, "All outputs are off.");
            break;
        case StopReason::ENGINE_HEAT_SENSOR_LOST:
            snprintf(buf, size, "No ambient reading for %lu min. The heater is off.",
                     (unsigned long)(ENGINE_HEAT_SENSOR_LOSS_MS / 60000UL));
            break;
        case StopReason::PURGE_MAX_TIME:
            snprintf(buf, size, "The purge ran %lu min, its maximum. All outputs are off.",
                     (unsigned long)(PURGE_MAX_MS / 60000UL));
            break;
        case StopReason::SATURATED:
            snprintf(buf, size, "To-Engine stayed above %.0f%% for %lu s with the pump on.",
                     SAT_LIMIT_RH, (unsigned long)(SAT_HOLD_MS / 1000UL));
            break;
        case StopReason::SENSOR_NODE_SILENT:
            snprintf(buf, size, "No radio data from the sensor node for %lu s.", graceSeconds);
            break;
        case StopReason::TO_ENGINE_LOST:
            snprintf(buf, size, "No valid To-Engine reading for %lu s.", graceSeconds);
            break;
        case StopReason::RELAY_DRIVER_FAULT:
            snprintf(buf, size, "The relay chip did not confirm the outputs twice in a row. All off is being retried.");
            break;
        case StopReason::SENSOR_BUS_FAILED:
            snprintf(buf, size, "The sensor bus mux did not answer for %lu s, even after a reset.", graceSeconds);
            break;
        case StopReason::FROM_ENGINE_LOST:
            snprintf(buf, size, "No valid From-Engine reading for %lu s.", graceSeconds);
            break;
        case StopReason::CHAMBER_LOST:
            snprintf(buf, size, "No valid chamber temperature for %lu s.", graceSeconds);
            break;
        case StopReason::VENT_SENSOR_LOST:
            snprintf(buf, size, "No vent pressure reading, so the valve position could not be confirmed.");
            break;
        case StopReason::VALVE_SUSPECT:
            snprintf(buf, size, "A pump pulse did not raise the vent pressure %ld counts.",
                     (long)VENT_PRESSURE_MIN_STEP);
            break;
        case StopReason::VALVE_NO_CURRENT:
            snprintf(buf, size, "No coil current while the valves were energized.");
            break;
        case StopReason::THERMAL_CHAMBER:
            snprintf(buf, size, "Chamber passed %d F. All outputs off.", THERMAL_CHAMBER_F);
            break;
        case StopReason::THERMAL_TO_PROBE:
            snprintf(buf, size, "To-Engine probe passed %d F. All outputs off.", THERMAL_SENSOR_F);
            break;
        case StopReason::THERMAL_FROM_PROBE:
            snprintf(buf, size, "From-Engine probe passed %d F. All outputs off.", THERMAL_SENSOR_F);
            break;
        case StopReason::HEATUP_TIMEOUT:
            snprintf(buf, size, "Still below %d F after %lu min of heating.",
                     RECHARGE_TARGET_TEMP_F, (unsigned long)(RECHARGE_HEATUP_MAX_MS / 60000UL));
            break;
        case StopReason::HEATER_NO_RISE:
            snprintf(buf, size, "Chamber rose less than %.0f F in %lu min of heater-on time.",
                     HEATER_MIN_RISE_F, (unsigned long)(HEATER_RESPONSE_MS / 60000UL));
            break;
        case StopReason::VENT_BLOCKED:
            snprintf(buf, size, "A pump pulse raised the vent pressure more than %ld counts.",
                     (long)VENT_PRESSURE_BLOCKED_STEP);
            break;
        case StopReason::VENT_UNSTABLE:
            snprintf(buf, size, "The vent pressure was not steady for %lu s, so no pump pulse could be checked.",
                     (unsigned long)(VENT_REF_WAIT_MAX_MS / 1000UL));
            break;
        case StopReason::SAFETY_FAILED:
            snprintf(buf, size, "To-Engine was above %.0f%% after the cool down.", RECHARGE_TARGET_RH);
            break;
        case StopReason::RECHARGE_COMPLETE:
            snprintf(buf, size, "%u dry samples, then %u safety samples at or below %.0f%%.",
                     (unsigned)RECHARGE_GOOD_CYCLES, (unsigned)SAFETY_SAMPLE_COUNT, RECHARGE_TARGET_RH);
            break;
        default:
            if (size > 0) buf[0] = '\0';
            break;
    }
}

static void appendLine(char* buf, size_t size, size_t &used, const char* line) {
    if (line == nullptr || line[0] == '\0' || used >= size) return;
    const int written = snprintf(buf + used, size - used, "%s%s", used > 0 ? "\n" : "", line);
    if (written > 0) used += (size_t)written;
    if (used >= size) used = size - 1;
}

void formatStopMessage(char* buf, size_t size, StopReason reason, SystemMode mode,
                       const char* detail, bool afterCooldown) {
    if (buf == nullptr || size == 0) return;
    buf[0] = '\0';
    size_t used = 0;
    const StopText& text = stopText(reason);
    char fallback[128];
    if (detail == nullptr) {
        defaultStopDetail(reason, fallback, sizeof(fallback));
        detail = fallback;
    }
    appendLine(buf, size, used, text.title);
    appendLine(buf, size, used, detail);
    appendLine(buf, size, used, text.action);
    if (afterCooldown) {
        appendLine(buf, size, used, "The chamber was cooled first, with the valves venting outside.");
    }
    char codeLine[48];
    if (mode == SystemMode::IDLE) {
        snprintf(codeLine, sizeof(codeLine), "Code S%02u", (unsigned)reason);
    } else {
        snprintf(codeLine, sizeof(codeLine), "%s ended. Code S%02u",
                 systemModeName(mode), (unsigned)reason);
    }
    appendLine(buf, size, used, codeLine);
}

/* One line per stop: "Stop: S09 VALVE_SUSPECT mode=Recharge | <message>".
   Analysis scripts look for lines starting "Stop:". */
static void printStopLine(StopReason reason, SystemMode mode, const char* message) {
    Serial.printf("Stop: S%02u %s mode=%s", (unsigned)reason, stopReasonName(reason),
                  systemModeName(mode));
    if (message != nullptr) {
        Serial.print(F(" | "));
        for (const char* c = message; *c != '\0'; ++c) {
            if (*c == '\n') Serial.print(F(" | "));
            else Serial.print(*c);
        }
    }
    Serial.println();
}

StateMachine::StateMachine()
    : _mode(SystemMode::IDLE)
    , _pendingCmd(Command::NONE)
    , _pendingSource(CommandSource::LOCAL)
    , _autoRechargeArmed(false)
    , _stopMessage(nullptr)
    , _manualPhase(ManualPhase::ON)
    , _autoPhase(AutoPhase::DRYING)
    , _rechargePhase(RechargePhase::HEATING)
    , _modeStartTime(0)
    , _phaseStartTime(0)
    , _saturationMark(0)
    , _lastLogTime(0)
    , _inGracePeriod(false)
    , _saturationTiming(false)
    , _pumpOn(false)
    , _heaterOn(false)
    , _fanOn(false)
    , _appliedPump(false)
    , _appliedHeater(false)
    , _appliedFan(false)
    , _chipHot(false)
    , _chipTempC(NAN)
    , _valveEnergized(false)
    , _appliedValve(false)
    , _appliedValveFrom(false)
    , _rechargeTriggeredByCycle(false)
    , _rechargeResumeMode(SystemMode::IDLE)
    , _rechargeFailure(false)
    , _rechargeEnd(RechargeEnd::NONE)
    , _rechargeFailureReason(StopReason::NONE)
    , _chamberReachedTarget(false)
    , _chamberReachedMs(0)
    , _rechargeTimedOut(false)
    , _sensorLost(false)
    , _sensorLostSinceMs(0)
    , _ventRef(0)
    , _ventRefFrozen(false)
    , _ventRefWaitStartMs(0)
    , _ventGoodPulses(0)
    , _ventBadPulses(0)
    , _ventRefCount(0)
    , _ventRefHead(0)
    , _ventRefLastStamp(0)
    , _ventPulsePeak(0)
    , _ventPulseSamples(0)
    , _ventPulseLastStamp(0)
    , _ventPulseValue()
    , _ventPulseHead(0)
    , _ventLastStep(0)
    , _ventLastStepValid(false)
    , _ventLastRef(0)
    , _cooldownWindow(UINT32_MAX)
    , _cooldownPulseRun(false)
    , _purgeStartMs(0)
    , _purgeLowSinceMs(0)
    , _valveNoCurrentCount(0)
    , _valveCommandMs(0)
    , _valveCheckMs(0)
    , _autoQuickCycles(0)
    , _safetyCheckCount(0)
    , _purgeSeen(false)
    , _purgeQualified(false)
    , _thermalLatched(false)
    , _purgeEpoch(0)
    , _rechargeGoodCycles(0)
    , _ratioLowCycles(0)
    , _ratioFlatCycles(0)
    , _ratioValue()
    , _ratioMs()
    , _ratioHead(0)
    , _ratioCount(0)
    , _lastRatio(0.0f)
    , _lastRatioValid(false)
    , _heaterCheckArmed(false)
    , _heaterCheckLowF(0.0f)
    , _heaterOnMs(0)
    , _heaterCheckLastMs(0)
    , _probeDryAsked(false)
    , _saturationConfirming(false)
    , _saturationConfirmMs(0)
{
    _stopText[0] = '\0';
    config.dryerOnMinutes = 3;
    config.dryerOffHours = 1;
    config.dryerTargetRH = 20;
    config.allowAutoRecharge = false;
}

void StateMachine::begin() {
    _mode = SystemMode::IDLE;
    _pendingCmd = Command::NONE;
    _benchHours = _pendingBenchHours = 0;
    _stopMessage = nullptr;
    _pumpOn = false;
    _heaterOn = false;
    _fanOn = false;
    _valveEnergized = false;
    _appliedValve = false;
    _appliedValveFrom = false;
    _rechargeTriggeredByCycle = false;
    _rechargeResumeMode = SystemMode::IDLE;
    _rechargeFailure = false;
    _rechargeFailureReason = StopReason::NONE;
    _rechargeEnd = RechargeEnd::NONE;
    _chamberReachedTarget = false;
    _rechargeTimedOut = false;
    _ventRef = 0;
    _ventRefFrozen = false;
    _ventRefWaitStartMs = 0;
    _ventRefCount = 0;
    _ventRefHead = 0;
    _ventRefLastStamp = 0;
    _ventLastRef = 0;
    _ventGoodPulses = 0;
    _ventBadPulses = 0;
    _pulseCount = 0;
    _valveNoCurrentCount = 0;
    _valveCommandMs = 0;
    _valveCheckMs = 0;
    _autoQuickCycles = 0;
    _safetyCheckCount = 0;
    _appliedPump = false;
    _appliedHeater = false;
    _appliedFan = false;
    _rechargeGoodCycles = 0;
    resetRechargeRatio();
    resetSaturation();
    _purgeEpoch = systemClockSavedPurge();
    _purgeSeen = _purgeEpoch != 0;
    relay.allOff();
}

bool StateMachine::handleCommand() {
    if (_pendingCmd == Command::NONE) return false;
    Command cmd = _pendingCmd;
    const CommandSource source = _pendingSource;
    const uint8_t benchHours = _pendingBenchHours;
    _pendingBenchHours = 0;
    _pendingCmd = Command::NONE;
    _pendingSource = CommandSource::LOCAL;
    if (cmd == Command::STOP || cmd == Command::STOP_REMOTE) {
        const StopReason reason = cmd == Command::STOP ? StopReason::USER : StopReason::USER_REMOTE;
        if (_mode == SystemMode::RECHARGE) stopRecharge(reason);
        else stopWith(reason);
        return true;
    }
    if (cmd == Command::FORCE_COOLDOWN) {
        forceCooldown();
        return true;
    }
    if (cmd == Command::STOP_ADMIN) {
        // Bench tests only (user, 2026-12-03): everything off and valves closed at once,
        // in any mode and any phase, no cool down and no message. The log says S22.
        stopWith(StopReason::ADMIN_STOP);
        return true;
    }
    if (_mode != SystemMode::IDLE || startBlockReason(cmd, source) != nullptr) return true;
    // Auto Recharge is armed per cycle, only for a dryer started at the screen.
    _autoRechargeArmed = source == CommandSource::LOCAL && config.allowAutoRecharge &&
                         (cmd == Command::START_DRYER_MANUAL || cmd == Command::START_DRYER_AUTO);
    if (_autoRechargeArmed) Serial.println(F("Auto Recharge armed for this cycle"));
    if ((cmd == Command::START_DRYER_MANUAL || cmd == Command::START_DRYER_AUTO) && beadsWet()) {
        // Desiccant lock: a full recharge first, then this dryer cycle starts by itself
        // (finishRecharge). startBlockReason() refuses this for a remote start.
        _autoQuickCycles = 0;
        _rechargeTriggeredByCycle = true;
        _rechargeResumeMode = cmd == Command::START_DRYER_AUTO ? SystemMode::DRYER_AUTO
                                                                : SystemMode::DRYER_MANUAL;
        Serial.printf("Desiccant lock: recharge first, then %s\n", systemModeName(_rechargeResumeMode));
        enterMode(SystemMode::RECHARGE);
        return true;
    }
    if (cmd == Command::START_PURGE) {
        _benchHours = source == CommandSource::LOCAL ? benchHours : 0;
        enterMode(SystemMode::PURGE);
        if (_benchHours) Serial.printf("Admin bench Purge: %u h\n", (unsigned)_benchHours);
    }
    else if (cmd == Command::START_DRYER_MANUAL) {
        _autoQuickCycles = 0;
        enterMode(SystemMode::DRYER_MANUAL);
    }
    else if (cmd == Command::START_DRYER_AUTO) {
        _autoQuickCycles = 0;
        enterMode(SystemMode::DRYER_AUTO);
    }
    else if (cmd == Command::START_RECHARGE) {
        _rechargeTriggeredByCycle = false;
        _rechargeResumeMode = SystemMode::IDLE;
        enterMode(SystemMode::RECHARGE);
    }
    return true;
}

void StateMachine::update() {
    // S23 (8DI-8RO): the relay chip did not take or hold the outputs. Stop at once, no cool
    // down (it could not be driven); the driver keeps writing all off until the chip confirms.
    if (relay.faulted() && _mode != SystemMode::IDLE) stopWith(StopReason::RELAY_DRIVER_FAULT);
    checkThermal();
    trackVentReference();
    if (handleCommand()) {
        updateFan();
        applyOutputs();
        return;
    }
    // Enforce the bench deadline even while sensor dropout holds the pump on.
    if (_mode == SystemMode::PURGE && _benchHours && millis() - _modeStartTime >= benchLimitMs()) {
        char detail[64];
        snprintf(detail, sizeof(detail), "Bench Purge reached its %u h limit.", (unsigned)_benchHours);
        stopWith(StopReason::PURGE_MAX_TIME, detail);
    }
    if (_mode != SystemMode::IDLE) {
        const bool sensorsOk = sensorsOkForMode();
        // Sensor dropout grace. The sensor node sends on ESP-NOW broadcast, which has no
        // retry, so a lost frame or two is normal. A 3.2 s gap (two lost packets) used to
        // stop a cycle at once. Required readings may be missing for SENSOR_LOSS_GRACE_MS.
        if (!sensorsOk) {
            if (!_sensorLost) {
                _sensorLost = true;
                _sensorLostSinceMs = millis();
                Serial.println(F("Sensor dropout - holding"));
            }
        } else if (_sensorLost) {
            _sensorLost = false;
            Serial.printf("Sensors back after %lu ms\n",
                          (unsigned long)(millis() - _sensorLostSinceMs));
        }
#ifdef AEROSENTRY_BOARD_8DI8RO
        if (_sensorLost && !_rechargeFailure && _resetsThisCycle < SENSOR_RESET_MAX_PER_CYCLE &&
            millis() - _sensorLostSinceMs >= SENSOR_RESET_AFTER_MS) {
            // A recovery restart would lose the bench deadline. End this test instead.
            if (_benchHours) stopWith(sensorLossReason());
            else planRecoveryReset();
            return;
        }
#endif
        if (sensorsOk && _inGracePeriod && (millis() - _modeStartTime >= GRACE_MS)) {
            _inGracePeriod = false;
        }
        if (_mode == SystemMode::RECHARGE) {
            // Recharge handles a dropout itself: no heat without a fresh chamber
            // reading, no pump pulse the vent check cannot confirm, and a failure
            // cool down that still advances if the sensors never come back.
            updateRecharge(sensorsOk);
        } else if (!sensorsOk) {
            // Purge and the dryers hold their outputs (no new decisions), then stop.
            if (millis() - _sensorLostSinceMs >= SENSOR_LOSS_GRACE_MS) {
                stopWith(sensorLossReason());
            }
        } else {
            switch (_mode) {
                case SystemMode::PURGE:        updatePurge(); break;
                case SystemMode::DRYER_MANUAL: updateManual(); break;
                case SystemMode::DRYER_AUTO:   updateAuto(); break;
                default: break;
            }
        }
        if (_mode != SystemMode::IDLE && sensorsOk) checkSaturation();
        if (_mode != SystemMode::IDLE && sensorsOk) maybeLog();
    }
    checkThermal();
    updateFan();
    applyOutputs();
}

static const char* const kEngineHeatBlocksRecharge =
    "Engine Heat is on. Stop it first: a Recharge and the heater share one 15 A circuit.";

const char* StateMachine::startBlockReason(Command cmd, CommandSource source) const {
    if (cmd == Command::STOP || cmd == Command::STOP_REMOTE || cmd == Command::STOP_ADMIN ||
        cmd == Command::FORCE_COOLDOWN || cmd == Command::NONE) {
        return "Invalid start.";
    }
    if (_mode != SystemMode::IDLE) return "A cycle is already running.";
    if (relay.faulted()) return "Relay driver fault: the outputs did not read back.\nCheck the controller board.";
    if (relay.testActive()) {
        static char text[80];
        snprintf(text, sizeof(text), "A relay test pulse is running.\nWait %lu seconds and try again.",
                 (unsigned long)(RELAY_TEST_PULSE_MS / 1000UL));
        return text;
    }
    float fahrenheit = NAN;
    if (thermalFault(fahrenheit) != StopReason::NONE) {
        return "Temperature is above the safety limit.\nLet the system cool and try again.";
    }
    const bool dryer = cmd == Command::START_DRYER_MANUAL || cmd == Command::START_DRYER_AUTO;
    if (beadsWet()) {
        if (cmd == Command::START_PURGE) {
            return "Desiccant not regenerated.\nRun a full Recharge first.";
        }
        if (dryer && source == CommandSource::REMOTE) {
            return "Desiccant not regenerated. Run a full Recharge at the unit first.";
        }
    }
    switch (cmd) {
        case Command::START_PURGE:
        case Command::START_DRYER_MANUAL:
            if (!toEngineReady()) {
                return "To-Engine sensor unavailable.\nCheck the sensor node and try again.";
            }
            break;
        case Command::START_DRYER_AUTO:
            if (!toEngineReady() || !fromEngineReady()) {
                return "Auto Cycle needs both sensors.\nCheck the sensor node and try again.";
            }
            break;
        case Command::START_RECHARGE:
            if (engineHeatActive()) return kEngineHeatBlocksRecharge;
            return rechargeSensorBlockReason();
        default:
            return "Unknown command.";
    }
    // A dryer under the desiccant lock runs a recharge first, so it needs those readings too.
    if (dryer && beadsWet()) {
        if (engineHeatActive()) return kEngineHeatBlocksRecharge;
        return rechargeSensorBlockReason();
    }
    return nullptr;
}

bool StateMachine::beadsWet() const { return runStateBeadsWet(); }

/* Readings a recharge needs before it may start, whether from the screen or
   from a saturated dryer cycle. nullptr when they are all present. The vent
   pressure sensor is required (2026-11-24): without it the valve position
   cannot be confirmed, so no recharge pump pulse may run. */
const char* StateMachine::rechargeSensorBlockReason() const {
    if (!toEngineReady() || !chamberReady()) {
        return "Recharge needs To-Engine and\nthe chamber thermistor.";
    }
    if (!ventSensorOk()) {
        return "Recharge needs the vent pressure sensor.\nCheck the pressure module and its cable.";
    }
    return nullptr;
}

/* Vent pressure reading present, or the check is compiled out. */
bool StateMachine::ventSensorOk() const {
#if VENT_PRESSURE_CHECK_ENABLED
    return pressureReady();
#else
    return true;
#endif
}

const char* StateMachine::startBenchPurge(uint8_t hours) {
    if (!hours || hours > BENCH_PURGE_MAX_HOURS) return "Invalid bench Purge duration.";
    if (_pendingCmd != Command::NONE) return "Another command is pending.";
    const char* block = startBlockReason(Command::START_PURGE);
    if (block) return block;
    if (!command(Command::START_PURGE)) return "Unable to start Purge.";
    _pendingBenchHours = hours;
    return nullptr;
}

bool StateMachine::command(Command cmd, CommandSource source) {
    if (cmd == Command::NONE) return false;
    const bool stop = cmd == Command::STOP || cmd == Command::STOP_REMOTE || cmd == Command::STOP_ADMIN ||
                      cmd == Command::FORCE_COOLDOWN;
    if (!stop && startBlockReason(cmd, source) != nullptr) {
        Serial.println(startBlockReason(cmd, source));
        return false;
    }
    _pendingBenchHours = 0;
    _pendingCmd = cmd;
    _pendingSource = source;
    return true;
}

void StateMachine::reportRestart(SystemMode interrupted, const char* cause) {
    formatStopMessage(_stopText, sizeof(_stopText), StopReason::CONTROLLER_RESTART,
                      interrupted, cause, false);
    _stopMessage = _stopText;
    printStopLine(StopReason::CONTROLLER_RESTART, interrupted, _stopMessage);
    logger.logStop((uint8_t)StopReason::CONTROLLER_RESTART,
                   stopReasonName(StopReason::CONTROLLER_RESTART), interrupted, _stopMessage);
}

void StateMachine::notice(StopReason reason, const char* detail) {
    formatStopMessage(_stopText, sizeof(_stopText), reason, SystemMode::IDLE, detail, false);
    _stopMessage = _stopText;
    printStopLine(reason, SystemMode::IDLE, _stopMessage);
    logger.logStop((uint8_t)reason, stopReasonName(reason), SystemMode::IDLE, _stopMessage);
}

const char* StateMachine::takeStopMessage() {
    const char* message = _stopMessage;
    _stopMessage = nullptr;
    return message;
}

void StateMachine::enterMode(SystemMode newMode) {
    SystemMode oldMode = _mode;
    _mode = newMode;
    _modeStartTime = millis();
    _phaseStartTime = _modeStartTime;
    _inGracePeriod = true;
    _resetsThisCycle = 0;
    _resumeCheckPending = false;
    _rechargeGoodCycles = 0;
    resetRechargeRatio();
    _stopMessage = nullptr;
    _lastLogTime = millis();
    resetSaturation();
    _heaterOn = false;
    _pumpOn = false;
    _fanOn = false;
    _safetyCheckCount = 0;
    _sensorLost = false;
    switch (newMode) {
        case SystemMode::PURGE:
            _pumpOn = true;
            _purgeQualified = false;
            break;
        case SystemMode::DRYER_MANUAL:
            _autoQuickCycles = 0;
            _manualPhase = ManualPhase::ON;
            _pumpOn = true;
            break;
        case SystemMode::DRYER_AUTO:
            _autoQuickCycles = 0;
            // Start with a real sample: run the pump so engine air reaches the From-Engine
            // sensor, settle, then read. Starting in DRYING read the first packet right
            // after the pump started, which was only dry air sitting in the chamber.
            // setAutoPhase() prints "Auto phase 4" so the first sample shows in the log.
            setAutoPhase(AutoPhase::SAMPLE_RUN);
            _pumpOn = true;
            break;
        case SystemMode::RECHARGE:
            _rechargePhase = RechargePhase::HEATING;
            // Intent only (2026-12-09): applyOutputs() opens the valves in this same
            // update() pass, and regulateHeater() starts the heat-up ramp on the next
            // pass from a fresh chamber reading. The heater is never switched on here.
            _heaterOn = false;
            _valveEnergized = true;
            _rechargeFailure = false;
            _rechargeFailureReason = StopReason::NONE;
            _rechargeEnd = RechargeEnd::NONE;
            _soakDone = false;
            _pulsingStartMs = 0;
            _cycleBaseCount = 0;
            _cycleBaseHead = 0;
            _cyclePeak = NAN;
            _cycleNo = 0;
            _chamberReachedTarget = false;
            _rechargeTimedOut = false;
            _ventRef = 0;
            _ventRefFrozen = false;
            _ventRefWaitStartMs = 0;
            _ventRefCount = 0;
            _ventRefHead = 0;
            _ventRefLastStamp = 0;
            _ventLastRef = 0;
            _ventGoodPulses = 0;
            _ventBadPulses = 0;
            _ventPulsePeak = 0;
            _ventPulseSamples = 0;
            _ventPulseLastStamp = 0;
            _ventPulseHead = 0;
            _ventLastStep = 0;
            _ventLastStepValid = false;
            _cooldownWindow = UINT32_MAX;
            _cooldownPulseRun = false;
            _pulseCount = 0;
            _valveNoCurrentCount = 0;
            _valveCommandMs = millis();
            _valveCheckMs = 0;
            _heaterCheckArmed = false;
            _heaterOnMs = 0;
            _heaterCheckLastMs = millis();
            runStateSetBeadsWet(true);  // cleared only when this recharge passes (finishRecharge)
            Serial.println(F("Recharge started - valve open loop"));
            break;
        default:
            break;
    }
    logger.logModeChange(oldMode, newMode);
    runStateSave(newMode);
    Serial.print(F("Mode -> "));
    Serial.println(systemModeName(newMode));
}

void StateMachine::stopWith(StopReason reason, const char* detail, bool afterCooldown) {
    SystemMode oldMode = _mode;
    _mode = SystemMode::IDLE;
    _pumpOn = false;
    _heaterOn = false;
    _fanOn = false;
    _valveEnergized = false;
    _appliedValve = false;
    _appliedValveFrom = false;
    setValve(false);
    _inGracePeriod = false;
    _pendingCmd = Command::NONE;
    _benchHours = _pendingBenchHours = 0;
    _sensorLost = false;
    _autoRechargeArmed = false;
    resetSaturation();
    relay.allOff();
    _appliedPump = false;
    _appliedHeater = false;
    _appliedFan = false;
    if (oldMode == SystemMode::IDLE) {
        // Nothing was running (for example Stop while idle). Outputs are forced
        // off above. No new message, and a message still waiting is kept.
        return;
    }
    if (oldMode == SystemMode::RECHARGE) {
        _rechargeFailure = false;
        _rechargeEnd = RechargeEnd::NONE;
        _chamberReachedTarget = false;
        _rechargeTimedOut = false;
        _rechargeTriggeredByCycle = false;
        _rechargeResumeMode = SystemMode::IDLE;
        _valveNoCurrentCount = 0;
        Serial.println(F("Recharge ended - valve closed loop"));
        probeCareRechargeEnded();
    }
    if (reason == StopReason::USER || reason == StopReason::USER_REMOTE ||
        reason == StopReason::ADMIN_STOP) {
        // Stop on the screen or the remote page: back to Idle, nothing to explain (user, 2026-11-29).
        // The log line still says S01 or S02.
        _stopMessage = nullptr;
    } else {
        formatStopMessage(_stopText, sizeof(_stopText), reason, oldMode, detail, afterCooldown);
        _stopMessage = _stopText;
    }
    logger.logModeChange(oldMode, SystemMode::IDLE);
    runStateSave(SystemMode::IDLE);
    printStopLine(reason, oldMode, _stopMessage);
    logger.logStop((uint8_t)reason, stopReasonName(reason), oldMode, _stopMessage);
}

void StateMachine::updatePurge() {
    _pumpOn = true;
    _heaterOn = false;
    if (!_purgeQualified && (millis() - _modeStartTime) >= PURGE_QUALIFY_MS) {
        _purgeQualified = true;
        _purgeSeen = true;
        _purgeEpoch = systemClockEpoch();
        systemClockSavePurge();
        Serial.printf("Purge qualified after %lu seconds\n", (unsigned long)(PURGE_QUALIFY_MS / 1000UL));
    }
    if (!_benchHours && millis() - _modeStartTime >= PURGE_MAX_MS) stopWith(StopReason::PURGE_MAX_TIME);
}

void StateMachine::updateManual() {
    _heaterOn = false;
    uint32_t onMs = (uint32_t)config.dryerOnMinutes * 60000UL;
    uint32_t offMs = (uint32_t)config.dryerOffHours * 3600000UL;
    if (_manualPhase == ManualPhase::ON) {
        _pumpOn = true;
        if (phaseElapsed() >= onMs) setManualPhase(ManualPhase::OFF);
    } else {
        _pumpOn = false;
        if (phaseElapsed() >= offMs) setManualPhase(ManualPhase::ON);
    }
}

void StateMachine::updateAuto() {
    _heaterOn = false;
    float target = (float)config.dryerTargetRH;
    switch (_autoPhase) {
        case AutoPhase::DRYING:
            _pumpOn = true;
            // Do not trust a reading until the pump has run long enough to bring engine
            // air to the sensor. The first packets after the pump starts are old air.
            if (phaseElapsed() >= AUTO_SAMPLE_RUN_MS && fromEngineSampleReady() &&
                !probeBusy(Probe::FROM_ENGINE) && sensors.fromEngineRH <= target) {
                _autoQuickCycles = 0;
                setAutoPhase(AutoPhase::WAITING);
            } else if (phaseElapsed() >= AUTO_MAX_RUN_MS) {
                _pumpOn = false;
                setAutoPhase(AutoPhase::COOLDOWN);
            }
            break;
        case AutoPhase::COOLDOWN:
            _pumpOn = false;
            if (phaseElapsed() >= AUTO_COOLDOWN_MS) {
                setAutoPhase(AutoPhase::QUICK_SAMPLE);
            }
            break;
        case AutoPhase::QUICK_SAMPLE:
            // Pump first so engine air reaches the sensor, then a short settle, then read.
            // This used to wait with the pump off and read stale chamber air.
            _pumpOn = phaseElapsed() < AUTO_SAMPLE_RUN_MS;
            if (phaseElapsed() < AUTO_SAMPLE_RUN_MS + AUTO_SAMPLE_SETTLE_MS) break;
            if (!fromEngineSampleReady()) break;
            // R1: the probe was dried at the start of this sample; wait for it to recover.
            if (probeBusy(Probe::FROM_ENGINE) &&
                phaseElapsed() < AUTO_SAMPLE_RUN_MS + AUTO_SAMPLE_SETTLE_MS + AUTO_PROBE_WAIT_MAX_MS) break;
            if (sensors.fromEngineRH <= target) {
                _autoQuickCycles = 0;
                setAutoPhase(AutoPhase::WAITING);
            } else if (_autoQuickCycles < AUTO_MAX_QUICK_CYCLES) {
                _autoQuickCycles++;
                setAutoPhase(AutoPhase::DRYING);
            } else {
                _autoQuickCycles = 0;
                setAutoPhase(AutoPhase::WAITING);
            }
            break;
        case AutoPhase::WAITING:
            _pumpOn = false;
            if (phaseElapsed() >= AUTO_SAMPLE_INTERVAL_MS) {
                setAutoPhase(AutoPhase::SAMPLE_RUN);
            }
            break;
        case AutoPhase::SAMPLE_RUN:
            _pumpOn = true;
            if (phaseElapsed() >= AUTO_SAMPLE_RUN_MS) {
                setAutoPhase(AutoPhase::SAMPLE_SETTLE);
            }
            break;
        case AutoPhase::SAMPLE_SETTLE:
            _pumpOn = false;
            if (phaseElapsed() < AUTO_SAMPLE_SETTLE_MS) break;
            if (!fromEngineSampleReady()) break;
            // R1: the probe was dried at the start of this sample; wait for it to recover.
            if (probeBusy(Probe::FROM_ENGINE) && phaseElapsed() < AUTO_SAMPLE_SETTLE_MS + AUTO_PROBE_WAIT_MAX_MS) break;
            if (sensors.fromEngineRH > target) setAutoPhase(AutoPhase::DRYING);
            else setAutoPhase(AutoPhase::WAITING);
            break;
    }
}

void StateMachine::updateRecharge(bool sensorsOk) {
    /* Sensor loss (2026-11-24). While required readings are missing there is no
       heat without a fresh chamber reading and no pump pulse that the vent check
       cannot confirm. When the grace runs out, the failure cool down starts once
       and then advances on time even if the sensors never come back. */
    const bool lossExpired = !sensorsOk && _sensorLost &&
                             millis() - _sensorLostSinceMs >= SENSOR_LOSS_GRACE_MS;
    if (lossExpired && !_rechargeFailure) {
        rechargeFailureCooldown(sensorLossReason());
        if (_mode != SystemMode::RECHARGE) return;
    }

    // Heat-up backstop. The max run time below only starts once the chamber reaches
    // target, so a heater or thermistor fault that never gets there needs its own limit.
    // The chamber may be hot, so it cools down with the valves venting before it stops.
    if (!_chamberReachedTarget && _rechargePhase == RechargePhase::HEATING &&
        millis() - _modeStartTime >= RECHARGE_HEATUP_MAX_MS) {
        Serial.println(F("Recharge heat-up timed out - chamber never reached target"));
        rechargeFailureCooldown(StopReason::HEATUP_TIMEOUT);
        if (_mode != SystemMode::RECHARGE) return;
    }
    if (!_rechargeTimedOut && _chamberReachedTarget &&
        millis() - _chamberReachedMs >= RECHARGE_MAX_MS &&
        (_rechargePhase == RechargePhase::PULSE_ON ||
         _rechargePhase == RechargePhase::SOAK ||
         _rechargePhase == RechargePhase::PULSE_WAIT)) {
        // Max run time, counted from the moment the chamber first reached target
        // (heat-up does not count). Latch it once so it cannot re-fire and run the normal cool down and safety check before
        // stopping. A cycle already in cool down or the safety check finishes
        // normally and is reported as complete.
        _rechargeTimedOut = true;
        Serial.printf("Recharge %luh max at temperature - cool down, line purge, then safety check\n",
                      (unsigned long)(RECHARGE_MAX_MS / 3600000UL));
        setRechargePhase(RechargePhase::COOLDOWN);
    }
    checkValveCurrent();
    if (_mode != SystemMode::RECHARGE) return;  // Coil fault stopped the cycle.

    const bool cooling = _rechargePhase == RechargePhase::COOLDOWN ||
                         _rechargePhase == RechargePhase::SAFETY_PULSE ||
                         _rechargePhase == RechargePhase::SAFETY_WAIT ||
                         _rechargePhase == RechargePhase::SAFETY_PREP ||
                         _rechargePhase == RechargePhase::PURGE;
    if (cooling) {
        _heaterOn = false;
        _heaterCheckArmed = false;
    } else if (_resumeCheckPending) {
        _heaterOn = false;  // after a reset: no heat until one vent-check pulse has been judged OK
        _heaterCheckArmed = false;
    } else {
        if (sensorsOk || chamberReady()) {
            regulateHeater();  // may hold the previous command briefly; never newly heats on a stale reading
        } else {
            _heaterOn = false;
        }
        checkHeaterResponse();
        if (_mode != SystemMode::RECHARGE) return;
    }

    if (!sensorsOk && _rechargePhase != RechargePhase::COOLDOWN) {
        holdRechargeForSensors();
        return;
    }

    probeCareSetStage(cooling ? ProbeStage::RECHARGE_COOL : ProbeStage::RECHARGE_HOT);
    cycleTrack();

    switch (_rechargePhase) {
        case RechargePhase::HEATING:
            _pumpOn = false;
            if (chamberReady() &&
                celsiusToFahrenheit(sensors.chamberTemp) >= (float)RECHARGE_TARGET_TEMP_F) {
                _chamberReachedTarget = true;
                _chamberReachedMs = millis();  // the long-pulse hour counts from here, not from start
                setRechargePhase(RechargePhase::PULSE_ON);
            }
            break;
        case RechargePhase::PULSE_ON: {
            // The pulse is judged against the pump-off pressure just before it. No
            // steady reference, no pulse: the pump stays off (fails closed after 2 min).
            if (!_ventRefFrozen && !beginVentPulse()) break;
            if (!_runStarted) {
                _runStarted = true;
                _nextVentCheckMs = RECHARGE_RUN_CHECK_MS;
                _runCount = 0;
                _runHead = 0;
                // The probe is burned off in every pause and still recovering at the start of a run, so the start value
                // is the last clean reading from before it (the end of the previous run).
                _runStartExitValid = _lastCleanExitValid;
                _runStartExitC = _lastCleanExitC;
            }
            _pumpOn = true;
            trackVentPulse();  // every reading of this pulse, judged on their median
            // Run length: 10 s for the first (vent-check) pulse, then the stage's run time (RECHARGE_STAGES).
            uint32_t pulseMs = (_pulseCount == 0) ? RECHARGE_FIRST_PULSE_MS : runPlan().onMs;
            const uint32_t runElapsed = phaseElapsed();
            if (runElapsed < pulseMs) {
                // Long runs: the vent check is judged 10 s in and every 10 s after, so a blocked line or a lost
                // flow stops the cycle within about 10 s, not at the end of the run.
                if (!ventRunCheck(runElapsed, "recharge run")) return;  // Stopped with VALVE_SUSPECT or VENT_BLOCKED.
                // Cold-front guard: the exit air fell far below its start value, the bed is being cooled. End the
                // run here (a pause lets the mat catch up). Not a stop.
                if (_pulseCount > 0 && runElapsed >= 5000UL && _runStartExitValid && toEngineReady() &&
                    !probeBusy(Probe::TO_ENGINE) &&
                    (_runStartExitC - sensors.toEngineTemp) > RECHARGE_COLD_FRONT_C) {
                    _coldFronts++;
                    Serial.printf("Cold front: exit air %.1f C, %.1f C below the start of the run - run ended early after %lu s (%u so far)\n",
                                  sensors.toEngineTemp, _runStartExitC - sensors.toEngineTemp,
                                  (unsigned long)(runElapsed / 1000UL), (unsigned)_coldFronts);
                    pulseMs = runElapsed;
                }
            }
            if (phaseElapsed() < pulseMs) break;
            _pumpOn = false;
            const VentResult vent = judgeVentPulse("recharge");
            if (vent == VentResult::FAULT) return;  // Stopped with VALVE_SUSPECT.
            if (vent == VentResult::NOT_JUDGED) {
                setRechargePhase(RechargePhase::PULSE_WAIT);  // does not count as a pulse
                break;
            }
            if (_pulseCount < 255) _pulseCount++;
            _resumeCheckPending = false;  // the vent path is proven again
            printCycleRecord(pulseMs);
            // R1: the probe was dried during the wait. A reading taken while it is
            // still heating or recovering is not counted either way.
            const bool probeHeld = probeBusy(Probe::TO_ENGINE);
            if (toEngineSampleReady() && !probeHeld) {
                if (sensors.toEngineRH <= RECHARGE_TARGET_RH) {
                    if (_rechargeGoodCycles < 255) _rechargeGoodCycles++;
                } else {
                    _rechargeGoodCycles = 0;
                }
            }
            Serial.printf("Recharge sample %.1f%% good %u/%u%s\n",
                          toEngineSampleReady() ? sensors.toEngineRH : -1.0f,
                          _rechargeGoodCycles, RECHARGE_GOOD_CYCLES,
                          probeHeld ? " (probe still drying, not counted)"
                                    : (probeDriedWithin(Probe::TO_ENGINE, 300000UL)
                                           ? " (dried probe)" : " (probe not dried)"));
            // End rule (2026-12-10): with a fresh ambient reading the water ratio decides;
            // without one, today's RECHARGE_TARGET_RH rule (the 4.3 has no ambient sensor).
            // Since 2026-12-13 (RECHARGE_EARLY_END 0) the ratio is logged only; RECHARGE_MAX_MS ends the hot phase.
            if (ambientReady()) {
                if (toEngineSampleReady() && !probeHeld && rechargeRatioDone()) {
                    setRechargePhase(RechargePhase::COOLDOWN);
                    return;
                }
            } else if (RECHARGE_EARLY_END && _rechargeGoodCycles >= RECHARGE_GOOD_CYCLES) {
                setRechargePhase(RechargePhase::COOLDOWN);
                return;
            }
            if (!_soakDone) {
                // The first pulse proved the vent path with the chamber at temperature. Now the heat soak.
                _soakDone = true;
                Serial.printf("Heat soak %lu min, pump off\n", (unsigned long)(RECHARGE_SOAK_MS / 60000UL));
                setRechargePhase(RechargePhase::SOAK);
                break;
            }
            setRechargePhase(RechargePhase::PULSE_WAIT);
            break;
        }
        case RechargePhase::SOAK:
            _pumpOn = false;
            if (phaseElapsed() >= RECHARGE_SOAK_MS) {
                _pulsingStartMs = millis();
                Serial.println(F("Heat soak done - pump stages start"));
                setRechargePhase(RechargePhase::PULSE_ON);
            }
            break;
        case RechargePhase::PULSE_WAIT:
            _pumpOn = false;
            // Burn-off in every pause (user, 2026-12-17): two SHT40 heater pulses early in the pause, with the pump off,
            // keep droplets off the probe. The pause is long enough for the pulses; the recovery runs into the next
            // run, whose last 20 s are the steady reading.
            if (!_probeDryAsked && phaseElapsed() >= 1500UL) {
                _probeDryAsked = true;
                probeDry(Probe::TO_ENGINE, PROBE_DRY_PULSES, "between pump runs");
            }
            if (phaseElapsed() >= stageWaitMs()) {
                setRechargePhase(RechargePhase::PULSE_ON);
            }
            break;
        case RechargePhase::COOLDOWN: {
            _heaterOn = false;
            _fanOn = true;
            // Cool down: heater off, case fan on, valves OPEN, pump 10 s ON / 60 s OFF
            // when the vent check can confirm it. Ends at 120 F or after 2 hours.
            // sensors.chamberTemp is Celsius, so convert before comparing. It was compared
            // to 120 as is, which is 248 F, so the cool down ended at once on every run.
            // Runs on time alone when the sensors are missing (failure cool down).
            const uint32_t cooldownMs = phaseElapsed();
            const float coolTargetF = coolDownTargetF();
            const bool coolReached = chamberReady() &&
                                     celsiusToFahrenheit(sensors.chamberTemp) <= coolTargetF;
            if (coolReached || cooldownMs >= RECHARGE_COOLDOWN_MS) {
                _pumpOn = false;
                resetVentPulse();
                if (coolReached) {
                    Serial.printf("Cool down done after %lu min: chamber at or below %.0f F\n",
                                  (unsigned long)(cooldownMs / 60000UL), coolTargetF);
                } else {
                    Serial.printf("Cool down done after %lu min: time limit\n", (unsigned long)(cooldownMs / 60000UL));
                }
                if (_rechargeFailure) {
                    StopReason reason = _rechargeFailureReason;
                    _valveEnergized = false;
                    stopWith(reason, nullptr, true);
                    return;
                }
                // Line purge first (2026-12-13), so the safety samples read the beads and not
                // the wet exhaust left in the line by the cool down.
                Serial.println(F("Line purge before the safety samples"));
                _purgeStartMs = millis();
                setRechargePhase(RechargePhase::PURGE);
                break;
            }
            runCooldownPulse(cooldownMs);
            break;
        }
        case RechargePhase::SAFETY_PREP: {
            // R1: the safety sample decides the cycle, and the probe has just spent
            // hours in saturated exhaust. Dry it first. Water only reads high, so if
            // the node refuses (probe too hot) the sample is still taken.
            _heaterOn = false;
            _pumpOn = false;
            if (!_probeDryAsked) {
                _probeDryAsked = true;
                probeDry(Probe::TO_ENGINE, PROBE_DRY_PULSES_LONG, "before a safety sample");
                break;
            }
            const bool ready = probeDriedWithin(Probe::TO_ENGINE, SAFETY_PREP_DRIED_MS) ||
                               (!probeBusy(Probe::TO_ENGINE) && probeRefused(Probe::TO_ENGINE));
            if (ready || phaseElapsed() >= SAFETY_PREP_MAX_MS) {
                if (!probeDriedWithin(Probe::TO_ENGINE, SAFETY_PREP_DRIED_MS)) {
                    Serial.println(F("Safety prep: To-Engine probe not dried, sample taken anyway"));
                }
                setRechargePhase(RechargePhase::SAFETY_PULSE);
            }
            break;
        }
        case RechargePhase::SAFETY_PULSE: {
            _heaterOn = false;
            if (!_ventRefFrozen && !beginVentPulse()) break;
            _pumpOn = true;
            trackVentPulse();
            if (phaseElapsed() < SAFETY_PULSE_MS) break;
            _pumpOn = false;
            const VentResult vent = judgeVentPulse("safety");
            if (vent == VentResult::FAULT) return;
            if (vent == VentResult::NOT_JUDGED) {
                setRechargePhase(RechargePhase::SAFETY_PULSE);  // run the pulse again
                break;
            }
            setRechargePhase(RechargePhase::SAFETY_WAIT);
            break;
        }
        case RechargePhase::SAFETY_WAIT:
            _heaterOn = false;
            _pumpOn = false;
            if (phaseElapsed() >= SAFETY_SAMPLE_INTERVAL_MS) {
                if (!toEngineSampleReady()) break;
                float probeRH = 0.0f, probeC = 0.0f, ambientC = NAN;
                const float judgedRH = safetySampleRH(&probeRH, &probeC, &ambientC);
                Serial.printf("Safety sample %u/%u: To-Engine %.1f%% at %.1f C = %.1f%% at ambient %.1f C, gate %.0f%%\n",
                              (unsigned)(_safetyCheckCount + 1), SAFETY_SAMPLE_COUNT, probeRH, probeC, judgedRH,
                              ambientC, SAFETY_PASS_RH);
                if (judgedRH <= SAFETY_PASS_RH) {
                    _safetyCheckCount++;
                    if (_safetyCheckCount >= SAFETY_SAMPLE_COUNT) {
                        // Passed (the line was purged before the samples): finishRecharge() seals
                        // the system (or resumes the dryer cycle).
                        Serial.println(F("Safety check passed - sealing"));
                        finishRecharge();
                        return;
                    }
                } else {
                    Serial.printf("Safety sample above %.0f%% - fail safe to idle (%s)\n", SAFETY_PASS_RH,
                                  probeDriedWithin(Probe::TO_ENGINE, SAFETY_PREP_DRIED_MS + SAFETY_SAMPLE_INTERVAL_MS)
                                      ? "dried probe" : "probe not dried");
                    _valveEnergized = false;
                    char detail[96];
                    snprintf(detail, sizeof(detail), "To-Engine read %.1f%% after the cool down. It must be %.0f%% or less.",
                             judgedRH, SAFETY_PASS_RH);
                    stopWith(StopReason::SAFETY_FAILED, detail);
                    return;
                }
                setRechargePhase(RechargePhase::SAFETY_PREP);
            }
            break;
        case RechargePhase::PURGE: {
            // Vent purge (user decision 2026-11-25): pump on in segments with the valves
            // venting outside, heater off. Each segment is judged against a fresh pump-off
            // reference, so the vent pressure check stays on throughout.
            _heaterOn = false;
            if (!_ventRefFrozen) {
                if (millis() - _purgeStartMs >= RECHARGE_PURGE_MS) {
                    Serial.println(F("Vent purge done - safety samples"));
                    _pumpOn = false;
                    _safetyCheckCount = 0;
                    setRechargePhase(RechargePhase::SAFETY_PREP);
                    return;
                }
                if (!beginVentPulse()) break;
                _purgeLowSinceMs = 0;
            }
            _pumpOn = true;
            trackVentPulse();
            // A long segment is watched while it runs: the median of the newest
            // VENT_LIVE_MEDIAN_SAMPLES readings must stay above the reference by the
            // minimum step, so a valve that moves is caught in seconds and one stray
            // reading neither stops the purge nor hides a fault (2026-12-10).
            if (phaseElapsed() >= RECHARGE_PURGE_FLOW_CHECK_AFTER_MS && pressureReady() && _ventPulseSamples > 0) {
                const int32_t liveStep = ventPulseMedian(VENT_LIVE_MEDIAN_SAMPLES) - _ventRef;
                char detail[96];
                if (liveStep >= VENT_PRESSURE_BLOCKED_STEP) {
                    Serial.printf("Vent purge: pressure rose %ld, line blocked\n", (long)liveStep);
                    snprintf(detail, sizeof(detail), "The purge raised the vent pressure %ld counts. More than %ld means the line is blocked.",
                             (long)liveStep, (long)VENT_PRESSURE_BLOCKED_STEP);
                    stopWith(StopReason::VENT_BLOCKED, detail);
                    return;
                }
                if (liveStep < VENT_PRESSURE_MIN_STEP) {
                    if (_purgeLowSinceMs == 0) {
                        _purgeLowSinceMs = millis();
                    } else if (millis() - _purgeLowSinceMs >= RECHARGE_PURGE_LOW_MS) {
                        Serial.printf("Vent purge: pressure fell to %ld over the reference - valve suspect\n", (long)liveStep);
                        snprintf(detail, sizeof(detail), "The purge pressure fell to %ld counts over the reference. It needs %ld.",
                                 (long)liveStep, (long)VENT_PRESSURE_MIN_STEP);
                        stopWith(StopReason::VALVE_SUSPECT, detail);
                        return;
                    }
                } else {
                    _purgeLowSinceMs = 0;
                }
            }
            if (phaseElapsed() < RECHARGE_PURGE_SEGMENT_MS) break;
            _pumpOn = false;
            const VentResult vent = judgeVentPulse("purge");
            if (vent == VentResult::FAULT) return;  // Stopped with VALVE_SUSPECT or VENT_BLOCKED.
            break;
        }
    }
}

/* Water vapour pressure in kPa (Magnus, the formula of tools/recharge_moisture.py). */
static float vapourKpa(float rh, float celsius) {
    return rh / 100.0f * 0.61094f * expf(17.625f * celsius / (celsius + 243.04f));
}

/* The To-Engine reading a safety sample is judged on: the RH the same air has at the ambient temperature
   (SAFETY_RH_AT_AMBIENT), else the probe's own RH. */
float StateMachine::safetySampleRH(float* probeRH, float* probeC, float* ambientC) const {
    *probeRH = sensors.toEngineRH;
    *probeC = sensors.toEngineTemp;
    *ambientC = ambientReady() ? sensors.ambientTemp : NAN;
    if (!SAFETY_RH_AT_AMBIENT || !ambientReady()) return sensors.toEngineRH;
    const float satAtAmbient = vapourKpa(100.0f, sensors.ambientTemp);
    if (!(satAtAmbient > 0.0f)) return sensors.toEngineRH;
    return vapourKpa(sensors.toEngineRH, sensors.toEngineTemp) / satAtAmbient * 100.0f;
}

void StateMachine::resetRechargeRatio() {
    _ratioLowCycles = 0;
    _ratioFlatCycles = 0;
    _ratioHead = 0;
    _ratioCount = 0;
    _lastRatioValid = false;
}

/* Recharge end rule with the ambient sensor (user, 2026-12-10; numbers in config.h).
   Called at a counted pulse end with a clean To-Engine sample and a fresh ambient
   reading. A pulse without them counts neither way, like the RECHARGE_TARGET_RH rule.
   True when the hot phase should end. */
bool StateMachine::rechargeRatioDone() {
    const float exhaust = vapourKpa(sensors.toEngineRH, sensors.toEngineTemp);
    const float ambient = vapourKpa(sensors.ambientRH, sensors.ambientTemp);
    if (!(ambient > 0.0f) || !(exhaust >= 0.0f)) {
        Serial.printf("Recharge ratio not counted (exhaust %.3f kPa, ambient %.3f kPa)\n", exhaust, ambient);
        return false;
    }
    const float ratio = exhaust / ambient;
    const uint32_t now = millis();
    _lastRatio = ratio;
    _lastRatioValid = true;

    // The kept ratio closest to RECHARGE_PLATEAU_MS ago (and at least that old).
    bool haveOld = false;
    float old = 0.0f;
    uint32_t oldAge = 0;
    for (uint8_t i = 0; i < _ratioCount; ++i) {
        const uint32_t age = now - _ratioMs[i];
        if (age >= RECHARGE_PLATEAU_MS && (!haveOld || age < oldAge)) {
            haveOld = true;
            old = _ratioValue[i];
            oldAge = age;
        }
    }
    const uint8_t newest = (uint8_t)((_ratioHead + RATIO_RING - 1) % RATIO_RING);
    if (_ratioCount == 0 || now - _ratioMs[newest] >= RECHARGE_RATIO_KEEP_MS) {
        _ratioValue[_ratioHead] = ratio;
        _ratioMs[_ratioHead] = now;
        _ratioHead = (uint8_t)((_ratioHead + 1) % RATIO_RING);
        if (_ratioCount < RATIO_RING) _ratioCount++;
    }

    const bool low = ratio <= RECHARGE_END_RATIO;
    const float fall = (haveOld && old > 0.0f) ? (old - ratio) / old : 0.0f;
    const bool flat = haveOld && old > 0.0f && fall < RECHARGE_PLATEAU_FALL;
    _ratioLowCycles = low ? (uint8_t)(_ratioLowCycles < 255 ? _ratioLowCycles + 1 : 255) : 0;
    _ratioFlatCycles = flat ? (uint8_t)(_ratioFlatCycles < 255 ? _ratioFlatCycles + 1 : 255) : 0;
    const uint32_t hotMin = (now - _chamberReachedMs) / 60000UL;
    const bool minDone = now - _chamberReachedMs >= RECHARGE_MIN_HOT_MS;
    char fallText[40];
    if (haveOld) snprintf(fallText, sizeof(fallText), "%.1f%% in %lu min", fall * 100.0f, (unsigned long)(oldAge / 60000UL));
    else snprintf(fallText, sizeof(fallText), "not yet");
    Serial.printf("Recharge ratio %.2f exhaust %.3f kPa ambient %.3f kPa | low %u/%u flat %u/%u | fall %s | %lu min hot\n",
                  ratio, exhaust, ambient, _ratioLowCycles, RECHARGE_GOOD_CYCLES, _ratioFlatCycles,
                  RECHARGE_GOOD_CYCLES, fallText, (unsigned long)hotMin);
    if (!RECHARGE_EARLY_END || !minDone) return false;
    if (_ratioLowCycles >= RECHARGE_GOOD_CYCLES) {
        Serial.printf("Recharge end: water ratio %.2f at or below %.2f for %u pulses\n", ratio, RECHARGE_END_RATIO,
                      RECHARGE_GOOD_CYCLES);
        return true;
    }
    if (_ratioFlatCycles >= RECHARGE_GOOD_CYCLES) {
        Serial.printf("Recharge end: water ratio %.2f stopped falling (%s)\n", ratio, fallText);
        return true;
    }
    return false;
}

/* The recharge passed: seal the system and either resume the dryer cycle that asked for
   it or stop as complete. A time-limited recharge with a passed safety check is a pass. */
void StateMachine::finishRecharge() {
    _valveEnergized = false;
    runStateSetBeadsWet(false);
    if (_rechargeEnd != RechargeEnd::NONE) {
        // Ended early on purpose (Stop, remote Stop, Admin force): the checks passed, so the lock is clear.
        const RechargeEnd kind = _rechargeEnd;
        const StopReason reason = kind == RechargeEnd::USER ? StopReason::USER
                                : kind == RechargeEnd::USER_REMOTE ? StopReason::USER_REMOTE
                                                                   : StopReason::RECHARGE_COMPLETE;
        Serial.println(F("Recharge ended early, safety check passed - desiccant lock cleared"));
        stopWith(reason, "Ended early: cooled, line purged and the safety check passed. The dryer is available.");
        if (kind != RechargeEnd::ADMIN) {
            snprintf(_stopText, sizeof(_stopText),
                     "Recharge ended early.\nCooled, line purged and the safety check passed.\n"
                     "The dryer is available. Code S%02u.", (unsigned)reason);
            _stopMessage = _stopText;
        }
        return;
    }
    const bool resumeWanted = _rechargeTriggeredByCycle &&
                              (_rechargeResumeMode == SystemMode::DRYER_MANUAL ||
                               _rechargeResumeMode == SystemMode::DRYER_AUTO);
    // The dryer resumes only with the sensors its start would need (2026-12-09). Before,
    // an Auto dryer resumed with From-Engine missing and stopped S06 30 s later.
    const bool resumeReady = _rechargeResumeMode == SystemMode::DRYER_AUTO
                                 ? toEngineReady() && fromEngineReady()
                                 : toEngineReady();
    if (resumeWanted && resumeReady) {
        SystemMode resumeMode = _rechargeResumeMode;
        _rechargeTriggeredByCycle = false;
        _rechargeResumeMode = SystemMode::IDLE;
        Serial.println(F("Recharge complete - resuming previous cycle"));
        probeCareRechargeEnded();
        // The recharge ended with S16 like any other stop: one "Stop:" line and one log entry
        // (2026-12-09: this path logged S16 without the serial line). No screen message,
        // because the dryer carries on.
        char detail[64];
        snprintf(detail, sizeof(detail), "Resuming the %s cycle.", systemModeName(resumeMode));
        char text[sizeof(_stopText)];
        formatStopMessage(text, sizeof(text), StopReason::RECHARGE_COMPLETE, SystemMode::RECHARGE, detail, false);
        printStopLine(StopReason::RECHARGE_COMPLETE, SystemMode::RECHARGE, text);
        logger.logStop((uint8_t)StopReason::RECHARGE_COMPLETE,
                       stopReasonName(StopReason::RECHARGE_COMPLETE),
                       SystemMode::RECHARGE, text);
        enterMode(resumeMode);
        return;
    }
    if (resumeWanted) {
        char detail[112];
        snprintf(detail, sizeof(detail), "The %s cycle could not resume: %s.",
                 systemModeName(_rechargeResumeMode),
                 _rechargeResumeMode == SystemMode::DRYER_AUTO ? "it needs To-Engine and From-Engine"
                                                               : "To-Engine is missing");
        Serial.println(F("Recharge complete - dryer cycle not resumed, sensors missing"));
        stopWith(StopReason::RECHARGE_COMPLETE, detail);
        return;
    }
    if (_rechargeTimedOut) {
        // A passed cool down safety check is a pass, even when the time limit ended the
        // hot phase (hot readings fall slowly; 15% at temperature can be out of reach).
        Serial.println(F("Recharge hit the time limit, cool down safety check passed - complete"));
        char detail[96];
        snprintf(detail, sizeof(detail),
                 "The %lu h limit ended the hot phase, and the cool down safety check passed.",
                 (unsigned long)(RECHARGE_MAX_MS / 3600000UL));
        stopWith(StopReason::RECHARGE_COMPLETE, detail);
        return;
    }
    stopWith(StopReason::RECHARGE_COMPLETE);
}

/* Heater response check (user idea 2026-11-24). Tracks the lowest chamber
   reading since the heater last proved it works (a rise of HEATER_MIN_RISE_F,
   or reaching target) and the heater-ON time since then. Only fresh chamber
   readings count, and only time the heater relay was really on. */
void StateMachine::checkHeaterResponse() {
    const uint32_t now = millis();
    const uint32_t elapsed = now - _heaterCheckLastMs;
    _heaterCheckLastMs = now;
    if (_rechargeFailure || !chamberReady()) return;
    const float fahrenheit = celsiusToFahrenheit(sensors.chamberTemp);
    if (!_heaterCheckArmed) {
        _heaterCheckArmed = true;
        _heaterCheckLowF = fahrenheit;
        _heaterOnMs = 0;
        return;
    }
    if (fahrenheit < _heaterCheckLowF) _heaterCheckLowF = fahrenheit;
    if (fahrenheit >= _heaterCheckLowF + HEATER_MIN_RISE_F ||
        fahrenheit >= (float)RECHARGE_TARGET_TEMP_F) {
        _heaterCheckLowF = fahrenheit;  // the heater works; start a new window
        _heaterOnMs = 0;
        return;
    }
    if (_appliedHeater) _heaterOnMs += elapsed;
    if (_heaterOnMs < HEATER_RESPONSE_MS) return;
    Serial.printf("Heater response fault: %.0f F, low %.0f F, %lu s of heater-on time\n",
                  fahrenheit, _heaterCheckLowF, (unsigned long)(_heaterOnMs / 1000UL));
    rechargeFailureCooldown(StopReason::HEATER_NO_RISE);
}

/* Required recharge readings are missing but the grace has not run out. No new
   decisions. The pump stops at once: a pulse the vent check cannot judge must
   not run. A cut pulse is not judged and is run again once the sensors return. */
void StateMachine::holdRechargeForSensors() {
    switch (_rechargePhase) {
        case RechargePhase::PULSE_ON:
            Serial.println(F("Recharge pulse cut short by a sensor dropout - not judged"));
            resetVentPulse();
            setRechargePhase(RechargePhase::PULSE_WAIT);
            break;
        case RechargePhase::SAFETY_PULSE:
            resetVentPulse();
            _phaseStartTime = millis();  // the full safety pulse runs once sensors are back
            break;
        case RechargePhase::PURGE:
            resetVentPulse();  // the segment in progress is cut and not judged; the next starts when sensors return
            break;
        default:
            break;
    }
    _pumpOn = false;
}

/* Cool down pump pulses (10 s ON, 60 s OFF) push the hot, wet air out of the
   vent. A pulse runs only when the vent pressure check can confirm the air is
   going outside, and it is judged like a recharge pulse. Without vent pressure
   the cool down runs on the case fan alone (user decision 2026-11-24). */
void StateMachine::runCooldownPulse(uint32_t cooldownMs) {
    const uint32_t window = cooldownMs / RECHARGE_COOLDOWN_INTERVAL_MS;
    const bool inPulse = (cooldownMs % RECHARGE_COOLDOWN_INTERVAL_MS) < RECHARGE_COOLDOWN_PULSE_ON_MS;
    if (window != _cooldownWindow) {
        _cooldownWindow = window;
        _nextVentCheckMs = RECHARGE_RUN_CHECK_MS;
        resetVentPulse();
        _cooldownPulseRun = inPulse && freezeVentReference();
        if (inPulse && !_cooldownPulseRun) {
            Serial.println(F("Cool down pulse skipped - no steady vent pressure reference to confirm the valves"));
        }
    }
    if (!_cooldownPulseRun) {
        _pumpOn = false;
        return;
    }
    if (!ventCheckReady()) {
        Serial.println(F("Cool down pulse cut short - vent pressure lost, not judged"));
        _cooldownPulseRun = false;
        _pumpOn = false;
        resetVentPulse();
        return;
    }
    if (inPulse) {
        _pumpOn = true;
        trackVentPulse();
        if (!ventRunCheck(cooldownMs % RECHARGE_COOLDOWN_INTERVAL_MS, "cool down run")) return;
        return;
    }
    _pumpOn = false;
    _cooldownPulseRun = false;
    judgeVentPulse("cool down");  // a fault stops the cycle
}

/* Purge age in 64-bit milliseconds: seconds * 1000 in 32 bits wrapped after about
   49.7 days and could make a very old purge look recent (fixed 2026-12-09). */
bool StateMachine::purgeRecent() const {
    if (!_purgeSeen || _purgeEpoch == 0) return false;
    const time_t now = systemClockEpoch();
    if (now < _purgeEpoch) return false;
    return (uint64_t)(now - _purgeEpoch) * 1000ULL <= PURGE_RECENT_MS;
}

uint32_t StateMachine::purgeAgeMs() const {
    if (!_purgeSeen || _purgeEpoch == 0) return 0;
    const time_t now = systemClockEpoch();
    if (now < _purgeEpoch) return 0;
    const uint64_t ms = (uint64_t)(now - _purgeEpoch) * 1000ULL;
    return ms > UINT32_MAX ? UINT32_MAX : (uint32_t)ms;
}

/* Which software thermal limit is exceeded, if any. fahrenheit returns the
   offending reading. Only fresh readings count; a stale one cannot trip or
   clear the limit. */
StopReason StateMachine::thermalFault(float &fahrenheit) const {
    if (chamberReady()) {
        fahrenheit = celsiusToFahrenheit(sensors.chamberTemp);
        if (fahrenheit > (float)THERMAL_CHAMBER_F) return StopReason::THERMAL_CHAMBER;
    }
    // A probe that is heating or recovering reads its own heated die, not the air.
    if (toEngineReady() && !probeBusy(Probe::TO_ENGINE)) {
        fahrenheit = celsiusToFahrenheit(sensors.toEngineTemp);
        if (fahrenheit > (float)THERMAL_SENSOR_F) return StopReason::THERMAL_TO_PROBE;
    }
    if (fromEngineReady() && !probeBusy(Probe::FROM_ENGINE)) {
        fahrenheit = celsiusToFahrenheit(sensors.fromEngineTemp);
        if (fahrenheit > (float)THERMAL_SENSOR_F) return StopReason::THERMAL_FROM_PROBE;
    }
    return StopReason::NONE;
}

void StateMachine::checkThermal() {
    float fahrenheit = NAN;
    const StopReason fault = thermalFault(fahrenheit);
    if (fault == StopReason::NONE) {
        _thermalLatched = false;
        return;
    }
    if (_thermalLatched) return;
    _thermalLatched = true;
    const bool chamber = fault == StopReason::THERMAL_CHAMBER;
    char detail[96];
    snprintf(detail, sizeof(detail), "%s read %.0f F, limit %d F. All outputs off.",
             chamber ? "Chamber" : (fault == StopReason::THERMAL_TO_PROBE ? "To-Engine probe"
                                                                         : "From-Engine probe"),
             fahrenheit, chamber ? THERMAL_CHAMBER_F : THERMAL_SENSOR_F);
    Serial.println(F("Thermal limit reached"));
    if (_mode != SystemMode::IDLE) {
        stopWith(fault, detail);
        return;
    }
    // Idle: nothing is running, but force everything off and tell the operator.
    _pumpOn = false;
    _heaterOn = false;
    _fanOn = false;
    relay.allOff();
    _appliedPump = false;
    _appliedHeater = false;
    _appliedFan = false;
    formatStopMessage(_stopText, sizeof(_stopText), fault, SystemMode::IDLE, detail, false);
    _stopMessage = _stopText;
    printStopLine(fault, SystemMode::IDLE, _stopMessage);
    logger.logStop((uint8_t)fault, stopReasonName(fault), SystemMode::IDLE, _stopMessage);
}

/* Which required sensor is missing, for the stop code. A silent sensor node
   beats a single missing probe because it explains all of them. */
StopReason StateMachine::sensorLossReason() const {
#ifdef AEROSENTRY_BOARD_8DI8RO
    if (!sensorPacketFresh()) return StopReason::SENSOR_BUS_FAILED;  // the mux, not one probe
#else
    if (!sensorPacketFresh()) return StopReason::SENSOR_NODE_SILENT;
#endif
    if (!toEngineReady()) return StopReason::TO_ENGINE_LOST;
    switch (_mode) {
        case SystemMode::DRYER_AUTO:
            if (!fromEngineReady()) return StopReason::FROM_ENGINE_LOST;
            break;
        case SystemMode::RECHARGE:
            if (!chamberReady() && !chamberRetryPending()) return StopReason::CHAMBER_LOST;
            if (!ventSensorOk()) return StopReason::VENT_SENSOR_LOST;
            break;
        default:
            break;
    }
    // Sensors came back in the same pass; name the sensor this mode depends on most.
    return _mode == SystemMode::RECHARGE ? StopReason::CHAMBER_LOST : StopReason::TO_ENGINE_LOST;
}

void StateMachine::regulateHeater() {
    if (chamberRetryPending()) {
        // Hold the previous command briefly; never newly enable heat without a sample.
        // sensorsOkForMode() stops the cycle and all outputs after CHAMBER_RETRY_MS.
        return;
    }
    if (!chamberReady()) {
        _heaterOn = false;
        return;
    }
    const float fahrenheit = celsiusToFahrenheit(sensors.chamberTemp);
    if (_rechargePhase == RechargePhase::HEATING) {
        // Heat-up ramp (2026-11-21): heater 30 s on / 15 s off until the chamber
        // first reaches target, so the mat does not slam up to temperature. The
        // normal hysteresis hold below takes over once the target is reached.
        const uint32_t rampCycleMs = RECHARGE_RAMP_ON_MS + RECHARGE_RAMP_OFF_MS;
        _heaterOn = fahrenheit < (float)RECHARGE_TARGET_TEMP_F &&
                    (phaseElapsed() % rampCycleMs) < RECHARGE_RAMP_ON_MS;
        return;
    }
    if (fahrenheit >= (float)RECHARGE_TARGET_TEMP_F) {
        _heaterOn = false;
    } else if (fahrenheit <= (float)(RECHARGE_TARGET_TEMP_F - RECHARGE_TEMP_HYSTERESIS_F)) {
        _heaterOn = true;
    }
}

void StateMachine::setValve(bool on) {
    if (on) {
        relay.valveToOn();
        relay.valveFromOn();
    } else {
        relay.valveToOff();
        relay.valveFromOff();
    }
}

/* Stop during a recharge (user, 2026-12-02; graceful since 2026-12-15). A Stop in the hot phase or the
   cool down does not abort: the chamber cools with the valves venting outside, the line is purged and the safety
   samples decide, and a pass clears the desiccant lock. A Stop during the line purge or the samples ends at once
   (the chamber is cool) with the lock still set. A fault is different: failure cool down only, no samples. */
void StateMachine::stopRecharge(StopReason reason) {
    switch (_rechargePhase) {
        case RechargePhase::SAFETY_PREP:
        case RechargePhase::SAFETY_PULSE:
        case RechargePhase::SAFETY_WAIT:
        case RechargePhase::PURGE:
            Serial.printf("Recharge stop requested (%s) - already cool, ending now\n", stopReasonName(reason));
            rechargeFailureCooldown(reason);  // stops at once; the lock stays set
            return;
        default:
            break;
    }
    if (_rechargeFailure || _rechargeEnd != RechargeEnd::NONE) {
        // Already cooling (an earlier Stop or a fault). There is no second, faster
        // stop (user, 2026-12-02): in a real emergency, unplug the unit.
        Serial.println(F("Stop during the recharge cool down - it ends by itself"));
        snprintf(_stopText, sizeof(_stopText),
                 "The Recharge is already ending: cool down with the valves\nventing outside"
                 "%s.\nIn an emergency, unplug the unit.",
                 _rechargeFailure ? "" : ", a line purge, then the safety check");
        _stopMessage = _stopText;
        return;
    }
    beginGracefulEnd(reason == StopReason::USER ? RechargeEnd::USER : RechargeEnd::USER_REMOTE);
    snprintf(_stopText, sizeof(_stopText),
             "Ending the Recharge.\nThe chamber cools first (to %.0f F above the\nambient, up to %lu h), with the valves venting outside, "
             "then a %lu min line purge and the safety check.\nThe dryer is available once the check passes.",
             RECHARGE_COOLDOWN_ABOVE_AMBIENT_F, (unsigned long)(RECHARGE_COOLDOWN_MS / 3600000UL),
             (unsigned long)(RECHARGE_PURGE_MS / 60000UL));
    _stopMessage = _stopText;
}

/* The sensors stayed lost for SENSOR_RESET_AFTER_MS: save the place of this cycle and restart the chip (user, 2026-12-15). */
void StateMachine::planRecoveryReset() {
    ResumeRecord r = {};
    r.magic = RESUME_MAGIC;
    r.mode = (uint8_t)_mode;
    r.phase = (uint8_t)_rechargePhase;
    r.pulseCount = _pulseCount;
    r.soakDone = _soakDone ? 1 : 0;
    r.chamberReached = _chamberReachedTarget ? 1 : 0;
    r.timedOut = _rechargeTimedOut ? 1 : 0;
    r.end = (uint8_t)_rechargeEnd;
    r.triggeredByCycle = _rechargeTriggeredByCycle ? 1 : 0;
    r.resumeMode = (uint8_t)_rechargeResumeMode;
    r.resetsUsed = (uint8_t)(_resetsThisCycle + 1);
    r.pulsingStarted = _pulsingStartMs != 0 ? 1 : 0;
    r.hotMs = _chamberReachedTarget ? millis() - _chamberReachedMs : 0;
    r.pulsingMs = _pulsingStartMs != 0 ? millis() - _pulsingStartMs : 0;
    r.epoch = (uint32_t)systemClockEpoch();
    Serial.printf("Event: E03 CONTROLLER_RESET - sensors lost for %lu s in %s, saving the cycle and restarting the controller (%u of %u)\n",
                  (unsigned long)((millis() - _sensorLostSinceMs) / 1000UL), systemModeName(_mode),
                  (unsigned)r.resetsUsed, (unsigned)SENSOR_RESET_MAX_PER_CYCLE);
    _heaterOn = false;
    _pumpOn = false;
    _valveEnergized = false;
    relay.allOff();
    runStateSaveResume(r);
    _resetsThisCycle = r.resetsUsed;  // the host build carries on after the "restart"; the board does not return
    runStateRestart();
}

/* Pick a cycle up after a planned recovery reset. A hot Recharge goes back into the hot phase with the time it had,
   with the heater held off until one vent-check pulse has been judged OK. The cool down, line purge and the samples
   start again from the cool down (it ends at once when the chamber is already cool). Dryers and Purge start their
   current cycle again. */
bool StateMachine::resumeCycle(const ResumeRecord& r) {
    if (_mode != SystemMode::IDLE || r.magic != RESUME_MAGIC) return false;
    const SystemMode mode = (SystemMode)r.mode;
    if (mode != SystemMode::PURGE && mode != SystemMode::DRYER_MANUAL && mode != SystemMode::DRYER_AUTO &&
        mode != SystemMode::RECHARGE) {
        return false;
    }
    enterMode(mode);
    _resetsThisCycle = r.resetsUsed;
    if (mode == SystemMode::RECHARGE) {
        _rechargeEnd = (RechargeEnd)r.end;
        _rechargeTimedOut = r.timedOut != 0;
        _rechargeTriggeredByCycle = r.triggeredByCycle != 0;
        _rechargeResumeMode = (SystemMode)r.resumeMode;
        _chamberReachedTarget = r.chamberReached != 0;
        if (_chamberReachedTarget) _chamberReachedMs = millis() - r.hotMs;
        _soakDone = r.soakDone != 0;
        _pulsingStartMs = r.pulsingStarted != 0 ? millis() - r.pulsingMs : 0;
        _pulseCount = r.pulseCount;
        switch ((RechargePhase)r.phase) {
            case RechargePhase::HEATING:
                break;  // enterMode() started it
            case RechargePhase::PULSE_ON:
            case RechargePhase::PULSE_WAIT:
            case RechargePhase::SOAK:
                _resumeCheckPending = true;  // no heat until a vent-check pulse proves the valves and the vent path
                setRechargePhase(RechargePhase::PULSE_ON);
                break;
            default:
                setRechargePhase(RechargePhase::COOLDOWN);
                break;
        }
    }
    Serial.printf("Event: E03 CONTROLLER_RESET - resumed %s after a recovery reset (%u of %u)\n", systemModeName(mode),
                  (unsigned)_resetsThisCycle, (unsigned)SENSOR_RESET_MAX_PER_CYCLE);
    return true;
}

/* Pump OFF time before the next pulse (2026-12-15): the stage table in config.h, one stage per hour counted from the end
   of the heat soak; the last value holds. */
StateMachine::RunPlan StateMachine::runPlan() const {
    struct StageDef { uint32_t onMs; uint32_t offMs; uint32_t durationMs; };
    static const StageDef STAGES[] = RECHARGE_STAGES;
    const size_t n = sizeof(STAGES) / sizeof(STAGES[0]);
    if (_pulsingStartMs == 0) return RunPlan{STAGES[0].onMs, STAGES[0].offMs};
    uint32_t t = millis() - _pulsingStartMs;
    for (size_t i = 0; i + 1 < n; ++i) {
        if (t < STAGES[i].durationMs) return RunPlan{STAGES[i].onMs, STAGES[i].offMs};
        t -= STAGES[i].durationMs;
    }
    return RunPlan{STAGES[n - 1].onMs, STAGES[n - 1].offMs};
}

uint32_t StateMachine::stageWaitMs() const { return runPlan().offMs; }

/* Clean To-Engine readings (water in kPa, not RH: RH follows the probe's temperature) for the per-cycle record. Readings
   while the probe is being dried or recovering are left out. The ring keeps the last few; a pulse keeps its highest. */
void StateMachine::cycleTrack() {
    if (_rechargePhase != RechargePhase::PULSE_WAIT && _rechargePhase != RechargePhase::PULSE_ON &&
        _rechargePhase != RechargePhase::SOAK) {
        return;
    }
    if (!toEngineSampleReady() || probeBusy(Probe::TO_ENGINE)) return;
    if (sensors.toTimestamp == _cycleToStamp) return;
    _cycleToStamp = sensors.toTimestamp;
    _lastCleanExitC = sensors.toEngineTemp;
    _lastCleanExitValid = true;
    const float kpa = vapourKpa(sensors.toEngineRH, sensors.toEngineTemp);
    _cycleLast = kpa;
    if (_rechargePhase == RechargePhase::PULSE_ON) {
        if (isnan(_cyclePeak) || kpa > _cyclePeak) _cyclePeak = kpa;
        _runVals[_runHead] = kpa;
        _runMs[_runHead] = millis();
        _runHead = (uint8_t)((_runHead + 1) % RUN_RING);
        if (_runCount < RUN_RING) _runCount++;
        return;
    }
    _cycleBase[_cycleBaseHead] = kpa;
    _cycleBaseMs[_cycleBaseHead] = millis();
    _cycleBaseHead = (uint8_t)((_cycleBaseHead + 1) % CYCLE_RING);
    if (_cycleBaseCount < CYCLE_RING) _cycleBaseCount++;
}

/* One line per pulse (user, 2026-12-15): the pump-off baseline (median of the clean readings in the last 10 s before
   the pulse), the highest and the last reading of the pulse, the same air as RH at the ambient temperature, the incoming
   air and ambient water, the chamber temperature and the pump stage. 2026-12-16 (logging only): dKpa = outlet minus ambient kPa (peak, and the
   pump-off base, which is also the no-flow sample) and the From-Engine air temperature (the pre-heated air arriving at the
   inlet end cap). Water is in kPa: the same air reads a different
   RH at a different temperature. */
void StateMachine::printCycleRecord(uint32_t pulseMs) {
    float vals[CYCLE_RING];
    uint8_t n = 0;
    const uint32_t now = millis();
    for (uint8_t i = 0; i < _cycleBaseCount; ++i) {
        if (now - _cycleBaseMs[i] <= pulseMs + 10000UL) vals[n++] = _cycleBase[i];
    }
    float base = NAN;
    if (n > 0) {
        for (uint8_t i = 1; i < n; ++i) {  // insertion sort, n <= CYCLE_RING
            const float v = vals[i];
            int8_t j = (int8_t)i - 1;
            while (j >= 0 && vals[j] > v) { vals[j + 1] = vals[j]; j--; }
            vals[j + 1] = v;
        }
        base = vals[n / 2];
    }
    const float ambKpa = ambientReady() ? vapourKpa(sensors.ambientRH, sensors.ambientTemp) : NAN;
    const float fromKpa = fromEngineReady() ? vapourKpa(sensors.fromEngineRH, sensors.fromEngineTemp) : NAN;
    float rhAtAmbient = NAN;
    if (ambientReady() && !isnan(_cyclePeak)) {
        const float sat = vapourKpa(100.0f, sensors.ambientTemp);
        if (sat > 0.0f) rhAtAmbient = _cyclePeak / sat * 100.0f;
    }
    // Steady reading: the median of the clean readings of the last RECHARGE_PLATEAU_WINDOW_MS of the run.
    float plateau = NAN;
    {
        float pv[RUN_RING];
        uint8_t pn = 0;
        for (uint8_t i = 0; i < _runCount; ++i) {
            if (now - _runMs[i] <= RECHARGE_PLATEAU_WINDOW_MS) pv[pn++] = _runVals[i];
        }
        if (pn >= 3) {
            for (uint8_t i = 1; i < pn; ++i) {
                const float v = pv[i];
                int8_t j = (int8_t)i - 1;
                while (j >= 0 && pv[j] > v) { pv[j + 1] = pv[j]; j--; }
                pv[j + 1] = v;
            }
            plateau = pv[pn / 2];
        }
    }
    // Estimated water of this run (ESTIMATE): free flow x run time x the humidity ratio of the exhaust above the
    // ambient's. Wet exhaust can condense in the line before the probe, so the real figure is higher.
    float estGrams = NAN;
    if (!isnan(plateau) && !isnan(ambKpa) && plateau > ambKpa) {
        estGrams = RECHARGE_FLOW_LH * ((float)pulseMs / 3600000.0f) * 1.2f * 0.622f * (plateau - ambKpa) / (101.3f - plateau);
    }
    _cycleNo++;
    Serial.printf("Recharge cycle %lu: To base %.3f peak %.3f last %.3f kPa (%u readings) = %.0f%% RH at ambient | "
                  "From %.3f Amb %.3f kPa | probe %.1f C | chamber %.1f F | off %lu s | "
                  "dKpa peak %.3f base %.3f | From air %.1f F | run %lu s plateau %.3f dKpa %.3f | exit C start %.1f end %.1f | est %.2f g | cold fronts %u\n",
                  (unsigned long)_cycleNo, base, _cyclePeak, _cycleLast, (unsigned)n, rhAtAmbient, fromKpa, ambKpa,
                  sensors.toEngineTemp, celsiusToFahrenheit(sensors.chamberTemp), (unsigned long)(stageWaitMs() / 1000UL),
                  _cyclePeak - ambKpa, base - ambKpa,
                  fromEngineReady() ? celsiusToFahrenheit(sensors.fromEngineTemp) : NAN,
                  (unsigned long)(pulseMs / 1000UL), plateau, plateau - ambKpa, _runStartExitC, _lastCleanExitC, estGrams,
                  (unsigned)_coldFronts);
    _cyclePeak = NAN;
    _runCount = 0;
}

/* The hot phase ends now: cool down, line purge, safety samples (Stop, remote Stop, Admin force). */
void StateMachine::beginGracefulEnd(RechargeEnd kind) {
    _rechargeEnd = kind;
    _rechargeTriggeredByCycle = false;  // an ended recharge never resumes a dryer cycle
    _heaterOn = false;
    _pumpOn = false;
    resetVentPulse();
    Serial.printf("Recharge end requested (%s) - cool down, line purge, then the safety samples\n",
                  kind == RechargeEnd::USER ? "Stop" : kind == RechargeEnd::USER_REMOTE ? "remote Stop" : "Admin force");
    if (_rechargePhase != RechargePhase::COOLDOWN) setRechargePhase(RechargePhase::COOLDOWN);
}

/* Admin > Force cool down (user, 2026-12-15): from any hot phase, go to cool down and the checks now. */
void StateMachine::forceCooldown() {
    if (_mode != SystemMode::RECHARGE) {
        Serial.println(F("Admin: Force cool down refused, no Recharge is running"));
        return;
    }
    if (_rechargeFailure || _rechargeEnd != RechargeEnd::NONE || _rechargePhase == RechargePhase::COOLDOWN ||
        _rechargePhase == RechargePhase::SAFETY_PREP || _rechargePhase == RechargePhase::SAFETY_PULSE ||
        _rechargePhase == RechargePhase::SAFETY_WAIT || _rechargePhase == RechargePhase::PURGE) {
        Serial.println(F("Admin: Force cool down ignored, the Recharge is already ending"));
        return;
    }
    Serial.println(F("Admin: Force cool down pressed"));
    beginGracefulEnd(RechargeEnd::ADMIN);
}

/* Cool down end temperature: ambient + RECHARGE_COOLDOWN_ABOVE_AMBIENT_F (capped) in a normal end, the old fixed
   RECHARGE_FAILED_FAN_TEMP_F with no ambient reading and in every failure cool down. */
float StateMachine::coolDownTargetF() const {
    if (_rechargeFailure || !ambientReady()) return RECHARGE_FAILED_FAN_TEMP_F;
    const float target = celsiusToFahrenheit(sensors.ambientTemp) + RECHARGE_COOLDOWN_ABOVE_AMBIENT_F;
    return target > RECHARGE_COOLDOWN_TARGET_MAX_F ? RECHARGE_COOLDOWN_TARGET_MAX_F : target;
}

/* On any recharge failure, keep venting outside and cool the chamber before
   closing the valves and going idle. Entered once: the first failure is the
   one reported, and a cool down already under way keeps the time it has
   spent. If only the safety check was left, the chamber is already cool, so
   it stops at once. */
void StateMachine::rechargeFailureCooldown(StopReason reason) {
    if (_rechargeFailure) return;
    _rechargeFailure = true;
    _rechargeFailureReason = reason;
    _rechargeTriggeredByCycle = false;  // a failed recharge never resumes a dryer cycle
    _heaterOn = false;
    _pumpOn = false;
    resetVentPulse();
    Serial.printf("Recharge failure %s - cool down, valves stay open\n", stopReasonName(reason));
    switch (_rechargePhase) {
        case RechargePhase::SAFETY_PREP:
        case RechargePhase::SAFETY_PULSE:
        case RechargePhase::SAFETY_WAIT:
        case RechargePhase::PURGE:
            _valveEnergized = false;
            stopWith(reason, nullptr, true);
            return;
        case RechargePhase::COOLDOWN:
            break;
        default:
            setRechargePhase(RechargePhase::COOLDOWN);
            break;
    }
}

/* Store pump-off vent readings (2026-11-25). Every fresh pressure packet that
   arrives while the pump is off goes into a small ring; the median of the ones
   from the last VENT_REF_WINDOW_MS becomes the reference for the next pulse
   (freezeVentReference). The old running average could sit 15,000 counts below
   the real idle level once the chamber was hot, which made good pulses look
   short. Nothing is stored while the pump runs or while a pulse is prepared. */
void StateMachine::trackVentReference() {
#if VENT_PRESSURE_CHECK_ENABLED
    if (_pumpOn || _ventRefFrozen) return;
    if (!pressureReady()) return;
    if (sensors.pressureTimestamp == _ventRefLastStamp) return;  // same packet as before
    _ventRefLastStamp = sensors.pressureTimestamp;
    _ventRefValue[_ventRefHead] = sensors.ventPressureRaw;
    _ventRefMs[_ventRefHead] = millis();
    _ventRefHead = (uint8_t)((_ventRefHead + 1) % VENT_REF_RING);
    if (_ventRefCount < VENT_REF_RING) _ventRefCount++;
#endif
}

/* Take the reference for the pulse about to start: the median of the recent
   pump-off readings, provided there are enough of them and they agree. False
   means the pulse must not start. Always true with the check compiled out. */
bool StateMachine::freezeVentReference() {
#if VENT_PRESSURE_CHECK_ENABLED
    if (!pressureReady()) return false;
    const uint32_t now = millis();
    int32_t values[VENT_REF_RING];
    uint8_t n = 0;
    for (uint8_t i = 0; i < _ventRefCount; ++i) {
        if (now - _ventRefMs[i] <= VENT_REF_WINDOW_MS) values[n++] = _ventRefValue[i];
    }
    if (n < VENT_REF_MIN_SAMPLES) return false;
    for (uint8_t i = 1; i < n; ++i) {  // insertion sort, n <= 8
        const int32_t v = values[i];
        int8_t j = (int8_t)i - 1;
        while (j >= 0 && values[j] > v) { values[j + 1] = values[j]; j--; }
        values[j + 1] = v;
    }
    const int32_t spread = values[n - 1] - values[0];
    if (spread > VENT_REF_MAX_SPREAD) return false;
    _ventRef = values[n / 2];
    _ventRefFrozen = true;
    Serial.printf("Vent reference %ld raw (median of %u, spread %ld)\n",
                  (long)_ventRef, (unsigned)n, (long)spread);
    return true;
#else
    return true;
#endif
}

/* Start of a recharge or safety pulse: take the reference, or keep the pump off
   and wait. A reference that stays unusable for VENT_REF_WAIT_MAX_MS fails the
   recharge closed (S21): no pulse that cannot be checked is ever run. The pulse
   timer starts when the reference is taken. */
bool StateMachine::beginVentPulse() {
#if VENT_PRESSURE_CHECK_ENABLED
    if (freezeVentReference()) {
        if (_ventRefWaitStartMs != 0) Serial.println(F("Vent pressure steady - pulse starting"));
        _ventRefWaitStartMs = 0;
        _phaseStartTime = millis();
        return true;
    }
    _pumpOn = false;
    const uint32_t now = millis();
    if (_ventRefWaitStartMs == 0) {
        _ventRefWaitStartMs = now;
        Serial.println(F("Vent pressure not steady enough for a reference - pulse waits"));
    }
    if (now - _ventRefWaitStartMs >= VENT_REF_WAIT_MAX_MS) {
        _ventRefWaitStartMs = 0;
        Serial.println(F("Vent pressure never steadied - failing closed"));
        rechargeFailureCooldown(StopReason::VENT_UNSTABLE);
    }
    return false;
#else
    return true;
#endif
}

/* True while a pulse is running with its reference taken and a fresh reading.
   Always true with the check compiled out. */
bool StateMachine::ventCheckReady() const {
#if VENT_PRESSURE_CHECK_ENABLED
    return pressureReady() && _ventRefFrozen;
#else
    return true;
#endif
}

/* Start a new pulse window: forget the samples, and restart
   the wait for a steady reference (2026-12-09: an old wait start, left over from
   before a sensor dropout or a skipped window, stopped the next pulse with S21 at once). */
void StateMachine::resetVentPulse() {
    _ventRefFrozen = false;
    _ventRefWaitStartMs = 0;
    _ventPulsePeak = 0;
    _ventPulseSamples = 0;
    _ventPulseLastStamp = 0;
    _ventPulseHead = 0;
}

/* Called every loop while the pump runs. Stores each new pressure packet once
   (the newest VENT_PULSE_RING of them) and keeps the highest for the log.
   Since 2026-12-10 the pulse is judged on the median of what is stored, not the
   peak: one spike at pump switch-on stopped a 24 h run with S20 (2026-12-03), and
   one low reading must not hide a fault either (user decision). */
void StateMachine::trackVentPulse() {
#if VENT_PRESSURE_CHECK_ENABLED
    if (!pressureReady()) return;
    if (sensors.pressureTimestamp == _ventPulseLastStamp) return;  // same packet as before
    _ventPulseLastStamp = sensors.pressureTimestamp;
    if (_ventPulseSamples == 0 || sensors.ventPressureRaw > _ventPulsePeak) {
        _ventPulsePeak = sensors.ventPressureRaw;
    }
    _ventPulseValue[_ventPulseHead] = sensors.ventPressureRaw;
    _ventPulseHead = (uint8_t)((_ventPulseHead + 1) % VENT_PULSE_RING);
    if (_ventPulseSamples < 0xFFFF) _ventPulseSamples++;
#endif
}

/* Median of the newest `newest` stored readings of this pulse (all stored ones if fewer).
   An even count takes the mean of the middle two. Call only with at least one sample. */
int32_t StateMachine::ventPulseMedian(uint16_t newest) const {
    const uint16_t stored = _ventPulseSamples < VENT_PULSE_RING ? _ventPulseSamples : VENT_PULSE_RING;
    const uint8_t n = (uint8_t)(newest < stored ? newest : stored);
    int32_t values[VENT_PULSE_RING];
    for (uint8_t i = 0; i < n; ++i) {
        values[i] = _ventPulseValue[(_ventPulseHead + VENT_PULSE_RING - 1 - i) % VENT_PULSE_RING];
    }
    for (uint8_t i = 1; i < n; ++i) {  // insertion sort, n <= VENT_PULSE_RING
        const int32_t v = values[i];
        int16_t j = (int16_t)i - 1;
        while (j >= 0 && values[j] > v) { values[j + 1] = values[j]; j--; }
        values[j + 1] = v;
    }
    if (n % 2 == 1) return values[n / 2];
    return (int32_t)(((int64_t)values[n / 2 - 1] + values[n / 2]) / 2);
}

/* Mid-run vent check for the long pump runs (2026-12-17): judged RECHARGE_RUN_CHECK_MS into the run and every
   RECHARGE_RUN_CHECK_MS after, on the median of the newest readings against the same pump-off reference, with the same
   limits and stop codes as the end-of-pulse check. Needs RECHARGE_RUN_CHECK_MIN_SAMPLES readings first (a pressure
   dropout is handled by the sensor-loss grace, as before). Returns false when a fault stopped the cycle. */
bool StateMachine::ventRunCheck(uint32_t runElapsedMs, const char* label) {
#if VENT_PRESSURE_CHECK_ENABLED
    if (runElapsedMs < _nextVentCheckMs) return true;
    if (_ventPulseSamples < RECHARGE_RUN_CHECK_MIN_SAMPLES || !_ventRefFrozen) return true;  // try again next loop
    const VentResult result = judgeVentPulse(label, false);
    _nextVentCheckMs += RECHARGE_RUN_CHECK_MS;
    return result != VentResult::FAULT;
#else
    (void)runElapsedMs; (void)label;
    return true;
#endif
}

/* Vent pressure verification. The pump draws air through the chamber and the
   dump valve sends the regen exhaust out the vent line. With the valve open
   the vent line must show a pressure step against the pump-off reading taken
   just before the pulse. No step means the dump valve did not open, so the
   exhaust is not leaving the system. A step far too big means the line is
   blocked (a closed valve or a pinched hose) and the pump is dead-heading.
   This is a positive check on the mechanical valve position and does not
   depend on humidity at all.

   A pulse is good only if the median of its readings rose by VENT_PRESSURE_MIN_STEP
   or more and less than VENT_PRESSURE_BLOCKED_STEP (2026-12-10; it was the peak). One bad pulse stops the cycle
   (VALVE_SUSPECT, or VENT_BLOCKED for a blocked line); each pulse stands
   alone, so a good pulse never hides a later disconnect. A pulse with no
   pressure sample at all is NOT judged and does not count: the callers never
   start a pulse without fresh pressure, so this only happens when the reading
   drops out mid-pulse, and the sensor-loss grace handles that (fails closed). */
StateMachine::VentResult StateMachine::judgeVentPulse(const char* label, bool final) {
#if VENT_PRESSURE_CHECK_ENABLED
    if (_ventPulseSamples == 0 || !_ventRefFrozen) {
        Serial.printf("Vent pressure: no samples in the %s pulse - not judged\n", label);
        resetVentPulse();
        return VentResult::NOT_JUDGED;
    }
    const int32_t step = ventPulseMedian(VENT_PULSE_RING) - _ventRef;
    const int32_t peakStep = _ventPulsePeak - _ventRef;
    const unsigned counted = _ventPulseSamples < VENT_PULSE_RING ? _ventPulseSamples : VENT_PULSE_RING;
    const bool blocked = step >= VENT_PRESSURE_BLOCKED_STEP;
    const bool sawStep = step >= VENT_PRESSURE_MIN_STEP && !blocked;
    if (sawStep) {
        if (final && _ventGoodPulses < 0xFFFF) _ventGoodPulses++;
    } else if (_ventBadPulses < 0xFFFF) {
        _ventBadPulses++;
    }
    _ventLastStep = step;
    _ventLastRef = _ventRef;
    _ventLastStepValid = true;
    // A mid-run check (final false) keeps the run's samples and reference; it logs only its first look and any fault.
    if (final || !sawStep || _nextVentCheckMs == RECHARGE_RUN_CHECK_MS) {
        Serial.printf("Vent pressure raw %ld peak %ld step %ld %s good %u bad %u %s %s (median of %u, peak step %ld)\n",
                      (long)sensors.ventPressureRaw, (long)_ventPulsePeak, (long)step,
                      sawStep ? "OK" : (blocked ? "BLOCKED" : "NO FLOW"), _ventGoodPulses, _ventBadPulses, label,
                      final ? "pulse" : "check", counted, (long)peakStep);
    }
    if (final) resetVentPulse();
    if (blocked) {
        Serial.printf("Vent pressure fault - pulse rose %ld, line blocked\n", (long)step);
        char detail[96];
        snprintf(detail, sizeof(detail), "Pump pulse raised the vent pressure %ld counts. More than %ld means the line is blocked.",
                 (long)step, (long)VENT_PRESSURE_BLOCKED_STEP);
        stopWith(StopReason::VENT_BLOCKED, detail);
        return VentResult::FAULT;
    }
    if (!sawStep) {
        Serial.printf("Vent pressure fault - pulse did not rise %ld over the reference\n",
                      (long)VENT_PRESSURE_MIN_STEP);
        char detail[96];
        snprintf(detail, sizeof(detail), "Pump pulse raised the vent pressure %ld counts. It needs %ld.",
                 (long)step, (long)VENT_PRESSURE_MIN_STEP);
        stopWith(StopReason::VALVE_SUSPECT, detail);
        return VentResult::FAULT;
    }
#else
    (void)label;
#endif
    return VentResult::OK;
}

/* Coil current supervision. The sensor node reads the 1-ohm shunt and reports
   millivolts in every packet. While the valve is commanded energized, the
   reading must stay above threshold; a dead coil, missing 12 V, or an open
   return wire shows up within a few seconds. Skipped when the sensor node is
   offline - the SENSOR_LOST path handles that case. */
void StateMachine::checkValveCurrent() {
#if VALVE_CURRENT_CHECK_ENABLED
    if (!_valveEnergized) {
        _valveNoCurrentCount = 0;
        return;
    }
    const uint32_t now = millis();
    if (now - _valveCommandMs < VALVE_CURRENT_GRACE_MS) return;
    if (now - _valveCheckMs < VALVE_CURRENT_CHECK_MS) return;
    _valveCheckMs = now;
    if (!sensorPacketFresh()) return;
    if (sensors.valveAdcMillivolts < VALVE_CURRENT_MIN_MV) {
        if (_valveNoCurrentCount < 255) _valveNoCurrentCount++;
    } else {
        _valveNoCurrentCount = 0;
    }
    if (_valveNoCurrentCount >= VALVE_CURRENT_FAULT_COUNT) {
        Serial.println(F("Valve coil fault - no current while commanded on"));
        stopWith(StopReason::VALVE_NO_CURRENT);
    }
#endif
}

void StateMachine::updateFan() {
    static uint32_t lastRead = 0;
    const uint32_t now = millis();
    if (now - lastRead >= CHIP_TEMP_READ_MS) {
        lastRead = now;
        const float chipC = temperatureRead();
        if (chipC == chipC) {
            _chipTempC = chipC;
            if (chipC >= CASE_FAN_CHIP_ON_C) _chipHot = true;
            else if (chipC <= CASE_FAN_CHIP_OFF_C) _chipHot = false;
        }
    }
    _fanOn = _pumpOn || _mode == SystemMode::RECHARGE || _chipHot;
}

void StateMachine::checkSaturation() {
    // Recharge ignores the 40% limit. During regeneration the To-Engine sensor sits in
    // the hot, wet exhaust and reads near 100% by design. The longer pulses used after the
    // first hour can last as long as SAT_HOLD_MS, so without this exclusion they tripped a
    // false "Desiccant saturated" stop.
    if (_mode == SystemMode::IDLE || _mode == SystemMode::RECHARGE || _inGracePeriod) {
        resetSaturation();
        return;
    }
    // A heating or recovering probe reads low (heated die), so neither start,
    // reset nor finish the timer on it: hold.
    if (probeBusy(Probe::TO_ENGINE)) return;
    if (!_pumpOn || !toEngineReady() || sensors.toEngineRH <= SAT_LIMIT_RH) {
        resetSaturation();
        return;
    }
    uint32_t now = millis();
    if (!_saturationTiming) {
        _saturationTiming = true;
        _saturationMark = now;
        Serial.printf("To-Engine above %.0f%% - %lus timer started\n", SAT_LIMIT_RH,
                      (unsigned long)(SAT_HOLD_MS / 1000UL));
        return;
    }
    if (now - _saturationMark >= SAT_HOLD_MS) {
        // R1: a wet probe reads high, so confirm on a freshly dried probe first.
        if (!probeDriedWithin(Probe::TO_ENGINE, SAT_CONFIRM_DRIED_MS)) {
            if (!_saturationConfirming) {
                _saturationConfirming = true;
                _saturationConfirmMs = now;
                Serial.printf("To-Engine above %.0f%% for %lu s - drying the probe to confirm\n", SAT_LIMIT_RH,
                              (unsigned long)(SAT_HOLD_MS / 1000UL));
                probeDry(Probe::TO_ENGINE, PROBE_DRY_PULSES, "confirm saturation");
                return;
            }
            if (now - _saturationConfirmMs < SAT_CONFIRM_MAX_MS && !probeRefused(Probe::TO_ENGINE)) return;
            Serial.println(F("Saturation confirm: probe could not be dried in time, stopping on the reading"));
        }
        const char* detail = nullptr;
        if (_mode == SystemMode::DRYER_MANUAL || _mode == SystemMode::DRYER_AUTO) {
            if (_autoRechargeArmed) {
                // An automatic recharge needs the same readings as one started on
                // the screen. enterMode() does not check them, so check here.
                const char* block = engineHeatActive() ? "Engine Heat is on." : rechargeSensorBlockReason();
                if (block == nullptr) {
                    Serial.println(F("Saturation reached - starting automatic recharge"));
                    _rechargeTriggeredByCycle = true;
                    _rechargeResumeMode = _mode;
                    enterMode(SystemMode::RECHARGE);
                    return;
                }
                Serial.printf("Automatic recharge not started: %s\n", block);
                detail = "Auto Recharge could not start: a recharge sensor is missing or Engine Heat is on.";
            }
        }
        stopWith(StopReason::SATURATED, detail);
    }
}

void StateMachine::resetSaturation() {
    _saturationTiming = false;
    _saturationMark = 0;
    _saturationConfirming = false;
}

void StateMachine::applyOutputs() {
    if (_pumpOn != _appliedPump) {
        if (_pumpOn) relay.pumpOn();
        else relay.pumpOff();
        _appliedPump = _pumpOn;
        Serial.println(_pumpOn ? F("Pump ON") : F("Pump OFF"));
    }
    if (_heaterOn != _appliedHeater) {
        if (_heaterOn) relay.heaterOn();
        else relay.heaterOff();
        _appliedHeater = _heaterOn;
        Serial.println(_heaterOn ? F("Heater ON") : F("Heater OFF"));
    }
    if (_fanOn != _appliedFan) {
        if (_fanOn) relay.fanOn();
        else relay.fanOff();
        _appliedFan = _fanOn;
        Serial.println(_fanOn ? F("Case fan ON") : F("Case fan OFF"));
    }
    // Purge opens the From-Engine valve alone (user, 2026-12-11): the pump then draws
    // atmosphere in and the hot engine air is pushed out, not pulled into the chamber.
    // Every other mode keeps the two valves together.
    const bool fromWanted = _valveEnergized || _mode == SystemMode::PURGE;
    if (_valveEnergized != _appliedValve) {
        if (_valveEnergized) relay.valveToOn();
        else relay.valveToOff();
        _appliedValve = _valveEnergized;
        Serial.println(_valveEnergized ? F("Valves OPEN loop") : F("Valves CLOSED loop"));
    }
    if (fromWanted != _appliedValveFrom) {
        if (fromWanted) relay.valveFromOn();
        else relay.valveFromOff();
        _appliedValveFrom = fromWanted;
        if (!_valveEnergized) {
            Serial.println(fromWanted ? F("From-Engine valve OPEN to atmosphere") : F("From-Engine valve CLOSED"));
        }
    }
}

void StateMachine::maybeLog() {
    uint32_t now = millis();
    if (now - _lastLogTime < LOG_INTERVAL_MS) return;
    _lastLogTime = now;
    uint32_t seconds = (now - _modeStartTime) / 1000UL;
    logger.logRunning(seconds, _mode,
                      sensors.toEngineRH, sensors.toEngineTemp, sensors.toValid,
                      sensors.fromEngineRH, sensors.fromEngineTemp, sensors.fromValid,
                      _pumpOn, _heaterOn);
    // toF/fromF: probe air temperature. In a recharge toF is the chamber exit air (user, 2026-12-02).
    Serial.printf("LOG %lus %s toRH=%.1f fromRH=%.1f toF=%.0f fromF=%.0f chamberF=%.0f pump=%d heat=%d fan=%d chipC=%.0f\n",
                  (unsigned long)seconds, systemModeName(_mode),
                  sensors.toEngineRH, sensors.fromEngineRH,
                  celsiusToFahrenheit(sensors.toEngineTemp), celsiusToFahrenheit(sensors.fromEngineTemp),
                  celsiusToFahrenheit(sensors.chamberTemp),
                  _pumpOn ? 1 : 0, _heaterOn ? 1 : 0, _fanOn ? 1 : 0, _chipTempC);
}

bool StateMachine::sensorsOkForMode() const {
    switch (_mode) {
        case SystemMode::PURGE:
        case SystemMode::DRYER_MANUAL:
            return toEngineReady();
        case SystemMode::RECHARGE:
            // A retry may hold the previous heater command, but cannot newly enable it.
            // Vent pressure is required too (2026-11-24): no pump pulse without it.
            return toEngineReady() && (chamberReady() || chamberRetryPending()) &&
                   ventSensorOk();
        case SystemMode::DRYER_AUTO:
            return toEngineReady() && fromEngineReady();
        default:
            return true;
    }
}

void StateMachine::setManualPhase(ManualPhase phase) {
    _manualPhase = phase;
    _phaseStartTime = millis();
    resetSaturation();
    Serial.println(phase == ManualPhase::ON ? F("Manual: pump on") : F("Manual: resting"));
}

void StateMachine::setAutoPhase(AutoPhase phase) {
    _autoPhase = phase;
    _phaseStartTime = millis();
    resetSaturation();
    if (phase == AutoPhase::SAMPLE_RUN || phase == AutoPhase::QUICK_SAMPLE) {
        // R1: dry the From-Engine probe while the sample pump pulls engine air.
        probeDry(Probe::FROM_ENGINE, PROBE_DRY_PULSES, "before an auto dryer sample");
    }
    Serial.print(F("Auto phase "));
    Serial.println((int)phase);
}

void StateMachine::setRechargePhase(RechargePhase phase) {
    _rechargePhase = phase;
    _phaseStartTime = millis();
    _probeDryAsked = false;
    _runStarted = false;
    if (phase == RechargePhase::COOLDOWN) {
        _cooldownWindow = UINT32_MAX;  // the first cool down pulse starts at once
        _cooldownPulseRun = false;
    }
    Serial.print(F("Recharge phase "));
    Serial.println((int)phase);
}

uint32_t StateMachine::phaseElapsed() const {
    return millis() - _phaseStartTime;
}

uint32_t StateMachine::phaseRemaining(uint32_t totalMs) const {
    uint32_t elapsed = phaseElapsed();
    return elapsed >= totalMs ? 0 : totalMs - elapsed;
}

const char* StateMachine::statusText() const {
    static char buf[80];
    char remain[24];

    if (_mode == SystemMode::IDLE) {
        if (!sensorPacketFresh()) return "Sensors offline";
        if (!sensors.toValid && !sensors.fromValid && !sensors.chamberValid) {
            return "Sensor node online, sensors not wired";
        }
        if (!sensors.toValid) return "To-Engine sensor offline";
        if (!sensors.fromValid) return "From-Engine sensor offline";
        if (!sensors.chamberValid) return "Humidity live, chamber offline";
        if (beadsWet()) return "Sensors ready, Recharge needed";
        return "Sensors ready";
    }

    if (_sensorLost && !_rechargeFailure) {
        const uint32_t lostMs = millis() - _sensorLostSinceMs;
        formatDuration(remain, sizeof(remain), lostMs >= SENSOR_LOSS_GRACE_MS ? 0 : SENSOR_LOSS_GRACE_MS - lostMs);
        snprintf(buf, sizeof(buf), "Sensor dropout - holding, %s left", remain);
        return buf;
    }

    switch (_mode) {
        case SystemMode::PURGE:
            if (_benchHours) {
                const uint32_t elapsed = millis() - _modeStartTime;
                formatDuration(remain, sizeof(remain), elapsed >= benchLimitMs() ? 0 : benchLimitMs() - elapsed);
                snprintf(buf, sizeof(buf), "Bench Purge %u h, %s left", (unsigned)_benchHours, remain);
            } else snprintf(buf, sizeof(buf), "Watching To-Engine, %.0f%% limit", SAT_LIMIT_RH);
            return buf;
        case SystemMode::DRYER_MANUAL:
            if (_manualPhase == ManualPhase::ON) {
                formatDuration(remain, sizeof(remain),
                               phaseRemaining((uint32_t)config.dryerOnMinutes * 60000UL));
                snprintf(buf, sizeof(buf), "Pump on, %s left", remain);
            } else {
                formatDuration(remain, sizeof(remain),
                               phaseRemaining((uint32_t)config.dryerOffHours * 3600000UL));
                snprintf(buf, sizeof(buf), "Resting, %s left", remain);
            }
            return buf;
        case SystemMode::DRYER_AUTO:
            switch (_autoPhase) {
                case AutoPhase::DRYING:
                    snprintf(buf, sizeof(buf), "Drying until From-Engine <= %u%%",
                             config.dryerTargetRH);
                    return buf;
                case AutoPhase::COOLDOWN:
                    formatDuration(remain, sizeof(remain), phaseRemaining(AUTO_COOLDOWN_MS));
                    snprintf(buf, sizeof(buf), "Cooling %s, %u/%u quick", remain,
                             _autoQuickCycles, AUTO_MAX_QUICK_CYCLES);
                    return buf;
                case AutoPhase::QUICK_SAMPLE:
                    formatDuration(remain, sizeof(remain),
                                   phaseRemaining(AUTO_SAMPLE_RUN_MS + AUTO_SAMPLE_SETTLE_MS));
                    snprintf(buf, sizeof(buf), "Quick sample, %s left", remain);
                    return buf;
                case AutoPhase::WAITING:
                    formatDuration(remain, sizeof(remain), phaseRemaining(AUTO_SAMPLE_INTERVAL_MS));
                    snprintf(buf, sizeof(buf), "Next sample in %s", remain);
                    return buf;
                case AutoPhase::SAMPLE_RUN:
                    formatDuration(remain, sizeof(remain), phaseRemaining(AUTO_SAMPLE_RUN_MS));
                    snprintf(buf, sizeof(buf), "Sample pump, %s left", remain);
                    return buf;
                case AutoPhase::SAMPLE_SETTLE:
                    formatDuration(remain, sizeof(remain), phaseRemaining(AUTO_SAMPLE_SETTLE_MS));
                    snprintf(buf, sizeof(buf), "Settling, %s left", remain);
                    return buf;
            }
            break;
        case SystemMode::RECHARGE:
            switch (_rechargePhase) {
                case RechargePhase::HEATING:
                    if (chamberRetryPending()) {
                        snprintf(buf, sizeof(buf), "Chamber reading retry");
                    } else if (chamberReady()) {
                        snprintf(buf, sizeof(buf), "%s %dF, now %.0fF",
                                 _heaterOn ? "Heating to" : "Holding",
                                 RECHARGE_TARGET_TEMP_F,
                                 celsiusToFahrenheit(sensors.chamberTemp));
                    } else {
                        snprintf(buf, sizeof(buf), "Heating to %dF", RECHARGE_TARGET_TEMP_F);
                    }
                    return buf;
                case RechargePhase::PULSE_ON:
                    if (_lastRatioValid && ambientReady()) {
                        snprintf(buf, sizeof(buf), "Chamber pulse, water ratio %.2f", _lastRatio);
                    } else {
                        snprintf(buf, sizeof(buf), "Chamber pulse, %u/%u dry",
                                 _rechargeGoodCycles, RECHARGE_GOOD_CYCLES);
                    }
                    return buf;
                case RechargePhase::PULSE_WAIT:
                    formatDuration(remain, sizeof(remain), phaseRemaining(stageWaitMs()));
                    if (_lastRatioValid && ambientReady()) {
                        snprintf(buf, sizeof(buf), "Pulse wait %s, water ratio %.2f", remain, _lastRatio);
                    } else {
                        snprintf(buf, sizeof(buf), "Pulse wait %s, %u/%u dry",
                                 remain, _rechargeGoodCycles, RECHARGE_GOOD_CYCLES);
                    }
                    return buf;
                case RechargePhase::SOAK:
                    formatDuration(remain, sizeof(remain), phaseRemaining(RECHARGE_SOAK_MS));
                    snprintf(buf, sizeof(buf), "Heat soak %s", remain);
                    return buf;
                case RechargePhase::COOLDOWN:
                    formatDuration(remain, sizeof(remain), phaseRemaining(RECHARGE_COOLDOWN_MS));
                    snprintf(buf, sizeof(buf), "%s %s, vent outside",
                             _rechargeFailure ? "Fault cool down"
                             : _rechargeEnd != RechargeEnd::NONE ? "Ending: cool down" : "Cool down",
                             remain);
                    return buf;
                case RechargePhase::SAFETY_PULSE:
                    formatDuration(remain, sizeof(remain),
                                   phaseRemaining(SAFETY_PULSE_MS));
                    snprintf(buf, sizeof(buf), "Safety pulse %s", remain);
                    return buf;
                case RechargePhase::SAFETY_PREP:
                    snprintf(buf, sizeof(buf), "Drying To-Engine probe for the safety sample");
                    return buf;
                case RechargePhase::SAFETY_WAIT:
                    formatDuration(remain, sizeof(remain),
                                   phaseRemaining(SAFETY_SAMPLE_INTERVAL_MS));
                    snprintf(buf, sizeof(buf), "Safety sample %s", remain);
                    return buf;
                case RechargePhase::PURGE: {
                    const uint32_t used = millis() - _purgeStartMs;
                    formatDuration(remain, sizeof(remain), used >= RECHARGE_PURGE_MS ? 0 : RECHARGE_PURGE_MS - used);
                    snprintf(buf, sizeof(buf), "Line purge %s, then safety samples", remain);
                    return buf;
                }
            }
            break;
        default:
            break;
    }
    return systemModeName(_mode);
}

StateMachine stateMachine;

int32_t StateMachine::ventBaseline() const { return _ventLastRef; }
bool StateMachine::ventBaselineValid() const { return _ventLastStepValid; }
bool StateMachine::ventLastStep(int32_t &step) const {
    step = _ventLastStep;
    return _ventLastStepValid;
}
uint32_t StateMachine::ventAmbientCount() const { return _ventRefCount; }
uint16_t StateMachine::ventGoodPulses() const { return _ventGoodPulses; }
uint16_t StateMachine::ventBadPulses() const { return _ventBadPulses; }

