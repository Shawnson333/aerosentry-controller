/* 8DI-8RO host fakes: the two I2C buses, register by register. See host_8di8ro.h. */

#include <Arduino.h>
#include <Wire.h>
#include <math.h>
#include "config.h"
#include "sht_probe.h"  // shtCrc8
#include "host_8di8ro.h"

TwoWire Wire(0);
TwoWire Wire1(1);
HostBoard8 hostBoard;

struct BusState {
    uint8_t address;
    uint8_t tx[16];
    size_t txLen;
    uint8_t rx[16];
    size_t rxLen, rxPos;
};
static BusState buses[2];
static uint8_t tcaPointer = 0;
static uint8_t pcfPointer = 0;
static uint8_t adsPointer = 0;

void hostBoardReset() {
    HostBoard8& b = hostBoard;
    b = HostBoard8();
    b.tca.reg[0] = 0xFF;
    b.tca.reg[1] = 0xFF;  // power-up: output 0xFF...
    b.tca.reg[2] = 0x00;
    b.tca.reg[3] = 0xFF;  // ...and every pin an input, so nothing is driven (bring-up 2026-12-03)
    b.tca.present = true;
    b.tca.stuckOutput = -1;
    b.pcfPresent = true;
    b.muxPresent = true;
    for (int i = 0; i < 3; ++i) {
        b.sht[i].present = true;
        b.sht[i].rh = i == 2 ? 50.0f : 30.0f;
        b.sht[i].tempC = i == 2 ? 20.0f : 25.0f;
    }
    b.lwlpPresent = true;
    b.adsPresent = true;
    b.chamberC = 21.0f;
    b.railV = 3.30f;
    tcaPointer = pcfPointer = adsPointer = 0;
}

uint8_t hostRelayOutputs() { return (uint8_t)(hostBoard.tca.reg[1] & (uint8_t)~hostBoard.tca.reg[3]); }

/* ---------- onboard bus: TCA9554, PCF85063 ---------- */

static uint8_t onboardWrite(uint8_t address, const uint8_t* tx, size_t len) {
    HostTca9554& t = hostBoard.tca;
    if (address == TCA9554_ADDR) {
        if (!t.present) return 2;
        if (len == 0) return 0;
        tcaPointer = tx[0] & 0x03;
        if (len >= 2) {
            if (t.nackWrites) return 3;
            if (tcaPointer != 0) t.reg[tcaPointer] = tx[1];
            if (t.stuckOutput >= 0) t.reg[1] = (uint8_t)t.stuckOutput;
            t.writes++;
        }
        t.reg[0] = (uint8_t)((t.reg[1] & ~t.reg[3]) | t.reg[3]);
        t.drivenEver |= hostRelayOutputs();
        return 0;
    }
    if (address == PCF85063_ADDR) {
        if (!hostBoard.pcfPresent) return 2;
        if (len == 0) return 0;
        pcfPointer = tx[0];
        for (size_t i = 1; i < len; ++i) {
            if (pcfPointer < sizeof(hostBoard.pcf)) hostBoard.pcf[pcfPointer] = tx[i];
            pcfPointer++;
        }
        return 0;
    }
    return 2;
}

static size_t onboardRead(uint8_t address, uint8_t* rx, size_t count) {
    if (address == TCA9554_ADDR && hostBoard.tca.present) {
        for (size_t i = 0; i < count; ++i) rx[i] = hostBoard.tca.reg[tcaPointer];
        return count;
    }
    if (address == PCF85063_ADDR && hostBoard.pcfPresent) {
        for (size_t i = 0; i < count; ++i) {
            rx[i] = pcfPointer < sizeof(hostBoard.pcf) ? hostBoard.pcf[pcfPointer] : 0;
            pcfPointer++;
        }
        return count;
    }
    return 0;
}

/* ---------- sensor bus: mux and the sensors behind it ---------- */

/* The one open channel, or -1 (none, or more than one: a real bus would see a conflict). */
static int openChannel() {
    const uint8_t m = hostBoard.muxMask;
    if (m == 0 || (m & (m - 1)) != 0) return -1;
    int ch = 0;
    while (((m >> ch) & 1) == 0) ch++;
    return ch;
}

static HostSht40* shtAt(uint8_t address) {
    const int ch = openChannel();
    if (address != 0x44 || ch < 0 || ch > 2 || !hostBoard.sht[ch].present) return nullptr;
    return &hostBoard.sht[ch];
}

static uint8_t sensorWrite(uint8_t address, const uint8_t* tx, size_t len) {
    HostBoard8& b = hostBoard;
    b.sensorBusTransactions++;
    if (!b.muxPresent) return 2;  // a dead mux holds every channel closed
    if (address == TCA9548A_ADDR) {
        if (len >= 1) b.muxMask = tx[len - 1];
        return 0;
    }
    const int ch = openChannel();
    if (HostSht40* s = shtAt(address)) {
        if ((int32_t)(hostNowMs - s->heaterUntilMs) < 0) return 2;  // busy heating: NACK
        if (len == 0) return 0;
        const uint8_t cmd = tx[0];
        if (shtIsHeaterCommand(cmd)) {
            s->heaterCommands++;
            s->lastHeaterCommand = cmd;
            s->pending = false;
            const bool long1s = cmd == 0x39 || cmd == 0x2F || cmd == 0x1E;
            s->heaterUntilMs = hostNowMs + (long1s ? 1100UL : 110UL);
            return 0;
        }
        s->pending = cmd == 0xFD || cmd == 0x89;
        s->pendingSerial = cmd == 0x89;
        s->commandMs = hostNowMs;
        return 0;
    }
    if (address == LWLP_ADDR && ch == CH_PRESSURE && b.lwlpPresent) {
        if (len == 3 && tx[0] == 0xAA && tx[1] == 0x00 && tx[2] == 0x80) {
            b.lwlpPending = true;
            b.lwlpCommandMs = hostNowMs;
        }
        return 0;
    }
    if (address == ADS1115_ADDR && ch == CH_ADC && b.adsPresent) {
        if (len >= 1) adsPointer = tx[0] & 0x03;
        if (len == 3 && adsPointer == 0x01) {
            const uint16_t config = (uint16_t)((tx[1] << 8) | tx[2]);
            b.adsInput = (int)((config >> 12) & 0x07) - 4;
            b.adsStartMs = hostNowMs;
        }
        return 0;
    }
    return 2;
}

