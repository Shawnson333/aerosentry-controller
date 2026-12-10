---
applyTo: "nodes/**,bringup/**,common/**,include/config.h,include/board_8di8ro.h,src/relay.cpp,src/relay_tca9554.cpp,src/sensors_i2c.cpp,src/rtc_pcf85063.cpp,src/display.cpp"
---
# Hardware rules
- GPIO numbers mean different things per board: GPIO 3, 47 and 48 are LCD pins on the Waveshare 4.3 controller and sensor-node pins on the Heltec. Never move a pin define between the config files (`include/config.h`, `include/board_8di8ro.h`, `nodes/heltec-sensor/include/config.h`, `bringup/8di8ro/include/config.h`).
- Controller I2C: SDA 8, SCL 9 (100 kHz). Devices: XL9535 relays 0x21, DS3231M RTC 0x68, GT911 touch 0x5D or 0x14, CH422G 0x24 and 0x38. GPIO 4 is the GT911 INT, held low through touch reset (keep that order in `setup()`). GPIO 19/20 are native USB. LCD pins: `src/display.cpp`.
- The Waveshare CH422G answers at the relay board's address: never read the XL9535 back and trust it. The driver only writes (`src/relay.cpp`).
- Relay map: the `RELAY_BIT_*` defines in `include/config.h`. K1 is reported dead on three boards; no cycle drives K1, K7 or K8 (K7/K8 are 120 V AC). Both valves are switched together.
- HX711 and the RTC run on 3.3 V only.
- Current hardware work is the 8DI-8RO with the I2C sensor bus: `bringup/8di8ro`, plan in `docs/HARDWARE_MIGRATION_NOTES.md` (2026-12-04). All humidity sensors are SHT40.
- 8DI-8RO controller build (env `controller-8di8ro`, `-DAEROSENTRY_BOARD_8DI8RO`, 2026-12-10): pins, addresses and the relay map are in `include/board_8di8ro.h` (RO1 pump, RO2 heater, RO3 fan, RO4/RO5 valves, RO6 panel power on NC, RO7/RO8 AUX never driven). Onboard I2C 42/41: TCA9554 0x20 (powers up output 0xFF, all inputs: write output before config), PCF85063 0x51. Sensor bus 1/2 (Wire1) behind the TCA9548A 0x70, RESET GPIO 21. RS485 Serial1 TX 17 / RX 18 to the panel (env `panel-43`). Host sim: `tools/host_test.py --board 8di8ro`.
- `common/*.h` packet structs are shared by the controller, the sensor node and the radio bridge. Change them only with all three rebuilt and flashed together. The version is `AEROSENTRY_PACKET_VERSION` in `common/sensor_packet.h`.
- Stay on ESP-NOW channel 1. No Wi-Fi joins. Do not flash the stock MeshCore ESP-NOW bridge. Do not buy the USS-PSV00033 valve again.
