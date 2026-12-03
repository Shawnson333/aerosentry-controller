/* AeroSentry 8DI-8RO bring-up (2026-12-02). Serial only. No cycles, no radio.
   Run it with no loads connected. Relays only move on a typed command and every
   pulse ends on its own after RELAY_PULSE_MS.

   Boot: every relay is made an output driven off before anything else, after the
   TCA9554 power-up registers are read and kept for the banner. Then the banner
   (chip, MAC = USB serial number, flash size, reset cause), an onboard I2C scan,
   the RTC state, and a status line every 2 s: both probes, chamber NTC, vent
   pressure, RTC time and the relay register read-back.

   Codes B01-B12 are bring-up only (the controller's codes are S01-S29). */

#include <Arduino.h>
#include <Wire.h>
#include <HX711.h>
#include <esp_mac.h>
#include <esp_flash.h>
#include <driver/gpio.h>
#include <math.h>
#include "config.h"

static TwoWire &onboard = Wire;   // controller 0: TCA9554 + PCF85063
static TwoWire &probeBus = Wire1; // controller 1: To-Engine and From-Engine, re-pinned
static HX711 pressureScale;

static bool tcaReady = false;
static int onboardSda = -1, onboardScl = -1;
static int bootConfig = -1, bootOutput = -1, bootInput = -1;  // TCA9554 before our writes
static bool bootOffOk = false;
static uint8_t relayOut = 0x00;

static int8_t pulseRelay = -1;     // relay index being pulsed, -1 none
static uint32_t pulseStartMs = 0;
static int8_t sweepNext = -1;      // next relay in a sweep, -1 no sweep
static uint32_t sweepIdleSinceMs = 0;

static int8_t probeActive = -1;    // 0 To-Engine, 1 From-Engine, -1 none
static uint8_t toAddress = 0, fromAddress = 0;
static uint32_t pressureMisses = 0;

/* ---------------- TCA9554 relays ---------------- */
/* Registers: 0 input (pin levels), 1 output, 2 polarity, 3 config (1 = input).
   Power-up default: output 0xFF, config 0xFF (all inputs). The output register
   must be written 0x00 BEFORE the pins become outputs, or all eight relays
   would pull in at once. */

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

/* Waveshare's demo pins are SDA 42 / SCL 41; try the swapped order too. */
static bool findOnboardBus() {
    const int orders[2][2] = {{ONBOARD_SDA_PIN, ONBOARD_SCL_PIN}, {ONBOARD_SCL_PIN, ONBOARD_SDA_PIN}};
    for (const auto &pins : orders) {
        onboard.begin(pins[0], pins[1], 100000);
        if (onboardHas(TCA9554_ADDR)) {
            onboardSda = pins[0];
            onboardScl = pins[1];
            return true;
        }
        onboard.end();
    }
    onboard.begin(ONBOARD_SDA_PIN, ONBOARD_SCL_PIN, 100000);  // leave the expected pins up for the scan
    onboardSda = ONBOARD_SDA_PIN;
    onboardScl = ONBOARD_SCL_PIN;
    return false;
}

static void relaysOffAtBoot() {
    if (!findOnboardBus()) return;
    bootConfig = tcaRead(0x03);
    bootOutput = tcaRead(0x01);
    bootInput = tcaRead(0x00);
    bootOffOk = tcaWrite(0x01, 0x00) && tcaWrite(0x02, 0x00) && tcaWrite(0x03, 0x00);
    relayOut = 0x00;
    tcaReady = bootOffOk;
}

