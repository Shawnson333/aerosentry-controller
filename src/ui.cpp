/* ========================================================================
   UI — Controller (ties all screens together)
   
   uiBegin() and uiLoop() are implemented here.
   Individual screen functions live in ui_main.cpp, ui_warning.cpp, etc.
   ======================================================================== */

#include "ui.h"
#include "lvgl_v8_port.h"
#include "panel_api.h"

void uiBegin() {
    uiShowLogo();
}

void uiLoop() {
    uiLogoTick();
    lvgl_port_loop();
}

void uiService() {
    const PanelStatus& st = panelStatus();
    static uint32_t lastUiTick = 0;
    if (millis() - lastUiTick >= 1000UL) {
        uiUpdateDateTime(st.clockText);
        uiUpdateStatus(st.statusText);
        uiUpdateSensors(st.toShownRH, st.fromShownRH, st.toShownOk, st.fromShownOk);
        uiUpdateExtras(st);
        uiUpdateOutputs(st.pumpOn, st.heaterOn, st.fanOn, st.valveOpen, st.chipC);
        if (uiAdminVisible()) uiUpdateAdmin();
        if (uiRelayTestVisible()) uiUpdateRelayTest();
        lastUiTick = millis();
    }

    static SystemMode lastMode = SystemMode::IDLE;
    if (st.mode != lastMode) {
        uiUpdateMode(st.mode);
        uiSetRunning(st.running);
        uiUpdateStatus(st.statusText);
        uiUpdateOutputs(st.pumpOn, st.heaterOn, st.fanOn, st.valveOpen, st.chipC);
        lastMode = st.mode;
    }

    const char* stopMessage = panelTakeStopMessage();
    if (stopMessage != nullptr) {
        uiShowWarning(stopMessage, [](lv_event_t*) { uiShowMain(); }, "OK");
    }
}

void uiHandleStartResult(Command cmd) {
    panelStart(cmd, [](bool accepted, const char* reason) {
        if (accepted) {
            uiShowMain();
            return;
        }
        uiShowWarning(reason, [](lv_event_t*) { uiShowMain(); }, "OK");
    });
}

/* Recharge safety text (user wording 2026-11-24). The old "Disconnect both
   engine lines" prompt predates the two isolation valves. */
const char* uiRechargeSafetyText() {
    static char text[320];
    snprintf(text, sizeof(text),
             "Ensure the system is in a safe location.\n"
             "The chamber heats to %d F and the unit gets HOT.\n"
             "Water will be expelled from the discharge port.\n"
             "Stopping early leaves the desiccant wet: the\n"
             "dryer stays locked until a Recharge finishes.",
             RECHARGE_TARGET_TEMP_F);
    return text;
}

const char* uiRechargeFirstText() {
    static char text[320];
    snprintf(text, sizeof(text),
             "Desiccant not regenerated: the last\n"
             "Recharge did not finish. A full Recharge runs\n"
             "first, then the dryer starts by itself.\n"
             "Ensure the system is in a safe location.\n"
             "The chamber heats to %d F and the unit gets HOT.\n"
             "Water will be expelled from the discharge port.",
             RECHARGE_TARGET_TEMP_F);
    return text;
}

/* Shown before a dryer cycle starts with Auto Recharge on: that cycle may run
   a recharge on its own, unattended. */
const char* uiAutoRechargeSafetyText() {
    static char text[320];
    snprintf(text, sizeof(text),
             "Auto Recharge is ON.\n"
             "If the desiccant saturates, this cycle starts a\n"
             "Recharge by itself, unattended.\n"
             "Ensure the system is in a safe location.\n"
             "The chamber heats to %d F and the unit gets HOT.\n"
             "Water will be expelled from the discharge port.",
             RECHARGE_TARGET_TEMP_F);
    return text;
}