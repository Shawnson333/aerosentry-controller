/* ========================================================================
   RELAY DRIVER — TCA9554 on the 8DI-8RO (AEROSENTRY_BOARD_8DI8RO)

   Bits 0-7 = RO1-RO8, active high; the map is in include/board_8di8ro.h.
   Registers: 0 input (pin levels), 1 output, 2 polarity, 3 config (1 = input).
   The chip powers up with output 0xFF and every pin an input (bring-up
   2026-12-03), so begin() writes output 0x00 BEFORE the pins become outputs.

   Unlike the XL9535 on the 4.3 (whose reads the CH422G corrupts), this chip
   is alone at its address and reads back cleanly (bring-up, 2026-12-09/10).
   Every write is read back: output register and config. A NACK or a
   mismatch is retried once; a second failure latches faulted(), which the
   state machine turns into stop S23, and update() keeps writing all off
   until the chip confirms it. A once-a-second check catches a chip that
   reset on its own (pins back to inputs: every relay silently off).

   What this cannot see: a relay coil or contact that failed. The board has
   no contact feedback (heater no rise S19, over temperature S11 and the vent
   check S09 catch those by their effects).
   ======================================================================== */

#include "relay.h"
#include <Wire.h>

static const uint8_t TCA_OUTPUT = 0x01;
static const uint8_t TCA_POLARITY = 0x02;
static const uint8_t TCA_CONFIG = 0x03;

RelayDriver::RelayDriver()
    : _state(0x00), _panelCut(false), _initialized(false), _fault(false), _testActive(false), _testStartMs(0),
      _testMs(0), _testPort0(0), _lastVerifyMs(0) {}

static bool tcaWrite(uint8_t reg, uint8_t value) {
    Wire.beginTransmission((uint8_t)TCA9554_ADDR);
    Wire.write(reg);
    Wire.write(value);
    return Wire.endTransmission() == 0;
}

static int tcaRead(uint8_t reg) {
    Wire.beginTransmission((uint8_t)TCA9554_ADDR);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0) return -1;
    if (Wire.requestFrom((uint8_t)TCA9554_ADDR, (uint8_t)1) != 1) return -1;
    return Wire.read();
}

bool RelayDriver::begin() {
    Wire.beginTransmission((uint8_t)TCA9554_ADDR);
    if (Wire.endTransmission() != 0) {
        _initialized = false;
        Serial.println(F("TCA9554 not found at 0x20: relays not driven"));
        return false;
    }
    _state = 0x00;
    _panelCut = false;
    const bool ok = tcaWrite(TCA_OUTPUT, 0x00) && tcaWrite(TCA_POLARITY, 0x00) && tcaWrite(TCA_CONFIG, 0x00) &&
                    tcaRead(TCA_OUTPUT) == 0x00 && tcaRead(TCA_CONFIG) == 0x00;
    _initialized = ok;
    _fault = !ok;
    _verifiedOutputs = 0;
    _switchPending = false;
    _lastVerifyMs = millis();
    Serial.println(ok ? F("TCA9554 outputs OFF, all pins outputs") : F("TCA9554 init failed"));
    return ok;
}

uint8_t RelayDriver::wanted() const {
    if (_testActive) return _testPort0;
    return (uint8_t)((_state & RELAY_ALLOWED_MASK) | (_panelCut ? (1u << RELAY_BIT_PANEL_POWER) : 0u));
}

/* Write the outputs and read them back; one retry. False leaves the fault latched. */
bool RelayDriver::writeVerified(uint8_t value) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (tcaWrite(TCA_OUTPUT, value) && tcaRead(TCA_OUTPUT) == value && tcaRead(TCA_CONFIG) == 0x00) {
            if (value != _verifiedOutputs) {
                _verifiedOutputs = value;
                _lastSwitchMs = millis();
                _switchPending = true;
            }
            if (_fault) Serial.printf("TCA9554 outputs confirmed 0x%02X again\n", value);
            _fault = false;
            return true;
        }
        // A chip that reset on its own has every pin an input again: output first, then config.
        tcaWrite(TCA_OUTPUT, value);
        tcaWrite(TCA_CONFIG, 0x00);
    }
    if (!_fault) {
        Serial.printf("Relay driver fault: wrote 0x%02X, output reads %d, config reads %d\n", value,
                      tcaRead(TCA_OUTPUT), tcaRead(TCA_CONFIG));
    }
    _fault = true;
    return false;
}

