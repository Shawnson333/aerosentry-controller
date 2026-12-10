/* AeroSentry 8DI-8RO bring-up. Serial only. No cycles, no radio.
   2026-12-02 first version (relays, RTC); 2026-12-04 sensor part rewritten for the
   I2C sensor plan: a TCA9548A mux on its own bus (GPIO 1/2), one sensor per channel.

   Relays only move on a typed command and every pulse ends on its own after
   RELAY_PULSE_MS. Boot: the TCA9554 power-up registers are read and kept for the
   banner, then output 0x00 is written BEFORE the pins become outputs (the chip
   powers up with output 0xFF, confirmed 2026-12-03).

   Status line every 2 s: To-Engine, From-Engine, ambient (RH, temperature, dew
   point), chamber NTC through the ADS1115, vent pressure in Pa, RTC, relays.
   "press" streams the pressure at about 10 readings a second for calibration.

   Codes B01-B17 are bring-up only (the controller's stop codes are in docs/ERROR_CODES.md).
   B08 (HX711) is retired. B10 is the sensor bus not starting (one bus now, two before). */

#include <Arduino.h>
#include <Wire.h>
#include <esp_mac.h>
#include <esp_flash.h>
#include <math.h>
#include "config.h"
#include "probe_heat.h"  // dewPointC
#include "sht_probe.h"
#include "panel_link.h"
#include <time.h>

static TwoWire &onboard = Wire;     // controller 0: TCA9554 + PCF85063
static TwoWire &sensorBus = Wire1;  // controller 1: TCA9548A and the sensors behind it

static bool tcaReady = false;
static int bootConfig = -1, bootOutput = -1, bootInput = -1;  // TCA9554 before our writes

static int8_t pulseRelay = -1;      // relay index being pulsed, -1 none
static uint32_t pulseStartMs = 0;
static int8_t sweepNext = -1;       // next relay in a sweep, -1 no sweep
static uint32_t sweepIdleSinceMs = 0;

static bool sensorBusUp = false;
static bool muxReady = false;
static uint32_t muxResets = 0;
static int idleSdaPull = -1, idleSclPull = -1;  // line levels before the I2C driver starts, pull-ups only
static bool muxAtBoot = false;

/* ---------------- Onboard bus: TCA9554 relays ---------------- */
/* Registers: 0 input (pin levels), 1 output, 2 polarity, 3 config (1 = input). */

static bool tcaWrite(uint8_t reg, uint8_t value) {
    onboard.beginTransmission(TCA9554_ADDR);
    onboard.write(reg);
    onboard.write(value);
    return onboard.endTransmission() == 0;
}

static int tcaRead(uint8_t reg) {
    onboard.beginTransmission(TCA9554_ADDR);
    onboard.write(reg);
    if (onboard.endTransmission(false) != 0) return -1;
    if (onboard.requestFrom((uint8_t)TCA9554_ADDR, (uint8_t)1) != 1) return -1;
    return onboard.read();
}

static bool onboardHas(uint8_t address) {
    onboard.beginTransmission(address);
    return onboard.endTransmission() == 0;
}

static void relaysOffAtBoot() {
    onboard.begin(ONBOARD_SDA_PIN, ONBOARD_SCL_PIN, 100000);
    if (!onboardHas(TCA9554_ADDR)) return;
    bootConfig = tcaRead(0x03);
    bootOutput = tcaRead(0x01);
    bootInput = tcaRead(0x00);
    tcaReady = tcaWrite(0x01, 0x00) && tcaWrite(0x02, 0x00) && tcaWrite(0x03, 0x00);
}

static void relayWrite(uint8_t mask, const char *why) {
    if (!tcaReady) {
        Serial.println(F("B01 TCA9554 not ready: no relay write made"));
        return;
    }
    const bool ok = tcaWrite(0x01, mask);
    const int out = tcaRead(0x01);
    const int in = tcaRead(0x00);
    Serial.printf("Relays %s: wrote 0x%02X, output reg 0x%02X, pins 0x%02X%s\n", why, mask,
                  out & 0xFF, in & 0xFF, ok ? "" : "  B02 WRITE FAILED");
    if (ok && (out != mask || in != mask)) {
        Serial.printf("B03 relay read-back mismatch: wrote 0x%02X, output reg %d, pins %d\n",
                      mask, out, in);
    }
}

