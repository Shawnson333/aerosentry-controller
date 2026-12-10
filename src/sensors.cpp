/* ========================================================================
   SENSORS — the Heltec V4.3 sensor node's SensorPacket (Waveshare 4.3 build)
   The radio and its callback are in src/espnow_rx.cpp (shared with the
   8DI-8RO); the readiness rules are in src/sensor_ready.cpp. A packet with
   all validity flags clear still counts as a live radio.
   ======================================================================== */

#include "sensors.h"
#include "config.h"
#include "espnow_rx.h"

SensorReading sensors = {};

static bool haveSequence = false;
static uint32_t lastSequence = 0;

static float fromCenti(int16_t value) {
    return value / 100.0f;
}

bool sensorsBegin() {
    sensors = {};
    return espnowBegin(true);
}

bool sensorsUpdate() {
    espnowService();

    SensorPacket packet;
    if (!espnowTakeSensorPacket(packet)) return false;

    // The sensor node sends each packet twice (SEND_REPEAT_COUNT). Keep the
    // first copy so timestamps, logs and gap analysis see one packet per
    // sequence number. A node reboot restarts at 0, which is accepted.
    if (haveSequence && packet.sequence == lastSequence) return false;
    haveSequence = true;
    lastSequence = packet.sequence;

    sensors.toValid = (packet.flags & SENSOR_FLAG_TO_VALID) != 0;
    sensors.fromValid = (packet.flags & SENSOR_FLAG_FROM_VALID) != 0;
    sensors.chamberValid = (packet.flags & SENSOR_FLAG_CHAMBER_VALID) != 0;
    sensors.valveAdcMillivolts = packet.valveAdcMillivolts;
    sensors.toStatus = packet.toStatus;
    sensors.fromStatus = packet.fromStatus;
    sensors.toDriedAgeS = packet.toDriedAgeS;
    sensors.fromDriedAgeS = packet.fromDriedAgeS;
    sensors.heatAck = packet.heatAck;
    sensors.pressureValid = (packet.flags & SENSOR_FLAG_PRESSURE_VALID) != 0;
    if (sensors.pressureValid) {
        sensors.ventPressureRaw = packet.ventPressureRaw;  // keeps the last valid value
        sensors.pressureTimestamp = millis();
    }
    if (sensors.toValid) {
        sensors.toEngineRH = fromCenti(packet.toEngineRhCenti);
        sensors.toEngineTemp = fromCenti(packet.toEngineTempCenti);
        sensors.toTimestamp = millis();
    }
    if (sensors.fromValid) {
        sensors.fromEngineRH = fromCenti(packet.fromEngineRhCenti);
        sensors.fromEngineTemp = fromCenti(packet.fromEngineTempCenti);
        sensors.fromTimestamp = millis();
    }
    if (sensors.chamberValid) {
        sensors.chamberTemp = fromCenti(packet.chamberTempCenti);
        sensors.chamberTimestamp = millis();
    }
    sensors.timestamp = millis();
    sensors.valid = true;

    const uint32_t logTime = millis();
    Serial.printf("%lu ms ESP-NOW seq %lu flags 0x%02X",
                  (unsigned long)logTime, (unsigned long)packet.sequence, packet.flags);
    if (packet.toStatus & 0x03 || packet.fromStatus & 0x03) {
        Serial.printf(" heat %02X/%02X", packet.toStatus, packet.fromStatus);
    }
    if (sensors.chamberValid) {
        Serial.printf(" chamber %.1fF", sensors.chamberTemp * 9.0f / 5.0f + 32.0f);
    } else if (chamberRetryPending()) {
        Serial.print(F(" chamber retry"));
    } else {
        Serial.print(F(" chamber --"));
    }
    if (sensors.chamberTimestamp != 0) {
        Serial.printf(" age %lu ms", (unsigned long)(logTime - sensors.chamberTimestamp));
    }
    Serial.printf(" valve %d mV", sensors.valveAdcMillivolts);
    Serial.printf(" press %ld", sensors.pressureValid ? (long)sensors.ventPressureRaw : 0L);
    Serial.println();
    return true;
}