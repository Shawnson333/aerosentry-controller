/* Admin diagnostics. Opened by tapping the AeroSentry title ten times. */

#include "ui.h"
#include "relay.h"
#include "logging.h"
#include "probe_care.h"
#include "run_state.h"
#include <time.h>

uint32_t mainLoopMaxMs();  // main.cpp

static lv_obj_t* adminScreen = nullptr;
static lv_obj_t* adminBody = nullptr;
static lv_obj_t* adminDiagBtnLabel = nullptr;
static bool adminVisible = false;
static bool diagnosticsVisible = true;

static void cbAdminBack(lv_event_t* e) {
    (void)e;
    adminVisible = false;
    uiShowMain();
}

static void cbRelayTest(lv_event_t* e) {
    (void)e;
    adminVisible = false;
    uiShowRelayTest();
}

static void cbDryTo(lv_event_t* e) {
    (void)e;
    probeDry(Probe::TO_ENGINE, PROBE_DRY_PULSES, "admin button");
}

static void cbDryFrom(lv_event_t* e) {
    (void)e;
    probeDry(Probe::FROM_ENGINE, PROBE_DRY_PULSES, "admin button");
}

/* Bench tests only (user, 2026-12-03): ends whatever is running at once, with
   no cool down and no message. Logged as S22 ADMIN_STOP. */
static void cbEndCycle(lv_event_t* e) {
    (void)e;
    Serial.println(F("Admin: End cycle pressed"));
    stateMachine.command(Command::STOP_ADMIN);
}

/* Bench tests only (user, 2026-12-03): clears the desiccant lock so a dryer can
   start without a full recharge first. Idle only; logged. */
static void cbClearLock(lv_event_t* e) {
    (void)e;
    if (stateMachine.isRunning()) {
        Serial.println(F("Admin: Clear lock refused, a cycle is running"));
        return;
    }
    Serial.println(F("Admin: Clear lock pressed"));
    runStateSetBeadsWet(false);
    uiUpdateAdmin();
}

static void cbToggleDiag(lv_event_t* e) {
    (void)e;
    diagnosticsVisible = !diagnosticsVisible;
    lv_label_set_text(adminDiagBtnLabel,
                      diagnosticsVisible ? "Hide main diag line" : "Show main diag line");
}

void uiSetDiagnosticsVisible(bool visible) { diagnosticsVisible = visible; }
bool uiDiagnosticsVisible() { return diagnosticsVisible; }
bool uiAdminVisible() {
    // A stop message or the idle logo may have replaced this screen: stop refreshing it then.
    if (adminVisible && lv_scr_act() != adminScreen) adminVisible = false;
    return adminVisible;
}