static void relayWrite(uint8_t mask, const char *why) {
    if (!tcaReady) {
        Serial.println(F("B01 TCA9554 not ready: no relay write made"));
        return;
    }
    const bool ok = tcaWrite(0x01, mask);
    relayOut = mask;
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

/* ---------------- PCF85063 RTC ---------------- */
/* Time registers 0x04-0x0A, BCD: seconds (bit 7 = OS, oscillator stopped since
   the flag was last cleared), minutes, hours (24 h), day, weekday, month, year. */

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

/* "YYYY-MM-DD HH:MM:SS". Writing the seconds register clears the OS flag. */
static void rtcSet(const char *text) {
    int y, mo, d, h, mi, s;
    if (sscanf(text, "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &s) != 6 || y < 2000 || y > 2099 ||
        mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || s > 59 || h < 0 || mi < 0 || s < 0) {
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
    if (onboard.endTransmission() != 0) {
        Serial.println(F("B04 RTC did not answer"));
        return;
    }
    Serial.println(F("RTC set"));
}

/* ---------------- Probe buses (shared I2C controller 1) ---------------- */
/* Wire1.end() does not unroute the old pins in the GPIO matrix: they would keep
   mirroring the controller's SDA/SCL, so the other probe would hear every
   command (heater commands included, once the full firmware sends them).
   gpio_reset_pin() puts each pin back to a plain GPIO with its output
   disconnected and the pull-up on. Reasoned from ESP-IDF 4.4, unverified. */

static void releasePins(int sda, int scl) {
    gpio_reset_pin((gpio_num_t)sda);
    gpio_reset_pin((gpio_num_t)scl);
}

static bool selectProbe(int8_t which) {
    if (probeActive == which) return true;
    if (probeActive >= 0) {
        probeBus.end();
        if (probeActive == 0) releasePins(TO_SDA_PIN, TO_SCL_PIN);
        else releasePins(FROM_SDA_PIN, FROM_SCL_PIN);
        probeActive = -1;
    }
    const bool ok = which == 0 ? probeBus.begin(TO_SDA_PIN, TO_SCL_PIN, PROBE_I2C_HZ)
                               : probeBus.begin(FROM_SDA_PIN, FROM_SCL_PIN, PROBE_I2C_HZ);
    if (ok) probeActive = which;
    else Serial.printf("B10 probe bus %s would not start\n", which == 0 ? "To-Engine" : "From-Engine");
    return ok;
}

static uint8_t crc8(const uint8_t *data, int length) {
    uint8_t crc = 0xFF;
    for (int i = 0; i < length; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x31) : (crc << 1);
        }
    }
    return crc;
}

/* One SHT40 command with a 6-byte answer, two CRC-checked words. */
static bool sht40Words(uint8_t command, uint32_t waitMs, uint8_t &found, uint16_t &w0, uint16_t &w1) {
    const uint8_t addresses[] = {0x44, 0x45};
    for (uint8_t address : addresses) {
        if (found != 0 && address != found) continue;
        probeBus.beginTransmission(address);
        probeBus.write(command);
        if (probeBus.endTransmission() != 0) continue;
        delay(waitMs);
        if (probeBus.requestFrom(address, (uint8_t)6) != 6) continue;
        uint8_t data[6];
        for (int i = 0; i < 6; ++i) data[i] = probeBus.read();
        if (crc8(data, 2) != data[2] || crc8(data + 3, 2) != data[5]) continue;
        w0 = ((uint16_t)data[0] << 8) | data[1];
        w1 = ((uint16_t)data[3] << 8) | data[4];
        found = address;
        return true;
    }
    return false;
}

static bool readProbe(int8_t which, float &rh, float &tempC) {
    if (!selectProbe(which)) return false;
    uint8_t &found = which == 0 ? toAddress : fromAddress;
    uint16_t rawT = 0, rawRh = 0;
    if (!sht40Words(0xFD, 10, found, rawT, rawRh)) return false;  // high precision, no heater
    tempC = -45.0f + 175.0f * ((float)rawT / 65535.0f);
    rh = constrain(-6.0f + 125.0f * ((float)rawRh / 65535.0f), 0.0f, 100.0f);
    return tempC >= -40.0f && tempC <= 125.0f;
}

/* Serial numbers: two different numbers prove the two buses reach two probes. */
static void probeSerials() {
    for (int8_t which = 0; which < 2; ++which) {
        const char *name = which == 0 ? "To-Engine" : "From-Engine";
        uint16_t hi = 0, lo = 0;
        if (selectProbe(which) && sht40Words(0x89, 10, which == 0 ? toAddress : fromAddress, hi, lo)) {
            Serial.printf("%s probe at 0x%02X serial %04X%04X\n", name,
                          which == 0 ? toAddress : fromAddress, hi, lo);
        } else {
            Serial.printf("%s %s probe did not answer\n", which == 0 ? "B06" : "B07", name);
        }
    }
}

static void scanProbeBus(int8_t which) {
    if (!selectProbe(which)) return;
    Serial.printf("%s bus:", which == 0 ? "To-Engine" : "From-Engine");
    int count = 0;
    for (uint8_t address = 0x08; address < 0x78; ++address) {
        probeBus.beginTransmission(address);
        if (probeBus.endTransmission() == 0) {
            Serial.printf(" 0x%02X", address);
            count++;
        }
    }
    Serial.println(count ? "" : " none");
}

static void scanOnboard() {
    Serial.printf("Onboard bus SDA %d SCL %d:", onboardSda, onboardScl);
    int count = 0;
    for (uint8_t address = 0x08; address < 0x78; ++address) {
        if (onboardHas(address)) {
            Serial.printf(" 0x%02X", address);
            count++;
        }
    }
    Serial.println(count ? "" : " none");
}

/* ---------------- Chamber NTC and vent pressure ---------------- */

static int chamberMv = -1, chamberSpread = -1;

/* Same divider and maths as the sensor node: 8 samples, trimmed mean. */
static bool readChamber(float &tempC) {
    const int n = 8;
    int s[n];
    int low = 4096, high = 0;
    for (int i = 0; i < n; ++i) {
        s[i] = analogReadMilliVolts(THERMISTOR_ADC_PIN);
        if (s[i] < low) low = s[i];
        if (s[i] > high) high = s[i];
        delay(2);
    }
    chamberSpread = high - low;
    long total = 0;
    for (int i = 0; i < n; ++i) total += s[i];
    total -= low + high;
    chamberMv = (int)(total / (n - 2));
    if (chamberSpread > NTC_MAX_SPREAD_MV || chamberMv < 80 || chamberMv > 3100) return false;
    const float volts = chamberMv / 1000.0f;
    const float ohms = NTC_SERIES_OHMS * (NTC_VCC - volts) / volts;
    if (ohms < 100.0f || ohms > 2000000.0f) return false;
    const float invK = 1.0f / (NTC_T0_C + 273.15f) + logf(ohms / NTC_R0_OHMS) / NTC_BETA;
    tempC = 1.0f / invK - 273.15f;
    return tempC >= -20.0f && tempC <= 150.0f;
}

static bool readPressure(int32_t &raw) {
    if (!pressureScale.wait_ready_timeout(PRESSURE_READY_TIMEOUT_MS, 1)) {
        pressureMisses++;
        return false;
    }
    raw = (int32_t)pressureScale.read();
    return true;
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
    Serial.println(F("\n=== AeroSentry 8DI-8RO bring-up ==="));
    Serial.printf("Built %s %s. %s rev %u, %u cores\n", __DATE__, __TIME__, ESP.getChipModel(),
                  ESP.getChipRevision(), ESP.getChipCores());
    Serial.printf("MAC %02X:%02X:%02X:%02X:%02X:%02X (native USB reports this as its serial number)\n",
                  mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    Serial.printf("Flash JEDEC 0x%06lX = %lu MB (this build uses 4 MB of it)\n", (unsigned long)jedec,
                  (unsigned long)((1UL << (jedec & 0xFF)) >> 20));
    Serial.printf("Reset cause: %s\n", resetCause());

    if (onboardSda < 0) {
        Serial.println(F("B01 TCA9554 not found on either pin order: relays never written"));
    } else if (!tcaReady) {
        Serial.printf("TCA9554 at 0x%02X on SDA %d SCL %d\n", TCA9554_ADDR, onboardSda, onboardScl);
        Serial.println(F("B02 TCA9554 write failed at boot: relay state unknown"));
    } else {
        Serial.printf("TCA9554 at 0x%02X on SDA %d SCL %d\n", TCA9554_ADDR, onboardSda, onboardScl);
        Serial.printf("Power-up registers before any write: config 0x%02X (1 = input), output 0x%02X, "
                      "pins 0x%02X\n", bootConfig & 0xFF, bootOutput & 0xFF, bootInput & 0xFF);
        Serial.println(F("All eight relays now outputs, driven off"));
    }
    scanOnboard();

    char now[24];
    bool osc = false;
    if (rtcRead(now, sizeof(now), osc)) {
        Serial.printf("RTC %s%s\n", now, osc ? "  B05 oscillator stopped since last set: time not valid" : "");
    } else {
        Serial.println(F("B04 RTC did not answer at 0x51"));
    }
    scanProbeBus(0);
    scanProbeBus(1);
    probeSerials();
    Serial.printf("HX711 DOUT %d SCK %d: %s\n", PRESSURE_DOUT_PIN, PRESSURE_SCK_PIN,
                  pressureScale.wait_ready_timeout(1000, 1) ? "ready" : "B08 not ready");
}

static void printHelp() {
    Serial.println(F("Commands: p N (pulse relay N=1-8 for 1 s), sweep (RO1-RO8 in turn), off,"));
    Serial.println(F("  scan, serials, time, settime YYYY-MM-DD HH:MM:SS, banner, help"));
}

static void printStatus() {
    const uint32_t start = millis();
    float toRh = 0, toC = 0, fromRh = 0, fromC = 0, chamberC = 0;
    const bool toOk = readProbe(0, toRh, toC);
    const bool fromOk = readProbe(1, fromRh, fromC);
    const uint32_t probeMs = millis() - start;
    const bool chamberOk = readChamber(chamberC);
    int32_t raw = 0;
    const bool pressOk = readPressure(raw);
    char now[24] = "B04";
    bool osc = false;
    if (!rtcRead(now, sizeof(now), osc)) snprintf(now, sizeof(now), "B04 no answer");
    const int out = tcaReady ? tcaRead(0x01) : -1;
    const int in = tcaReady ? tcaRead(0x00) : -1;

    char to[32], from[32], chamber[48], press[32];
    if (toOk) snprintf(to, sizeof(to), "%.2f%% %.2fC", toRh, toC);
    else snprintf(to, sizeof(to), "B06 no answer");
    if (fromOk) snprintf(from, sizeof(from), "%.2f%% %.2fC", fromRh, fromC);
    else snprintf(from, sizeof(from), "B07 no answer");
    if (chamberOk) snprintf(chamber, sizeof(chamber), "%.1fC %.1fF", chamberC, chamberC * 1.8f + 32.0f);
    else snprintf(chamber, sizeof(chamber), "B09 out of range");
    if (pressOk) snprintf(press, sizeof(press), "%ld", (long)raw);
    else snprintf(press, sizeof(press), "B08 not ready");
    Serial.printf("%lu ms | To %s | From %s | probes %lu ms | chamber %s (%d mV, spread %d) | "
                  "press %s (misses %lu) | RTC %s%s | relays out 0x%02X pins 0x%02X\n",
                  (unsigned long)millis(), to, from, (unsigned long)probeMs, chamber, chamberMv,
                  chamberSpread, press, (unsigned long)pressureMisses, now, osc ? " B05" : "",
                  out & 0xFF, in & 0xFF);
}

static void handleCommand(char *line) {
    while (*line == ' ') ++line;
    if (*line == '\0') return;
    if (line[0] == 'p' && line[1] == ' ') {
        const int n = atoi(line + 2);
        if (n < 1 || n > 8) {
            Serial.println(F("B11 relay number must be 1-8"));
        } else if (pulseRelay >= 0 || sweepNext >= 0) {
            Serial.println(F("B11 a pulse or sweep is running: wait, or type off"));
        } else {
            relayPulseStart((uint8_t)(n - 1));
        }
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
        scanOnboard();
        scanProbeBus(0);
        scanProbeBus(1);
    } else if (strcmp(line, "serials") == 0) {
        probeSerials();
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
    // Relays first, before the USB console wait.
    relaysOffAtBoot();

    // Probe pins to plain GPIO with pull-ups. This also takes GPIO 43 off UART0 TX,
    // so nothing printed to UART0 after boot reaches the From-Engine probe.
    releasePins(TO_SDA_PIN, TO_SCL_PIN);
    releasePins(FROM_SDA_PIN, FROM_SCL_PIN);

    pinMode(THERMISTOR_ADC_PIN, INPUT);
    analogReadResolution(12);
    analogSetPinAttenuation(THERMISTOR_ADC_PIN, ADC_11db);
    pressureScale.begin(PRESSURE_DOUT_PIN, PRESSURE_SCK_PIN);

    Serial.begin(115200);
    const uint32_t waitStart = millis();
    while (!Serial && millis() - waitStart < 3000UL) delay(10);
    delay(200);
    printBanner();
    printHelp();
}

void loop() {
    readCommands();
    relayUpdate();
    static uint32_t lastStatus = 0;
    if (millis() - lastStatus >= STATUS_INTERVAL_MS) {
        lastStatus = millis();
        printStatus();
    }
    delay(5);
}
