#ifdef AEROSENTRY_PANEL
#include "ui.h"
#include "config.h"
#include "panel_api.h"
#include "panel_network.h"

namespace {
namespace wifi = PanelNetwork;
enum Action {
    Home, Menu, Links, Wireless, Networks, Password, Cellular, Apn, Radio, Info, Storage, Display,
    ConfirmForget, Clock, ToggleWifi, Scan, Test, Forget, Remove, More, Reveal, Submit, ToggleRadio,
    Off, Primary, Backup, Economy, Save, One, Three, Ten, Never, Extra, Pick = Extra + 4
};
Action page = Menu;
lv_obj_t *screen, *statusLine, *field, *hint;
bool redraw, pending, wasScanning, fresh, hadProfile;
unsigned first;
uint32_t updated;
NetworkReport report;
NetworkSettings draft;
char ssid[33], feedback[88];
const char extra[] = "^~|\x60";

void go(Action next) {
    page = next;
    redraw = true;
    feedback[0] = 0;
}

void cbSaved(bool ok, const char* reason) {
    pending = false;
    if (!screen) return;
    if (ok) go(Links);
    strlcpy(feedback, ok ? "Saved to controller" : (reason ? reason : "Save failed"), sizeof(feedback));
    if (page != Password && page != Apn) redraw = true;
}

void cbAction(lv_event_t* event) {
    const auto action = (Action)(uintptr_t)lv_event_get_user_data(event);
    if (action == Home) { uiShowMain(); return; }
    if (pending || redraw) return;
    if (action >= Pick) {
        unsigned index = first + action - Pick;
        if (index >= wifi::count()) return;
        strlcpy(ssid, wifi::at(index).name, sizeof(ssid));
        go(Password);
    } else if (action >= Extra) {
        lv_textarea_add_char(field, extra[action-Extra]);
    } else if (action >= One && action <= Never) {
        const uint8_t minutes[] = {1,3,10,0};
        go(Display);
        if (!wifi::setIdleMinutes(minutes[action-One])) strcpy(feedback, "Could not save idle time");
    } else if (action >= Off && action <= Backup) {
        draft.cell = (CellPolicy)(action-Off);
        go(Cellular);
    } else switch (action) {
        case Clock: uiShowClock(); break;
        case ToggleWifi: wifi::enable(!wifi::enabled()); go(Wireless); break;
        case Test: wifi::reconnect(); go(Wireless); break;
        case Scan: first = 0; wifi::scan(); go(Networks); break;
        case More: first = first+4 < wifi::count() ? first+4 : 0; go(Networks); break;
        case Forget: go(ConfirmForget); break;
        case Remove: wifi::forget(); go(Wireless); break;
        case Reveal: {
            bool hidden = lv_textarea_get_password_mode(field);
            lv_textarea_set_password_mode(field, !hidden);
            lv_label_set_text(lv_obj_get_child(lv_event_get_target(event), 0), hidden ? "Hide" : "Show");
            break;
        }
        case Submit: {
            const char* text = lv_textarea_get_text(field);
            if (page == Password) {
                if (!validPersonalKey(text)) { lv_label_set_text(hint, "Use 8 to 63 printable characters"); return; }
                wifi::join(ssid, text);
                go(Wireless);
            } else {
                if (!validApn(text)) { lv_label_set_text(hint, "Enter a valid APN, e.g. simbase"); return; }
                strlcpy(draft.apn, text, sizeof(draft.apn));
                go(Cellular);
            }
            break;
        }
        case Economy: draft.economy ^= 1; go(Cellular); break;
        case ToggleRadio: draft.radio ^= 1; go(Radio); break;
        case Save:
            if (!panelNetworkReport(report)) { go(Links); return; }
            pending = true;
            lv_label_set_text(statusLine, "Saving...");
            panelNetworkSave(draft, cbSaved);
            break;
        case Radio: case Cellular:
            if (!panelNetworkReport(report)) { go(Links); break; }
            draft = report.settings;
            go(action);
            break;
        default: go(action);
    }
}

lv_obj_t* line(int y, const char* text, uint32_t color = UI_TEXT_COLOR) {
    auto obj = lv_label_create(screen);
    lv_obj_set_pos(obj, 24, y);
    lv_obj_set_width(obj, 752);
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(obj, &lv_font_montserrat_20, 0);
    lv_label_set_text(obj, text);
    return obj;
}

void button(int x, int y, int w, const char* text, Action action, bool selected = false) {
    auto obj = lv_btn_create(screen);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, 56);
    lv_obj_set_style_bg_color(obj, lv_color_hex(selected ? UI_ACCENT_COLOR : UI_PANEL_COLOR), 0);
    lv_obj_set_style_border_color(obj, lv_color_hex(selected ? UI_ACCENT_COLOR : UI_INFO_COLOR), 0);
    lv_obj_set_style_border_width(obj, 2, 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    lv_obj_add_event_cb(obj, cbAction, LV_EVENT_CLICKED, (void*)(uintptr_t)action);
    auto label = lv_label_create(obj);
    lv_obj_set_style_text_color(label, lv_color_hex(selected ? UI_BG_COLOR : UI_TEXT_COLOR), 0);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_20, 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
    lv_obj_set_width(label, w-12);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(label, text);
    lv_obj_center(label);
}

void editor() {
    const bool secret = page == Password;
    hint = line(83, secret ? ssid : "IPv4 data profile 0", UI_ACCENT_COLOR);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_DOT);
    field = lv_textarea_create(screen);
    lv_obj_set_pos(field, 24, 116);
    lv_obj_set_style_text_font(field, &lv_font_montserrat_20, 0);
    lv_textarea_set_one_line(field, true);
    lv_textarea_set_max_length(field, 63);
    lv_obj_set_size(field, 474, 56);
    lv_textarea_set_password_show_time(field, 0);
    lv_textarea_set_password_mode(field, secret);
    lv_textarea_set_text(field, secret ? "" : draft.apn);
    if (secret) button(510, 116, 106, "Show", Reveal);
    button(628, 116, 148, secret ? "Connect" : "Done", Submit, true);
    for (int i=0;i<4;i++) {
        char key[] = {extra[i],0};
        button(24+100*i, 180, 90, key, (Action)(Extra+i));
    }
    auto kb = lv_keyboard_create(screen);
    lv_obj_set_size(kb, 800, 236);
    lv_keyboard_set_textarea(kb, field);
    lv_obj_add_event_cb(kb, cbAction, LV_EVENT_READY, (void*)(uintptr_t)Submit);
    lv_obj_add_event_cb(kb, cbAction, LV_EVENT_CANCEL, (void*)(uintptr_t)(secret ? Networks : Cellular));
}

