/* ========================================================================
   SENSORS — 8DI-8RO I2C sensor bus (AEROSENTRY_BOARD_8DI8RO, 2026-12-10)

   A TCA9548A mux on Wire1 with one sensor per channel (include/board_8di8ro.h):
   To-Engine, From-Engine and ambient SHT40s, the SEN0343 vent pressure sensor,
   and the ADS1115 reading the chamber NTC. Fills the same SensorReading as the
   ESP-NOW receiver on the 4.3, so the state machine and the readiness rules
   (src/sensor_ready.cpp) are the same on both boards.

   No loop pass waits for a conversion (the RS485 reply deadline is 50 ms):
   every read is a job with a start and a collect, one job at a time, and the
   mux channel stays selected in between. Pressure every SENSOR_PRESSURE_MS,
   the others every SENSOR_SLOW_MS.

   sensors.timestamp is the last time the mux answered: with the mux silent for
   SENSOR_STALE_MS the whole bus counts as lost (stop S24 in a cycle).

   Pressure is stored in ventPressureRaw as 0.1 Pa on the datasheet scale (the
   bring-up's Pa x 10). The water column (2026-12-09) says the sensor reads about
   3.1x low on that scale; no correction is applied, the vent thresholds are in
   the same units.

   Probe drying runs here, as it ran on the sensor node: ProbeHeater
   (common/probe_heat.h) takes the requests from probe care and enforces the
   limits (probe under HEATER_MAX_PROBE_C, 10% duty); heaterPulseStart() is
   the only code that sends a heater command, and only when ProbeHeater says a
   pulse is due. The probe heats on its own for HEATER_PULSE_MS; the bus keeps
   reading the other channels meanwhile.
   ======================================================================== */

#include "sensors.h"
#include "config.h"
#include "espnow_rx.h"
#include "probe_heat.h"
#include "probe_care.h"
#include "humidity.h"
#include "relay.h"
#include "sht_probe.h"
#include <Wire.h>
#include <math.h>

SensorReading sensors = {};

static TwoWire &bus = Wire1;

class WireOneSht : public ShtBus {
public:
    bool write(uint8_t address, const uint8_t *data, uint8_t length) override {
        bus.beginTransmission(address);
        if (length > 0) bus.write(data, length);
        return bus.endTransmission() == 0;
    }
    bool read(uint8_t address, uint8_t *data, uint8_t length) override {
        if (bus.requestFrom(address, length) != length) return false;
        for (uint8_t i = 0; i < length; ++i) data[i] = (uint8_t)bus.read();
        return true;
    }
    void waitMs(uint32_t ms) override { delay(ms); }  // only detect(), when a probe is first found
};

enum class Job : uint8_t { NONE, PRESSURE, TO, FROM, AMBIENT, CHAMBER_A0, CHAMBER_A1 };
enum Slow : uint8_t { SLOW_TO, SLOW_FROM, SLOW_AMBIENT, SLOW_CHAMBER, SLOW_COUNT };

static WireOneSht shtBus;
static ShtProbe probes[3];       // To, From, ambient
static ProbeHeater heaters[2];   // To, From
static uint32_t heatUntilMs[2] = {0, 0};
static bool heating[2] = {false, false};
static uint8_t heatAck = 0;

static Job job = Job::NONE;
static uint32_t jobStartMs = 0;
static uint32_t jobWaitMs = 0;
static uint32_t nextPressureMs = 0;
static uint32_t nextSlowMs[SLOW_COUNT] = {};
static bool muxOk = false;
static uint32_t muxRetryMs = 0;
static uint32_t muxResets = 0;
static uint32_t muxLostMs = 0;   // when the mux was last marked missing
static uint32_t muxLooks = 0;    // looks for it since (each with a mux reset and a bus clear)
struct AdsSample {
    int16_t raw;
    uint32_t startMs;
    uint32_t readMs;
    float volts() const { return raw * 4.096f / 32768.0f; }
};
static AdsSample chamberA0;
static uint32_t lastLineMs = 0;

static const uint8_t SHT_CHANNEL[3] = {CH_TO_ENGINE, CH_FROM_ENGINE, CH_AMBIENT};

static void muxReset() {
    digitalWrite(MUX_RESET_PIN, LOW);
    delayMicroseconds(50);  // datasheet minimum is 6 ns
    digitalWrite(MUX_RESET_PIN, HIGH);
    delayMicroseconds(50);
    muxResets++;
}

