/* ========================================================================
   UI — Main Screen (AeroSentry)
   
   Shows title, date/time, mode, sensor readings, and mode buttons.
   When a cycle runs: mode buttons hide, red "Stop Cycle" button shows.
   ======================================================================== */

#include "ui.h"
#include "config.h"
#include "panel_api.h"

static lv_obj_t* mainScreen = nullptr;
static lv_obj_t* titleLabel = nullptr;
static lv_obj_t* dateTimeBtn = nullptr;
static lv_obj_t* dateTimeLabel = nullptr;
static lv_obj_t* modeLabel = nullptr;
static lv_obj_t* statusLabel = nullptr;
static lv_obj_t* toEngineLabel = nullptr;
static lv_obj_t* fromEngineLabel = nullptr;
static lv_obj_t* outputLabel = nullptr;
static lv_obj_t* extrasLabel = nullptr;  // ambient, chamber, vent (8DI-8RO, link version 2)
static lv_obj_t* btnPurge = nullptr;
static lv_obj_t* btnDryer = nullptr;
static lv_obj_t* btnRecharge = nullptr;
static lv_obj_t* btnEngineHeat = nullptr;
static lv_obj_t* btnEngineHeatLabel = nullptr;
static lv_obj_t* btnStop = nullptr;
static int16_t cycleW = 180, cycleGap = 16, cycleX0 = 0;  // four buttons in one row

static void cbPurge(lv_event_t* e);
static void cbDryer(lv_event_t* e);
static void cbRecharge(lv_event_t* e);
static void cbStop(lv_event_t* e);
static void cbEngineHeat(lv_event_t* e);
static void cbDateTime(lv_event_t* e);
static void cbTitle(lv_event_t* e);

static lv_obj_t* makeButton(lv_obj_t* parent, int16_t x, int16_t y,
                            uint16_t w, uint16_t h,
                            uint32_t bgColor, const char* text,
                            lv_event_cb_t callback) {
    lv_obj_t* btn = lv_btn_create(parent);
    lv_obj_set_size(btn, w, h);
    lv_obj_set_pos(btn, x, y);
    // Dark fill with a bright outline; only the red Stop button stays solid.
    const bool solid = bgColor == UI_WARN_COLOR;
    lv_obj_set_style_bg_color(btn, lv_color_hex(solid ? bgColor : UI_PANEL_COLOR), 0);
    lv_obj_set_style_radius(btn, 10, 0);
    lv_obj_set_style_border_width(btn, 2, 0);
    lv_obj_set_style_border_color(btn, lv_color_hex(bgColor), 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_add_event_cb(btn, callback, LV_EVENT_CLICKED, nullptr);
    lv_obj_t* label = lv_label_create(btn);
    lv_label_set_text(label, text);
    lv_obj_center(label);
    lv_obj_set_style_text_color(label, lv_color_hex(solid ? UI_TEXT_COLOR : bgColor), 0);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_28, 0);
    return btn;
}

