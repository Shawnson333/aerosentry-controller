#include "engine_heat.h"
#include "config.h"
#include "relay.h"
#include "sensors.h"
#include "statemachine.h"
#include "system_clock.h"
#include "run_state.h"

/* See engine_heat.h. The record in NVS is written only on start, stop, an edit,
   the one planned restart and the re-arm of it; never from a periodic path. */

#ifdef AEROSENTRY_BOARD_8DI8RO

#define ENGINE_HEAT_MAGIC 0xA3E50E01UL

struct EngineHeatRecord {
    uint32_t magic;
    EngineHeatSettings settings;
    uint8_t activeKind;   // EngineHeatKind running when saved (OFF = none)
    uint8_t restarts;     // sensor-loss restarts used by this run
    uint8_t reserved[2];
    uint32_t endEpoch;    // end of the window (0 = indefinite or no valid clock)
};

static EngineHeatRecord rec = {ENGINE_HEAT_MAGIC, {(uint8_t)EngineHeatKind::HOLD, 4, 1, 0, 40}, 0, 0, {0, 0}, 0};
static bool outputOn = false;
static uint32_t startMs = 0;       // this run's start (millis)
static uint32_t durationMs = 0;    // 0 = indefinite
static uint32_t lostSinceMs = 0;   // ambient missing since, valid while lostTiming
static bool lostTiming = false;
static uint32_t okSinceMs = 0;     // ambient present since, valid while okTiming
static bool okTiming = false;
static uint32_t lastPassMs = 0;
static bool passTiming = false;
static uint32_t lastLogMs = 0;

static bool clockSet() { return (uint32_t)systemClockEpoch() >= ENGINE_HEAT_RESUME_EPOCH_MIN; }

static uint8_t clampU8(uint8_t v, uint8_t lo, uint8_t hi) { return v < lo ? lo : (v > hi ? hi : v); }

static void clampSettings(EngineHeatSettings& s) {
    if (s.kind != (uint8_t)EngineHeatKind::HOLD && s.kind != (uint8_t)EngineHeatKind::BELOW_TEMP) {
        s.kind = (uint8_t)EngineHeatKind::HOLD;
        s.indefinite = 0;
    }
    s.holdHours = clampU8(s.holdHours, ENGINE_HEAT_HOLD_HOURS_MIN, ENGINE_HEAT_HOLD_HOURS_MAX);
    s.days = clampU8(s.days, ENGINE_HEAT_DAYS_MIN, ENGINE_HEAT_DAYS_MAX);
    if (s.indefinite != engineHeatUntilChoice(s.kind)) s.indefinite = 0;
    s.belowF = clampU8(s.belowF, ENGINE_HEAT_BELOW_F_MIN, ENGINE_HEAT_BELOW_F_MAX);
}

static void save() { runStateSaveEngineHeat(&rec, sizeof(rec)); }

static EngineHeatKind activeKind() { return (EngineHeatKind)rec.activeKind; }

static float ambientF() { return sensors.ambientTemp * 9.0f / 5.0f + 32.0f; }

static void drive(bool on) {
    if (relay.isReady()) relay.setChannel(RELAY_BIT_AUX_ENGINE, on);
    if (on != outputOn) {
        outputOn = on;
        if (activeKind() == EngineHeatKind::BELOW_TEMP && sensors.ambientValid) {
            Serial.printf("Engine Heat output %s (ambient %.0f F, on below %u F, off at %u F)\n", on ? "ON" : "OFF",
                          ambientF(), (unsigned)rec.settings.belowF,
                          (unsigned)(rec.settings.belowF + ENGINE_HEAT_HYSTERESIS_F));
        } else {
            Serial.printf("Engine Heat output %s\n", on ? "ON" : "OFF");
        }
    }
}

static void finish(const char* why) {
    Serial.printf("Engine Heat ended: %s\n", why);
    rec.activeKind = (uint8_t)EngineHeatKind::OFF;
    rec.restarts = 0;
    rec.endEpoch = 0;
    save();
    durationMs = 0;
    lostTiming = false;
    drive(false);
}

