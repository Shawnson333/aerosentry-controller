/* ========================================================================
   AEROSENTRY CONTROLLER — 8DI-8RO entry point (env controller-8di8ro, 2026-12-10)
   Waveshare ESP32-S3-ETH-8DI-8RO: state machine, I2C sensors (src/sensors_i2c.cpp),
   TCA9554 relays (src/relay_tca9554.cpp), PCF85063 RTC (src/rtc_pcf85063.cpp),
   ESP-NOW bridge link, and the RS485 panel server on Serial1. No display: the
   Waveshare 4.3 is the screen (env panel-43, docs/RS485_PANEL_LINK.md).
   ======================================================================== */

#include <Arduino.h>
#include <Wire.h>

#include "config.h"
#include "relay.h"
#include "sensors.h"
#include "statemachine.h"
#include "logging.h"
#include "system_clock.h"
#include "radio_link.h"
#include "run_state.h"
#include "probe_care.h"
#include "engine_heat.h"
#include "sd_log.h"
#include "serial_tee.h"
#include "panel_server.h"
#include "panel_power.h"
#ifdef AEROSENTRY_SIM7080
#include "sim7080.h"
#include "panel_network.h"
static Sim7080 modem;

static void updateModem() {
    const uint32_t now = millis();
    NetworkReport& net = controllerNetwork();
    static NetworkSettings previous = net.settings;
    static unsigned long txBytes = 0, rxBytes = 0;
    net.cellWanted = panelCellWanted();
    modem.configure(net.cellWanted, net.settings, strcmp(previous.apn, net.settings.apn) != 0);
    previous = net.settings;
    for (unsigned i = 0; i < SIM7080_RX_BUDGET && Serial2.available(); ++i) {
        const int c = Serial2.read();
        if (c < 0) break;
        ++rxBytes;
        modem.receive((char)c, now);
    }
    // Drain stale replies before sending, and never wait for TX buffer space.
    if (!Serial2.available() && Serial2.availableForWrite() >= 88) {
        if (const char* command = modem.next(now)) txBytes += Serial2.print(command);
    } else {
        modem.checkTimeout(now);
    }
    net.simReady = modem.ready;
    net.signalDbm = modem.signalDbm;
    net.dataActive = modem.state() == Sim7080::State::DataActive;
    strlcpy(net.carrier, modem.carrier, sizeof(net.carrier));
    strlcpy(net.modem, modem.description(), sizeof(net.modem));
    static Sim7080::State reported = Sim7080::State::Starting;
    if (reported != modem.state()) {
        reported = modem.state();
        Serial.println(modem.description());
        Serial.printf("SIM7080 UART2 since boot: TX %lu bytes, RX %lu bytes\n", txBytes, rxBytes);
    }
}
#endif

static uint32_t loopMaxMs = 0;  // Slowest loop() pass since boot, for the watchdog margin

uint32_t mainLoopMaxMs() { return loopMaxMs; }

static void rs485Write(const uint8_t *data, size_t length) { Serial1.write(data, length); }

static void rs485Read() {
    uint8_t buf[256];
    int n;
    while ((n = Serial1.available()) > 0) {
        const size_t take = n > (int)sizeof(buf) ? sizeof(buf) : (size_t)n;
        const size_t got = Serial1.readBytes(buf, take);
        if (got == 0) break;
        panelServerFeed(buf, got);
    }
}

void setup() {
    Serial.begin(115200);
    serialTeeBegin();  // ESP-IDF log lines go to the SD log too (include/serial_tee.h)

    // Relays first: output 0x00 is written before the pins become outputs, before anything
    // else, including the wait for the USB console. The TCA9554 itself powers up with every
    // pin an input (relays off); after an ESP32-only reset it may still hold the old outputs.
    Wire.begin(ONBOARD_SDA_PIN, ONBOARD_SCL_PIN, ONBOARD_I2C_HZ);
    Wire.setTimeOut(ONBOARD_I2C_TIMEOUT_MS);
    const bool relaysOk = relay.begin();

    delay(1000);
    Serial.println(F("\n=== AeroSentry Controller (8DI-8RO) Starting ==="));
    Serial.printf("Firmware %s, built %s %s, panel link version %d\n", FIRMWARE_VERSION, __DATE__, __TIME__,
                  PANEL_LINK_VERSION);
    Serial.println(relaysOk ? F("Relay driver OK - all relays OFF") : F("Relay driver NOT ready; no relay writes made"));

    if (sensorsBegin()) {
        Serial.println(F("Sensor bus and ESP-NOW ready"));
    } else {
        Serial.println(F("Sensor bus or ESP-NOW NOT ready (see above)"));
    }
    if (logger.begin()) {
        Serial.println(F("SD writer task created"));
    } else {
        Serial.println(F("Event: E07 SD_TASK_FAILED - cannot create SD writer task"));
    }

    systemClockBegin();
    const SystemMode interrupted = runStateBegin();
    probeCareBegin();
    stateMachine.begin();
    engineHeatBegin();
    ResumeRecord resume = {};
    const bool resumed = interrupted != SystemMode::IDLE && runStateTakeResume(resume) && stateMachine.resumeCycle(resume);
    if (!resumed && (interrupted != SystemMode::IDLE || runStateUnexpectedReset())) {
        // Sent to the panel like any other stop message. A watchdog, crash or brownout
        // reset is reported even when nothing was running.
        stateMachine.reportRestart(interrupted, runStateResetCause());
    }
    Serial.println(F("State machine ready - Idle mode"));

    // A panel request is small, but keep room for a burst after a slow pass.
    Serial1.setRxBufferSize(1024);
    Serial1.begin(RS485_BAUD, SERIAL_8N1, RS485_RX_PIN, RS485_TX_PIN);
    panelServerBegin(rs485Write);
    panelPowerBegin();
    Serial.printf("RS485 panel server on RX %d TX %d, %lu baud\n", RS485_RX_PIN, RS485_TX_PIN,
                  (unsigned long)RS485_BAUD);

#ifdef AEROSENTRY_SIM7080
    Serial2.begin(SIM7080_BAUD, SERIAL_8N1, SIM7080_RX_PIN, SIM7080_TX_PIN);
    Serial.println("SIM7080: checking UART2 on RX44 TX43");
#endif
#if LOOP_WATCHDOG_ENABLED
    enableLoopWDT();
    Serial.println(F("Loop watchdog on (5 s)"));
#endif
    Serial.println(F("=== Setup complete ==="));
}

void loop() {
    const uint32_t loopStart = millis();
    sensorsUpdate();                        // one I2C job step, never waits for a conversion
    probeCareUpdate(stateMachine.mode());   // SHT40 drying rules and display smoothing
    relay.update();                         // test pulse end, read-back check, fault retries
    radioLinkUpdate();
    stateMachine.update();
    engineHeatUpdate();                     // RO7, independent of the cycle modes
    sdLogUpdate();                          // the readings row for the SD log, when due
    rs485Read();
    panelServerUpdate();                    // stop messages, E01
    panelPowerUpdate();                     // RO6 reset, E02
    rs485Read();                            // answer a request that arrived during this pass
#ifdef AEROSENTRY_SIM7080
    updateModem();
#endif
    static uint32_t lastClockSave = 0;
    if (millis() - lastClockSave >= 1000UL) {
        systemClockSave();
        lastClockSave = millis();
    }
    const uint32_t loopMs = millis() - loopStart;
    if (loopMs > loopMaxMs) {
        loopMaxMs = loopMs;
        if (loopMs >= 250UL) Serial.printf("Slow loop pass: %lu ms\n", (unsigned long)loopMs);
    }
    delay(2);
}