void uiShowMain() {
    if (mainScreen == nullptr) {
        mainScreen = lv_obj_create(nullptr);
        lv_obj_set_style_bg_color(mainScreen, lv_color_hex(UI_BG_COLOR), 0);

        titleLabel = lv_label_create(mainScreen);
        lv_label_set_text(titleLabel, "AeroSentry");
        lv_obj_set_style_text_color(titleLabel, lv_color_hex(UI_TEXT_COLOR), 0);
        lv_obj_set_style_text_font(titleLabel, &lv_font_montserrat_36, 0);
        lv_obj_align(titleLabel, LV_ALIGN_TOP_MID, 0, 20);
        lv_obj_add_flag(titleLabel, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(titleLabel, cbTitle, LV_EVENT_CLICKED, nullptr);

        dateTimeBtn = lv_btn_create(mainScreen);
        lv_obj_set_size(dateTimeBtn, 280, 50);
        lv_obj_align(dateTimeBtn, LV_ALIGN_TOP_MID, 0, 85);
        lv_obj_set_style_bg_color(dateTimeBtn, lv_color_hex(UI_PANEL_COLOR), 0);
        lv_obj_set_style_radius(dateTimeBtn, 8, 0);
        lv_obj_set_style_border_width(dateTimeBtn, 1, 0);
        lv_obj_set_style_border_color(dateTimeBtn, lv_color_hex(UI_ACCENT_COLOR), 0);
        lv_obj_set_style_shadow_width(dateTimeBtn, 0, 0);
        lv_obj_add_event_cb(dateTimeBtn, cbDateTime, LV_EVENT_CLICKED, nullptr);
        dateTimeLabel = lv_label_create(dateTimeBtn);
        lv_label_set_text(dateTimeLabel, "--:--  --/--/----");
        lv_obj_center(dateTimeLabel);
        lv_obj_set_style_text_color(dateTimeLabel, lv_color_hex(UI_TEXT_COLOR), 0);
        lv_obj_set_style_text_font(dateTimeLabel, &lv_font_montserrat_20, 0);

        modeLabel = lv_label_create(mainScreen);
        lv_label_set_text(modeLabel, "Mode: Idle");
        lv_obj_align(modeLabel, LV_ALIGN_TOP_MID, 0, 155);
        lv_obj_set_style_text_color(modeLabel, lv_color_hex(UI_ACCENT_COLOR), 0);
        lv_obj_set_style_text_font(modeLabel, &lv_font_montserrat_28, 0);

        statusLabel = lv_label_create(mainScreen);
        lv_label_set_text(statusLabel, "Sensors offline");
        lv_obj_align(statusLabel, LV_ALIGN_TOP_MID, 0, 198);
        lv_obj_set_style_text_color(statusLabel, lv_color_hex(UI_TEXT_COLOR), 0);
        lv_obj_set_style_text_font(statusLabel, &lv_font_montserrat_20, 0);

        toEngineLabel = lv_label_create(mainScreen);
        lv_label_set_text(toEngineLabel, "To Engine: -- %");
        lv_obj_align(toEngineLabel, LV_ALIGN_TOP_LEFT, 40, 240);
        lv_obj_set_style_text_color(toEngineLabel, lv_color_hex(UI_TEXT_COLOR), 0);
        lv_obj_set_style_text_font(toEngineLabel, &lv_font_montserrat_28, 0);

        fromEngineLabel = lv_label_create(mainScreen);
        lv_label_set_text(fromEngineLabel, "From Engine: -- %");
        lv_obj_align(fromEngineLabel, LV_ALIGN_TOP_RIGHT, -40, 240);
        lv_obj_set_style_text_color(fromEngineLabel, lv_color_hex(UI_TEXT_COLOR), 0);
        lv_obj_set_style_text_font(fromEngineLabel, &lv_font_montserrat_28, 0);

        outputLabel = lv_label_create(mainScreen);
        lv_label_set_text(outputLabel, "Pump off   Heat off   Fan off   Valves closed");
        lv_obj_align(outputLabel, LV_ALIGN_TOP_MID, 0, 285);
        lv_obj_set_style_text_color(outputLabel, lv_color_hex(UI_TEXT_COLOR), 0);
        lv_obj_set_style_text_font(outputLabel, &lv_font_montserrat_20, 0);

        extrasLabel = lv_label_create(mainScreen);
        lv_label_set_text(extrasLabel, "");
        lv_obj_align(extrasLabel, LV_ALIGN_TOP_MID, 0, 438);
        lv_obj_set_style_text_color(extrasLabel, lv_color_hex(UI_TEXT_COLOR), 0);
        lv_obj_set_style_text_font(extrasLabel, &lv_font_montserrat_20, 0);
        lv_obj_add_flag(extrasLabel, LV_OBJ_FLAG_HIDDEN);

        // Four buttons in one row (2026-12-16): Engine Heat stays on screen while a cycle runs and the
        // Stop button takes the first three places.
        const int16_t btnW = cycleW, btnH = 100, gap = cycleGap;
        cycleX0 = (DISPLAY_WIDTH - (btnW * 4 + gap * 3)) / 2;
        const int16_t startX = cycleX0;

        btnPurge = makeButton(mainScreen, startX, 320, btnW, btnH,
                              UI_ACCENT_COLOR, "Purge", cbPurge);
        btnDryer = makeButton(mainScreen, startX + btnW + gap, 320, btnW, btnH,
                              UI_ACCENT_COLOR, "Dryer", cbDryer);
        btnRecharge = makeButton(mainScreen, startX + (btnW + gap) * 2, 320, btnW, btnH,
                                 UI_ACCENT_COLOR, "Recharge", cbRecharge);
        btnEngineHeat = makeButton(mainScreen, startX + (btnW + gap) * 3, 320, btnW, btnH,
                                   UI_ACCENT_COLOR, "Engine\nHeat", cbEngineHeat);
        btnEngineHeatLabel = lv_obj_get_child(btnEngineHeat, 0);
        lv_obj_set_style_text_align(btnEngineHeatLabel, LV_TEXT_ALIGN_CENTER, 0);

        btnStop = makeButton(mainScreen, startX, 320, btnW * 3 + gap * 2, btnH,
                             UI_WARN_COLOR, "STOP CYCLE", cbStop);
        lv_obj_add_flag(btnStop, LV_OBJ_FLAG_HIDDEN);
    }

    lv_scr_load(mainScreen);
    lv_obj_clear_flag(mainScreen, LV_OBJ_FLAG_HIDDEN);
    uiSetRunning(panelStatus().running);
}

void uiSetRunning(bool running) {
    if (btnPurge == nullptr) return;
    if (running) {
        lv_obj_add_flag(btnPurge, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(btnDryer, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(btnRecharge, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(btnStop, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_clear_flag(btnPurge, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(btnDryer, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(btnRecharge, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(btnStop, LV_OBJ_FLAG_HIDDEN);
    }
}

void uiUpdateDateTime(const char *text) {
    if (dateTimeLabel != nullptr) {
        lv_label_set_text(dateTimeLabel, text);
    }
}

void uiUpdateStatus(const char* text) {
    if (statusLabel != nullptr && text != nullptr) {
        lv_label_set_text(statusLabel, text);
        lv_obj_align(statusLabel, LV_ALIGN_TOP_MID, 0, 198);
    }
}

void uiUpdateOutputs(bool pumpOn, bool heaterOn, bool fanOn, bool valvesOpen, float chipC) {
    if (outputLabel == nullptr) return;
    if (!uiDiagnosticsVisible()) {
        lv_obj_add_flag(outputLabel, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_clear_flag(outputLabel, LV_OBJ_FLAG_HIDDEN);
    char buf[96];
    if (chipC == chipC) {
        snprintf(buf, sizeof(buf), "Pump %s   Heat %s   Fan %s   Valves %s   Chip %.0fC",
                 pumpOn ? "ON" : "off",
                 heaterOn ? "ON" : "off",
                 fanOn ? "ON" : "off",
                 valvesOpen ? "VENT" : "closed",
                 chipC);
    } else {
        snprintf(buf, sizeof(buf), "Pump %s   Heat %s   Fan %s   Valves %s",
                 pumpOn ? "ON" : "off",
                 heaterOn ? "ON" : "off",
                 fanOn ? "ON" : "off",
                 valvesOpen ? "VENT" : "closed");
    }
    lv_label_set_text(outputLabel, buf);
}

/* One line under the buttons: ambient RH and temperature when the controller reports them valid. Hidden
   otherwise (the 4.3 single board has none). Chamber and vent are Admin-only (user, 2026-12-11). */
void uiUpdateExtras(const PanelStatus& st) {
    if (extrasLabel == nullptr) return;
    char buf[96];
    size_t used = 0;
    buf[0] = '\0';
    if (st.ambientOk) {
        used += snprintf(buf + used, sizeof(buf) - used, "Ambient %.0f %%  %.0f F", st.ambientRH,
                         st.ambientC * 9.0f / 5.0f + 32.0f);
    }
    if (used == 0) {
        lv_obj_add_flag(extrasLabel, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_label_set_text(extrasLabel, buf);
    lv_obj_align(extrasLabel, LV_ALIGN_TOP_MID, 0, 438);
    lv_obj_clear_flag(extrasLabel, LV_OBJ_FLAG_HIDDEN);
}

void uiUpdateSensors(float toRH, float fromRH, bool toValid, bool fromValid) {
    char buf[40];
    if (toEngineLabel != nullptr) {
        if (toValid) snprintf(buf, sizeof(buf), "To Engine: %.0f %%", toRH);
        else snprintf(buf, sizeof(buf), "To Engine: -- %%");
        lv_label_set_text(toEngineLabel, buf);
    }
    if (fromEngineLabel != nullptr) {
        if (fromValid) snprintf(buf, sizeof(buf), "From Engine: %.0f %%", fromRH);
        else snprintf(buf, sizeof(buf), "From Engine: -- %%");
        lv_label_set_text(fromEngineLabel, buf);
    }
}

static void cbTitle(lv_event_t* e) {
    (void)e;
    static uint8_t taps = 0;
    static uint32_t lastTap = 0;
    const uint32_t now = millis();
    if (now - lastTap > 3000UL) taps = 0;
    lastTap = now;
    if (++taps >= 10) {
        taps = 0;
        uiShowAdmin();
    }
}

static void promptPurge() {
    uiShowWarning("Connect To Engine Line.\nLeave From Engine Line Disconnected.",
                  [](lv_event_t*) {
                      uiHandleStartResult(Command::START_PURGE);
                  });
}

static void promptDryer() {
    uiShowWarning("Connect both To Engine and From Engine Lines.",
                  [](lv_event_t*) { uiShowDryerSetup(); });
}

static void cbPurge(lv_event_t* e) {
    (void)e;
    promptPurge();
}

static void cbDryer(lv_event_t* e) {
    (void)e;
    if (panelStatus().purgeRecent) {
        promptDryer();
        return;
    }
    uiShowChoice("No purge cycle detected.\nRecommend Purge Cycle.",
                 [](lv_event_t*) { promptPurge(); }, "Purge",
                 [](lv_event_t*) { promptDryer(); }, "Continue to Dryer");
}

static void cbRecharge(lv_event_t* e) {
    (void)e;
    uiShowChoice(uiRechargeSafetyText(),
                 [](lv_event_t*) { uiHandleStartResult(Command::START_RECHARGE); }, "Start Recharge",
                 [](lv_event_t*) { uiShowMain(); }, "Back");
}

static void cbEngineHeat(lv_event_t* e) {
    (void)e;
    uiShowEngineHeat();
}

/* The button turns green with "ON" while Engine Heat is running (output on) and shows "waiting" when it is armed
   but the heater is off (below-temperature mode, warm enough). */
void uiUpdateEngineHeatButton(const PanelStatus& st) {
    if (btnEngineHeat == nullptr) return;
    const bool active = st.engineHeat != EngineHeatKind::OFF;
    const uint32_t color = !active ? UI_ACCENT_COLOR : (st.engineHeatOutput ? 0x44DD66 : UI_INFO_COLOR);
    lv_obj_set_style_border_color(btnEngineHeat, lv_color_hex(color), 0);
    lv_obj_set_style_text_color(btnEngineHeatLabel, lv_color_hex(color), 0);
    lv_label_set_text(btnEngineHeatLabel, !active ? "Engine\nHeat" : (st.engineHeatOutput ? "Engine Heat\nON" : "Engine Heat\narmed"));
}

static void cbStop(lv_event_t* e) {
    (void)e;
    panelStop();
    uiShowMain();
}

static void cbDateTime(lv_event_t* e) {
    (void)e;
    uiShowClock();
}

void uiUpdateMode(SystemMode mode) {
    if (modeLabel == nullptr) return;
    const char* text;
    switch (mode) {
        case SystemMode::IDLE:        text = "Mode: Idle"; break;
        case SystemMode::PURGE:       text = "Mode: Purge"; break;
        case SystemMode::DRYER_MANUAL:text = "Mode: Dryer (Manual)"; break;
        case SystemMode::DRYER_AUTO:  text = "Mode: Dryer (Auto)"; break;
        case SystemMode::RECHARGE:    text = "Mode: Recharge"; break;
        default:                      text = "Mode: ?"; break;
    }
    lv_label_set_text(modeLabel, text);
}