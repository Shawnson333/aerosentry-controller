#pragma once

#include <stdint.h>

/* SHT40 humidity probe on an I2C bus. Shared by the 8DI-8RO firmware and the
   host simulation, so the heater guard below is tested on the PC.
   Every humidity sensor is an SHT40 (user, 2026-12-09); the SHT31 path was removed.

   Heater guard (2026-12-09): the SHT4x heater commands are 0x39, 0x32, 0x2F,
   0x24, 0x1E and 0x15 (see probe_heat.h). The old bring-up sent the SHT3x
   measurement 0x24 0x00 after a failed read (a CRC error), which an SHT4x takes
   as a 110 mW heater command, so one bad read heated the probe. Now:
   - Only measure (0xFD) and serial (0x89) are ever sent. shtWords() refuses
     every heater command, so a later edit cannot send one from this code. Drying
     a probe is the sensor node's ProbeHeater, never this path.
   - A failed read (NACK, short read, CRC error) returns false and changes
     nothing. Only a probe that stops answering its address is forgotten, and it
     is found again the same safe way. */

/* The bus the probe sits on (the mux channel is already selected). */
class ShtBus {
public:
    virtual ~ShtBus() {}
    virtual bool write(uint8_t address, const uint8_t* data, uint8_t length) = 0;  // true on ACK; length 0 = ping
    virtual bool read(uint8_t address, uint8_t* data, uint8_t length) = 0;         // true when all bytes came back
    virtual void waitMs(uint32_t ms) = 0;
};

enum class ShtKind : uint8_t { NONE, SHT4X };

inline uint8_t shtCrc8(const uint8_t* data, int length) {
    uint8_t crc = 0xFF;
    for (int i = 0; i < length; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1);
    }
    return crc;
}

/* SHT4x heater commands (datasheet 4.9). Never sent from here. */
inline bool shtIsHeaterCommand(uint8_t command) {
    return command == 0x39 || command == 0x32 || command == 0x2F || command == 0x24 || command == 0x1E ||
           command == 0x15;
}

/* Send a command, wait, read two CRC-checked words. A heater command is refused (false, nothing sent). */
inline bool shtWords(ShtBus& bus, uint8_t address, const uint8_t* cmd, uint8_t cmdLength, uint32_t waitMs,
                     uint16_t& w0, uint16_t& w1) {
    if (cmdLength == 0 || shtIsHeaterCommand(cmd[0])) return false;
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
    const char* kindName() const { return _kind == ShtKind::SHT4X ? "SHT4x" : "none"; }
    void forget() { _kind = ShtKind::NONE; _address = 0; }

    /* One measurement (0xFD: high precision, no heater). False on any failure; the probe is kept
       unless it no longer answers its address. */
    bool read(ShtBus& bus, float& rh, float& tempC) {
        if (_kind == ShtKind::NONE && !detect(bus)) return false;
        static const uint8_t measure[1] = {0xFD};
        uint16_t t = 0, h = 0;
        if (shtWords(bus, _address, measure, 1, 10, t, h)) {
            rh = clampRh(-6.0f + 125.0f * h / 65535.0f);
            tempC = -45.0f + 175.0f * t / 65535.0f;
            return true;
        }
        if (!bus.write(_address, nullptr, 0)) forget();
        return false;
    }

    bool readSerial(ShtBus& bus, uint32_t& serial) {
        if (_kind == ShtKind::NONE && !detect(bus)) return false;
        uint16_t hi = 0, lo = 0;
        if (!shtWords(bus, _address, serialCommand(), 1, 10, hi, lo)) return false;
        serial = ((uint32_t)hi << 16) | lo;
        return true;
    }

    /* read() in two halves for a loop that must not wait (8DI-8RO, 2026-12-10): start() sends the
       measure command (0xFD, the only command it can send); collect(), SHT_MEASURE_MS or more later,
       reads and checks the answer. Same rules as read(): a failure changes nothing unless the probe
       no longer answers its address. Finding the probe the first time still waits (detect()). */
    bool start(ShtBus& bus) {
        if (_kind == ShtKind::NONE && !detect(bus)) return false;
        static const uint8_t measure[1] = {0xFD};
        if (bus.write(_address, measure, 1)) return true;
        if (!bus.write(_address, nullptr, 0)) forget();
        return false;
    }

    bool collect(ShtBus& bus, float& rh, float& tempC) {
        if (_kind == ShtKind::NONE) return false;
        uint8_t d[6];
        if (bus.read(_address, d, 6) && shtCrc8(d, 2) == d[2] && shtCrc8(d + 3, 2) == d[5]) {
            const uint16_t t = (uint16_t)((d[0] << 8) | d[1]);
            const uint16_t h = (uint16_t)((d[3] << 8) | d[4]);
            rh = clampRh(-6.0f + 125.0f * h / 65535.0f);
            tempC = -45.0f + 175.0f * t / 65535.0f;
            return true;
        }
        if (!bus.write(_address, nullptr, 0)) forget();
        return false;
    }

private:
    static const uint8_t* serialCommand() { static const uint8_t c[1] = {0x89}; return c; }
    static float clampRh(float rh) { return rh < 0.0f ? 0.0f : (rh > 100.0f ? 100.0f : rh); }

    bool detect(ShtBus& bus) {
        static const uint8_t measure[1] = {0xFD};
        static const uint8_t addresses[2] = {0x44, 0x45};
        for (uint8_t address : addresses) {
            if (!bus.write(address, nullptr, 0)) continue;  // nothing at this address
            uint16_t a = 0, b = 0;
            if (shtWords(bus, address, serialCommand(), 1, 10, a, b) || shtWords(bus, address, measure, 1, 10, a, b)) {
                _kind = ShtKind::SHT4X;
                _address = address;
                return true;
            }
        }
        return false;  // a bad read or an unknown chip: try again next time, never guess
    }

    ShtKind _kind;
    uint8_t _address;
};
