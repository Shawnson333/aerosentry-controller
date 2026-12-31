/* Admin diagnostics. Opened by tapping the AeroSentry title ten times. */

#include "ui.h"
#include "panel_api.h"

static lv_obj_t* adminScreen = nullptr;
static lv_obj_t* adminBody = nullptr;
static bool adminVisible = false;

static void cbAdminBack(lv_event_t* e) {
    (void)e;
    adminVisible = false;
    uiShowMain();
}

#ifdef AEROSENTRY_PANEL
static uint8_t benchHours = 1;
static lv_obj_t* benchLabel = nullptr;

static void refreshBenchHours() {
    lv_label_set_text_fmt(benchLabel, "Purge %uh", (unsigned)benchHours);
}

static void cbBenchLess(lv_event_t*) {
    if (benchHours > 1) --benchHours;
    refreshBenchHours();
}

static void cbBenchMore(lv_event_t*) {
    if (benchHours < BENCH_PURGE_MAX_HOURS) ++benchHours;
    refreshBenchHours();
}

static void cbBenchCancel(lv_event_t*) { uiShowAdmin(); }

static void cbBenchStart(lv_event_t*) {
    uiShowMain();
    panelBenchPurge(benchHours, [](bool ok, const char* reason) {
        if (!ok && !uiWarningActive())
            uiShowWarning(reason ? reason : "Check Purge status.", cbAdminBack, "OK");
    });
}

static void cbBenchConfirm(lv_event_t*) {
    if (panelStatus().running) return;
    char msg[180];
    snprintf(msg, sizeof(msg), "Bench Purge for %u h?\nContinuous pump, no Auto Recharge.\nDisconnect the engine first.\nSupervise the test.", (unsigned)benchHours);
    adminVisible = false;
    uiShowChoice(msg, cbBenchCancel, "Cancel", cbBenchStart, "Start Purge");
}
#endif

static void cbRelayTest(lv_event_t* e) {
    (void)e;
    adminVisible = false;
    uiShowRelayTest();
}

static void cbDryTo(lv_event_t* e) {
    (void)e;
    panelDryProbe(PanelProbe::TO_ENGINE);
}

static void cbDryFrom(lv_event_t* e) {
    (void)e;
    panelDryProbe(PanelProbe::FROM_ENGINE);
}

/* Bench tests only: S22, no cool down (panel_direct.cpp). */
static void cbEndCycle(lv_event_t* e) {
    (void)e;
    panelEndCycle();
}

/* A running Recharge goes to cool down, line purge and the safety samples now (panel_direct.cpp). */
static void cbForceCooldown(lv_event_t* e) {
    (void)e;
    panelForceCooldown();
}

/* Bench tests only: clears the desiccant lock, idle only (panel_direct.cpp). */
static void cbClearLock(lv_event_t* e) {
    (void)e;
    if (panelClearLock()) uiUpdateAdmin();
}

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

        lv_obj_t* forceCool = lv_btn_create(adminScreen);
        lv_obj_set_size(forceCool, 190, 50);
        lv_obj_align(forceCool, LV_ALIGN_TOP_LEFT, 10, 8);
        lv_obj_set_style_bg_color(forceCool, lv_color_hex(UI_PANEL_COLOR), 0);
        lv_obj_add_event_cb(forceCool, cbForceCooldown, LV_EVENT_CLICKED, nullptr);
        lv_obj_t* forceLabel = lv_label_create(forceCool);
        lv_label_set_text(forceLabel, "Force cool down");
        lv_obj_center(forceLabel);
        lv_obj_set_style_text_font(forceLabel, &lv_font_montserrat_20, 0);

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
#ifdef AEROSENTRY_PANEL
        makeButton("-", 10, 50, cbBenchLess, nullptr);
        makeButton("Purge", 66, 128, cbBenchConfirm, &benchLabel);
        makeButton("+", 200, 50, cbBenchMore, nullptr);
#endif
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

    // Load first: uiAdminVisible() clears adminVisible while another screen is active, which
    // left the body at the label's default "Text" for good (found on the 8DI-8RO panel, 2026-12-11).
#ifdef AEROSENTRY_PANEL
    benchHours = 1;
    refreshBenchHours();
#endif
    adminVisible = true;
    lv_scr_load(adminScreen);
    uiUpdateAdmin();
}

void uiUpdateAdmin() {
    if (!uiAdminVisible() || adminBody == nullptr) return;

    static PanelDiag d;  // about 900 bytes: kept off the loop task's stack
    panelDiag(d);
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
             d.toProbe, d.fromProbe, d.chamber, d.chip, d.relays, d.pressure, d.pressureRef,
             d.goodPulses, d.badPulses, d.purge, d.stops,
             d.beadsWet ? "LOCKED: needs a full Recharge" : "ok",
             d.firmware, (unsigned long)d.loopMaxMs);
    lv_label_set_text(adminBody, body);
}