static void putWord(uint8_t* out, uint16_t word) {
    out[0] = (uint8_t)(word >> 8);
    out[1] = (uint8_t)word;
    out[2] = shtCrc8(out, 2);
}

static float ntcVolts() {
    const float tK = hostBoard.chamberC + 273.15f;
    const float ohms = NTC_R0_OHMS * expf(NTC_BETA * (1.0f / tK - 1.0f / (NTC_T0_C + 273.15f)));
    return hostBoard.railV * ohms / (ohms + NTC_SERIES_OHMS);
}

static size_t sensorRead(uint8_t address, uint8_t* rx, size_t count) {
    HostBoard8& b = hostBoard;
    b.sensorBusTransactions++;
    if (!b.muxPresent) return 0;
    if (address == TCA9548A_ADDR) {
        rx[0] = b.muxMask;
        return 1;
    }
    const int ch = openChannel();
    if (HostSht40* s = shtAt(address)) {
        if ((int32_t)(hostNowMs - s->heaterUntilMs) < 0 || !s->pending || count != 6) return 0;
        if (hostNowMs - s->commandMs < 9) {  // 0xFD takes up to 8.3 ms: the chip NACKs before that
            b.earlyReads++;
            return 0;
        }
        s->pending = false;
        if (s->pendingSerial) {
            putWord(rx, 0x1223);
            putWord(rx + 3, 0x353A);
            return 6;
        }
        const float rh = s->rh < 0.0f ? 0.0f : (s->rh > 100.0f ? 100.0f : s->rh);
        putWord(rx, (uint16_t)lroundf((s->tempC + 45.0f) / 175.0f * 65535.0f));
        putWord(rx + 3, (uint16_t)lroundf((rh + 6.0f) / 125.0f * 65535.0f));
        return 6;
    }
    if (address == LWLP_ADDR && ch == CH_PRESSURE && b.lwlpPresent) {
        if (!b.lwlpPending || count != 7) return 0;
        if (hostNowMs - b.lwlpCommandMs < 30) {
            b.earlyReads++;
            return 0;
        }
        b.lwlpPending = false;
        long raw = lroundf((b.pressurePa + 500.0f) * 16384.0f / 1000.0f);
        if (raw < 0) raw = 0;
        if (raw > 16383) raw = 16383;  // the sensor's full scale
        const uint32_t p24 = (uint32_t)raw << 10;
        const uint32_t t24 = (uint32_t)lroundf((25.0f + 40.0f) * 65536.0f / 125.0f) << 8;
        rx[0] = 0x00;
        rx[1] = (uint8_t)(p24 >> 16);
        rx[2] = (uint8_t)(p24 >> 8);
        rx[3] = (uint8_t)p24;
        rx[4] = (uint8_t)(t24 >> 16);
        rx[5] = (uint8_t)(t24 >> 8);
        rx[6] = (uint8_t)t24;
        return 7;
    }
    if (address == ADS1115_ADDR && ch == CH_ADC && b.adsPresent && count == 2 && adsPointer == 0x00) {
        if (hostNowMs - b.adsStartMs < 8) b.earlyReads++;  // 128 SPS: 7.8 ms (the real chip gives the old value)
        const float volts = b.adsInput == 0 ? ntcVolts() : b.adsInput == 1 ? b.railV : 0.0f;
        const int16_t raw = (int16_t)lroundf(volts / 4.096f * 32768.0f);
        rx[0] = (uint8_t)((uint16_t)raw >> 8);
        rx[1] = (uint8_t)raw;
        return 2;
    }
    return 0;
}

/* ---------- TwoWire on both buses ---------- */

void TwoWire::beginTransmission(uint8_t address) {
    BusState& s = buses[_bus & 1];
    s.address = address;
    s.txLen = 0;
}

size_t TwoWire::write(uint8_t value) {
    BusState& s = buses[_bus & 1];
    if (s.txLen < sizeof(s.tx)) s.tx[s.txLen++] = value;
    return 1;
}

uint8_t TwoWire::endTransmission(bool) {
    BusState& s = buses[_bus & 1];
    return _bus == 0 ? onboardWrite(s.address, s.tx, s.txLen) : sensorWrite(s.address, s.tx, s.txLen);
}

uint8_t TwoWire::requestFrom(uint8_t address, uint8_t count) {
    BusState& s = buses[_bus & 1];
    s.rxPos = 0;
    const size_t want = count < sizeof(s.rx) ? count : sizeof(s.rx);
    s.rxLen = _bus == 0 ? onboardRead(address, s.rx, want) : sensorRead(address, s.rx, want);
    return (uint8_t)s.rxLen;
}

int TwoWire::available() {
    const BusState& s = buses[_bus & 1];
    return (int)(s.rxLen - s.rxPos);
}

int TwoWire::read() {
    BusState& s = buses[_bus & 1];
    return s.rxPos < s.rxLen ? s.rx[s.rxPos++] : -1;
}
