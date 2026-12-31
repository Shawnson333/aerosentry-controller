#ifndef STATEMACHINE_H
#define STATEMACHINE_H

#include "run_state.h"
#include <Arduino.h>
#include "config.h"
#include "sensors.h"

/* ========================================================================
   MODE STATE MACHINE
   Purge and manual dryer watch To-Engine only.
   Auto dryer watches both sensors.
   Recharge watches the chamber thermistor, To-Engine humidity and the vent
   pressure, and ignores 40%.
   ======================================================================== */

enum class SystemMode {
    IDLE,
    PURGE,
    DRYER_MANUAL,
    DRYER_AUTO,
    RECHARGE
};

enum class Command {
    NONE,
    START_PURGE,
    START_DRYER_MANUAL,
    START_DRYER_AUTO,
    START_RECHARGE,
    STOP,
    STOP_REMOTE,    // STOP from the remote page; same effect, its own stop code
    STOP_ADMIN,     // Admin > End cycle (bench tests only): ends any cycle at once, no cool down
    FORCE_COOLDOWN  // Admin > Force cool down (user, 2026-12-15): a Recharge goes to cool down, line purge and the safety samples now
};

/* Where a command came from. A remote start never arms Auto Recharge: only
   someone at the unit can see that it is somewhere safe to get hot. */
enum class CommandSource {
    LOCAL,   // touch screen
    REMOTE   // radio bridge / phone page
};

/* Every way a cycle can end. The number is the stop code shown on screen
   ("Code S09") and written to the serial log and the future SD event log.
   Never renumber or reuse a code: logs and notes refer to them. A new reason
   takes the next free number. The full list is in docs/ERROR_CODES.md. */
enum class StopReason : uint8_t {
    NONE               = 0,
    USER               = 1,   // Stop pressed on the screen
    USER_REMOTE        = 2,   // Stop from the remote page
    SATURATED          = 3,   // To-Engine above 40% for 30 s (not in recharge)
    SENSOR_NODE_SILENT = 4,   // No packets from the sensor node
    TO_ENGINE_LOST     = 5,
    FROM_ENGINE_LOST   = 6,
    CHAMBER_LOST       = 7,
    VENT_SENSOR_LOST   = 8,   // Vent pressure missing, valve position unconfirmed
    VALVE_SUSPECT      = 9,   // Pump pulse without the vent pressure step
    VALVE_NO_CURRENT   = 10,  // Coil current check (disabled until the shunt is wired)
    THERMAL_CHAMBER    = 11,
    THERMAL_TO_PROBE   = 12,
    THERMAL_FROM_PROBE = 13,
    HEATUP_TIMEOUT     = 14,
    SAFETY_FAILED      = 15,
    RECHARGE_COMPLETE  = 16,
    RECHARGE_MAX_TIME  = 17,  // No longer produced (2026-11-25: a passed safety check after the 6 h limit is S16); code kept, never reuse
    CONTROLLER_RESTART = 18,  // Power loss during a cycle, or any watchdog / crash / brownout (shown at boot)
    HEATER_NO_RISE     = 19,  // Heater on for HEATER_RESPONSE_MS without the chamber rising
    VENT_BLOCKED       = 20,  // Pump pulse raised the vent pressure far too much: line blocked or valve closed
    VENT_UNSTABLE      = 21,  // Vent pressure never steady enough to take a pump-off reference
    ADMIN_STOP         = 22,  // Admin > End cycle (bench tests only): everything off at once, no cool down
    RELAY_DRIVER_FAULT = 23,  // 8DI-8RO: the TCA9554 did not take or hold the outputs (write or read-back failed twice)
    SENSOR_BUS_FAILED  = 24,  // 8DI-8RO: the sensor bus mux stopped answering (every sensor at once)
    PURGE_MAX_TIME     = 25,  // A Purge ran PURGE_MAX_MS: normal end, not a fault
    ENGINE_HEAT_SENSOR_LOST = 26,  // Engine Heat (below-temperature mode) lost the ambient sensor for ENGINE_HEAT_SENSOR_LOSS_MS
};

/* Stable upper-case name for a stop code, e.g. "VALVE_SUSPECT". */
const char* stopReasonName(StopReason reason);

/* Write the on-screen text for a stop into buf: title, detail, what to do,
   and "<mode> ended. Code Sxx". detail may be nullptr for the default line. */
void formatStopMessage(char* buf, size_t size, StopReason reason, SystemMode mode,
                       const char* detail, bool afterCooldown);

struct ModeConfig {
    uint8_t  dryerOnMinutes;    // 1-5 min, manual pump-on time
    uint16_t dryerOffHours;     // 1-3 hr, manual rest time
    uint8_t  dryerTargetRH;     // 15-30%, auto From-Engine target
    bool     allowAutoRecharge; // Allow automatic recharge on saturation stop
};

