#pragma once

#include <stdint.h>

/* SHT4x / SHT3x humidity probe on an I2C bus. Shared by the 8DI-8RO firmware
   and the host simulation, so the heater guard below is tested on the PC.

   Heater guard (2026-12-09): on an SHT4x, 0x24 is a heater command (110 mW
   0.1 s, see probe_heat.h), and 0x24 0x00 is the SHT3x measurement. The old
   bring-up sent 0x24 0x00 whenever an SHT4x read failed once (a CRC error),
   which heated the probe. Now:
   - The chip kind is found once, with heater-free commands only: SHT4x serial
     (0x89) or measurement (0xFD), then SHT3x serial (0x37 0x80). 0x37 and 0x80
     are not SHT4x commands.
   - A SHT3x measurement is sent only to a chip that answered as an SHT3x.
   - A failed read (NACK, short read, CRC error) returns false and never changes
     the kind. Only a probe that stops answering its address is forgotten, so a
     swapped probe is found again the same safe way. */

/* The bus the probe sits on (the mux channel is already selected). */
class ShtBus {
public:
    virtual ~ShtBus() {}
    virtual bool write(uint8_t address, const uint8_t* data, uint8_t length) = 0;  // true on ACK; length 0 = ping
    virtual bool read(uint8_t address, uint8_t* data, uint8_t length) = 0;         // true when all bytes came back
    virtual void waitMs(uint32_t ms) = 0;
};

enum class ShtKind : uint8_t { NONE, SHT4X, SHT3X };

inline uint8_t shtCrc8(const uint8_t* data, int length) {
    uint8_t crc = 0xFF;
    for (int i = 0; i < length; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1);
    }
    return crc;
}

/* Send a command, wait, read two CRC-checked words. */
inline bool shtWords(ShtBus& bus, uint8_t address, const uint8_t* cmd, uint8_t cmdLength, uint32_t waitMs,
                     uint16_t& w0, uint16_t& w1) {
    if (!bus.write(address, cmd, cmdLength)) return false;
    bus.waitMs(waitMs);
    uint8_t d[6];
    if (!bus.read(address, d, 6)) return false;
    if (shtCrc8(d, 2) != d[2] || shtCrc8(d + 3, 2) != d[5]) return false;
    w0 = (uint16_t)((d[0] << 8) | d[1]);
    w1 = (uint16_t)((d[3] << 8) | d[4]);
    return true;
}

class ShtProbe {
public:
    ShtProbe() : _kind(ShtKind::NONE), _address(0) {}

    ShtKind kind() const { return _kind; }
    uint8_t address() const { return _address; }
    const char* kindName() const {
        return _kind == ShtKind::SHT4X ? "SHT4x" : _kind == ShtKind::SHT3X ? "SHT3x" : "none";
    }
    void forget() { _kind = ShtKind::NONE; _address = 0; }

    /* One measurement. False on any failure; the kind is kept unless the
       probe no longer answers its address. */
    bool read(ShtBus& bus, float& rh, float& tempC) {
        if (_kind == ShtKind::NONE && !detect(bus)) return false;
        uint16_t t = 0, h = 0;
        if (_kind == ShtKind::SHT4X) {
            static const uint8_t measure[1] = {0xFD};  // high precision, no heater
            if (shtWords(bus, _address, measure, 1, 10, t, h)) {
                rh = clampRh(-6.0f + 125.0f * h / 65535.0f);
                tempC = -45.0f + 175.0f * t / 65535.0f;
                return true;
            }
        } else {
            static const uint8_t measure[2] = {0x24, 0x00};  // high repeatability, no clock stretching
            if (shtWords(bus, _address, measure, 2, 16, t, h)) {
                rh = clampRh(100.0f * h / 65535.0f);
                tempC = -45.0f + 175.0f * t / 65535.0f;
                return true;
            }
        }
        if (!bus.write(_address, nullptr, 0)) forget();
        return false;
    }

    bool readSerial(ShtBus& bus, uint32_t& serial) {
        if (_kind == ShtKind::NONE && !detect(bus)) return false;
        uint16_t hi = 0, lo = 0;
        const bool ok = _kind == ShtKind::SHT4X ? shtWords(bus, _address, sht4xSerial(), 1, 10, hi, lo)
                                                : shtWords(bus, _address, sht3xSerial(), 2, 2, hi, lo);
        if (ok) serial = ((uint32_t)hi << 16) | lo;
        return ok;
    }

private:
    static const uint8_t* sht4xSerial() { static const uint8_t c[1] = {0x89}; return c; }
    static const uint8_t* sht3xSerial() { static const uint8_t c[2] = {0x37, 0x80}; return c; }

    static float clampRh(float rh) { return rh < 0.0f ? 0.0f : (rh > 100.0f ? 100.0f : rh); }

    bool detect(ShtBus& bus) {
        static const uint8_t sht4xMeasure[1] = {0xFD};
        static const uint8_t addresses[2] = {0x44, 0x45};
        for (uint8_t address : addresses) {
            if (!bus.write(address, nullptr, 0)) continue;  // nothing at this address
            uint16_t a = 0, b = 0;
            if (shtWords(bus, address, sht4xSerial(), 1, 10, a, b) ||
                shtWords(bus, address, sht4xMeasure, 1, 10, a, b)) {
                _kind = ShtKind::SHT4X;
                _address = address;
                return true;
            }
            if (shtWords(bus, address, sht3xSerial(), 2, 2, a, b)) {
                _kind = ShtKind::SHT3X;
                _address = address;
                return true;
            }
        }
        return false;  // unknown chip or a bad read: try again next time, never guess
    }

    ShtKind _kind;
    uint8_t _address;
};
