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
static lv_obj_t* extrasLabel = nullptr;  // ambient, chamber, vent (8DI-8RO, link version 2)
static lv_obj_t* btnPurge = nullptr;
static lv_obj_t* btnDryer = nullptr;
static lv_obj_t* btnRecharge = nullptr;
static lv_obj_t* btnEngineHeat = nullptr;
static lv_obj_t* btnEngineHeatLabel = nullptr;
static lv_obj_t* btnStop = nullptr;
#ifdef AEROSENTRY_PANEL
static lv_obj_t* btnSettings = nullptr;
static void cbSettings(lv_event_t*) {
    if (!panelStatus().running) uiShowSettings();
}
#endif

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

#ifdef AEROSENTRY_PANEL
        btnSettings = makeButton(mainScreen, 20, 86, 66, 58, UI_ACCENT_COLOR, LV_SYMBOL_SETTINGS, cbSettings);
#endif
        modeLabel = lv_label_create(mainScreen);
        lv_label_set_text(modeLabel, "Mode: Idle");
        lv_obj_align(modeLabel, LV_ALIGN_TOP_MID, 0, 155);
        lv_obj_set_style_text_color(modeLabel, lv_color_hex(UI_ACCENT_COLOR), 0);
        lv_obj_set_style_text_font(modeLabel, &lv_font_montserrat_28, 0);

        statusLabel = lv_label_create(mainScreen);
        lv_label_set_text(statusLabel, "Sensors offline");
        lv_obj_align(statusLabel, LV_ALIGN_TOP_MID, 0, 190);
        lv_obj_set_style_text_color(statusLabel, lv_color_hex(UI_TEXT_COLOR), 0);
        lv_obj_set_style_text_font(statusLabel, &lv_font_montserrat_20, 0);

        // From-Engine top left, To-Engine top right (user, 2026-12-16): the centre is for the buttons.
        fromEngineLabel = lv_label_create(mainScreen);
        lv_label_set_text(fromEngineLabel, "From Engine\n-- %");
        lv_obj_align(fromEngineLabel, LV_ALIGN_TOP_LEFT, 20, 12);
        lv_obj_set_style_text_color(fromEngineLabel, lv_color_hex(UI_TEXT_COLOR), 0);
        lv_obj_set_style_text_font(fromEngineLabel, &lv_font_montserrat_28, 0);
        lv_obj_set_style_text_align(fromEngineLabel, LV_TEXT_ALIGN_CENTER, 0);

        toEngineLabel = lv_label_create(mainScreen);
        lv_label_set_text(toEngineLabel, "To Engine\n-- %");
        lv_obj_align(toEngineLabel, LV_ALIGN_TOP_RIGHT, -20, 12);
        lv_obj_set_style_text_color(toEngineLabel, lv_color_hex(UI_TEXT_COLOR), 0);
        lv_obj_set_style_text_font(toEngineLabel, &lv_font_montserrat_28, 0);
        lv_obj_set_style_text_align(toEngineLabel, LV_TEXT_ALIGN_CENTER, 0);

        extrasLabel = lv_label_create(mainScreen);
        lv_label_set_text(extrasLabel, "");
        lv_obj_align(extrasLabel, LV_ALIGN_TOP_MID, 0, 438);
        lv_obj_set_style_text_color(extrasLabel, lv_color_hex(UI_TEXT_COLOR), 0);
        lv_obj_set_style_text_font(extrasLabel, &lv_font_montserrat_20, 0);
        lv_obj_add_flag(extrasLabel, LV_OBJ_FLAG_HIDDEN);

        // 2x2 grid (user, 2026-12-16): Purge, Dryer / Recharge, Engine Heat. Engine Heat stays on screen while a cycle
        // runs; the Stop button then takes the whole left column.
        const int16_t btnW = 300, btnH = 95, gap = 20, rowGap = 13;
        const int16_t x0 = (DISPLAY_WIDTH - (btnW * 2 + gap)) / 2;
        const int16_t y0 = 222, y1 = y0 + btnH + rowGap;

        btnPurge = makeButton(mainScreen, x0, y0, btnW, btnH, UI_ACCENT_COLOR, "Purge", cbPurge);
        btnDryer = makeButton(mainScreen, x0 + btnW + gap, y0, btnW, btnH, UI_ACCENT_COLOR, "Dryer", cbDryer);
        btnRecharge = makeButton(mainScreen, x0, y1, btnW, btnH, UI_ACCENT_COLOR, "Recharge", cbRecharge);
        btnEngineHeat = makeButton(mainScreen, x0 + btnW + gap, y1, btnW, btnH, UI_ACCENT_COLOR, "Engine Heat", cbEngineHeat);
        btnEngineHeatLabel = lv_obj_get_child(btnEngineHeat, 0);
        lv_obj_set_style_text_align(btnEngineHeatLabel, LV_TEXT_ALIGN_CENTER, 0);

        btnStop = makeButton(mainScreen, x0, y0, btnW, btnH * 2 + rowGap, UI_WARN_COLOR, "STOP CYCLE", cbStop);
        lv_obj_add_flag(btnStop, LV_OBJ_FLAG_HIDDEN);
    }

    lv_scr_load(mainScreen);
    lv_obj_clear_flag(mainScreen, LV_OBJ_FLAG_HIDDEN);
    uiSetRunning(panelStatus().running);
}

void uiSetRunning(bool running) {
    if (btnPurge == nullptr) return;
#ifdef AEROSENTRY_PANEL
    if (running) lv_obj_add_flag(btnSettings, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(btnSettings, LV_OBJ_FLAG_HIDDEN);
#endif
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

/* The status line is for the user only while it matters (2026-12-16): the progress of a running cycle, a link problem
   and "Recharge needed". The idle sensor status (ready, offline...) lives on the Admin screen. */
void uiUpdateStatus(const char* text) {
    if (statusLabel == nullptr || text == nullptr) return;
    const PanelStatus& st = panelStatus();
    const bool linkProblem = strncmp(text, "No link", 7) == 0 || strncmp(text, "Controller firmware", 19) == 0;
    const char* shown = text;
    if (!st.running && !linkProblem) shown = st.beadsWet ? "Recharge needed" : "";
    lv_label_set_text(statusLabel, shown);
    lv_obj_align(statusLabel, LV_ALIGN_TOP_MID, 0, 190);
}

/* The Pump/Heat/Fan/Valves line was a hold-over from before the Admin screen (user, 2026-12-16): gone from the user screen. */
void uiUpdateOutputs(bool pumpOn, bool heaterOn, bool fanOn, bool valvesOpen, float chipC) {
    (void)pumpOn; (void)heaterOn; (void)fanOn; (void)valvesOpen; (void)chipC;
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

void uiUpdateSensors(float toRH, float fromRH, bool toValid, bool fromValid, bool rhAtAmbient) {
    auto show = [rhAtAmbient](lv_obj_t* label, const char* name, float rh, bool valid) {
        if (!label) return;
        char value[12] = "--";
        if (valid) snprintf(value, sizeof(value), "%.0f", rh);
        char buf[48];
        snprintf(buf, sizeof(buf), "%s\n%s%% %s", name, valid && rh > 100 ? ">100" : value, rhAtAmbient ? "@ Amb" : "raw");
        lv_label_set_text(label, buf);
    };
    show(toEngineLabel, "To Engine", toRH, toValid);
    show(fromEngineLabel, "From Engine", fromRH, fromValid);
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