class StateMachine {
public:
    StateMachine();

    void begin();
    void update();

    /* STOP is always queued. A start is rejected when a required sensor is
       offline or another cycle is already running. */
    const char* startBenchPurge(uint8_t hours);
    bool command(Command cmd, CommandSource source = CommandSource::LOCAL);

    /* nullptr when this start can be accepted. While the desiccant lock is set
       a local dryer start is accepted (it runs a recharge first, see below) and
       a remote one is refused. */
    const char* startBlockReason(Command cmd, CommandSource source = CommandSource::LOCAL) const;

    /* Desiccant lock (user, 2026-12-02): the last recharge did not pass, so the
       beads may be wet. Purge is refused; a dryer started at the screen runs a
       full recharge first and starts by itself when that passes. */
    bool beadsWet() const;

    /* Warning text for a non-user stop, or nullptr. Clears the reason. */
    const char* takeStopMessage();

    /* Boot only: a cycle was running when the controller restarted. Queues
       the S18 message for the screen and logs it like any other stop. */
    void reportRestart(SystemMode interrupted, const char* cause);
    /* After a planned recovery reset: pick the cycle up where it was (user, 2026-12-15). False = nothing resumed. */
    bool resumeCycle(const ResumeRecord& record);
    /* A stop-style message for something that is not a cycle (Engine Heat): logged, shown on the panel, mode Idle. */
    void notice(StopReason reason, const char* detail);

    SystemMode mode() const { return _mode; }
    bool isRunning() const { return _mode != SystemMode::IDLE; }
    bool pumpOn() const { return _pumpOn; }
    bool heaterOn() const { return _heaterOn; }
    bool fanOn() const { return _fanOn; }
    bool valveOpen() const { return _valveEnergized; }
    /* True when the running dryer cycle may start a recharge on saturation:
       Auto Recharge was on AND the cycle was started at the screen. */
    bool autoRechargeArmed() const { return _autoRechargeArmed; }
    float chipTempC() const { return _chipTempC; }

    /* Phase line for the main screen. Valid until the next call. */
    const char* statusText() const;
    /* Reference (pump-off median just before the pump started) of the last judged pulse. */
    int32_t ventBaseline() const;
    bool ventBaselineValid() const;  // a pulse has been judged
    /* Step of the last judged pump pulse (peak minus reference). False if none yet. */
    bool ventLastStep(int32_t &step) const;
    uint32_t ventAmbientCount() const;  // pump-off readings stored for the next reference
    uint16_t ventGoodPulses() const;
    uint16_t ventBadPulses() const;
    bool purgeRecent() const;
    uint32_t purgeAgeMs() const;
    bool hasPurgeRecord() const { return _purgeSeen; }

    ModeConfig config;

private:
    enum class ManualPhase { ON, OFF };
    enum class AutoPhase { DRYING, COOLDOWN, QUICK_SAMPLE, WAITING, SAMPLE_RUN, SAMPLE_SETTLE };
    // SAFETY_PREP (6, 2026-11-24) dries the To-Engine probe before each safety pulse.
    enum class RechargePhase { HEATING, PULSE_ON, PULSE_WAIT, COOLDOWN, SAFETY_PULSE, SAFETY_WAIT, SAFETY_PREP, PURGE, SOAK };  // SOAK added last so the logged phase numbers stay as they were

    SystemMode _mode;
    Command _pendingCmd;
    CommandSource _pendingSource;
    uint8_t _pendingBenchHours = 0;
    uint8_t _benchHours = 0;  // zero selects the normal Purge limit
    uint32_t benchLimitMs() const { return _benchHours * 3600000UL; }
    bool _autoRechargeArmed;        // This dryer cycle may start a recharge (local start + setting on)
    const char* _stopMessage;       // Points at _stopText while a message waits for the UI
    char _stopText[360];
    ManualPhase _manualPhase;
    AutoPhase _autoPhase;
    RechargePhase _rechargePhase;

