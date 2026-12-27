#ifdef AEROSENTRY_PANEL
#include "panel_network.h"
#include "config.h"
#include <WiFi.h>
#include <Preferences.h>

namespace PanelNetwork {
namespace {
struct Profile { char ssid[33], key[64]; };
Profile saved{}, candidate{};
Preferences prefs;
NearbyNetwork nearby[16];
unsigned found;
bool on, searching, joining, replaceSaved, online, storage;
uint32_t started, retryAt;
uint8_t idle = 3;
char note[96] = "Off";

void clearAttempt() {
    memset(&candidate, 0, sizeof(candidate));
    joining = replaceSaved = online = false;
}

void connectTo(const Profile& p, bool remember) {
    if (!on || searching || !p.ssid[0]) return;
    WiFi.disconnect();
    candidate = p;
    joining = true;
    online = false;
    replaceSaved = remember;
    started = millis();
    strcpy(note, "Connecting...");
    WiFi.begin((const char*)candidate.ssid, candidate.key);
}

void collect(int n) {
    searching = false;
    for (int i = 0; i < n && found < 16; ++i) {
        auto auth = WiFi.encryptionType(i);
        if (auth != WIFI_AUTH_WPA2_PSK && auth != WIFI_AUTH_WPA_WPA2_PSK &&
            auth != WIFI_AUTH_WPA3_PSK && auth != WIFI_AUTH_WPA2_WPA3_PSK) continue;
        String ssid = WiFi.SSID(i);
        if (!ssid.length() || ssid.length() > 32) continue;
        bool skip = false;
        for (unsigned j = 0; j < ssid.length(); ++j)
            if ((unsigned char)ssid[j] < 32) skip = true;
        for (unsigned j = 0; j < found; ++j)
            if (ssid == nearby[j].name) skip = true;
        if (skip) continue;
        NearbyNetwork& net = nearby[found++];
        strlcpy(net.name, ssid.c_str(), sizeof(net.name));
        net.rssi = WiFi.RSSI(i);
    }
    WiFi.scanDelete();
}
}

void begin() {
    WiFi.persistent(false);
    WiFi.setAutoReconnect(false);
    WiFi.setMinSecurity(WIFI_AUTH_WPA2_PSK);
    storage = prefs.begin("panel-links", false);
    if (!storage) { strcpy(note, "Panel storage unavailable"); return; }
    idle = prefs.getUChar("idle", 3);
    if (prefs.isKey("wifi")) prefs.getBytes("wifi", &saved, sizeof(saved));
    saved.ssid[32] = saved.key[63] = 0;
    if (!validPersonalKey(saved.key)) saved = {};
    if (prefs.getBool("enabled", false)) enable(true);
}

void enable(bool value) {
    if (value == on) return;
    if (value && !WiFi.mode(WIFI_STA)) { strcpy(note, "Wi-Fi unavailable"); return; }
    if (!value) {
        WiFi.disconnect(true, true);
        WiFi.scanDelete();
        searching = false;
        clearAttempt();
    }
    on = value;
    strcpy(note, on ? "Choose a network" : "Off");
    if (!storage || (prefs.getBool("enabled", false) != on && !prefs.putBool("enabled", on)))
        strcpy(note, "Could not save Wi-Fi preference");
    if (on) reconnect();
}

void update() {
    if (!on) return;
    if (searching) {
        int n = WiFi.scanComplete();
        if (n != WIFI_SCAN_RUNNING) collect(n);
        return;
    }
    if (joining) {
        if (WiFi.isConnected() && WiFi.SSID() == candidate.ssid && WiFi.localIP()[0]) {
            bool ok = true;
            if (replaceSaved && memcmp(&saved, &candidate, sizeof(saved))) {
                ok = storage && prefs.putBytes("wifi", &candidate, sizeof(candidate)) == sizeof(candidate);
                if (ok) saved = candidate;
            }
            if (!ok) {
                WiFi.disconnect();
                strcpy(note, "Could not save network");
            } else {
                snprintf(note, sizeof(note), "Connected   %s", WiFi.localIP().toString().c_str());
            }
            clearAttempt();
            online = ok;
            retryAt = millis();
        } else if (millis() - started >= NETWORK_JOIN_MS) {
            WiFi.disconnect();
            clearAttempt();
            strcpy(note, "Join failed. Check signal and password.");
            retryAt = millis();
        }
    } else if (online && !WiFi.isConnected()) {
        online = false;
        strcpy(note, "Disconnected. Retrying shortly.");
        retryAt = millis();
    } else if (!online && saved.ssid[0] && millis() - retryAt >= NETWORK_RETRY_MS) reconnect();
}

void scan() {
    if (!on || searching) return;
    if (joining) { WiFi.disconnect(); clearAttempt(); }
    found = 0;
    retryAt = millis();
    if (!online) strcpy(note, "Choose a network");
    int n = WiFi.scanNetworks(true);
    searching = n == WIFI_SCAN_RUNNING;
    if (!searching) collect(n);
}
void join(const char* ssid, const char* password) {
    if (!ssid[0] || strlen(ssid) > 32 || !validPersonalKey(password)) return;
    Profile p{};
    strcpy(p.ssid, ssid);
    strcpy(p.key, password);
    connectTo(p, true);
    memset(&p, 0, sizeof(p));
}
void forget() {
    if (storage && prefs.isKey("wifi") && !prefs.remove("wifi")) {
        strcpy(note, "Could not forget network");
        return;
    }
    saved = {};
    clearAttempt();
    if (on) WiFi.disconnect(false, true);
    strcpy(note, "Saved network removed");
}
void reconnect() { connectTo(saved, false); }
bool scanning() { return searching; }
unsigned count() { return found; }
const NearbyNetwork& at(unsigned index) { return nearby[index]; }
bool enabled() { return on; }
bool savedNetwork() { return saved.ssid[0] != 0; }
bool connected() { return online && WiFi.isConnected(); }
const char* name() { return joining ? candidate.ssid : saved.ssid; }
const char* message() { return note; }
int signal() { return WiFi.RSSI(); }
uint8_t idleMinutes() { return idle; }
bool setIdleMinutes(uint8_t value) {
    if (idle == value) return true;
    if (!storage || !prefs.putUChar("idle", value)) return false;
    idle = value;
    return true;
}
}
#endif
