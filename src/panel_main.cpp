/* ========================================================================
   AeroSentry PANEL firmware (4.3 Type B as the RS485 panel of the 8DI-8RO).
   Build env: panel-43. docs/RS485_PANEL_LINK.md.

   No state machine, no relays, no sensors, no ESP-NOW: the screens run as
   before and every read or request goes over the link (src/panel_client.cpp).
   The 8DI-8RO decides everything; this board only shows what it reports.
   ======================================================================== */

#include <Arduino.h>
#include <Wire.h>
#include <esp_random.h>
#include "config.h"
#include "ui.h"
#include "lvgl_v8_port.h"
#include "panel_api.h"
#include "panel_client.h"

static PanelClient client;
static bool lvglReady = false;

static void rs485Write(const uint8_t* data, size_t length) { Serial1.write(data, length); }

/* ---------- include/panel_api.h, answered over the link ---------- */

void panelUpdate() {
    uint8_t buf[256];
    int n;
    while ((n = Serial1.available()) > 0) {
        const size_t take = n > (int)sizeof(buf) ? sizeof(buf) : (size_t)n;
        const size_t got = Serial1.readBytes(buf, take);
        if (got == 0) break;
        client.feed(buf, got);
    }
    client.wifiConnected(PanelNetwork::connected());
    client.update();
}
bool panelNetworkReport(NetworkReport& out) { return client.networkReport(out); }
void panelNetworkSave(const NetworkSettings& settings, PanelResultFn result) {
    client.saveNetwork(settings, result);
}
const PanelStatus& panelStatus() { return client.status(); }
void panelDiag(PanelDiag& out) { client.diag(out); }
const char* panelTakeStopMessage() { return client.takeStopMessage(); }
void panelBenchPurge(uint8_t hours, PanelResultFn result) { client.benchPurge(hours, result); }
void panelStart(Command cmd, PanelResultFn onResult) { client.start(cmd, onResult); }
void panelStop() { client.stop(); }
void panelEngineHeatStart(const EngineHeatSettings& settings, PanelResultFn onResult) { client.engineHeatStart(settings, onResult); }
void panelEngineHeatStop() { client.engineHeatStop(); }
void panelSetConfig(const ModeConfig& config) { client.setConfig(config); }
void panelEndCycle() { client.endCycle(); }
void panelForceCooldown() { client.forceCooldown(); }
bool panelClearLock() { return client.clearLock(); }
void panelDryProbe(PanelProbe probe) { client.dryProbe(probe); }
int panelClockGet(ClockField field) { return client.clockGet(field); }
void panelClockAdjust(ClockField field, int delta) { client.clockAdjust(field, delta); }
void panelClockCommit() { client.clockCommit(); }

void setup() {
    Serial.begin(115200);
    Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN);  // CH422G (LCD and touch resets) and the touch controller
    delay(1000);
    Serial.println(F("\n=== AeroSentry Panel Starting ==="));
    Serial.printf("Firmware %s (panel), built %s %s, link version %d\n", FIRMWARE_VERSION, __DATE__, __TIME__,
                  PANEL_LINK_VERSION);

    // A controller reply can be over 1 kB; the default 256-byte buffer would overflow during a slow LVGL pass.
    Serial1.setRxBufferSize(4096);
    Serial1.begin(PANEL_RS485_BAUD, SERIAL_8N1, PANEL_RS485_RX_PIN, PANEL_RS485_TX_PIN);
    PanelNetwork::begin();
    client.begin(rs485Write, (uint16_t)(esp_random() | 1));  // random first id: see PanelClient::begin
    Serial.printf("RS485 on RX %d TX %d, %lu baud\n", PANEL_RS485_RX_PIN, PANEL_RS485_TX_PIN,
                  (unsigned long)PANEL_RS485_BAUD);

    lvglReady = lvgl_port_init();
    if (lvglReady) {
        panelUpdate();
        uiBegin();
        Serial.println(F("UI started"));
    } else {
        Serial.println(F("ERROR: Display/LVGL initialization failed"));
    }

#if LOOP_WATCHDOG_ENABLED
    enableLoopWDT();
    Serial.println(F("Loop watchdog on (5 s)"));
#endif
}

void loop() {
    panelUpdate();
    PanelNetwork::update();
    if (lvglReady) {
        uiService();
        uiLoop();
    }

    static bool wasUp = false;
    static uint32_t lastReport = 0;
    const bool up = client.linkUp();
    if (up != wasUp || millis() - lastReport >= 10000UL) {
        Serial.printf("Panel link %s | frames good %lu bad %lu | %s\n", up ? "UP" : "DOWN",
                      (unsigned long)client.goodFrames(), (unsigned long)client.badFrames(),
                      client.status().statusText);
        wasUp = up;
        lastReport = millis();
    }
    delay(5);
}
