/* Panel API answered directly by the controller on the same chip (single-board
   firmware and the host sim). See include/panel_api.h. The bodies are the code
   the screens used to run themselves; nothing here changes behavior. */

#include "panel_api.h"
#include "sensors.h"
#include "relay.h"
#include "logging.h"
#include "probe_care.h"
#include "run_state.h"
#include "engine_heat.h"
#include <math.h>
#include <time.h>

uint32_t mainLoopMaxMs();  // main.cpp

static PanelStatus status = {};

void panelUpdate() {
    status.mode = stateMachine.mode();
    status.running = stateMachine.isRunning();
    status.pumpOn = stateMachine.pumpOn();
    status.heaterOn = stateMachine.heaterOn();
    status.fanOn = stateMachine.fanOn();
    status.valveOpen = stateMachine.valveOpen();
    status.beadsWet = stateMachine.beadsWet();
    status.purgeRecent = stateMachine.purgeRecent();
    status.chipC = stateMachine.chipTempC();
    // R5: the user screen shows smoothed values from clean readings only.
    status.toShownRH = NAN;
    status.fromShownRH = NAN;
    status.toShownOk = probeDisplayRH(Probe::TO_ENGINE, status.toShownRH);
    status.fromShownOk = probeDisplayRH(Probe::FROM_ENGINE, status.fromShownRH);
#ifdef AEROSENTRY_BOARD_8DI8RO
    status.rhAtAmbient = true;
    status.ambientOk = ambientReady();
    status.ambientRH = status.ambientOk ? sensors.ambientRH : NAN;
    status.ambientC = status.ambientOk ? sensors.ambientTemp : NAN;
    status.chamberOk = chamberReady();
    status.chamberF = status.chamberOk ? sensors.chamberTemp * 9.0f / 5.0f + 32.0f : NAN;
    status.ventOk = pressureReady();
    status.ventPa = status.ventOk ? sensors.ventPressureRaw / 10.0f : NAN;
#else
    // The 4.3 single board keeps its screen as it was: no ambient sensor, vent in raw counts.
    status.ambientOk = status.chamberOk = status.ventOk = false;
    status.ambientRH = status.ambientC = status.chamberF = status.ventPa = NAN;
#endif
    status.config = stateMachine.config;
    status.engineHeat = engineHeatKind();
    status.engineHeatOutput = engineHeatOutputOn();
    status.engineHeatIndefinite = engineHeatIndefinite();
    status.engineHeatRemainingS = engineHeatRemainingS();
    status.engineHeatSettings = engineHeatSettings();
    snprintf(status.engineHeatText, sizeof(status.engineHeatText), "%s", engineHeatStatusText());
    snprintf(status.statusText, sizeof(status.statusText), "%s", stateMachine.statusText());
    systemClockFormat(status.clockText, sizeof(status.clockText));
}

const PanelStatus& panelStatus() { return status; }

const char* panelTakeStopMessage() { return stateMachine.takeStopMessage(); }

void panelBenchPurge(uint8_t hours, PanelResultFn onResult) {
    const char* block = stateMachine.startBenchPurge(hours);
    if (onResult) onResult(block == nullptr, block);
}

void panelStart(Command cmd, PanelResultFn onResult) {
    const char* block = stateMachine.startBlockReason(cmd);
    const bool accepted = block == nullptr && stateMachine.command(cmd);
    if (onResult != nullptr) {
        onResult(accepted, accepted ? nullptr : (block != nullptr ? block : "Unable to start cycle."));
    }
}

void panelEngineHeatStart(const EngineHeatSettings& settings, PanelResultFn onResult) {
    const char* block = engineHeatStart(settings);
    if (onResult != nullptr) onResult(block == nullptr, block);
}

void panelEngineHeatStop() { engineHeatStop(false); }

void panelStop() { stateMachine.command(Command::STOP); }

void panelSetConfig(const ModeConfig& config) {
    stateMachine.config = config;
    status.config = config;
}

/* Bench tests only (user, 2026-12-03): ends whatever is running at once, with
   no cool down and no message. Logged as S22 ADMIN_STOP. */
void panelEndCycle() {
    Serial.println(F("Admin: End cycle pressed"));
    stateMachine.command(Command::STOP_ADMIN);
}

/* Bench tests (user, 2026-12-15): a running Recharge goes to cool down, line purge and the safety samples now. */
void panelForceCooldown() {
    Serial.println(F("Admin: Force cool down pressed"));
    stateMachine.command(Command::FORCE_COOLDOWN);
}

/* Bench tests only (user, 2026-12-03): clears the desiccant lock so a dryer can
   start without a full recharge first. Idle only; logged. */
bool panelClearLock() {
    if (stateMachine.isRunning()) {
        Serial.println(F("Admin: Clear lock refused, a cycle is running"));
        return false;
    }
    Serial.println(F("Admin: Clear lock pressed"));
    runStateSetBeadsWet(false);
    return true;
}

void panelDryProbe(PanelProbe probe) {
    probeDry(probe == PanelProbe::TO_ENGINE ? Probe::TO_ENGINE : Probe::FROM_ENGINE, PROBE_DRY_PULSES,
             "admin button");
}