/* Free a bus that a sensor or the mux holds low after noise cut a byte short (user, 2026-12-14; the 12-13 run lost the
   mux at a Heater ON and the 50 us mux RESET alone never brought it back). Standard recovery: release the
   pins from the I2C hardware, clock SCL up to 9 times until SDA lets go, send a STOP, start the hardware again.
   The SDA level before and after goes to the log, so a stuck line is seen, not guessed. */
static uint32_t busClears = 0;

static void busClear() {
    bus.end();
    pinMode(SENSOR_SDA_PIN, INPUT_PULLUP);
    pinMode(SENSOR_SCL_PIN, OUTPUT_OPEN_DRAIN);
    digitalWrite(SENSOR_SCL_PIN, HIGH);
    delayMicroseconds(SENSOR_BUS_CLEAR_HALF_US);
    const bool lowBefore = digitalRead(SENSOR_SDA_PIN) == LOW;
    uint8_t clocks = 0;
    while (digitalRead(SENSOR_SDA_PIN) == LOW && clocks < SENSOR_BUS_CLEAR_CLOCKS) {
        digitalWrite(SENSOR_SCL_PIN, LOW);
        delayMicroseconds(SENSOR_BUS_CLEAR_HALF_US);
        digitalWrite(SENSOR_SCL_PIN, HIGH);
        delayMicroseconds(SENSOR_BUS_CLEAR_HALF_US);
        clocks++;
    }
    pinMode(SENSOR_SDA_PIN, OUTPUT_OPEN_DRAIN);  // STOP: SDA low to high while SCL is high
    digitalWrite(SENSOR_SDA_PIN, LOW);
    delayMicroseconds(SENSOR_BUS_CLEAR_HALF_US);
    digitalWrite(SENSOR_SDA_PIN, HIGH);
    delayMicroseconds(SENSOR_BUS_CLEAR_HALF_US);
    pinMode(SENSOR_SDA_PIN, INPUT_PULLUP);
    const bool lowAfter = digitalRead(SENSOR_SDA_PIN) == LOW;
    bus.begin(SENSOR_SDA_PIN, SENSOR_SCL_PIN, SENSOR_I2C_HZ);
    bus.setTimeOut(SENSOR_I2C_TIMEOUT_MS);
    busClears++;
    if (busClears <= 5 || busClears % 60 == 0) {
        Serial.printf("Sensor bus: bus clear %lu, SDA %s before, %s after, %u clocks\n", (unsigned long)busClears,
                      lowBefore ? "LOW" : "high", lowAfter ? "LOW" : "high", (unsigned)clocks);
    }
}

/* One try at selecting a channel. */
static bool muxTry(uint8_t channel) {
    bus.beginTransmission((uint8_t)TCA9548A_ADDR);
    bus.write((uint8_t)(1u << channel));
    return bus.endTransmission() == 0;
}

/* Select one channel. A first failure gets one mux reset and a retry (a stuck channel can hold the bus). If that
   fails too the mux counts as missing, and is looked for every SENSOR_BUS_RETRY_MS; each look first resets the
   mux and clears the bus (one 20 ms try per look, so the RS485 reply deadline is not at risk). */
static bool muxSelect(uint8_t channel) {
    const uint32_t now = millis();
    if (!muxOk && now - muxRetryMs < SENSOR_BUS_RETRY_MS) return false;
    const bool wasMissing = !muxOk;
    bool ok;
    const char *how = "direct";
    if (wasMissing) {
        muxLooks++;
        muxReset();
        busClear();
        ok = muxTry(channel);
        how = "mux reset + bus clear";
    } else {
        ok = muxTry(channel);
        if (!ok) {
            muxReset();
            ok = muxTry(channel);
            how = "mux reset";
        }
    }
    if (ok) {
        if (wasMissing) {
            Serial.printf("Sensor bus: mux answering again after %lu s missing, %lu looks, back by %s\n",
                          (unsigned long)((now - muxLostMs) / 1000UL), (unsigned long)muxLooks, how);
        } else if (how[0] == 'm') {
            Serial.println(F("Sensor bus: a failed select recovered by a mux reset"));
        }
        muxOk = true;
        sensors.timestamp = millis();
        sensors.valid = true;
        return true;
    }
    if (muxOk) {
        Serial.println(F("Sensor bus: mux not answering after a reset"));
        muxLostMs = now;
        muxLooks = 0;
    }
    muxOk = false;
    muxRetryMs = now;
    return false;
}

/* ---------------- SEN0343 vent pressure ---------------- */

static bool pressureStart() {
    if (!muxSelect(CH_PRESSURE)) return false;
    bus.beginTransmission((uint8_t)LWLP_ADDR);
    bus.write(0xAA);
    bus.write(0x00);
    bus.write(0x80);
    return bus.endTransmission() == 0;
}