void engineHeatBegin() {
    rec = EngineHeatRecord{ENGINE_HEAT_MAGIC, {(uint8_t)EngineHeatKind::HOLD, 4, 1, 0, 40}, 0, 0, {0, 0}, 0};
    outputOn = false;
    durationMs = 0;
    lostSinceMs = okSinceMs = lastPassMs = 0;
    lostTiming = okTiming = passTiming = false;
    lastLogMs = millis();
    EngineHeatRecord loaded = {};
    if (runStateLoadEngineHeat(&loaded, sizeof(loaded)) && loaded.magic == ENGINE_HEAT_MAGIC) {
        rec = loaded;
        clampSettings(rec.settings);
    }
    if (activeKind() == EngineHeatKind::OFF) return;
    if (activeKind() == EngineHeatKind::HOLD && rec.settings.indefinite) {
        finish("unlimited hold ended on restart");
        return;
    }
    const bool timed = !rec.settings.indefinite;
    startMs = millis();
    durationMs = 0;
    if (timed) {
        const time_t now = systemClockEpoch();
        if (rec.endEpoch == 0 || (uint32_t)now < ENGINE_HEAT_RESUME_EPOCH_MIN) {
            // No end time or no clock: a timed window cannot be proven open.
            finish("the time window could not be checked after the restart");
            return;
        }
        if ((time_t)rec.endEpoch <= now) {
            finish("its time window ended while the controller was off");
            return;
        }
        durationMs = (uint32_t)(rec.endEpoch - now) * 1000UL;
    }
    Serial.printf("Engine Heat resumed after a restart (%s, %lu s left)\n",
                  activeKind() == EngineHeatKind::HOLD ? "hold" : "below temperature",
                  (unsigned long)(durationMs / 1000UL));
}

const char* engineHeatStartBlockReason(const EngineHeatSettings& settings) {
    if (!relay.isReady() || relay.faulted()) return "Relay driver not ready.\nCheck the controller board.";
    if (stateMachine.mode() == SystemMode::RECHARGE) {
        return "A Recharge is running.\nEngine Heat cannot run with it\n(one 15 A circuit).";
    }
    if (settings.kind == (uint8_t)EngineHeatKind::BELOW_TEMP && !ambientReady()) {
        return "Ambient sensor unavailable.\nBelow-temperature mode needs it.";
    }
    return nullptr;
}

const char* engineHeatStart(const EngineHeatSettings& settingsIn) {
    EngineHeatSettings s = settingsIn;
    clampSettings(s);
    const char* block = engineHeatStartBlockReason(s);
    if (block != nullptr) return block;
    rec.settings = s;
    rec.activeKind = s.kind;
    rec.restarts = 0;
    startMs = millis();
    lostTiming = false;
    okTiming = false;
    uint32_t seconds = 0;
    if (!s.indefinite) {
        seconds = s.kind == (uint8_t)EngineHeatKind::HOLD ? (uint32_t)s.holdHours * 3600UL
                                                         : (uint32_t)s.days * 86400UL;
    }
    durationMs = seconds * 1000UL;
    rec.endEpoch = (seconds != 0 && clockSet()) ? (uint32_t)systemClockEpoch() + seconds : 0;
    save();
    if (s.kind == (uint8_t)EngineHeatKind::HOLD) {
        if (s.indefinite) Serial.println("Engine Heat started: hold until stopped");
        else Serial.printf("Engine Heat started: hold %u h\n", (unsigned)s.holdHours);
    } else if (s.indefinite) {
        Serial.printf("Engine Heat started: on below %u F, no end time\n", (unsigned)s.belowF);
    } else {
        Serial.printf("Engine Heat started: on below %u F for %u days\n", (unsigned)s.belowF, (unsigned)s.days);
    }
    passTiming = false;
    return nullptr;
}

const char* engineHeatStartSaved() {
    if (rec.settings.kind == (uint8_t)EngineHeatKind::HOLD && rec.settings.indefinite)
        return "Start unlimited hold at the unit.";
    return engineHeatStart(rec.settings);
}

void engineHeatStop(bool remote) {
    if (activeKind() == EngineHeatKind::OFF) return;
    finish(remote ? "stopped from the remote page" : "stopped at the screen");
}