void uiShowAdmin() {
    if (adminScreen == nullptr) {
        adminScreen = lv_obj_create(nullptr);
        lv_obj_set_style_bg_color(adminScreen, lv_color_hex(UI_BG_COLOR), 0);

        lv_obj_t* title = lv_label_create(adminScreen);
        lv_label_set_text(title, "Admin");
        lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 16);
        lv_obj_set_style_text_color(title, lv_color_hex(UI_ACCENT_COLOR), 0);
        lv_obj_set_style_text_font(title, &lv_font_montserrat_28, 0);

        lv_obj_t* endCycle = lv_btn_create(adminScreen);
        lv_obj_set_size(endCycle, 160, 50);
        lv_obj_align(endCycle, LV_ALIGN_TOP_RIGHT, -10, 8);
        lv_obj_set_style_bg_color(endCycle, lv_color_hex(UI_WARN_COLOR), 0);
        lv_obj_add_event_cb(endCycle, cbEndCycle, LV_EVENT_CLICKED, nullptr);
        lv_obj_t* endLabel = lv_label_create(endCycle);
        lv_label_set_text(endLabel, "End cycle");
        lv_obj_center(endLabel);
        lv_obj_set_style_text_font(endLabel, &lv_font_montserrat_20, 0);

        lv_obj_t* clearLock = lv_btn_create(adminScreen);
        lv_obj_set_size(clearLock, 160, 50);
        lv_obj_align(clearLock, LV_ALIGN_TOP_RIGHT, -180, 8);
        lv_obj_set_style_bg_color(clearLock, lv_color_hex(UI_PANEL_COLOR), 0);
        lv_obj_add_event_cb(clearLock, cbClearLock, LV_EVENT_CLICKED, nullptr);
        lv_obj_t* clearLabel = lv_label_create(clearLock);
        lv_label_set_text(clearLabel, "Clear lock");
        lv_obj_center(clearLabel);
        lv_obj_set_style_text_font(clearLabel, &lv_font_montserrat_20, 0);

        adminBody = lv_label_create(adminScreen);
        lv_obj_set_width(adminBody, 740);
        lv_obj_align(adminBody, LV_ALIGN_TOP_LEFT, 30, 64);
        lv_label_set_long_mode(adminBody, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_color(adminBody, lv_color_hex(UI_TEXT_COLOR), 0);
        lv_obj_set_style_text_font(adminBody, &lv_font_montserrat_20, 0);

        auto makeButton = [](const char* text, int x, int w, lv_event_cb_t cb, lv_obj_t** labelOut) {
            lv_obj_t* btn = lv_btn_create(adminScreen);
            lv_obj_set_size(btn, w, 60);
            lv_obj_align(btn, LV_ALIGN_BOTTOM_LEFT, x, -24);
            lv_obj_set_style_bg_color(btn, lv_color_hex(UI_PANEL_COLOR), 0);
            lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, nullptr);
            lv_obj_t* label = lv_label_create(btn);
            lv_label_set_text(label, text);
            lv_obj_center(label);
            lv_obj_set_style_text_font(label, &lv_font_montserrat_20, 0);
            if (labelOut != nullptr) *labelOut = label;
        };
        makeButton("Hide main diag line", 10, 240, cbToggleDiag, &adminDiagBtnLabel);
        makeButton("Relay test", 258, 130, cbRelayTest, nullptr);
        makeButton("Dry To", 396, 120, cbDryTo, nullptr);
        makeButton("Dry From", 524, 130, cbDryFrom, nullptr);

        lv_obj_t* back = lv_btn_create(adminScreen);
        lv_obj_set_size(back, 120, 60);
        lv_obj_align(back, LV_ALIGN_BOTTOM_RIGHT, -10, -24);
        lv_obj_set_style_bg_color(back, lv_color_hex(UI_ACCENT_COLOR), 0);
        lv_obj_add_event_cb(back, cbAdminBack, LV_EVENT_CLICKED, nullptr);
        lv_obj_t* backLabel = lv_label_create(back);
        lv_label_set_text(backLabel, "Back");
        lv_obj_center(backLabel);
        lv_obj_set_style_text_color(backLabel, lv_color_hex(UI_BG_COLOR), 0);
        lv_obj_set_style_text_font(backLabel, &lv_font_montserrat_20, 0);
    }

    adminVisible = true;
    uiUpdateAdmin();
    lv_scr_load(adminScreen);
}