static void relayAllOff(const char *why) {
    pulseRelay = -1;
    sweepNext = -1;
    relayWrite(0x00, why);
}

static void relayPulseStart(uint8_t index) {
    pulseRelay = (int8_t)index;
    pulseStartMs = millis();
    Serial.printf("%s ON for %lu ms (bit %u)\n", RELAY_NAMES[index],
                  (unsigned long)RELAY_PULSE_MS, index);
    relayWrite((uint8_t)(1u << index), "pulse");
}

/* Ends pulses on time and steps a sweep. Never leaves a relay on. */
static void relayUpdate() {
    const uint32_t now = millis();
    if (pulseRelay >= 0 && now - pulseStartMs >= RELAY_PULSE_MS) {
        Serial.printf("%s OFF\n", RELAY_NAMES[pulseRelay]);
        pulseRelay = -1;
        relayWrite(0x00, "pulse end");
        sweepIdleSinceMs = now;
    }
    if (sweepNext >= 0 && pulseRelay < 0 && now - sweepIdleSinceMs >= RELAY_SWEEP_GAP_MS) {
        if (sweepNext >= 8) {
            sweepNext = -1;
            Serial.println(F("Sweep done"));
        } else {
            relayPulseStart((uint8_t)sweepNext++);
        }
    }
}

/* ---------------- Onboard bus: PCF85063 RTC ---------------- */
/* Time registers 0x04-0x0A, BCD. Seconds bit 7 = OS (oscillator stopped). */

static uint8_t bcd(uint8_t value) { return (uint8_t)(((value / 10) << 4) | (value % 10)); }
static uint8_t unbcd(uint8_t value) { return (uint8_t)((value >> 4) * 10 + (value & 0x0F)); }

static bool rtcRead(char *out, size_t size, bool &oscStopped) {
    onboard.beginTransmission(PCF85063_ADDR);
    onboard.write(0x04);
    if (onboard.endTransmission(false) != 0) return false;
    if (onboard.requestFrom((uint8_t)PCF85063_ADDR, (uint8_t)7) != 7) return false;
    uint8_t r[7];
    for (int i = 0; i < 7; ++i) r[i] = onboard.read();
    oscStopped = (r[0] & 0x80) != 0;
    snprintf(out, size, "20%02u-%02u-%02u %02u:%02u:%02u", unbcd(r[6]), unbcd(r[5] & 0x1F),
             unbcd(r[3] & 0x3F), unbcd(r[2] & 0x3F), unbcd(r[1] & 0x7F), unbcd(r[0] & 0x7F));
    return true;
}