void engineHeatUpdate() {
    const uint32_t now = millis();
    if (activeKind() == EngineHeatKind::OFF) {
        if (outputOn) drive(false);
        return;
    }
    if (passTiming && now - lastPassMs < 1000UL) {
        drive(outputOn);  // keep RO7 asserted: a cycle stop calls relay.allOff()
        return;
    }
    lastPassMs = now;
    passTiming = true;
    if (durationMs != 0 && now - startMs >= durationMs) {
        finish("its time was up");
        return;
    }
    if (activeKind() == EngineHeatKind::HOLD) {
        drive(true);
    } else if (ambientReady()) {
        lostTiming = false;
        if (!okTiming) {
            okTiming = true;
            okSinceMs = now;
        }
        if (rec.restarts != 0 && now - okSinceMs >= ENGINE_HEAT_SENSOR_OK_MS) {
            rec.restarts = 0;
            save();
        }
        const float f = ambientF();
        if (f < (float)rec.settings.belowF) drive(true);
        else if (f >= (float)(rec.settings.belowF + ENGINE_HEAT_HYSTERESIS_F)) drive(false);
        else drive(outputOn);
    } else {
        okTiming = false;
        if (!lostTiming) {
            lostTiming = true;
            lostSinceMs = now;
            Serial.println(F("Engine Heat: ambient sensor lost, the heater keeps its last state"));
        }
        const uint32_t lost = now - lostSinceMs;
        if (lost >= ENGINE_HEAT_SENSOR_LOSS_MS) {
            finish("the ambient sensor was lost");
            stateMachine.notice(StopReason::ENGINE_HEAT_SENSOR_LOST, nullptr);
            return;
        }
        if (lost >= ENGINE_HEAT_SENSOR_RESET_MS && rec.restarts == 0) {
            rec.restarts = 1;
            save();
            Serial.println(F("Engine Heat: ambient lost, restarting the controller to recover the sensor bus"));
            drive(false);
            relay.allOff();
            runStateRestart();
            return;
        }
    }
    if (now - lastLogMs >= 600000UL) {
        lastLogMs = now;
        if (durationMs == 0) {
            Serial.println(engineHeatStatusText());
            return;
        }
        Serial.printf("Engine Heat: %s, output %s, %lu min left\n",
                      activeKind() == EngineHeatKind::HOLD ? "hold" : "below temperature",
                      outputOn ? "ON" : "OFF", (unsigned long)(engineHeatRemainingS() / 60UL));
    }
}

bool engineHeatActive() { return activeKind() != EngineHeatKind::OFF; }
EngineHeatKind engineHeatKind() { return activeKind(); }
bool engineHeatOutputOn() { return outputOn; }
bool engineHeatIndefinite() { return engineHeatActive() && durationMs == 0; }
const EngineHeatSettings& engineHeatSettings() { return rec.settings; }

uint32_t engineHeatRemainingS() {
    if (!engineHeatActive() || durationMs == 0) return 0;
    const uint32_t used = millis() - startMs;
    return used >= durationMs ? 0 : (durationMs - used) / 1000UL;
}

void engineHeatSetSettings(const EngineHeatSettings& s) {
    rec.settings = s;
    clampSettings(rec.settings);
    save();
}

const char* engineHeatStatusText() {
    static char text[64];
    if (!engineHeatActive()) {
        snprintf(text, sizeof(text), "Engine Heat off");
        return text;
    }
    const uint32_t left = engineHeatRemainingS();
    char tail[24] = "until stopped";
    if (durationMs != 0) {
        if (left >= 86400UL) {
            snprintf(tail, sizeof(tail), "%lu d %lu h left", (unsigned long)(left / 86400UL),
                     (unsigned long)(left % 86400UL / 3600UL));
        } else {
            snprintf(tail, sizeof(tail), "%lu h %lu min left", (unsigned long)(left / 3600UL),
                     (unsigned long)(left % 3600UL / 60UL));
        }
    }
    if (activeKind() == EngineHeatKind::HOLD) {
        snprintf(text, sizeof(text), "Engine Heat %s, %s", outputOn ? "on" : "off", tail);
    } else {
        snprintf(text, sizeof(text), "Engine Heat <%u F, %s, %s", (unsigned)rec.settings.belowF,
                 outputOn ? "on" : "off", tail);
    }
    return text;
}

#else  // 4.3 single board: no Engine Heat

static EngineHeatSettings none = {1, 4, 1, 0, 40};
void engineHeatBegin() {}
void engineHeatUpdate() {}
const char* engineHeatStartBlockReason(const EngineHeatSettings&) { return "Engine Heat needs the 8DI-8RO controller."; }
const char* engineHeatStart(const EngineHeatSettings&) { return engineHeatStartBlockReason(none); }
const char* engineHeatStartSaved() { return engineHeatStartBlockReason(none); }
void engineHeatStop(bool) {}
bool engineHeatActive() { return false; }
EngineHeatKind engineHeatKind() { return EngineHeatKind::OFF; }
bool engineHeatOutputOn() { return false; }
bool engineHeatIndefinite() { return false; }
uint32_t engineHeatRemainingS() { return 0; }
const EngineHeatSettings& engineHeatSettings() { return none; }
void engineHeatSetSettings(const EngineHeatSettings&) {}
const char* engineHeatStatusText() { return "Engine Heat off"; }

#endif