static void pressureCollect() {
    bool ok = bus.requestFrom((uint8_t)LWLP_ADDR, (uint8_t)7) == 7;
    uint8_t d[7] = {};
    for (int i = 0; ok && i < 7; ++i) d[i] = (uint8_t)bus.read();
    sensors.pressureValid = ok;
    if (!ok) return;
    const uint32_t pressure24 = ((uint32_t)d[1] << 16) | ((uint32_t)d[2] << 8) | d[3];
    const float pa = 1000.0f / 16384.0f * (float)(pressure24 >> 10) - 500.0f;
    sensors.ventPressureRaw = (int32_t)lroundf(pa * 10.0f);
    sensors.pressureTimestamp = millis();
#if SENSOR_PRESSURE_LOG
    Serial.printf("P %lu %ld\n", (unsigned long)sensors.pressureTimestamp, (long)sensors.ventPressureRaw);
#endif
}

/* ---------------- ADS1115 chamber NTC ---------------- */

/* Single-shot AINx against GND, +/-4.096 V (125 uV a count), 128 SPS. */
static bool adsStart(uint8_t input) {
    const uint16_t config = 0x8000 | (uint16_t)((4 + input) << 12) | 0x0200 | 0x0100 | 0x0080 | 0x0003;
    bus.beginTransmission((uint8_t)ADS1115_ADDR);
    bus.write(0x01);
    bus.write((uint8_t)(config >> 8));
    bus.write((uint8_t)config);
    return bus.endTransmission() == 0;
}

static bool adsCollect(AdsSample &sample) {
    sample.startMs = jobStartMs;
    sample.readMs = millis();
    bus.beginTransmission((uint8_t)ADS1115_ADDR);
    bus.write(0x00);
    if (bus.endTransmission(false) != 0) return false;
    if (bus.requestFrom((uint8_t)ADS1115_ADDR, (uint8_t)2) != 2) return false;
    const uint16_t high = bus.read();
    sample.raw = (int16_t)((high << 8) | bus.read());
    return true;
}

/* NTC on the low side: A0 = NTC / (NTC + 10k) of the rail on A1. */
static void chamberFinish(float ntcVolts, float railVolts) {
    sensors.chamberValid = false;
    if (railVolts < 2.5f || ntcVolts <= 0.02f || ntcVolts >= railVolts - 0.02f) return;
    const float ratio = ntcVolts / railVolts;
    const float ohms = NTC_SERIES_OHMS * ratio / (1.0f - ratio);
    const float invK = 1.0f / (NTC_T0_C + 273.15f) + logf(ohms / NTC_R0_OHMS) / NTC_BETA;
    const float tempC = 1.0f / invK - 273.15f;
    if (tempC < -20.0f || tempC > 150.0f) return;
    sensors.chamberTemp = tempC;
    sensors.chamberValid = true;
    sensors.chamberTimestamp = millis();
}

/* ---------------- SHT40s and their heaters ---------------- */

static void shtFinish(uint8_t index, bool ok, float rh, float tempC) {
    const uint32_t now = millis();
    if (index == 0) {
        sensors.toValid = ok;
        if (ok) { sensors.toEngineRH = rh; sensors.toEngineTemp = tempC; sensors.toTimestamp = now; }
    } else if (index == 1) {
        sensors.fromValid = ok;
        if (ok) { sensors.fromEngineRH = rh; sensors.fromEngineTemp = tempC; sensors.fromTimestamp = now; }
    } else {
        sensors.ambientValid = ok;
        if (ok) { sensors.ambientRH = rh; sensors.ambientTemp = tempC; sensors.ambientTimestamp = now; }
    }
    if (ok && index < 2) heaters[index].observe(tempC, now);
}

/* The only place a heater command is sent: 0x39, 200 mW for HEATER_PULSE_MS, and only when
   ProbeHeater says a pulse is due (limits in common/probe_heat.h). Not through shtWords(),
   whose guard refuses every heater command. */
static void heaterPulseStart(uint8_t index) {
    static const char *const NAMES[2] = {"To-Engine", "From-Engine"};
    const uint8_t address = probes[index].address();
    bool sent = false;
    if (address != 0 && muxSelect(SHT_CHANNEL[index])) {
        bus.beginTransmission(address);
        bus.write((uint8_t)0x39);
        sent = bus.endTransmission() == 0;
    }
    heating[index] = true;
    heatUntilMs[index] = millis() + HEATER_PULSE_MS + 100UL;
    Serial.printf("Heater pulse %s: %s\n", NAMES[index], sent ? "sent" : "NO ANSWER");
}

