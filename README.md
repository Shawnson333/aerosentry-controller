# AeroSentry Controller

Hangar-based aircraft-engine dehumidifier controller. Firmware version `1.0.0-beta.1` (`FIRMWARE_VERSION` in
`include/config.h`).

Start here: `NEXT_SESSION.md` (current state), `.github/copilot-instructions.md` (rules), `docs/HANDOFF.md` (design
history), `docs/BENCH_TEST_CHECKLIST.md` (what still has to be proven on the
hardware), `docs/ERROR_CODES.md` (every stop code), `docs/PROJECT_NOTES.md` (dated engineering log).

## Hardware

- **Controller:** Waveshare ESP32-S3 4.3-inch Touch LCD **Type B**, 800x480, ST7262 RGB panel, GT911 touch,
  LVGL 8.3.11. The root PlatformIO project.
- **I2C (GPIO 8 SDA / 9 SCL, 100 kHz):** XL9535 relays 0x21, DS3231M RTC 0x68 (3.3 V only), GT911 0x5D,
  CH422G 0x24/0x38. Boot prints every address that answers.
- **Sensor node:** no-display Heltec WiFi LoRa 32 V4.3 (`nodes/heltec-sensor`). To-Engine SHT40 on 17/18,
  From-Engine SHT40 on 15/16, chamber 100K NTC on 4, valve shunt on 3, HX711 vent pressure DOUT 48 / SCK 47
  (3.3 V only). Sends the packet in `common/sensor_packet.h` on ESP-NOW channel 1 about once a second, each packet twice.
- **Radio bridge:** a second Heltec V4.3 (`nodes/heltec-radio`) on USB to the PC running
  `tools/remote_bridge.py`.
- **Relays (XL9535 port 0, active-high):** K2 pump, K3 heater mat (120 V AC), K4 case fan, K5 To-Engine valve
  (energized = dump to atmosphere), K6 From-Engine valve (energized = fresh-air intake). K1 (12 V aux) and
  K7/K8 (120 V AC aux) are not driven. **K1 has been reported dead on three boards; see Admin > Relay test.**
- Mechanical thermal fuse 266 F on the heater: hardware only.

## Cycles

- **Purge / Manual dryer:** pump, To-Engine 40% saturation stop.
- **Auto dryer:** samples (pump `AUTO_SAMPLE_RUN_MS`, settle `AUTO_SAMPLE_SETTLE_MS`, read From-Engine), dries to the target RH, samples hourly.
  With Auto Recharge on (set at the screen, with a warning) a saturated dryer runs a recharge by itself and
  then resumes.
- **Recharge:** both valves vent outside; heater ramps to `RECHARGE_TARGET_TEMP_F` and holds it (`RECHARGE_TEMP_HYSTERESIS_F` band); pump pulses
  (`RECHARGE_PULSE_ON_MS` every `RECHARGE_PULSE_WAIT_MS`), each confirmed by the vent pressure step; `RECHARGE_GOOD_CYCLES`
  To-Engine samples at or below `RECHARGE_TARGET_RH` end it; `RECHARGE_MAX_MS` limit from first reaching the target; then
  cool down (fan, valves open, confirmed pulses) to `RECHARGE_FAILED_FAN_TEMP_F` or `RECHARGE_COOLDOWN_MS`, and
  `SAFETY_SAMPLE_COUNT` safety samples at or below `RECHARGE_TARGET_RH`. The two safety samples are the real pass: if they pass, the recharge is complete even
  when the 6 h limit ended the hot phase. Then a vent purge (`RECHARGE_PURGE_MS`: valves open, pump in `RECHARGE_PURGE_SEGMENT_MS` segments of steady
  air, vent pressure watched the whole time) clears the line, the system seals, and a dryer cycle that asked for the recharge resumes.

## Safety summary

- Software thermal trip: chamber `THERMAL_CHAMBER_F`, humidity probes `THERMAL_SENSOR_F`. Starts are refused above them.
- Heater is never newly enabled without a fresh chamber reading.
- SHT40 probe heaters (burn-off of condensation) are requested by the controller and limited on the sensor node:
  probe under 60 C, 10% duty, 10 s between pulses. Decisions use a freshly dried probe; see `include/probe_care.h`.
- Vent pressure check **fails closed**: no recharge and no pump pulse without a fresh pressure reading; one
  pulse without the `VENT_PRESSURE_MIN_STEP` rise stops the cycle (S09).
- Sensor loss: `SENSOR_LOSS_GRACE_MS` grace, then stop (dryers) or a failure cool down that advances on time (recharge).
- Loop watchdog (5 s). Every relay is turned off first thing at boot, and a restart mid-cycle is reported (S18).
- Remote: Recharge cannot be started remotely, remote dryer starts never arm Auto Recharge, starts are accepted
  only from the bridge MAC, Stop is accepted from anyone.
- Every stop has a code, a cause, an action, and one serial line: `Stop: S09 VALVE_SUSPECT mode=Recharge | ...`.

## Build, test, flash (Windows PowerShell, repo root)

```powershell
$pio = "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe"
$py  = "$env:USERPROFILE\.platformio\penv\Scripts\python.exe"
& $pio run                                   # controller
& $pio run -d nodes/heltec-sensor            # sensor node
& $pio run -d nodes/heltec-radio             # radio bridge
& $py tools/host_test.py                     # host simulation of the controller logic (no board needed)
& $pio run --target upload --upload-port COM4    # flash the Waveshare: only when told; always pin the port
& $py tools/capture_serial.py --port COM4 --seconds 20 --reset
```

The platform is pinned to `espressif32@6.11.0` (Arduino-ESP32 2.0.17) in every environment. The host test
needs PlatformIO's MinGW compiler once: `pio pkg install -g --tool "platformio/toolchain-gccmingw32"`.
Python tools need `pip install -r requirements.txt`.

## Layout

- `src/`, `include/`: controller. All pins, thresholds and timings are in `include/config.h`.
- `common/`: packet layouts shared by the controller and both nodes (change only with all three rebuilt).
- `nodes/heltec-sensor`, `nodes/heltec-radio`, `nodes/heltec-sensor-test` (serial-only bench test).
- `test/host/`: stubs, fakes and scenarios for `tools/host_test.py`.
- `tools/`: serial capture, remote bridge, logo generator, host test runner.
- `web/`: phone control page and the history page mockup.
- `archive/`: the retired XIAO ESP32-C3 sensor node.
