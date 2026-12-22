/* ========================================================================
   UI — Engine Heat page (user, 2026-12-16)
   Two modes: "On and hold" (1-24 h or until stopped) and "Below temperature" (on below 32-55 F,
   for 1-10 days or until stopped). Start sends the settings to the controller,
   which saves the selection. Unlimited hold starts locally. While it runs the page shows its
   state and a Stop button. Stopping a cycle never touches it.
   ======================================================================== */

#include "ui.h"
#include "panel_api.h"

static lv_obj_t* ehScreen = nullptr;
static lv_obj_t* stateLabel = nullptr;
static lv_obj_t* btnHold = nullptr;
static lv_obj_t* btnBelow = nullptr;
static lv_obj_t* holdGroup = nullptr;
static lv_obj_t* belowGroup = nullptr;
static lv_obj_t* hoursLabel = nullptr;
static lv_obj_t* holdNotice = nullptr;
static lv_obj_t* belowLabel = nullptr;
static lv_obj_t* daysLabel = nullptr;
static lv_obj_t* indefCheck = nullptr;
static lv_obj_t* btnStart = nullptr;
static lv_obj_t* btnStartLabel = nullptr;

static EngineHeatSettings edit = {1, 4, 1, 0, 40};  // what the page shows; sent with Start

static void refresh() {
    if (ehScreen == nullptr) return;
    const PanelStatus& st = panelStatus();
    const bool running = st.engineHeat != EngineHeatKind::OFF;
    const bool hold = edit.kind == (uint8_t)EngineHeatKind::HOLD;
    lv_label_set_text(stateLabel, st.engineHeatText);
    lv_obj_set_style_bg_color(btnHold, lv_color_hex(hold ? UI_ACCENT_COLOR : UI_PANEL_COLOR), 0);
    lv_obj_set_style_bg_color(btnBelow, lv_color_hex(hold ? UI_PANEL_COLOR : UI_ACCENT_COLOR), 0);
    lv_obj_set_style_text_color(lv_obj_get_child(btnHold, 0), hold ? lv_color_black() : lv_color_hex(UI_TEXT_COLOR), 0);
    lv_obj_set_style_text_color(lv_obj_get_child(btnBelow, 0), hold ? lv_color_hex(UI_TEXT_COLOR) : lv_color_black(), 0);
    if (hold) {
        if (edit.indefinite) lv_obj_add_flag(holdGroup, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_clear_flag(holdGroup, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(belowGroup, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(holdGroup, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(belowGroup, LV_OBJ_FLAG_HIDDEN);
    }
    if (hold && edit.indefinite) lv_obj_clear_flag(holdNotice, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(holdNotice, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_pos(indefCheck, 50, hold ? 282 : 322);
    char buf[24];
    snprintf(buf, sizeof(buf), "%d hr", (int)edit.holdHours);
    lv_label_set_text(hoursLabel, buf);
    snprintf(buf, sizeof(buf), "%d F", (int)edit.belowF);
    lv_label_set_text(belowLabel, buf);
    if (edit.indefinite) snprintf(buf, sizeof(buf), "until stopped");
    else snprintf(buf, sizeof(buf), "%d day%s", (int)edit.days, edit.days == 1 ? "" : "s");
    lv_label_set_text(daysLabel, buf);
    if (edit.indefinite) lv_obj_add_state(indefCheck, LV_STATE_CHECKED);
    else lv_obj_clear_state(indefCheck, LV_STATE_CHECKED);
    lv_label_set_text(btnStartLabel, running ? "Stop Heat" : "Start");
    lv_obj_set_style_bg_color(btnStart, lv_color_hex(running ? UI_WARN_COLOR : UI_ACCENT_COLOR), 0);
}

static void selectMode(EngineHeatKind kind) {
    if (edit.kind != (uint8_t)kind) edit.indefinite = 0;
    edit.kind = (uint8_t)kind;
    refresh();
}

static void cbHold(lv_event_t*) { selectMode(EngineHeatKind::HOLD); }
static void cbBelow(lv_event_t*) { selectMode(EngineHeatKind::BELOW_TEMP); }
static void cbHoursUp(lv_event_t*) { if (edit.holdHours < ENGINE_HEAT_HOLD_HOURS_MAX) edit.holdHours++; refresh(); }
static void cbHoursDown(lv_event_t*) { if (edit.holdHours > ENGINE_HEAT_HOLD_HOURS_MIN) edit.holdHours--; refresh(); }
static void cbBelowUp(lv_event_t*) { if (edit.belowF < ENGINE_HEAT_BELOW_F_MAX) edit.belowF++; refresh(); }
static void cbBelowDown(lv_event_t*) { if (edit.belowF > ENGINE_HEAT_BELOW_F_MIN) edit.belowF--; refresh(); }
static void cbDaysUp(lv_event_t*) { if (edit.days < ENGINE_HEAT_DAYS_MAX) edit.days++; refresh(); }
static void cbDaysDown(lv_event_t*) { if (edit.days > ENGINE_HEAT_DAYS_MIN) edit.days--; refresh(); }
static void cbIndef(lv_event_t*) {
    const uint8_t choice = engineHeatUntilChoice(edit.kind);
    edit.indefinite = (lv_obj_get_state(indefCheck) & LV_STATE_CHECKED) ? choice : 0;
    refresh();
}
static void cbBack(lv_event_t*) { uiShowMain(); }

static void cbStart(lv_event_t*) {
    if (panelStatus().engineHeat != EngineHeatKind::OFF) {
        panelEngineHeatStop();
        uiShowMain();
        return;
    }
    panelEngineHeatStart(edit, [](bool accepted, const char* reason) {
        if (accepted) {
            uiShowMain();
            return;
        }
        uiShowWarning(reason, [](lv_event_t*) { uiShowEngineHeat(); }, "OK");
    });
}

static void styleLabel(lv_obj_t* label, const lv_font_t* font) {
    lv_obj_set_style_text_color(label, lv_color_hex(UI_TEXT_COLOR), 0);
    lv_obj_set_style_text_font(label, font, 0);
}

static lv_obj_t* makeBtn(lv_obj_t* parent, int16_t x, int16_t y, uint16_t w, uint16_t h, uint32_t color,
                         const char* text, lv_event_cb_t cb, lv_obj_t** labelOut = nullptr) {
    lv_obj_t* btn = lv_btn_create(parent);
    lv_obj_set_size(btn, w, h);
    lv_obj_set_pos(btn, x, y);
    lv_obj_set_style_bg_color(btn, lv_color_hex(color), 0);
    lv_obj_set_style_radius(btn, 8, 0);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, nullptr);
    lv_obj_t* label = lv_label_create(btn);
    lv_label_set_text(label, text);
    lv_obj_center(label);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_28, 0);
    if (labelOut != nullptr) *labelOut = label;
    return btn;
}

/* One row: a title on the left, - value + on the right. y is relative to the group. */
static lv_obj_t* makeRow(lv_obj_t* group, int16_t y, const char* title, lv_event_cb_t down, lv_event_cb_t up) {
    lv_obj_t* t = lv_label_create(group);
    lv_label_set_text(t, title);
    lv_obj_set_pos(t, 50, y + 12);
    styleLabel(t, &lv_font_montserrat_28);
    makeBtn(group, 430, y, 70, 56, UI_PANEL_COLOR, "-", down);
    lv_obj_t* value = lv_label_create(group);
    lv_label_set_text(value, "");
    lv_obj_set_pos(value, 520, y + 12);
    lv_obj_set_width(value, 190);
    styleLabel(value, &lv_font_montserrat_28);
    makeBtn(group, 720, y, 70, 56, UI_PANEL_COLOR, "+", up);
    return value;
}

static lv_obj_t* makeGroup(lv_obj_t* parent) {
    lv_obj_t* g = lv_obj_create(parent);
    lv_obj_set_size(g, DISPLAY_WIDTH, 170);
    lv_obj_set_pos(g, 0, 190);
    lv_obj_set_style_bg_opa(g, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g, 0, 0);
    lv_obj_set_style_pad_all(g, 0, 0);
    lv_obj_clear_flag(g, LV_OBJ_FLAG_SCROLLABLE);
    return g;
}

void uiShowEngineHeat() {
    if (ehScreen == nullptr) {
        ehScreen = lv_obj_create(nullptr);
        lv_obj_set_style_bg_color(ehScreen, lv_color_hex(UI_BG_COLOR), 0);

        lv_obj_t* title = lv_label_create(ehScreen);
        lv_label_set_text(title, "Engine Heat");
        lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 15);
        styleLabel(title, &lv_font_montserrat_36);

        stateLabel = lv_label_create(ehScreen);
        lv_label_set_text(stateLabel, "");
        lv_obj_align(stateLabel, LV_ALIGN_TOP_MID, 0, 66);
        styleLabel(stateLabel, &lv_font_montserrat_20);

        lv_obj_t* hint = lv_label_create(ehScreen);
        lv_label_set_text(hint, "Switches the engine heater plugged into RO7");
        lv_obj_align(hint, LV_ALIGN_TOP_MID, 0, 96);
        styleLabel(hint, &lv_font_montserrat_20);

        btnHold = makeBtn(ehScreen, 60, 130, 330, 56, UI_PANEL_COLOR, "On and hold", cbHold);
        btnBelow = makeBtn(ehScreen, 410, 130, 330, 56, UI_PANEL_COLOR, "Below temperature", cbBelow);

        holdGroup = makeGroup(ehScreen);
        hoursLabel = makeRow(holdGroup, 20, "Run time:", cbHoursDown, cbHoursUp);

        belowGroup = makeGroup(ehScreen);
        belowLabel = makeRow(belowGroup, 0, "On below:", cbBelowDown, cbBelowUp);
        daysLabel = makeRow(belowGroup, 65, "Run for:", cbDaysDown, cbDaysUp);
        holdNotice = lv_label_create(ehScreen);
        lv_label_set_text(holdNotice, "No timer. Ends on Stop Heat or restart.");
        lv_obj_set_pos(holdNotice, 50, 222);
        styleLabel(holdNotice, &lv_font_montserrat_28);
        indefCheck = lv_checkbox_create(ehScreen);
        lv_checkbox_set_text(indefCheck, "Run until stopped");
        lv_obj_set_ext_click_area(indefCheck, 8);
        styleLabel(indefCheck, &lv_font_montserrat_20);
        lv_obj_add_event_cb(indefCheck, cbIndef, LV_EVENT_VALUE_CHANGED, nullptr);

        makeBtn(ehScreen, 120, 400, 240, 60, UI_PANEL_COLOR, "Back", cbBack);
        btnStart = makeBtn(ehScreen, 440, 400, 240, 60, UI_ACCENT_COLOR, "Start", cbStart, &btnStartLabel);
    }
    // The controller keeps the last settings (a remote start uses them): show those, not stale edits.
    edit = panelStatus().engineHeatSettings;
    if (edit.kind != (uint8_t)EngineHeatKind::BELOW_TEMP) edit.kind = (uint8_t)EngineHeatKind::HOLD;
    const uint8_t choice = engineHeatUntilChoice(edit.kind);
    if (edit.indefinite != choice) edit.indefinite = 0;
    if (edit.holdHours < ENGINE_HEAT_HOLD_HOURS_MIN || edit.holdHours > ENGINE_HEAT_HOLD_HOURS_MAX) edit.holdHours = 4;
    if (edit.days < ENGINE_HEAT_DAYS_MIN || edit.days > ENGINE_HEAT_DAYS_MAX) edit.days = 1;
    if (edit.belowF < ENGINE_HEAT_BELOW_F_MIN || edit.belowF > ENGINE_HEAT_BELOW_F_MAX) edit.belowF = 40;
    refresh();
    lv_scr_load(ehScreen);
    lv_obj_clear_flag(ehScreen, LV_OBJ_FLAG_HIDDEN);
}

/* Called once a second while the page is shown: the running text and the Start/Stop button. */
void uiUpdateEngineHeatPage() {
    if (ehScreen != nullptr && lv_scr_act() == ehScreen) refresh();
}