    uint32_t _modeStartTime;
    uint32_t _phaseStartTime;
    uint32_t _saturationMark;
    uint32_t _lastLogTime;
    bool _inGracePeriod;
    bool _saturationTiming;
    bool _pumpOn;
    bool _heaterOn;
    bool _fanOn;
    bool _appliedPump;
    bool _appliedHeater;
    bool _appliedFan;
    bool _chipHot;
    float _chipTempC;
    bool _valveEnergized;
    bool _appliedValve;
    bool _appliedValveFrom;
    bool _rechargeTriggeredByCycle; // true if recharge was triggered by saturation during dryer/auto
    SystemMode _rechargeResumeMode; // Cycle to resume after a successful auto recharge
    bool _rechargeFailure;          // true while running the failure cool down
    /* A Stop (screen or remote) or Admin > Force cool down ends the hot phase gracefully (user, 2026-12-15): cool down, line purge
       and the safety samples, and a pass clears the desiccant lock. A fault is still _rechargeFailure: cool down only. */
    enum class RechargeEnd : uint8_t { NONE, USER, USER_REMOTE, ADMIN };
    RechargeEnd _rechargeEnd;
    uint8_t _resetsThisCycle = 0;       // recovery resets this cycle has used
    bool _resumeCheckPending = false;   // after a resume: no heat until one vent-check pulse has been judged OK
    bool _soakDone = false;             // the first vent-check pulse and the heat soak are over
    uint32_t _pulsingStartMs = 0;       // millis() when the soak ended: the pump stages count from here
    bool _runStarted = false;           // the current pump run has taken its reference and start values
    uint32_t _nextVentCheckMs = 0;      // run time of the next mid-run vent check
    bool _runStartExitValid = false;
    float _runStartExitC = NAN;         // To-Engine exit air at the start of the run (cold-front guard)
    bool _lastCleanExitValid = false;   // last exit-air reading taken while the probe was not being burned off
    float _lastCleanExitC = NAN;
    uint16_t _coldFronts = 0;           // runs ended early by the cold-front guard
    static const uint8_t RUN_RING = 24;
    float _runVals[RUN_RING] = {};      // clean To-Engine kPa readings of the current run
    uint32_t _runMs[RUN_RING] = {};
    uint8_t _runCount = 0;
    uint8_t _runHead = 0;
    /* One clean record per pulse cycle (2026-12-15): the last few clean To-Engine readings before a pulse, and the
       highest one during it. */
    static const uint8_t CYCLE_RING = 12;
    float _cycleBase[CYCLE_RING] = {};
    uint32_t _cycleBaseMs[CYCLE_RING] = {};
    uint8_t _cycleBaseCount = 0;
    uint8_t _cycleBaseHead = 0;
    uint32_t _cycleToStamp = 0;
    float _cyclePeak = NAN;
    float _cycleLast = NAN;
    uint32_t _cycleNo = 0;
    StopReason _rechargeFailureReason;
    bool _chamberReachedTarget;     // Arms the valve verification after real heat-up
    uint32_t _chamberReachedMs;     // millis() when the chamber first reached target; starts the long-pulse hour
    bool _rechargeTimedOut;         // Max run time reached: cool down and safety check, then stop
    bool _sensorLost;               // Required sensors are missing right now (grace timer running)
    uint32_t _sensorLostSinceMs;    // millis() when they went missing
    int32_t _ventRef;               // Pump-off reference for the current pulse (median just before it)
    bool _ventRefFrozen;            // _ventRef is taken for the pulse being prepared or run
    uint32_t _ventRefWaitStartMs;   // When the pulse started waiting for a steady reference (0 = not waiting)
    uint16_t _ventGoodPulses;       // Pulses that showed the expected pressure step
    uint16_t _ventBadPulses;        // Pulses that showed no step (one stops the cycle)
    // Recent pump-OFF readings (2026-11-25), newest overwrite oldest. The median of the ones
    // from the last VENT_REF_WINDOW_MS is the reference for the next pulse.
    static const uint8_t VENT_REF_RING = 32;  // VENT_REF_WINDOW_MS of readings at 5 Hz (8DI-8RO); about 6 at 1 Hz (4.3)
    uint8_t _ventRefCount;
    uint8_t _ventRefHead;
    uint32_t _ventRefLastStamp;     // sensors.pressureTimestamp of the last stored reading
    int32_t _ventRefValue[VENT_REF_RING];
    uint32_t _ventRefMs[VENT_REF_RING];
    int32_t _ventPulsePeak;         // Max raw seen during the current 10 s pulse (log and Admin only)
    uint16_t _ventPulseSamples;     // Pressure packets seen during the current pulse
    uint32_t _ventPulseLastStamp;   // sensors.pressureTimestamp of the last counted packet
    static const uint8_t VENT_PULSE_RING = 64;
    int32_t _ventPulseValue[VENT_PULSE_RING];  // The newest readings of the current pulse, for its median
    uint8_t _ventPulseHead;
    int32_t _ventLastStep;          // Step of the last judged pulse, for the Admin page
    bool _ventLastStepValid;
    int32_t _ventLastRef;           // Reference of the last judged pulse, for the Admin page
    uint32_t _cooldownWindow;       // Which cool down pulse period the pulse logic is in
    bool _cooldownPulseRun;         // This window's cool down pulse is running
    uint32_t _purgeStartMs;         // When the post-safety vent purge began
    uint32_t _purgeLowSinceMs;      // When the running purge pressure first fell below the minimum step (0 = fine)
    uint8_t _pulseCount;            // Recharge pulses completed, used for the first-pulse flush
    uint8_t _valveNoCurrentCount;   // Consecutive low shunt readings while energized
    uint32_t _valveCommandMs;       // millis() when the valve was energized
    uint32_t _valveCheckMs;         // Last coil-current check
    uint8_t _autoQuickCycles;       // Count of 10-min quick cycles attempted
    uint8_t _safetyCheckCount;      // Safety check pulses completed (0, 1, 2)
    bool _purgeSeen;
    bool _purgeQualified;
    bool _thermalLatched;
    time_t _purgeEpoch;
    uint8_t _rechargeGoodCycles;
    uint8_t _ratioLowCycles;        // Pulses in a row with the water ratio at or below RECHARGE_END_RATIO
    uint8_t _ratioFlatCycles;       // Pulses in a row with the ratio no longer falling
    static const uint8_t RATIO_RING = 16;  // one kept every RECHARGE_RATIO_KEEP_MS: 80 min
    float _ratioValue[RATIO_RING];
    uint32_t _ratioMs[RATIO_RING];
    uint8_t _ratioHead;
    uint8_t _ratioCount;
    float _lastRatio;               // For the status text; valid while _lastRatioValid
    bool _lastRatioValid;
    bool _heaterCheckArmed;         // Heater response check: a low point is being tracked
    float _heaterCheckLowF;         // Lowest chamber F since the heater last proved it works
    uint32_t _heaterOnMs;           // Heater-ON time since then
    uint32_t _heaterCheckLastMs;
    bool _probeDryAsked;            // R1 burn-off already requested in this phase
    bool _saturationConfirming;     // saturation timer ran out; drying the probe to confirm
    uint32_t _saturationConfirmMs;

