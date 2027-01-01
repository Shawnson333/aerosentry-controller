#ifndef RELAY_H
#define RELAY_H

#include <Arduino.h>
#include "config.h"

#ifdef AEROSENTRY_BOARD_8DI8RO
/* ========================================================================
   RELAY DRIVER — TCA9554 on the 8DI-8RO (src/relay_tca9554.cpp)
   RO1 pump, RO2 heater, RO3 fan, RO4/RO5 the two valves (setChannel), RO6
   panel power on its NC contact (setPanelPowerCut, src/panel_power.cpp only),
   RO7 Engine Heat (src/engine_heat.cpp), RO8 AUX never driven. Map: include/board_8di8ro.h.
   ======================================================================== */

class RelayDriver {
public:
    RelayDriver();

    /* Outputs 0x00, then every pin an output; read back. True on success. */
    bool begin();
    bool isReady() const { return _initialized; }

    /* channel is a bit (RO1 = 0). Bits outside RELAY_ALLOWED_MASK are ignored. */
    void setChannel(uint8_t channel, bool on);

    void pumpOn();
    void pumpOff();
    void heaterOn();
    void heaterOff();
    void fanOn();
    void fanOff();
    void valveToOn();
    void valveToOff();
    void valveFromOn();
    void valveFromOff();

    /* Everything off, RO6 included (= panel powered); ends a test pulse. */
    void allOff();

    /* RO6: true cuts the panel's 12 V (NC contact). */
    void setPanelPowerCut(bool cut);

    /* One relay on for ms, then the cycle outputs again (Admin relay test, idle only). */
    bool testPulseStart(uint8_t port, uint8_t bit, uint32_t ms);
    bool testActive() const { return _testActive; }

    /* What the firmware is driving right now (bit 0 = RO1), test pulse included. */
    uint8_t commandedPort0() const { return wanted(); }
    bool recentlySwitched(uint32_t now) const {
        return _switchPending && now - _lastSwitchMs < SHT_RELAY_QUIET_MS;
    }
    uint8_t commandedPort1() const { return 0x00; }

    /* Ends a test pulse, checks the chip every RELAY_VERIFY_MS, retries after a fault. Call every loop. */
    void update();

    /* The chip did not take or hold the outputs twice in a row (stop S23). Clears once it confirms again. */
    bool faulted() const { return _fault; }

private:
    uint8_t _state;     // cycle outputs (RELAY_ALLOWED_MASK bits)
    bool _panelCut;     // RO6
    bool _initialized;
    bool _fault;
    bool _testActive;
    uint32_t _testStartMs;
    uint32_t _testMs;
    uint8_t _testPort0;
    uint32_t _lastVerifyMs;
    uint8_t _verifiedOutputs = 0;
    uint32_t _lastSwitchMs = 0;
    bool _switchPending = false;

    uint8_t wanted() const;
    bool writeVerified(uint8_t value);
    void applyState();
};

#else
/* ========================================================================
   RELAY DRIVER — XL9535 8-channel I2C expander
   K2 pump, K3 heater, K4 case fan, K5/K6 the two recharge valves.
   K1, K7, K8 are aux outputs and are enabled in the driver mask, but no
   cycle drives them. K1 has been reported dead on three boards with no
   known software cause; Admin > Relay test checks it on the bench.
   ======================================================================== */

class RelayDriver {
public:
    RelayDriver();

    /* Initialize I2C and set all relays OFF. Returns true on success. */
    bool begin();
    bool isReady() const { return _initialized; }

    /* channel is a port-0 bit. Bits outside RELAY_ALLOWED_MASK are ignored. */
    void setChannel(uint8_t channel, bool on);

    /* Convenience helpers */
    void pumpOn();
    void pumpOff();
    void heaterOn();
    void heaterOff();
    void fanOn();
    void fanOff();
    void valveToOn();
    void valveToOff();
    void valveFromOn();
    void valveFromOff();

    /* Emergency stop: turn everything OFF (also ends a relay test pulse) */
    void allOff();

    /* Bench diagnostic for the K1 investigation (2026-11-24). Drives ONE pin
       of either port (port 0 or 1, bit 0-7) high for ms, then restores the
       cycle outputs. Bypasses RELAY_ALLOWED_MASK on purpose so P0.0 (K1) and
       every P1 pin can be checked. The caller must only use it while idle;
       starts are refused while a pulse is active. */
    bool testPulseStart(uint8_t port, uint8_t bit, uint32_t ms);
    bool testActive() const { return _testActive; }

    /* What the firmware is driving right now, port 0 and port 1, including a
       test pulse. Use this, not a register read, to show relay states: on the
       Waveshare bus a register read at XL9535_ADDR comes back ANDed with the
       CH422G's answer (see readbackTest), so read-back bits are not reliable. */
    uint8_t commandedPort0() const { return _testActive ? _testPort0 : _state; }
    uint8_t commandedPort1() const { return _testActive ? _testPort1 : 0x00; }
    /* Ends a test pulse when its time is up. Call every loop. */
    void update();

    /* The 8DI-8RO driver reports a relay chip fault here (stop S23); this driver only writes and
       cannot see one (the CH422G corrupts its reads). */
    bool faulted() const { return false; }

    /* Read one register pair: 0x00 input (actual pin levels), 0x02 output,
       0x04 polarity, 0x06 config (0 = output). */
    bool readPair(uint8_t reg, uint8_t &port0, uint8_t &port1);

    /* True register pair despite the CH422G overlap (2026-11-24). The overlap
       masks the FIRST byte of a read with 0x26 and the SECOND with 0xFD, by
       position. Reading the pair twice, starting at port 0 and then at port 1
       (the XL9535 pointer toggles within a pair), puts each port in both
       positions; OR-ing the two reads gives every bit back. readbackTest()
       checks that this recovers what was written. */
    bool readPairTrue(uint8_t reg, uint8_t &port0, uint8_t &port1);

    /* List the 7-bit addresses that ACK on the shared I2C bus, runs joined:
       "0x20-0x27 0x30-0x3F 0x5D 0x68". Takes about 30 ms. */
    static void scanBus(char *out, size_t size);

    /* Read-back check (2026-11-24): write test patterns to the polarity
       register (it only changes how INPUT pins read, never the outputs) and
       read them back, plainly and with readPairTrue(). Restores polarity
       0x00 0x00. Returns true when readPairTrue() recovered every pattern,
       which proves the writes (including bit 0, K1) reach the XL9535 intact.
       report shows both reads for each pattern. */
    bool readbackTest(char *report, size_t size);

private:
    uint8_t _addr;
    uint8_t _state;   // Bit mask of which relays are ON
    bool _initialized;
    bool _testActive;
    uint32_t _testStartMs;
    uint32_t _testMs;
    uint8_t _testPort0;
    uint8_t _testPort1;

    bool writePairChecked(uint8_t reg, uint8_t port0, uint8_t port1);
    void applyState();
};
#endif  // AEROSENTRY_BOARD_8DI8RO

extern RelayDriver relay;

#endif // RELAY_H