void refresh() {
    if (!statusLine || pending) return;
    char text[360] = {};
    if (feedback[0]) strlcpy(text, feedback, sizeof(text));
    else if (page == Wireless) {
        snprintf(text, sizeof(text), "%s\n%s", wifi::message(), wifi::name());
        if (wifi::connected()) snprintf(text+strlen(text), sizeof(text)-strlen(text), "   %d dBm", wifi::signal());
    } else if (page == Links) {
        snprintf(text, sizeof(text), "Wi-Fi %s   /   %s\nCloud service not configured",
                 wifi::connected() ? "connected" : wifi::enabled() ? "disconnected" : "off",
                 !fresh ? "Controller unavailable" : !report.hasModem ? "No modem support" :
                 report.dataActive ? "Cellular connected" : "Cellular inactive");
    } else if (!fresh) strcpy(text, "Waiting for compatible controller...");
    else if (page == Cellular) {
        char signal[24] = "Signal unknown";
        if (report.signalDbm) snprintf(signal, sizeof(signal), "%d dBm", report.signalDbm);
        snprintf(text, sizeof(text), "SIM %s   /   %s   /   %s\n%s",
                 report.simReady ? "ready" : "unconfirmed", report.carrier[0] ? report.carrier : "No carrier info",
                 signal, report.modem);
    } else if (page == Radio) {
        const auto m = report.bridge;
        snprintf(text, sizeof(text), "Paired Heltec    %02X:%02X:%02X:%02X:%02X:%02X\n%s",
                 m[0], m[1], m[2], m[3], m[4], m[5], report.radioRecent ? "Heard in the last 30 s" : "No recent signal");
    } else if (page == Info) {
        snprintf(text, sizeof(text), "Panel    %s\n\nController    %s\n\nRS485 connected    /    %s",
            FIRMWARE_VERSION, report.firmware, report.hasModem ? "SIM7080 firmware" : "Standard firmware");
    } else if (page == Storage) {
        snprintf(text, sizeof(text), "SD card    %s\n\nWritten since boot    %lu bytes\n\nDropped lines    %lu",
            report.sdBlocked ? "Writes blocked" : report.sdMounted ? "Mounted" : "Unavailable",
            (unsigned long)report.sdWritten, (unsigned long)report.sdDropped);
    }
    lv_label_set_text(statusLine, text);
}

