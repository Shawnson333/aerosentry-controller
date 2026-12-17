#ifndef RUN_STATE_H
#define RUN_STATE_H

#include <Arduino.h>

enum class SystemMode;

/* ========================================================================
   RUN STATE — remembers in NVS whether a cycle was running.
   If the controller restarts in the middle of a cycle (power loss, the loop
   watchdog, a crash, a brownout), the next boot reports it with stop code
   S18 instead of silently sitting idle. Written only when a cycle starts
   and when it ends: NVS writes briefly block the PSRAM bus, which can
   glitch the RGB display, so never write it from a periodic path.
   ======================================================================== */

/* Read the saved state and the reset cause, print both, and clear the saved
   state. Returns the mode that was running when the controller restarted,
   or SystemMode::IDLE. Call once in setup(). */
SystemMode runStateBegin();

/* One sentence for why the chip restarted, from esp_reset_reason(). */
const char* runStateResetCause();

/* True when the last reset was a watchdog, a crash or a brownout: worth
   reporting even if no cycle was running. */
bool runStateUnexpectedReset();

/* Record the mode now running (IDLE when a cycle ends). Skips the write
   when the saved value already matches. */
void runStateSave(SystemMode mode);

/* Desiccant lockout (user, 2026-12-02). Set when a recharge starts, cleared only
   when one passes its cool down safety check. Survives a power cycle, so a
   recharge cut short by Stop, a fault or power loss still blocks the dryer and
   purge until a full recharge has run. Written only at recharge start and end. */
bool runStateBeadsWet();
void runStateSetBeadsWet(bool wet);

/* The saved place of a cycle for a planned recovery reset (user, 2026-12-15). Written once, just before the restart. */
struct ResumeRecord {
    uint32_t magic;
    uint8_t mode;            // SystemMode
    uint8_t phase;           // RechargePhase
    uint8_t pulseCount;
    uint8_t soakDone;
    uint8_t chamberReached;
    uint8_t timedOut;
    uint8_t end;             // RechargeEnd
    uint8_t triggeredByCycle;
    uint8_t resumeMode;      // SystemMode
    uint8_t resetsUsed;      // recovery resets already used by this cycle
    uint8_t pulsingStarted;
    uint8_t reserved;
    uint32_t hotMs;          // time at temperature so far
    uint32_t pulsingMs;      // time since the soak ended
    uint32_t epoch;          // RTC time of the save
};
#define RESUME_MAGIC 0xA3E50001UL

/* Save the record and restart the chip (ESP_RST_SW). */
void runStateSaveResume(const ResumeRecord& record);
void runStateRestart();
/* At boot: the record when the last reset was the planned one and the record is fresh, else false. Always consumed. */
bool runStateTakeResume(ResumeRecord& record);

/* Engine Heat record (src/engine_heat.cpp): small blob, written only when it is started, stopped or edited (never periodically). */
bool runStateLoadEngineHeat(void* data, size_t size);
void runStateSaveEngineHeat(const void* data, size_t size);

#endif // RUN_STATE_H