static void heatersService() {
    const uint32_t now = millis();
    for (uint8_t i = 0; i < 2; ++i) {
        if (heating[i] && (int32_t)(now - heatUntilMs[i]) >= 0) {
            heating[i] = false;
            heaters[i].pulseDone(now);
        }
    }
    // At most one pulse at a time, To-Engine first (as on the sensor node).
    if (heating[0] || heating[1] || job != Job::NONE) return;
    if (heaters[0].pulseDue(now, false)) heaterPulseStart(0);
    else if (heaters[1].pulseDue(now, heaters[0].pulsing())) heaterPulseStart(1);
}

void sensorsHeatRequest(const ProbeHeatRequest &request) {
    if (request.magic != AEROSENTRY_HEAT_MAGIC || request.seq == 0 || request.seq == heatAck) return;
    heatAck = request.seq;
    ProbeHeater &heater = request.probe == HEAT_PROBE_FROM ? heaters[1] : heaters[0];
    const bool taken = heater.request(request.pulses, millis());
    Serial.printf("Heat request %u: %s probe, %u pulses, %s\n", request.seq,
                  request.probe == HEAT_PROBE_FROM ? "From-Engine" : "To-Engine", request.pulses,
                  taken ? "taken" : "refused (duty limit)");
}

/* ---------------- Scheduler ---------------- */

static void startJob(Job next, uint32_t waitMs) {
    job = next;
    jobStartMs = millis();
    jobWaitMs = waitMs;
}

static bool startSlow(uint8_t which) {
    if (which == SLOW_CHAMBER) {
        if (muxSelect(CH_ADC) && adsStart(0)) { startJob(Job::CHAMBER_A0, ADS_CONVERT_MS); return true; }
        sensors.chamberValid = false;
        Serial.printf("NTC %lu failed=A0-start\n", (unsigned long)millis());
        return false;
    }
    if (which < 2 && heating[which]) return false;  // heating: the reading would be the hot die
    if (muxSelect(SHT_CHANNEL[which]) && probes[which].start(shtBus)) {
        startJob(which == SLOW_TO ? Job::TO : which == SLOW_FROM ? Job::FROM : Job::AMBIENT, SHT_MEASURE_MS);
        return true;
    }
    shtFinish(which, false, 0.0f, 0.0f);
    return false;
}

static void collectJob() {
    float rh = 0.0f, tempC = 0.0f;
    switch (job) {
        case Job::PRESSURE:
            pressureCollect();
            break;
        case Job::TO:
        case Job::FROM:
        case Job::AMBIENT: {
            const uint8_t index = job == Job::TO ? 0 : job == Job::FROM ? 1 : 2;
            const bool ok = probes[index].collect(shtBus, rh, tempC);
            shtFinish(index, ok, rh, tempC);
            break;
        }
        case Job::CHAMBER_A0: {
            const bool collected = adsCollect(chamberA0);
            if (collected && adsStart(1)) {
                startJob(Job::CHAMBER_A1, ADS_CONVERT_MS);
                return;
            }
            sensors.chamberValid = false;
            Serial.printf("NTC %lu failed=%s\n", (unsigned long)millis(), collected ? "A1-start" : "A0-read");
            break;
        }
        case Job::CHAMBER_A1: {
            AdsSample a1;
            if (!adsCollect(a1)) {
                sensors.chamberValid = false;
                Serial.printf("NTC %lu failed=A1-read\n", (unsigned long)millis());
                break;
            }
            chamberFinish(chamberA0.volts(), a1.volts());
            char temperature[16] = "--";
            if (sensors.chamberValid) snprintf(temperature, sizeof(temperature), "%.2f", sensors.chamberTemp);
            Serial.printf("NTC %lu A0=%d %.6fV wait0=%lu gap=%lu A1=%d %.6fV wait1=%lu chamberC=%s valid=%d\n",
                          (unsigned long)chamberA0.startMs, chamberA0.raw, chamberA0.volts(),
                          (unsigned long)(chamberA0.readMs - chamberA0.startMs),
                          (unsigned long)(a1.startMs - chamberA0.readMs), a1.raw, a1.volts(),
                          (unsigned long)(a1.readMs - a1.startMs),
                          temperature, (int)sensors.chamberValid);
            break;
        }
        case Job::NONE:
            break;
    }
    job = Job::NONE;
}