int panelClockGet(ClockField field) { return systemClockGet(field); }
void panelClockAdjust(ClockField field, int delta) { systemClockAdjust(field, delta); }
void panelClockCommit() { systemClockCommit(); }

void panelDiag(PanelDiag& d) {
    auto reading = [](char* buf, size_t size, bool valid, float value, const char* unit) {
        if (valid) snprintf(buf, size, "%.0f%s", value, unit);
        else snprintf(buf, size, "--");
    };
    reading(d.chamber, sizeof(d.chamber), chamberReady(), sensors.chamberTemp * 9.0f / 5.0f + 32.0f, "F");
    // Raw probe readings (not the smoothed user display) with heater state.
    probeStateText(Probe::TO_ENGINE, d.toProbe, sizeof(d.toProbe));
    probeStateText(Probe::FROM_ENGINE, d.fromProbe, sizeof(d.fromProbe));

    // Commanded state, not a register read: on the 4.3 reads at the relay address are
    // corrupted by the CH422G (see relay.cpp). K1-K8 on the 4.3, RO1-RO8 on the 8DI-8RO.
    const uint8_t port0 = relay.commandedPort0();
    snprintf(d.relays, sizeof(d.relays), "offline");
    if (relay.isReady()) {
        snprintf(d.relays, sizeof(d.relays),
                 RELAY_LABEL "1 %s  " RELAY_LABEL "2 %s  " RELAY_LABEL "3 %s  " RELAY_LABEL "4 %s  "
                 RELAY_LABEL "5 %s  " RELAY_LABEL "6 %s  " RELAY_LABEL "7 %s  " RELAY_LABEL "8 %s%s",
                 (port0 & 0x01) ? "ON" : "off",
                 (port0 & 0x02) ? "ON" : "off",
                 (port0 & 0x04) ? "ON" : "off",
                 (port0 & 0x08) ? "ON" : "off",
                 (port0 & 0x10) ? "ON" : "off",
                 (port0 & 0x20) ? "ON" : "off",
                 (port0 & 0x40) ? "ON" : "off",
                 (port0 & 0x80) ? "ON" : "off", relay.faulted() ? " FAULT" : "");
    }

    snprintf(d.purge, sizeof(d.purge), "none since power-up");
    if (stateMachine.hasPurgeRecord()) {
        const uint32_t minutes = stateMachine.purgeAgeMs() / 60000UL;
        snprintf(d.purge, sizeof(d.purge), "%lu min ago", (unsigned long)minutes);
    }

    snprintf(d.chip, sizeof(d.chip), "--");
    const float chip = stateMachine.chipTempC();
    if (chip == chip) snprintf(d.chip, sizeof(d.chip), "%.0fC", chip);

    snprintf(d.pressure, sizeof(d.pressure), "--");
    snprintf(d.pressureRef, sizeof(d.pressureRef), "--");
    if (pressureReady()) {
        snprintf(d.pressure, sizeof(d.pressure), "%ld " VENT_PRESSURE_UNIT, (long)sensors.ventPressureRaw);
        int32_t lastStep = 0;
        if (stateMachine.ventBaselineValid() && stateMachine.ventLastStep(lastStep)) {
            snprintf(d.pressureRef, sizeof(d.pressureRef), "ref %ld last step %ld %s",
                     (long)stateMachine.ventBaseline(), (long)lastStep,
                     lastStep >= VENT_PRESSURE_BLOCKED_STEP ? "BLOCKED"
                     : (lastStep >= VENT_PRESSURE_MIN_STEP ? "OK" : "NO FLOW"));
        } else {
            snprintf(d.pressureRef, sizeof(d.pressureRef), "no pulse yet, %lu pump-off readings",
                     (unsigned long)stateMachine.ventAmbientCount());
        }
    } else {
        snprintf(d.pressure, sizeof(d.pressure), "no sensor");
        snprintf(d.pressureRef, sizeof(d.pressureRef), "n/a");
    }

    // Last stops, newest first: "S09 VALVE_SUSPECT, Recharge, 11/24 14:02".
    snprintf(d.stops, sizeof(d.stops), "none since power-up");
    StopEvent events[3];
    const uint8_t eventCount = logger.recentStops(events, 3);
    size_t used = 0;
    for (uint8_t i = 0; i < eventCount && used < sizeof(d.stops); ++i) {
        const time_t when = (time_t)events[i].epoch;
        struct tm local = {};
        localtime_r(&when, &local);
        const int written = snprintf(d.stops + used, sizeof(d.stops) - used,
                                     "%sS%02u %s, %s, %02d/%02d %02d:%02d",
                                     i == 0 ? "" : "\n            ",
                                     events[i].code, stopReasonName((StopReason)events[i].code),
                                     systemModeName((SystemMode)events[i].mode),
                                     local.tm_mon + 1, local.tm_mday, local.tm_hour, local.tm_min);
        if (written < 0) break;
        used += (size_t)written;
    }

    d.goodPulses = stateMachine.ventGoodPulses();
    d.badPulses = stateMachine.ventBadPulses();
    d.beadsWet = runStateBeadsWet();
    snprintf(d.firmware, sizeof(d.firmware), "%s", FIRMWARE_VERSION);
    d.loopMaxMs = mainLoopMaxMs();
}