void RelayDriver::applyState() {
    const uint8_t value = wanted();
    Serial.printf("TCA9554 out 0x%02X\n", value);
    writeVerified(value);
}

void RelayDriver::setChannel(uint8_t channel, bool on) {
    if (!_initialized) return;
    if (channel > 7) return;
    const uint8_t bit = (uint8_t)(1u << channel);
    if ((bit & RELAY_ALLOWED_MASK) == 0) return;
    const uint8_t before = _state;
    if (on) {
        _state |= bit;
    } else {
        _state &= (uint8_t)~bit;
    }
    // An Admin relay test pulse owns the outputs until it ends; update() restores _state then.
    if (_testActive || _state == before) return;
    applyState();
}

void RelayDriver::pumpOn()    { setChannel(RELAY_BIT_PUMP,   true); }
void RelayDriver::pumpOff()   { setChannel(RELAY_BIT_PUMP,   false); }
void RelayDriver::heaterOn()  { setChannel(RELAY_BIT_HEATER, true); }
void RelayDriver::heaterOff() { setChannel(RELAY_BIT_HEATER, false); }
void RelayDriver::fanOn()     { setChannel(RELAY_BIT_FAN,    true); }
void RelayDriver::fanOff()    { setChannel(RELAY_BIT_FAN,    false); }
void RelayDriver::valveToOn()   { setChannel(RELAY_BIT_VALVE_TO, true); }
void RelayDriver::valveToOff()  { setChannel(RELAY_BIT_VALVE_TO, false); }
void RelayDriver::valveFromOn() { setChannel(RELAY_BIT_VALVE_FROM, true); }
void RelayDriver::valveFromOff(){ setChannel(RELAY_BIT_VALVE_FROM, false); }

void RelayDriver::allOff() {
    if (!_initialized) return;
    _testActive = false;
    _state = 0x00;
    _panelCut = false;  // RO6 off = the panel powered (NC contact)
    applyState();
}

void RelayDriver::setPanelPowerCut(bool cut) {
    if (!_initialized || cut == _panelCut) return;
    _panelCut = cut;
    if (_testActive) return;
    applyState();
}

bool RelayDriver::testPulseStart(uint8_t port, uint8_t bit, uint32_t ms) {
    if (!_initialized || port != 0 || bit > 7 || _testActive) return false;
    _testActive = true;
    _testStartMs = millis();
    _testMs = ms;
    _testPort0 = (uint8_t)(1u << bit);
    Serial.printf("Relay test: RO%u on for %lu ms\n", (unsigned)(bit + 1), (unsigned long)ms);
    applyState();
    return true;
}

void RelayDriver::update() {
    if (!_initialized) return;
    const uint32_t now = millis();
    if (!recentlySwitched(now)) _switchPending = false;
    if (_testActive && now - _testStartMs >= _testMs) {
        _testActive = false;
        applyState();  // back to the cycle outputs (all off while idle)
        Serial.println(F("Relay test: pulse ended"));
        return;
    }
    // A latched fault: keep writing until the chip confirms, every RELAY_FAULT_RETRY_MS (a dead bus
    // must not eat every loop pass). Otherwise check the chip every RELAY_VERIFY_MS.
    if (now - _lastVerifyMs >= (_fault ? RELAY_FAULT_RETRY_MS : RELAY_VERIFY_MS)) {
        _lastVerifyMs = now;
        const uint8_t value = wanted();
        if (_fault || tcaRead(TCA_OUTPUT) != value || tcaRead(TCA_CONFIG) != 0x00) writeVerified(value);
    }
}

// Global instance
RelayDriver relay;
