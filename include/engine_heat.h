#ifndef ENGINE_HEAT_H
#define ENGINE_HEAT_H

#include <Arduino.h>

/* ========================================================================
   ENGINE HEAT (user, 2026-12-16) - RO7 switches a dumb off-the-shelf heater
   (no temperature feedback, its own thermal protection). 8DI-8RO only; on the
   4.3 single board every call refuses. Independent of the cycle modes: a Stop
   of a Purge, dryer or Recharge does not touch it. Two modes:
     HOLD        on for holdHours (1-24), then off.
     BELOW_TEMP  on below belowF (32-55 F), off at belowF + ENGINE_HEAT_HYSTERESIS_F,
                 for days (1-10) or until stopped (indefinite).
   The running state is saved to NVS when it changes, so a restart (power loss
   or the planned sensor-loss restart) resumes it while its window is open.
   ======================================================================== */

enum class EngineHeatKind : uint8_t { OFF = 0, HOLD = 1, BELOW_TEMP = 2 };

struct EngineHeatSettings {
    uint8_t kind;        // EngineHeatKind chosen last (a remote start uses these)
    uint8_t holdHours;   // 1-24
    uint8_t days;        // 1-10
    uint8_t indefinite;  // 1 = below-temperature mode runs until stopped
    uint8_t belowF;      // 32-55
};

void engineHeatBegin();   // after the relay, sensors and clock are up: load the record, resume
void engineHeatUpdate();  // every loop pass

/* nullptr when started; else the reason, in screen words. Saves the settings. */
const char* engineHeatStart(const EngineHeatSettings& settings);
/* Same, with the settings saved last (the remote start). */
const char* engineHeatStartSaved();
const char* engineHeatStartBlockReason(const EngineHeatSettings& settings);
void engineHeatStop(bool remote);

bool engineHeatActive();
EngineHeatKind engineHeatKind();
bool engineHeatOutputOn();            // RO7 is being driven on
bool engineHeatIndefinite();
uint32_t engineHeatRemainingS();      // 0 when indefinite or off
const EngineHeatSettings& engineHeatSettings();
void engineHeatSetSettings(const EngineHeatSettings& settings);  // clamps and saves; does not start
const char* engineHeatStatusText();   // one line for the screen, valid until the next call

#endif // ENGINE_HEAT_H
