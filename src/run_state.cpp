/* Cycle-running flag in NVS, for restart reporting (stop code S18). */

#include "run_state.h"
#include "statemachine.h"
#include <Preferences.h>
#include "system_clock.h"
#include "config.h"
#include <esp_system.h>

static Preferences runStore;
static bool storeOpen = false;
static uint8_t savedMode = 0;
static bool beadsWet = false;
static esp_reset_reason_t resetReason = ESP_RST_UNKNOWN;

const char* runStateResetCause() {
    switch (resetReason) {
        case ESP_RST_POWERON:  return "Power was lost or switched off.";
        case ESP_RST_TASK_WDT:
        case ESP_RST_INT_WDT:
        case ESP_RST_WDT:      return "The controller froze and the watchdog restarted it.";
        case ESP_RST_PANIC:    return "The controller crashed and restarted.";
        case ESP_RST_BROWNOUT: return "The supply voltage dropped too low.";
        case ESP_RST_SW:       return "The controller restarted itself.";
        case ESP_RST_EXT:      return "The reset line was pulled (reset button or USB).";
        default:               return "Reset over USB (flashing or a serial tool), or the cause is unknown.";
    }
}

bool runStateUnexpectedReset() {
    switch (resetReason) {
        case ESP_RST_TASK_WDT:
        case ESP_RST_INT_WDT:
        case ESP_RST_WDT:
        case ESP_RST_PANIC:
        case ESP_RST_BROWNOUT:
            return true;
        default:
            return false;
    }
}

SystemMode runStateBegin() {
    resetReason = esp_reset_reason();
    storeOpen = runStore.begin("aerorun", false);
    savedMode = storeOpen ? runStore.getUChar("mode", 0) : 0;
    beadsWet = storeOpen && runStore.getBool("wet", false);
    Serial.printf("Reset cause %d: %s\n", (int)resetReason, runStateResetCause());
    if (beadsWet) Serial.println(F("Desiccant not regenerated: the last recharge did not finish"));
    if (savedMode > (uint8_t)SystemMode::RECHARGE) savedMode = 0;
    const SystemMode interrupted = (SystemMode)savedMode;
    if (interrupted != SystemMode::IDLE) {
        Serial.printf("A %s cycle was running when the controller restarted\n",
                      systemModeName(interrupted));
        runStateSave(SystemMode::IDLE);
    }
    return interrupted;
}

void runStateSave(SystemMode mode) {
    const uint8_t value = (uint8_t)mode;
    if (!storeOpen || value == savedMode) return;
    runStore.putUChar("mode", value);
    savedMode = value;
}

bool runStateBeadsWet() { return beadsWet; }

void runStateSetBeadsWet(bool wet) {
    if (wet == beadsWet) return;
    beadsWet = wet;
    if (storeOpen) runStore.putBool("wet", wet);
    Serial.println(wet ? F("Desiccant lock set: dryer and purge need a full recharge first")
                       : F("Desiccant lock cleared: recharge passed"));
}

void runStateSaveResume(const ResumeRecord& record) {
    if (!storeOpen) return;
    runStore.putBytes("resume", &record, sizeof(record));
}

void runStateRestart() {
    Serial.flush();
    delay(100);
    esp_restart();
}

bool runStateTakeResume(ResumeRecord& record) {
    if (!storeOpen) return false;
    ResumeRecord r = {};
    const size_t got = runStore.getBytes("resume", &r, sizeof(r));
    if (got == 0) return false;
    runStore.remove("resume");  // consumed either way: one try
    if (got != sizeof(r) || r.magic != RESUME_MAGIC) return false;
    if (resetReason != ESP_RST_SW) return false;  // power loss, watchdog, crash, USB reset: not a planned restart
    const time_t now = systemClockEpoch();
    if (now > 0 && r.epoch > 0 && (now < (time_t)r.epoch || now - (time_t)r.epoch > RESUME_MAX_AGE_S)) {
        Serial.println(F("A saved cycle place was too old to use"));
        return false;
    }
    record = r;
    return true;
}

bool runStateLoadEngineHeat(void* data, size_t size) {
    if (!storeOpen) return false;
    return runStore.getBytes("eheat", data, size) == size;
}

void runStateSaveEngineHeat(const void* data, size_t size) {
    if (storeOpen) runStore.putBytes("eheat", data, size);
}
