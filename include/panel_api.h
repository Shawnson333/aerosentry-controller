#ifndef PANEL_API_H
#define PANEL_API_H

/* ========================================================================
   PANEL API — everything the touch screen reads from or asks of the controller.

   The UI (src/ui*.cpp) goes through these calls only. Today they are answered
   directly by the controller in the same chip (src/panel_direct.cpp). Later the
   4.3 becomes a separate panel on RS485 (docs/RS485_PANEL_LINK.md) and the same
   calls are answered over the link, so the screens do not change.

   Rules for the UI:
   - Show what the controller reports (panelStatus()), not a local guess.
   - Requests are answered through a callback; over RS485 the answer arrives a
     poll later, so never assume it has run when the call returns.
   - Exception kept from the single-board firmware: the Admin relay test page
     (src/ui_relay_test.cpp) still talks to the old relay board directly and is
     single-board only.
   ======================================================================== */

#include <stdint.h>
#include <stddef.h>
#include "statemachine.h"  // Command, SystemMode, ModeConfig (types only)
#include "system_clock.h"  // ClockField
#include "engine_heat.h"   // EngineHeatSettings

struct PanelStatus {
    SystemMode mode;
    bool running;
    bool pumpOn, heaterOn, fanOn, valveOpen;
    bool beadsWet;              // desiccant lock: a full recharge must finish first
    bool purgeRecent;
    float chipC;                // NaN when there is no reading
    bool toShownOk, fromShownOk;
    bool rhAtAmbient;
    float toShownRH, fromShownRH;  // smoothed values for the user screen
    bool ambientOk, chamberOk, ventOk;  // 8DI-8RO (link version 2); never set on the 4.3 single board
    float ambientRH, ambientC;
    float chamberF;
    float ventPa;               // the vent sensor's datasheet scale (about 3.1x low, PROJECT_NOTES 2026-12-09)
    ModeConfig config;          // the controller's settings
    EngineHeatKind engineHeat;  // running kind, OFF when not (8DI-8RO)
    bool engineHeatOutput;      // RO7 on
    bool engineHeatIndefinite;
    uint32_t engineHeatRemainingS;
    EngineHeatSettings engineHeatSettings;  // the saved ones
    char engineHeatText[56];
    char statusText[80];
    char clockText[24];
};

/* Admin screen lines, formatted by the controller. */
struct PanelDiag {
    char toProbe[96], fromProbe[96];
    char chamber[16];
    char chip[16];
    char relays[96];
    char pressure[48];
    char pressureRef[64];
    uint16_t goodPulses, badPulses;
    char purge[40];
    char stops[200];
    bool beadsWet;
    char firmware[24];
    uint32_t loopMaxMs;
};

enum class PanelProbe : uint8_t { TO_ENGINE, FROM_ENGINE };

/* accepted, and a reason when refused (nullptr when accepted). */
typedef void (*PanelResultFn)(bool accepted, const char* reason);

/* Refresh the snapshot. Call once per loop before the UI reads it. */
void panelUpdate();
const PanelStatus& panelStatus();
void panelDiag(PanelDiag& out);

/* A stop message to show once, or nullptr. */
const char* panelTakeStopMessage();

/* Start a cycle (START_* commands). The callback gets the result. */
void panelBenchPurge(uint8_t hours, PanelResultFn onResult);
void panelStart(Command cmd, PanelResultFn onResult);
/* STOP from the screen. Always accepted. */
void panelStop();
/* Replace the dryer settings (live, not saved; the controller clamps them). */
void panelSetConfig(const ModeConfig& config);

/* Engine Heat (2026-12-16): independent of the cycles. Start saves the settings; Stop always works. */
void panelEngineHeatStart(const EngineHeatSettings& settings, PanelResultFn onResult);
void panelEngineHeatStop();

/* Admin (bench tests). */
void panelEndCycle();                   // S22, no cool down
void panelForceCooldown();              // Recharge: cool down, line purge and the safety samples now
bool panelClearLock();                  // false = refused (a cycle is running)
void panelDryProbe(PanelProbe probe);   // SHT40 heater pulses

/* Clock editor: each +/- is written at once, as before. */
int panelClockGet(ClockField field);
void panelClockAdjust(ClockField field, int delta);
void panelClockCommit();

#endif  // PANEL_API_H
