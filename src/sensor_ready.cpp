/* ========================================================================
   SENSOR READINESS — shared by both boards (split out of sensors.cpp, 2026-12-10)
   Rules on the SensorReading that src/sensors.cpp (4.3, ESP-NOW) or
   src/sensors_i2c.cpp (8DI-8RO) fills. sensors.timestamp is the last packet
   from the sensor node, or the last time the 8DI-8RO's mux answered.
   ======================================================================== */

#include "sensors.h"
#include "config.h"

static bool ageOk(uint32_t maxAgeMs) {
    if (!sensors.valid || sensors.timestamp == 0) return false;
    return (millis() - sensors.timestamp) <= maxAgeMs;
}

/* A reading is ready when a VALID sample of it arrived within
   SAMPLE_MAX_AGE_MS (2026-11-24). It used to also need the latest packet's
   flag, so one bad read (an SHT40 CRC error, an HX711 not ready) made the
   sensor "missing" at once and cut recharge pulses short; the host
   simulation showed a sensor that failed one read in five stalled a
   recharge forever. With no valid sample for SAMPLE_MAX_AGE_MS the reading
   still counts as missing, so this still fails closed. The chamber keeps
   the stricter rule below because it gates the heater. */
static bool sampleFresh(uint32_t timestamp) {
    return sensorPacketFresh() && timestamp != 0 &&
           (millis() - timestamp) <= SAMPLE_MAX_AGE_MS;
}

bool sensorPacketFresh() {
    return ageOk(SENSOR_STALE_MS);
}

bool toEngineReady() {
    return sampleFresh(sensors.toTimestamp);
}

bool fromEngineReady() {
    return sampleFresh(sensors.fromTimestamp);
}

bool chamberReady() {
    if (!sensorPacketFresh() || !sensors.chamberValid || sensors.chamberTimestamp == 0) {
        return false;
    }
    return (millis() - sensors.chamberTimestamp) <= SAMPLE_MAX_AGE_MS;
}

bool chamberRetryPending() {
    if (chamberReady() || sensors.chamberTimestamp == 0) return false;
    // This also catches radio loss once the last valid chamber sample ages out.
    return (millis() - sensors.chamberTimestamp) <= CHAMBER_RETRY_MS;
}

bool toEngineSampleReady() {
    return toEngineReady() && ageOk(SAMPLE_MAX_AGE_MS);
}

bool fromEngineSampleReady() {
    return fromEngineReady() && ageOk(SAMPLE_MAX_AGE_MS);
}

bool pressureReady() {
    return sampleFresh(sensors.pressureTimestamp);
}

bool ambientReady() {
    return sensors.ambientValid && sampleFresh(sensors.ambientTimestamp);
}