void draw() {
    if (field) lv_textarea_set_text(field, "");
    lv_obj_clean(screen);
    field = statusLine = hint = nullptr;
    redraw = false;
    fresh = panelNetworkReport(report);
    wasScanning = wifi::scanning();
    hadProfile = wifi::savedNetwork();
    const char* titles[] = {"", "Settings", "Connectivity", "Wi-Fi", "Choose network", "Wi-Fi password",
        "Cellular", "Edit APN", "Heltec radio", "Device information", "SD card & storage",
        "Display settings", "Forget network?"};
    Action back = page == Menu ? Home : page == Networks || page == ConfirmForget ? Wireless :
        page == Password ? Networks : page == Apn ? Cellular :
        page == Wireless || page == Cellular || page == Radio ? Links : Menu;
    auto title = line(24, titles[page], UI_ACCENT_COLOR);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
    if (page != Menu) button(24, 12, 122, LV_SYMBOL_LEFT " Back", back);
    button(654, 12, 122, LV_SYMBOL_HOME " Home", Home);
    if (page == Password || page == Apn) { editor(); return; }
    statusLine = line(90, "", UI_ACCENT_COLOR);
    switch (page) {
        case Menu:
            button(84, 100, 632, "Connectivity", Links);
            button(84, 172, 632, "Date & time", Clock);
            button(84, 244, 632, "Display settings", Display);
            button(84, 316, 632, "SD card & storage", Storage);
            button(84, 388, 632, "Device information", Info);
            break;
        case Links:
            button(24, 182, 752, "Wi-Fi", Wireless);
            if (fresh) {
                if (report.hasModem) button(24, 268, 752, "Cellular & Wi-Fi backup policy", Cellular);
                button(24, 354, 752, "Heltec radio", Radio);
            }
            break;
        case Wireless:
            button(24, 194, 360, wifi::enabled() ? "Turn Wi-Fi off" : "Turn Wi-Fi on", ToggleWifi);
            if (wifi::enabled() && !wifi::scanning()) {
                button(406, 194, 370, "Scan networks", Scan);
                if (wifi::savedNetwork()) {
                    button(24, 274, 360, "Test by reconnecting", Test);
                    button(406, 274, 370, "Forget network", Forget);
                }
            }
            line(365, "2.4 GHz personal networks. Password saved on this panel.\nConnection test checks local network access only.");
            break;
        case ConfirmForget:
            line(154, "Remove the saved Wi-Fi name and password from this panel?");
            button(164, 264, 472, "Forget and disconnect", Remove);
            break;
        case Networks:
            if (wasScanning) { line(128, "Scanning..."); break; }
            if (!wifi::count()) line(130, "No compatible personal networks found.");
            for (unsigned i=0; i<4 && first+i<wifi::count(); ++i) {
                auto& net = wifi::at(first+i);
                char name[88];
                snprintf(name, sizeof(name), "%d dBm    " LV_SYMBOL_WIFI "    %s", net.rssi, net.name);
                button(24, 92+72*i, 752, name, (Action)(Pick+i));
            }
            button(24, 392, 360, "Scan again", Scan);
            if (wifi::count()>4) button(406, 392, 370, first+4<wifi::count() ? "Next" : "First page", More);
            break;
        case Cellular: {
            if (!fresh || !report.hasModem) break;
            button(24, 188, 144, "Data off", Off, draft.cell == CellPolicy::Off);
            button(180, 188, 200, "Cellular on", Primary, draft.cell == CellPolicy::Primary);
            button(392, 188, 384, "Prefer Wi-Fi, cellular backup", Backup, draft.cell == CellPolicy::Backup);
            char profile[76];
            snprintf(profile, sizeof(profile), "APN    %s", draft.apn);
            button(24, 258, 380, profile, Apn);
            button(418, 258, 358, draft.economy ? "Low data on" : "Low data off", Economy, draft.economy);
            line(325, draft.economy ?
                "Backup after 30 s offline. Modem checks every 3 min.\nApp usage 0 bytes. Carrier totals unavailable." :
                "Backup after 30 s offline. Modem checks every minute.\nApp usage 0 bytes. Carrier totals unavailable.");
            button(224, 402, 352, "Save cellular settings", Save);
            break;
        }
        case Radio:
            if (!fresh) break;
            button(24, 194, 752, draft.radio ? "Radio enabled" : "Radio disabled", ToggleRadio, draft.radio);
            line(278, "Disabling blocks status broadcasts and remote starts.\nSTOP and paired heater-off remain available.");
            button(224, 388, 352, "Save radio settings", Save);
            break;
        case Display:
            line(160, "Show the idle logo after");
            button(24, 218, 176, "1 minute", One, wifi::idleMinutes() == 1);
            button(216, 218, 176, "3 minutes", Three, wifi::idleMinutes() == 3);
            button(408, 218, 176, "10 minutes", Ten, wifi::idleMinutes() == 10);
            button(600, 218, 176, "Never", Never, !wifi::idleMinutes());
            break;
        default: break;
    }
    refresh();
}
}

uint32_t uiIdleLogoMs() { return PanelNetwork::idleMinutes() * 60000UL; }

void uiShowSettings() {
    if (screen || uiWarningActive() || panelStatus().running) return;
    screen = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(screen, lv_color_hex(UI_BG_COLOR), 0);
    lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    go(Menu);
    draw();
    lv_scr_load(screen);
}

void uiSettingsTick() {
    if (!screen) return;
    if (lv_scr_act() == screen && panelStatus().running && !uiWarningActive()) uiShowMain();
    if (lv_scr_act() != screen) {
        if (field) lv_textarea_set_text(field, "");
        lv_obj_del(screen);
        screen = field = statusLine = hint = nullptr;
        return;
    }
    if (redraw || (page == Networks && wasScanning != wifi::scanning()) ||
        (page == Wireless && (wasScanning != wifi::scanning() || hadProfile != wifi::savedNetwork()))) draw();
    if (millis() - updated >= NETWORK_REPORT_MS) {
        updated = millis();
        bool available = panelNetworkReport(report);
        if (fresh != available && (page == Links || page == Radio || page == Cellular)) draw();
        else { fresh = available; refresh(); }
    }
}
#endif