static void printLine() {
    const uint32_t now = millis();
    const float to = probeAmbientRH(Probe::TO_ENGINE);
    const float from = probeAmbientRH(Probe::FROM_ENGINE);
    Serial.printf("RHambient %lu to=%.2f from=%.2f toKpa=%.3f fromKpa=%.3f\n",
                  (unsigned long)now, to, from,
                  toEngineReady() && !probeBusy(Probe::TO_ENGINE) ? vapourKpa(sensors.toEngineRH, sensors.toEngineTemp) : NAN,
                  fromEngineReady() && !probeBusy(Probe::FROM_ENGINE) ? vapourKpa(sensors.fromEngineRH, sensors.fromEngineTemp) : NAN);
    Serial.printf("%lu ms Sensors To %.1f%% %.1fC%s | From %.1f%% %.1fC%s | Amb %.1f%% %.1fC%s | chamber %.1fF%s | "
                  "press %ld%s | heat %02X/%02X | mux %s, resets %lu\n",
                  (unsigned long)now, sensors.toEngineRH, sensors.toEngineTemp, sensors.toValid ? "" : " --",
                  sensors.fromEngineRH, sensors.fromEngineTemp, sensors.fromValid ? "" : " --", sensors.ambientRH,
                  sensors.ambientTemp, sensors.ambientValid ? "" : " --", sensors.chamberTemp * 9.0f / 5.0f + 32.0f,
                  sensors.chamberValid ? "" : " --", (long)sensors.ventPressureRaw, sensors.pressureValid ? "" : " --",
                  sensors.toStatus, sensors.fromStatus, muxOk ? "ok" : "MISSING", (unsigned long)muxResets);
}

bool sensorsBegin() {
    sensors = {};
    pinMode(MUX_RESET_PIN, OUTPUT);
    digitalWrite(MUX_RESET_PIN, HIGH);
    bus.begin(SENSOR_SDA_PIN, SENSOR_SCL_PIN, SENSOR_I2C_HZ);
    bus.setTimeOut(SENSOR_I2C_TIMEOUT_MS);
    muxReset();
    muxOk = true;  // looked for at the first select
    job = Job::NONE;
    for (uint8_t i = 0; i < 2; ++i) {
        heaters[i] = ProbeHeater();
        heating[i] = false;
    }
    heatAck = 0;
    const uint32_t now = millis();
    nextPressureMs = now;
    for (uint8_t i = 0; i < SLOW_COUNT; ++i) nextSlowMs[i] = now + i * (SENSOR_SLOW_MS / SLOW_COUNT);
    const bool radio = espnowBegin(false);  // the bridge link; sensor-node packets are not taken on this board
    const bool found = muxSelect(CH_TO_ENGINE);
    Serial.printf("Sensor bus SDA %d SCL %d: mux %s\n", SENSOR_SDA_PIN, SENSOR_SCL_PIN, found ? "found" : "NOT FOUND");
    return radio && found;
}

bool sensorsUpdate() {
    espnowService();
    const uint32_t now = millis();
    if (job != Job::NONE) {
        if (now - jobStartMs < jobWaitMs) return false;
        collectJob();
        if (job != Job::NONE) return false;  // the chamber's second input started
    }
    heatersService();
    if (job == Job::NONE && (int32_t)(now - nextPressureMs) >= 0) {
        nextPressureMs = now + SENSOR_PRESSURE_MS;
        if (pressureStart()) startJob(Job::PRESSURE, LWLP_CONVERT_MS);
        else sensors.pressureValid = false;
    }
    for (uint8_t i = 0; job == Job::NONE && i < SLOW_COUNT; ++i) {
        if ((int32_t)(now - nextSlowMs[i]) < 0) continue;
        // Never hold the mux across the quiet window or defer a missing sample's recovery.
        if (i != SLOW_CHAMBER && relay.recentlySwitched(now) && now - nextSlowMs[i] < SHT_RELAY_QUIET_MS) {
            const bool valid = i == SLOW_TO ? sensors.toValid : i == SLOW_FROM ? sensors.fromValid : sensors.ambientValid;
            const uint32_t stamp = i == SLOW_TO ? sensors.toTimestamp :
                                   i == SLOW_FROM ? sensors.fromTimestamp : sensors.ambientTimestamp;
            if (valid && stamp && now - stamp < SAMPLE_MAX_AGE_MS - SHT_RELAY_QUIET_MS - SHT_MEASURE_MS) continue;
        }
        nextSlowMs[i] = now + SENSOR_SLOW_MS;
        startSlow(i);
    }
    sensors.toStatus = heaters[0].status();
    sensors.fromStatus = heaters[1].status();
    sensors.toDriedAgeS = heaters[0].driedAgeS(now);
    sensors.fromDriedAgeS = heaters[1].driedAgeS(now);
    sensors.heatAck = heatAck;
    if (now - lastLineMs >= SENSOR_LINE_MS) {
        lastLineMs = now;
        printLine();
    }
    return true;
}