    bool handleCommand();
    /* Stop pressed during a recharge (user, 2026-12-02): the chamber cools with the
       valves venting outside first, like a failure cool down, then ends S01/S02. */
    void stopRecharge(StopReason reason);
    void beginGracefulEnd(RechargeEnd kind);
    void planRecoveryReset();
    uint32_t stageWaitMs() const;
    struct RunPlan { uint32_t onMs; uint32_t offMs; };
    RunPlan runPlan() const;                          // the pump run / pause of the current stage
    bool ventRunCheck(uint32_t runElapsedMs, const char* label);  // mid-run vent check; false = a fault stopped the cycle
    void cycleTrack();
    void printCycleRecord(uint32_t pulseMs);
    void forceCooldown();
    float coolDownTargetF() const;
    float safetySampleRH(float* probeRH, float* probeC, float* ambientC) const;
    void enterMode(SystemMode newMode);
    /* End the cycle: all outputs off, valves closed, one log line, one message.
       detail replaces the default second line; afterCooldown adds the line
       that says the chamber was cooled with the valves venting first. */
    void stopWith(StopReason reason, const char* detail = nullptr, bool afterCooldown = false);
    StopReason sensorLossReason() const;
    StopReason thermalFault(float &fahrenheit) const;
    void updatePurge();
    void updateManual();
    void updateAuto();
    void updateRecharge(bool sensorsOk);
    void holdRechargeForSensors();
    void runCooldownPulse(uint32_t cooldownMs);
    void checkHeaterResponse();
    void checkSaturation();
    void resetSaturation();
    void checkThermal();
    void applyOutputs();
    void updateFan();
    void regulateHeater();
    void maybeLog();
    bool sensorsOkForMode() const;
    void setManualPhase(ManualPhase phase);
    void setAutoPhase(AutoPhase phase);
    void setRechargePhase(RechargePhase phase);
    void setValve(bool on);
    void rechargeFailureCooldown(StopReason reason);
    void finishRecharge();
    void checkValveCurrent();
    enum class VentResult { OK, FAULT, NOT_JUDGED };
    VentResult judgeVentPulse(const char* label, bool final = true);
    void trackVentPulse();
    int32_t ventPulseMedian(uint16_t newest) const;
    bool rechargeRatioDone();
    void resetRechargeRatio();
    void resetVentPulse();
    bool ventCheckReady() const;
    bool freezeVentReference();
    bool beginVentPulse();
    bool ventSensorOk() const;
    const char* rechargeSensorBlockReason() const;
    void trackVentReference();
    uint32_t phaseElapsed() const;
    uint32_t phaseRemaining(uint32_t totalMs) const;
};

extern StateMachine stateMachine;

const char* systemModeName(SystemMode mode);

#endif // STATEMACHINE_H
