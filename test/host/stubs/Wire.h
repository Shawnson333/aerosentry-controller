/* Host-test I2C bus. The 4.3 build (test/host/fakes.cpp) emulates the XL9535 at
   XL9535_ADDR register by register (input, output, polarity, config; two-byte
   auto-increment), so the real relay driver can be tested at the register level.
   The 8DI-8RO build (test/host/fakes_8di8ro.cpp) emulates the TCA9554 and
   PCF85063 on Wire and the mux with its sensors on Wire1. */
#pragma once

#include <Arduino.h>

class TwoWire {
public:
    explicit TwoWire(int bus = 0) : _bus(bus) {}
    void begin(int sda = -1, int scl = -1, uint32_t frequency = 0) { (void)sda; (void)scl; (void)frequency; }
    void setClock(uint32_t) {}
    void setTimeOut(uint16_t) {}
    void end() {}
    void beginTransmission(uint8_t address);
    size_t write(uint8_t value);
    size_t write(const uint8_t* data, size_t length) {
        size_t n = 0;
        for (size_t i = 0; i < length; ++i) n += write(data[i]);
        return n;
    }
    uint8_t endTransmission(bool sendStop = true);
    uint8_t requestFrom(uint8_t address, uint8_t count);
    int available();
    int read();
    int bus() const { return _bus; }
private:
    int _bus;
};
extern TwoWire Wire;
extern TwoWire Wire1;  // 8DI-8RO build only

/* XL9535 register file: 0/1 input, 2/3 output, 4/5 polarity, 6/7 config.
   Input reads back the output level of pins configured as outputs. */
extern uint8_t hostXl9535[8];
extern bool hostXl9535Present;
/* The Waveshare CH422G also answers reads at 0x20-0x27; its bytes are ANDed
   into every read at the relay address (bench 2026-11-24: 0x26 0xFD). */
extern bool hostCh422Overlap;
extern uint8_t hostCh422Answer[2];
uint8_t hostRelayPort0();