static void rtcSet(const char *text) {
    int y, mo, d, h, mi, s;
    if (sscanf(text, "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &s) != 6 || y < 2000 || y > 2099 ||
        mo < 1 || mo > 12 || d < 1 || d > 31 || h < 0 || h > 23 || mi < 0 || mi > 59 || s < 0 || s > 59) {
        Serial.println(F("B12 bad time: use settime YYYY-MM-DD HH:MM:SS"));
        return;
    }
    onboard.beginTransmission(PCF85063_ADDR);
    onboard.write(0x04);
    onboard.write(bcd((uint8_t)s));
    onboard.write(bcd((uint8_t)mi));
    onboard.write(bcd((uint8_t)h));
    onboard.write(bcd((uint8_t)d));
    onboard.write(0);  // weekday, not used
    onboard.write(bcd((uint8_t)mo));
    onboard.write(bcd((uint8_t)(y - 2000)));
    Serial.println(onboard.endTransmission() == 0 ? F("RTC set") : F("B04 RTC did not answer"));
}

/* ---------------- Sensor bus: TCA9548A mux ---------------- */

static void muxReset() {
    digitalWrite(MUX_RESET_PIN, LOW);
    delayMicroseconds(50);   // datasheet minimum is 6 ns
    digitalWrite(MUX_RESET_PIN, HIGH);
    delayMicroseconds(50);
    muxResets++;
}

/* Select one channel (0-7), or 0xFF for none. Does nothing while the mux is missing;
   printStatus() looks for it again every 2 s. */
static bool muxSelect(uint8_t channel) {
    if (!muxReady) return false;
    sensorBus.beginTransmission(TCA9548A_ADDR);
    sensorBus.write(channel > 7 ? 0x00 : (uint8_t)(1u << channel));
    if (sensorBus.endTransmission() == 0) return true;
    // One recovery attempt: a stuck channel can hold the bus; the reset opens every channel.
    muxReset();
    sensorBus.beginTransmission(TCA9548A_ADDR);
    sensorBus.write(channel > 7 ? 0x00 : (uint8_t)(1u << channel));
    muxReady = sensorBus.endTransmission() == 0;
    if (!muxReady) Serial.println(F("B14 mux write failed after a reset"));
    return muxReady;
}

static bool muxDetect();

static bool sensorHas(uint8_t address) {
    sensorBus.beginTransmission(address);
    return sensorBus.endTransmission() == 0;
}

static void scanSensorBus() {
    if (!sensorBusUp) {
        Serial.println(F("B10 sensor bus did not start"));
        return;
    }
    muxDetect();
    Serial.printf("Sensor bus SDA %d SCL %d, mux at 0x70: %s, main side:", SENSOR_SDA_PIN, SENSOR_SCL_PIN,
                  muxReady ? "yes" : "no");
    Serial.flush();  // if a probe below hangs, this line still reaches the log
    for (uint8_t a = 0x08; a < 0x78; ++a) if (sensorHas(a)) Serial.printf(" 0x%02X", a);
    Serial.println();
    if (!muxReady) {
        Serial.println(F("B13 TCA9548A not found at 0x70"));
        return;
    }
    for (uint8_t ch = 0; ch < 8; ++ch) {
        if (!muxSelect(ch)) return;
        Serial.printf("  channel %u:", ch);
        int count = 0;
        for (uint8_t a = 0x08; a < 0x78; ++a) {
            if (a == TCA9548A_ADDR) continue;
            if (sensorHas(a)) {
                Serial.printf(" 0x%02X", a);
                count++;
            }
        }
        // The SEN0343 answers at 0x00 (the general-call address), which a normal scan skips.
        if (ch == CH_PRESSURE && sensorHas(LWLP_ADDR)) {
            Serial.print(" 0x00");
            count++;
        }
        Serial.println(count ? "" : " none");
    }
    muxSelect(0xFF);
}

/* ---------------- SHT40 (common/sht_probe.h) ---------------- */

/* The probe code is shared with the host simulation. It sends only measure and serial
   commands and refuses every SHT4x heater command, and a failed read never changes the
   probe (an SHT3x measurement, 0x24 0x00, is a heater command on an SHT40). */
class SensorBusSht : public ShtBus {
public:
    bool write(uint8_t address, const uint8_t *data, uint8_t length) override {
        sensorBus.beginTransmission(address);
        if (length > 0) sensorBus.write(data, length);
        return sensorBus.endTransmission() == 0;
    }
    bool read(uint8_t address, uint8_t *data, uint8_t length) override {
        if (sensorBus.requestFrom(address, length) != length) return false;
        for (uint8_t i = 0; i < length; ++i) data[i] = (uint8_t)sensorBus.read();
        return true;
    }
    void waitMs(uint32_t ms) override { delay(ms); }
};

static SensorBusSht shtBus;
static ShtProbe probes[8];  // one per mux channel; each finds its chip kind once

struct HumidityReading {
    bool ok;
    const char *type;  // "SHT4x" or "none"
    uint8_t address;
    float rh, tempC;
};

static HumidityReading readHumidity(uint8_t channel) {
    HumidityReading r = {false, "none", 0, 0, 0};
    if (channel >= 8 || !muxSelect(channel)) return r;
    ShtProbe &probe = probes[channel];
    r.ok = probe.read(shtBus, r.rh, r.tempC);
    r.type = probe.kindName();
    r.address = probe.address();
    return r;
}

static void formatHumidity(char *buf, size_t size, const HumidityReading &r, const char *missingCode) {
    if (!r.ok) {
        snprintf(buf, size, "%s no answer", missingCode);
        return;
    }
    const float f = r.tempC * 1.8f + 32.0f;
    const float dew = dewPointC(r.tempC, r.rh) * 1.8f + 32.0f;  // common/probe_heat.h: (tempC, rh)
    snprintf(buf, size, "%.1f%% %.1fF dew %.0fF", r.rh, f, dew);
}

static void shtSerials() {
    const uint8_t channels[3] = {CH_TO_ENGINE, CH_FROM_ENGINE, CH_AMBIENT};
    const char *names[3] = {"To-Engine", "From-Engine", "Ambient"};
    for (int i = 0; i < 3; ++i) {
        const HumidityReading r = readHumidity(channels[i]);
        if (!r.ok) {
            Serial.printf("%s (channel %u): no answer\n", names[i], channels[i]);
            continue;
        }
        uint32_t serial = 0;
        const bool ok = muxSelect(channels[i]) && probes[channels[i]].readSerial(shtBus, serial);
        Serial.printf("%s (channel %u): %s at 0x%02X, serial %s%08lX\n", names[i], channels[i], r.type,
                      r.address, ok ? "" : "unread ", (unsigned long)serial);
    }
}

/* ---------------- ADS1115: chamber NTC ---------------- */

/* Single-shot read of AINx against GND, +/-4.096 V range (125 uV per count), 128 SPS. */
static bool adsReadVolts(uint8_t input, float &volts) {
    const uint16_t config = 0x8000 | (uint16_t)((4 + input) << 12) | 0x0200 | 0x0100 | 0x0080 | 0x0003;
    sensorBus.beginTransmission(ADS1115_ADDR);
    sensorBus.write(0x01);
    sensorBus.write((uint8_t)(config >> 8));
    sensorBus.write((uint8_t)config);
    if (sensorBus.endTransmission() != 0) return false;
    delay(10);  // one conversion at 128 SPS is 7.8 ms
    sensorBus.beginTransmission(ADS1115_ADDR);
    sensorBus.write(0x00);
    if (sensorBus.endTransmission(false) != 0) return false;
    if (sensorBus.requestFrom((uint8_t)ADS1115_ADDR, (uint8_t)2) != 2) return false;
    const int16_t raw = (int16_t)(((uint16_t)sensorBus.read() << 8) | sensorBus.read());
    volts = raw * 4.096f / 32768.0f;
    return true;
}

struct ChamberReading {
    int state;  // 0 ok, 1 ADS1115 missing, 2 out of range
    float tempC, ntcVolts, railVolts, ohms;
};

static ChamberReading readChamber() {
    ChamberReading c = {1, NAN, NAN, NAN, NAN};
    if (!muxSelect(CH_ADC)) return c;
    if (!adsReadVolts(0, c.ntcVolts) || !adsReadVolts(1, c.railVolts)) return c;
    c.state = 2;
    if (c.railVolts < 2.5f || c.ntcVolts <= 0.02f || c.ntcVolts >= c.railVolts - 0.02f) return c;
    const float ratio = c.ntcVolts / c.railVolts;               // NTC / (NTC + 10k), NTC on the low side
    c.ohms = NTC_SERIES_OHMS * ratio / (1.0f - ratio);
    const float invK = 1.0f / (NTC_T0_C + 273.15f) + logf(c.ohms / NTC_R0_OHMS) / NTC_BETA;
    c.tempC = 1.0f / invK - 273.15f;
    if (c.tempC < -20.0f || c.tempC > 150.0f) return c;
    c.state = 0;
    return c;
}

/* ---------------- SEN0343 (LWLP5000-5XD) vent pressure ---------------- */
/* Datasheet v1.0: write 0xAA 0x00 0x80 to start a conversion, wait 30 ms or more,
   then read 7 bytes: status, pressure (3 bytes, bits 23:10 used), temperature
   (3 bytes, bits 23:8 used). P = 1000 / 2^14 * P1 - 500 Pa; T = 125 / 2^16 * T1 - 40 C.
   Not checked against the DFRobot library yet. */

struct PressureReading {
    bool ok;
    uint8_t status;
    uint16_t raw;
    float pa, tempC;
};

static PressureReading readPressure() {
    PressureReading p = {false, 0, 0, NAN, NAN};
    if (!muxSelect(CH_PRESSURE)) return p;
    sensorBus.beginTransmission(LWLP_ADDR);
    sensorBus.write(0xAA);
    sensorBus.write(0x00);
    sensorBus.write(0x80);
    if (sensorBus.endTransmission() != 0) return p;
    delay(35);
    if (sensorBus.requestFrom((uint8_t)LWLP_ADDR, (uint8_t)7) != 7) return p;
    uint8_t d[7];
    for (int i = 0; i < 7; ++i) d[i] = sensorBus.read();
    p.status = d[0];
    const uint32_t pressure24 = ((uint32_t)d[1] << 16) | ((uint32_t)d[2] << 8) | d[3];
    const uint32_t temp24 = ((uint32_t)d[4] << 16) | ((uint32_t)d[5] << 8) | d[6];
    p.raw = (uint16_t)(pressure24 >> 10);
    p.pa = 1000.0f / 16384.0f * p.raw - 500.0f;
    p.tempC = 125.0f / 65536.0f * (float)(temp24 >> 8) - 40.0f;
    p.ok = true;
    return p;
}

/* About 10 readings a second for the given seconds, for the water-column check. */
static void streamPressure(uint32_t seconds) {
    Serial.printf("Pressure stream for %lu s\n", (unsigned long)seconds);
    const uint32_t end = millis() + seconds * 1000UL;
    while ((int32_t)(end - millis()) > 0) {
        const PressureReading p = readPressure();
        if (p.ok) {
            Serial.printf("P %lu ms %.2f Pa raw %u status 0x%02X\n", (unsigned long)millis(), p.pa, p.raw,
                          p.status);
        } else {
            Serial.println(F("B16 pressure sensor did not answer"));
        }
        relayUpdate();
        delay(60);
    }
    muxSelect(0xFF);
}

/* ---------------- Banner, status, commands ---------------- */

static const char *resetCause() {
    switch (esp_reset_reason()) {
        case ESP_RST_POWERON: return "power on";
        case ESP_RST_SW: return "software";
        case ESP_RST_PANIC: return "crash";
        case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: return "watchdog";
        case ESP_RST_BROWNOUT: return "brownout";
        case ESP_RST_EXT: return "reset pin";
        default: return "other";
    }
}

static void printBanner() {
    uint8_t mac[6] = {};
    esp_efuse_mac_get_default(mac);
    uint32_t jedec = 0;
    esp_flash_read_id(nullptr, &jedec);
    Serial.println(F("\n=== AeroSentry 8DI-8RO bring-up (I2C sensors) ==="));
    Serial.printf("Built %s %s. MAC %02X:%02X:%02X:%02X:%02X:%02X. Flash %lu MB. Reset cause: %s\n",
                  __DATE__, __TIME__, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
                  (unsigned long)((1UL << (jedec & 0xFF)) >> 20), resetCause());
    if (!tcaReady) {
        Serial.println(F("B01 TCA9554 not ready: relays never written"));
    } else {
        Serial.printf("TCA9554 power-up registers: config 0x%02X, output 0x%02X, pins 0x%02X; "
                      "now all outputs, off\n", bootConfig & 0xFF, bootOutput & 0xFF, bootInput & 0xFF);
    }
    Serial.print(F("Onboard bus:"));
    for (uint8_t a = 0x08; a < 0x78; ++a) if (onboardHas(a)) Serial.printf(" 0x%02X", a);
    Serial.println();
    char now[24];
    bool osc = false;
    if (rtcRead(now, sizeof(now), osc)) {
        Serial.printf("RTC %s%s\n", now, osc ? "  B05 oscillator stopped since last set: time not valid" : "");
    } else {
        Serial.println(F("B04 RTC did not answer at 0x51"));
    }
    Serial.printf("Sensor bus before start (pull-ups only): SDA %s, SCL %s; mux answered at boot: %s\n",
                  idleSdaPull ? "high" : "LOW", idleSclPull ? "high" : "LOW", muxAtBoot ? "yes" : "no");
    Serial.flush();
    scanSensorBus();
    shtSerials();
}

/* ---------------- RS485 link test responder ---------------- */
/* Answers the 4.3 panel build like a controller would, with real To/From humidity and
   the RTC time, so the link can be proven before any control exists. Every command is
   refused except STOP (accepted: there is nothing to stop). Nothing here moves a relay. */

static PanelLinkReader linkReader;
static uint32_t linkRequests = 0, linkCommands = 0;
static uint16_t linkLastCmdId = 0;
static uint8_t linkLastResult = PANEL_RESULT_NONE;
static char linkLastReason[80] = "";
static uint32_t linkLastRequestMs = 0;
static bool linkToOk = false, linkFromOk = false;
static float linkToRh = 0, linkFromRh = 0;

static void linkSend(uint8_t type, uint16_t seq, const void *payload, uint16_t length) {
    static uint8_t wire[PANEL_LINK_MAX_WIRE];
    const size_t n = panelLinkEncode(PANEL_LINK_VERSION, type, seq, payload, length, wire, sizeof(wire));
    if (n > 0) Serial1.write(wire, n);
}

static void linkStatus(uint16_t seq, bool versionBad) {
    PanelStatusMsg m = {};
    m.flags = (linkToOk ? PANEL_ST_TO_OK : 0) | (linkFromOk ? PANEL_ST_FROM_OK : 0) | PANEL_ST_CHIP_OK |
              (versionBad ? PANEL_ST_VERSION_BAD : 0);
    m.mode = 0;  // idle
    m.onMinutes = 3;
    m.offHours = 1;
    m.targetRH = 20;
    m.toRhCenti = linkToOk ? (int16_t)lroundf(linkToRh * 100.0f) : -1;
    m.fromRhCenti = linkFromOk ? (int16_t)lroundf(linkFromRh * 100.0f) : -1;
    m.chipCTimes10 = (int16_t)lroundf(temperatureRead() * 10.0f);
    char now[24] = "";
    bool osc = false;
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
    if (rtcRead(now, sizeof(now), osc) && sscanf(now, "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &s) == 6) {
        struct tm t = {};
        t.tm_year = y - 1900;
        t.tm_mon = mo - 1;
        t.tm_mday = d;
        t.tm_hour = h;
        t.tm_min = mi;
        t.tm_sec = s;
        m.epoch = (uint32_t)mktime(&t);
        snprintf(m.clockText, sizeof(m.clockText), "%02d:%02d  %02d/%02d/%04d", h, mi, mo, d, y);
    }
    m.lastCmdId = linkLastCmdId;
    m.lastResult = linkLastResult;
    panelLinkCopyText(m.statusText, sizeof(m.statusText), "LINK TEST: 8DI-8RO bring-up, no control");
    panelLinkCopyText(m.lastReason, sizeof(m.lastReason), linkLastReason);
    linkSend(PANEL_STATUS, seq, &m, sizeof(m));
}

static void linkCommand(const char *what, uint16_t id, bool accept) {
    if (id == 0 || id == linkLastCmdId) return;  // a resend: report the same result again
    linkCommands++;
    linkLastCmdId = id;
    linkLastResult = accept ? PANEL_RESULT_ACCEPTED : PANEL_RESULT_REFUSED;
    panelLinkCopyText(linkLastReason, sizeof(linkLastReason),
                      accept ? "" : "Link test: the bring-up does not control anything.");
    Serial.printf("Link: %s id %u %s\n", what, (unsigned)id, accept ? "accepted (nothing to do)" : "refused");
}

/* Answer only the newest request waiting: after a long blocking command (press) old
   requests are dropped instead of answered in a burst that would collide with new ones. */
static void linkService() {
    bool have = false;
    PanelFrame f;
    while (Serial1.available() > 0) {
        if (linkReader.feed((uint8_t)Serial1.read())) {
            f = linkReader.frame();
            if (f.type < PANEL_STATUS) have = true;
        }
    }
    if (!have) return;
    linkRequests++;
    linkLastRequestMs = millis();
    const bool versionBad = f.version != PANEL_LINK_VERSION;
    uint16_t id = 0;
    if (f.length >= 2) id = (uint16_t)(f.payload[0] | (f.payload[1] << 8));
    if (f.type == PANEL_STOP) linkCommand("STOP", id, true);
    else if (!versionBad && f.type == PANEL_START) linkCommand("START", id, false);
    else if (!versionBad && f.type == PANEL_SETTINGS) linkCommand("SETTINGS", id, false);
    else if (!versionBad && f.type == PANEL_ADMIN) linkCommand("ADMIN", id, false);
    linkStatus(f.seq, versionBad);
}

static void printHelp() {
    Serial.println(F("Commands: p N (pulse relay N=1-8 for 1 s), sweep, off, scan, serials,"));
    Serial.println(F("  press [seconds] (pressure stream, default 20), muxreset, time,"));
    Serial.println(F("  settime YYYY-MM-DD HH:MM:SS, banner, help"));
}

static bool muxDetect() {
    if (!sensorBusUp) return false;
    sensorBus.beginTransmission(TCA9548A_ADDR);
    sensorBus.write(0x00);
    muxReady = sensorBus.endTransmission() == 0;
    return muxReady;
}

static void printStatus() {
    if (!muxReady) muxDetect();
    const uint32_t start = millis();
    const HumidityReading to = readHumidity(CH_TO_ENGINE);
    const HumidityReading from = readHumidity(CH_FROM_ENGINE);
    linkToOk = to.ok;
    linkToRh = to.rh;
    linkFromOk = from.ok;
    linkFromRh = from.rh;
    const HumidityReading amb = readHumidity(CH_AMBIENT);
    const ChamberReading ch = readChamber();
    const PressureReading pr = readPressure();
    muxSelect(0xFF);
    const uint32_t busMs = millis() - start;

    char toText[48], fromText[48], ambText[48], chText[64], prText[48], now[24] = "";
    formatHumidity(toText, sizeof(toText), to, "B06");
    formatHumidity(fromText, sizeof(fromText), from, "B07");
    formatHumidity(ambText, sizeof(ambText), amb, "B15");
    if (ch.state == 0) {
        snprintf(chText, sizeof(chText), "%.1fF (%.0f ohm, %.3f of %.3f V)", ch.tempC * 1.8f + 32.0f, ch.ohms,
                 ch.ntcVolts, ch.railVolts);
    } else if (ch.state == 1) {
        snprintf(chText, sizeof(chText), "B17 ADS1115 no answer");
    } else {
        snprintf(chText, sizeof(chText), "B09 out of range (%.3f of %.3f V)", ch.ntcVolts, ch.railVolts);
    }
    if (pr.ok) snprintf(prText, sizeof(prText), "%.1f Pa (raw %u, status 0x%02X)", pr.pa, pr.raw, pr.status);
    else snprintf(prText, sizeof(prText), "B16 no answer");
    bool osc = false;
    if (!rtcRead(now, sizeof(now), osc)) snprintf(now, sizeof(now), "B04");
    const int out = tcaReady ? tcaRead(0x01) : -1;
    Serial.printf("%lu ms |%s To %s | From %s | Amb %s | chamber %s | press %s | bus %lu ms, mux resets %lu | "
                  "RTC %s%s | relays 0x%02X | link requests %lu commands %lu bad %lu%s\n",
                  (unsigned long)millis(), muxReady ? "" : " B13 mux missing |", toText, fromText, ambText, chText,
                  prText, (unsigned long)busMs,
                  (unsigned long)muxResets, now, osc ? " B05" : "", out & 0xFF, (unsigned long)linkRequests,
                  (unsigned long)linkCommands, (unsigned long)linkReader.badFrames(),
                  millis() - linkLastRequestMs < 2000UL ? "" : " (no panel)");
}

static void handleCommand(char *line) {
    while (*line == ' ') ++line;
    if (*line == '\0') return;
    if (line[0] == 'p' && line[1] == ' ') {
        const int n = atoi(line + 2);
        if (n < 1 || n > 8) Serial.println(F("B11 relay number must be 1-8"));
        else if (pulseRelay >= 0 || sweepNext >= 0) Serial.println(F("B11 a pulse or sweep is running: wait, or type off"));
        else relayPulseStart((uint8_t)(n - 1));
    } else if (strcmp(line, "sweep") == 0) {
        if (pulseRelay >= 0 || sweepNext >= 0) {
            Serial.println(F("B11 a pulse or sweep is running: wait, or type off"));
        } else {
            Serial.println(F("Sweep: RO1 to RO8, 1 s each, 1 s apart"));
            sweepNext = 0;
            sweepIdleSinceMs = millis() - RELAY_SWEEP_GAP_MS;
        }
    } else if (strcmp(line, "off") == 0) {
        relayAllOff("off command");
    } else if (strcmp(line, "scan") == 0) {
        scanSensorBus();
    } else if (strcmp(line, "serials") == 0) {
        shtSerials();
    } else if (strncmp(line, "press", 5) == 0) {
        const int seconds = atoi(line + 5);
        streamPressure(seconds > 0 && seconds <= 120 ? (uint32_t)seconds : 20UL);
    } else if (strcmp(line, "muxreset") == 0) {
        muxReset();
        Serial.println(F("Mux reset pulsed"));
    } else if (strcmp(line, "time") == 0) {
        char now[24];
        bool osc = false;
        if (rtcRead(now, sizeof(now), osc)) Serial.printf("RTC %s%s\n", now, osc ? "  B05 oscillator stopped" : "");
        else Serial.println(F("B04 RTC did not answer at 0x51"));
    } else if (strncmp(line, "settime ", 8) == 0) {
        rtcSet(line + 8);
    } else if (strcmp(line, "banner") == 0) {
        printBanner();
    } else if (strcmp(line, "help") == 0) {
        printHelp();
    } else {
        Serial.printf("Unknown command: %s\n", line);
        printHelp();
    }
}

static void readCommands() {
    static char line[64];
    static size_t used = 0;
    while (Serial.available() > 0) {
        const char c = (char)Serial.read();
        if (c == '\r' || c == '\n') {
            line[used] = '\0';
            used = 0;
            handleCommand(line);
        } else if (used < sizeof(line) - 1) {
            line[used++] = c;
        }
    }
}

void setup() {
    relaysOffAtBoot();  // relays first, before the USB console wait

    pinMode(MUX_RESET_PIN, OUTPUT);
    digitalWrite(MUX_RESET_PIN, HIGH);
    muxReset();
    muxResets = 0;
    // Idle levels with only the pull-ups (board and mux), before the driver owns the pins:
    // both should read high. Low = line held down (short, unpowered mux, swapped wire).
    pinMode(SENSOR_SDA_PIN, INPUT);
    pinMode(SENSOR_SCL_PIN, INPUT);
    delayMicroseconds(100);
    idleSdaPull = digitalRead(SENSOR_SDA_PIN);
    idleSclPull = digitalRead(SENSOR_SCL_PIN);
    sensorBusUp = sensorBus.begin(SENSOR_SDA_PIN, SENSOR_SCL_PIN, SENSOR_I2C_HZ);
    muxAtBoot = muxDetect();

    Serial1.setRxBufferSize(1024);
    Serial1.setTxBufferSize(1024);
    Serial1.begin(RS485_BAUD, SERIAL_8N1, RS485_RX_PIN, RS485_TX_PIN);

    Serial.begin(115200);
    const uint32_t waitStart = millis();
    while (!Serial && millis() - waitStart < 3000UL) delay(10);
    delay(200);
    printBanner();
    printHelp();
}

void loop() {
    linkService();
    readCommands();
    relayUpdate();
    static uint32_t lastStatus = 0;
    if (millis() - lastStatus >= STATUS_INTERVAL_MS) {
        lastStatus = millis();
        printStatus();
    }
    delay(5);
}