void uiUpdateAdmin() {
    if (!uiAdminVisible() || adminBody == nullptr) return;

    auto reading = [](char* buf, size_t size, bool valid, float value, const char* unit) {
        if (valid) snprintf(buf, size, "%.0f%s", value, unit);
        else snprintf(buf, size, "--");
    };
    char chamber[16];
    reading(chamber, sizeof(chamber), chamberReady(),
            sensors.chamberTemp * 9.0f / 5.0f + 32.0f, "F");
    // Raw probe readings (not the smoothed user display) with heater state.
    char toProbe[96], fromProbe[96];
    probeStateText(Probe::TO_ENGINE, toProbe, sizeof(toProbe));
    probeStateText(Probe::FROM_ENGINE, fromProbe, sizeof(fromProbe));

    // Commanded state, not a register read: reads at the relay address are
    // corrupted by the CH422G on this bus (see relay.cpp).
    const uint8_t port0 = relay.commandedPort0();
    const bool relaysLive = relay.isReady();
    char relays[96] = "offline";
    if (relaysLive) {
        snprintf(relays, sizeof(relays),
                 "K1 %s  K2 %s  K3 %s  K4 %s  K5 %s  K6 %s  K7 %s  K8 %s",
                 (port0 & 0x01) ? "ON" : "off",
                 (port0 & 0x02) ? "ON" : "off",
                 (port0 & 0x04) ? "ON" : "off",
                 (port0 & 0x08) ? "ON" : "off",
                 (port0 & 0x10) ? "ON" : "off",
                 (port0 & 0x20) ? "ON" : "off",
                 (port0 & 0x40) ? "ON" : "off",
                 (port0 & 0x80) ? "ON" : "off");
    }

    char purge[40] = "none since power-up";
    if (stateMachine.hasPurgeRecord()) {
        const uint32_t minutes = stateMachine.purgeAgeMs() / 60000UL;
        snprintf(purge, sizeof(purge), "%lu min ago", (unsigned long)minutes);
    }

    char chipText[16] = "--";
    const float chip = stateMachine.chipTempC();
    if (chip == chip) snprintf(chipText, sizeof(chipText), "%.0fC", chip);

    char pressure[48] = "--";
    char pressureAvg[48] = "--";
    if (pressureReady()) {
        snprintf(pressure, sizeof(pressure), "%ld raw", (long)sensors.ventPressureRaw);
        int32_t lastStep = 0;
        if (stateMachine.ventBaselineValid() && stateMachine.ventLastStep(lastStep)) {
            snprintf(pressureAvg, sizeof(pressureAvg), "ref %ld last step %ld %s",
                     (long)stateMachine.ventBaseline(), (long)lastStep,
                     lastStep >= VENT_PRESSURE_BLOCKED_STEP ? "BLOCKED"
                     : (lastStep >= VENT_PRESSURE_MIN_STEP ? "OK" : "NO FLOW"));
        } else {
            snprintf(pressureAvg, sizeof(pressureAvg), "no pulse yet, %lu pump-off readings",
                     (unsigned long)stateMachine.ventAmbientCount());
        }
    } else {
        snprintf(pressure, sizeof(pressure), "no sensor");
        snprintf(pressureAvg, sizeof(pressureAvg), "n/a");
    }

    // Last stops, newest first: "S09 VALVE_SUSPECT, Recharge, 11/24 14:02".
    char stops[200] = "none since power-up";
    StopEvent events[3];
    const uint8_t eventCount = logger.recentStops(events, 3);
    size_t used = 0;
    for (uint8_t i = 0; i < eventCount && used < sizeof(stops); ++i) {
        const time_t when = (time_t)events[i].epoch;
        struct tm local = {};
        localtime_r(&when, &local);
        const int written = snprintf(stops + used, sizeof(stops) - used,
                                     "%sS%02u %s, %s, %02d/%02d %02d:%02d",
                                     i == 0 ? "" : "\n            ",
                                     events[i].code, stopReasonName((StopReason)events[i].code),
                                     systemModeName((SystemMode)events[i].mode),
                                     local.tm_mon + 1, local.tm_mday, local.tm_hour, local.tm_min);
        if (written < 0) break;
        used += (size_t)written;
    }

    char body[1200];
    snprintf(body, sizeof(body),
             "To-Engine   %s\n"
             "From-Engine %s\n"
             "Chamber     %s\n"
             "Chip        %s\n"
             "Relays      %s\n"
             "Vent press  %s\n"
             "Vent ref    %s\n"
             "Pulses      good %u bad %u\n"
             "Last purge  %s\n"
             "Last stops  %s\n"
             "Desiccant   %s\n"
             "Firmware    %s   Loop max %lu ms",
             toProbe, fromProbe, chamber, chipText, relays, pressure, pressureAvg,
             stateMachine.ventGoodPulses(), stateMachine.ventBadPulses(), purge, stops,
             runStateBeadsWet() ? "LOCKED: needs a full Recharge" : "ok",
             FIRMWARE_VERSION, (unsigned long)mainLoopMaxMs());
    lv_label_set_text(adminBody, body);
}
