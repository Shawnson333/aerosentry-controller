#ifndef UI_H
#define UI_H

#include <Arduino.h>
#include <lvgl.h>
#include "config.h"
#include "statemachine.h"

/* ========================================================================
   USER INTERFACE — LVGL screens for Waveshare 4.3" touch
   Screens: Main, Warning, Dryer Setup, Auto Cycle, Clock
   ======================================================================== */

/* Initialize LVGL and show the Main screen. Call once in setup(). */
void uiBegin();

/* Call from loop() to keep LVGL running (lv_timer_handler). */
void uiLoop();

/* Call from loop() after panelUpdate(): refreshes the screens from panelStatus()
   once a second and on a mode change, and shows a stop message. */
void uiService();

/* Show a warning or confirmation.
   buttonText defaults to "Continue"; use "OK" for faults. */
void uiShowWarning(const char* message, lv_event_cb_t onContinue,
                   const char* buttonText = "Continue");

/* Two actions. The left button is the recommended path. */
void uiShowChoice(const char* message,
                  lv_event_cb_t onLeft, const char* leftText,
                  lv_event_cb_t onRight, const char* rightText);

void uiShowLogo();
void uiLogoTick();
void uiLogoHide();
/* True while a warning or fault message is on screen waiting for OK. The idle logo
   must not replace it. */
bool uiWarningActive();
void uiShowAdmin();
bool uiAdminVisible();
void uiUpdateAdmin();
void uiShowRelayTest();
bool uiRelayTestVisible();
void uiUpdateRelayTest();

/* Return to the Main screen. */
void uiShowMain();
#ifdef AEROSENTRY_PANEL
void uiShowSettings();
void uiSettingsTick();
uint32_t uiIdleLogoMs();
#endif
void uiShowDryerSetup();
void uiShowAutoCycle();
void uiShowClock();
struct PanelStatus;
void uiShowEngineHeat();
void uiUpdateEngineHeatPage();   // once a second while the page is shown
void uiUpdateEngineHeatButton(const PanelStatus& st);  // main screen button: shows when it is on

/* Start a cycle, or show why the required sensor is unavailable. */
void uiHandleStartResult(Command cmd);

/* Safety prompts shown before anything that can heat the chamber. */
const char* uiRechargeSafetyText();
const char* uiAutoRechargeSafetyText();
/* Shown before a dryer start while the desiccant lock is set: a full recharge
   runs first and the dryer starts by itself when it passes. */
const char* uiRechargeFirstText();

/* Update the main-screen software clock text. */
void uiUpdateDateTime(const char *text);

/* Update sensor values shown on the Main screen. Invalid readings display "--". */
void uiUpdateSensors(float toRH, float fromRH, bool toValid, bool fromValid, bool rhAtAmbient);
/* Ambient, chamber and vent line (link version 2); hidden when none is valid. */
struct PanelStatus;
void uiUpdateExtras(const PanelStatus& st);

/* Show which mapped relays the cycle logic is commanding. */
void uiUpdateOutputs(bool pumpOn, bool heaterOn, bool fanOn, bool valvesOpen, float chipC);

/* Update the phase/status line on the Main screen. */
void uiUpdateStatus(const char* text);

/* Update the mode label on the Main screen. */
void uiUpdateMode(SystemMode mode);

/* Show/hide Stop Cycle button based on whether a cycle is running. */
void uiSetRunning(bool running);

#endif // UI_H