---
applyTo: "nodes/**,bringup/**,common/**,include/config.h,src/relay.cpp,src/display.cpp"
---
# Hardware rules
- GPIO numbers mean different things per board: GPIO 3, 47 and 48 are LCD pins on the Waveshare 4.3 controller and sensor-node pins on the Heltec. Never move a pin define between the config files (`include/config.h`, `nodes/heltec-sensor/include/config.h`, `bringup/8di8ro/include/config.h`).
- Controller I2C: SDA 8, SCL 9 (100 kHz). Devices: XL9535 relays 0x21, DS3231M RTC 0x68, GT911 touch 0x5D or 0x14, CH422G 0x24 and 0x38. GPIO 4 is the GT911 INT, held low through touch reset (keep that order in `setup()`). GPIO 19/20 are native USB. LCD pins: `src/display.cpp`.
- The Waveshare CH422G answers at the relay board's address: never read the XL9535 back and trust it. The driver only writes (`src/relay.cpp`).
- Relay map: the `RELAY_BIT_*` defines in `include/config.h`. K1 is reported dead on three boards; no cycle drives K1, K7 or K8 (K7/K8 are 120 V AC). Both valves are switched together.
- HX711 and the RTC run on 3.3 V only.
- Current hardware work is the 8DI-8RO with the I2C sensor bus: `bringup/8di8ro`, plan in `docs/HARDWARE_MIGRATION_NOTES.md` (2026-12-04). All humidity sensors are SHT40.
- `common/*.h` packet structs are shared by the controller, the sensor node and the radio bridge. Change them only with all three rebuilt and flashed together. The version is `AEROSENTRY_PACKET_VERSION` in `common/sensor_packet.h`.
- Stay on ESP-NOW channel 1. No Wi-Fi joins. Do not flash the stock MeshCore ESP-NOW bridge. Do not buy the USS-PSV00033 valve again.
