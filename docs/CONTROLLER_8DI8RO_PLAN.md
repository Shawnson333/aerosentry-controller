# Step 4: controller build on the 8DI-8RO (agreed by the user 2026-12-10)

User decisions of 2026-12-10 are marked **[user]**. Numbers marked *proposed* are mine, unverified.

**Status 2026-12-10:** sections 1-9 built and host-tested (commits 5d01d52 .. the panel fields commit; PROJECT_NOTES
2026-12-10). Nothing flashed. Left: section 10's last steps on hardware (each on the user's word), and the docs.
Order as built: RTC refactor, median vent, end rule + 16 h, sensors split (refactor), 8DI-8RO build + host build,
panel fields (link version 2).
Follows docs/RS485_PANEL_LINK.md section 9 step 4. The link bench test (step 3) passed on 2026-12-10.

## 1. Shape of the build
- New env `controller-8di8ro` in the root `platformio.ini`: `-DAEROSENTRY_BOARD_8DI8RO`, no LVGL, no PSRAM flags,
  flash settings copied from the bring-up (4 MB dio, proven on this board) unless the image does not fit.
- New `src/controller_main.cpp` (like `panel_main.cpp`): setup()/loop() for this board. `main.cpp`, the UI, display,
  LVGL port, logo and XL9535 driver are left out by `build_src_filter`. The 4.3 envs are unchanged and stay the
  restore path (plus tag `pre-8di8ro-port`).
- Board pins and addresses in a new `include/board_8di8ro.h` (included by `config.h` only under the board macro);
  thresholds and timings stay in `config.h`. Nothing moves between the existing config files.
- setup() order: Serial, onboard I2C (SDA 42 / SCL 41), **relays off first** (TCA9554 output 0x00, then config
  0x00), RTC, sensor bus (SDA 1 / SCL 2, mux reset GPIO 21), logger, run state (S18 on restart), state machine,
  ESP-NOW bridge link, RS485 server, loop watchdog on. Wire timeouts set on both buses.
- loop(): sensors (non-blocking), state machine, relay update, radio link, RS485 server, panel power watch,
  clock save (every pass, not tied to LVGL as in `main.cpp`).

## 2. Relays: TCA9554 driver with the 2026-12-10 map
- `src/relay_tca9554.cpp` implements the same `RelayDriver` interface the state machine uses (`pumpOn` ...
  `allOff`, `testActive`, `update`); `relay.h` private members split by the board macro. The state machine does
  not change for this.
- Map: RO1 pump, RO2 heater, RO3 fan, RO4 To valve, RO5 From valve, RO6 panel power (NC), RO7 AUX engine heater,
  RO8 AUX accessory. Cycles may drive RO1-RO5 only; RO6 only by the panel power reset; RO7/RO8 never.
  `allOff()` writes 0x00, which also means panel powered.
- Faults: every write is read back from the output register (the bring-up read it back fine; the "never trust a
  read-back" rule is about the XL9535). A NACK or mismatch is retried once in the same pass; a second failure
  stops the cycle with a new code **S23 RELAY_DRIVER_FAULT** **[user]**, and `allOff()` is retried every pass
  until it reads back 0x00. Today a runtime write failure on the 4.3 is only printed.
- What S23 can see: only the TCA9554 chip (the I2C write failed, or its output latch does not hold what was
  written). It cannot see a relay whose coil or contact failed: the board has no contact feedback. Those are caught
  by their effects, as today: heater no rise (S19), chamber over temperature (S11), no vent step (S09) for the
  pump and valves. A welded heater contact cannot be switched off by any firmware; the hardware thermal fuse and
  the e-stop are the protection. Later option: wire load sensing to the 8DI-8RO's digital inputs.

## 3. RTC: PCF85063
- Refactor commit first: the DS3231 register code in `src/system_clock.cpp` moves behind `readRtc`/`writeRtc`
  in `src/rtc_ds3231.cpp` (no behavior change). Then `src/rtc_pcf85063.cpp` (0x51 on the onboard bus): BCD,
  24 h, oscillator-stop flag (seconds bit 7) = time invalid -> the existing NVS fallback, as with the DS3231 OSF;
  a write clears it.
- Seen on 2026-12-10: the board's RTC ran a steady 4 s behind the PC (it matched on 12-09). Cause unknown; compare
  again before trusting it.

## 4. Sensors over the mux, non-blocking
- `src/sensors_i2c.cpp` implements the `sensors.h` API and fills `SensorReading` (same fields, same readiness
  rules: `SAMPLE_MAX_AGE_MS`, `SENSOR_LOSS_GRACE_MS`). New fields: ambient RH / temp / valid / timestamp.
- Every read is split into "start" and "collect" across loop passes (SHT40 10 ms, ADS1115 about 8 ms per input,
  SEN0343 35 ms), so no pass blocks. The bring-up's `delay()` reads cannot be reused as they are: the RS485 reply
  deadline is 50 ms.
- Rates *proposed*: pressure every 200 ms (about 50 samples per 10 s pulse); To, From, ambient and chamber every
  1 s. Same SHT40 code (`common/sht_probe.h`, heater guard kept).
- Pressure stays in `ventPressureRaw` (int32, so the parsed `Vent pressure raw` line keeps its wording); on this
  board its unit is **0.1 Pa on the datasheet scale** (the bring-up scale, about 3.1x low against the water
  column; no correction applied, thresholds are picked in the same units).
- New stop **S24 SENSOR_BUS_FAILED**: the mux does not answer after a reset for `SENSOR_LOSS_GRACE_MS`
  (S04 sensor-node-silent cannot happen on this board). Per-sensor losses keep S05/S07/S08.
- Ambient loss is not a stop: event **E03 AMBIENT_LOST** (logged once per loss); see section 6 for what it changes.
- Probe drying (SHT40 heater) is **ported in step 4** (correction 2026-12-10: every decision reading in the cycles
  asks for a dried probe first, rule R1 in `include/probe_care.h`). `ProbeHeater` (`common/probe_heat.h`) runs on
  the 8DI-8RO with the same limits as on the sensor node: a dry is refused when the probe is at or above the heater
  limit or over the 10% duty budget, and the refusal is reported as before. Heater pulses go out through one
  separate function, called only when `ProbeHeater` says a pulse is due; the guard in `shtWords()` stays, so no
  read path can send a heater command. Probe care talks to it directly instead of over ESP-NOW.

## 5. Median vent judging (shared code, both boards)
- Pulse: every pump-on sample of the pulse goes into a buffer; the step judged is **median(pulse) - reference**
  instead of peak - reference. One spike at switch-on (what ended run 2 with S20) no longer decides it; a blocked
  vent (pressure high for most of the pulse) still gives S20, a missing step still gives S09.
- Purge running check: the live step becomes the median of the last `VENT_LIVE_MEDIAN_MS` (*proposed* 2 s).
- Reference: unchanged rule (median of pump-off readings, steadiness check, S21), ring sized for the new rate.
- This changes safety rule 3 in `.github/instructions/safety.instructions.md` ("track the peak on each new packet")
  **[user]**: one bad high reading must not cause a fault, and one bad low reading must not hide one.
- Thresholds in 0.1 Pa for this board **[user: start with these, confirm from the live-test serial data]**:
  `VENT_PRESSURE_MIN_STEP` 50 (5 Pa), `VENT_PRESSURE_BLOCKED_STEP` 4500 (450 Pa, near the 500 Pa full scale),
  `VENT_REF_MAX_SPREAD` 30 (3 Pa). Basis: old normal pulses were about 35-115 real Pa, about 11-37 on this scale.
  The 4.3 keeps its count thresholds (20,000 / 500,000).

## 6. Recharge end rule
- Water ratio = vapour pressure of the hot exhaust (To probe, read at the pulse end as today) / vapour pressure of
  the ambient sensor, same formula as `tools/recharge_moisture.py` (so it matches the 4.06 ... 2.00 table).
- Hot phase ends (then cool down and the safety check decide, unchanged) at the first of:
  1. after `RECHARGE_MIN_HOT_MS`, ratio <= `RECHARGE_END_RATIO` for `RECHARGE_GOOD_CYCLES` pulses in a row;
  2. after `RECHARGE_MIN_HOT_MS`, the ratio fell less than `RECHARGE_PLATEAU_FALL` over the last
     `RECHARGE_PLATEAU_MS` ("stopped falling");
  3. `RECHARGE_MAX_MS` from reaching target (unchanged backstop).
- Ambient missing: the current 15% rule is used (so the 4.3, which has no ambient sensor, keeps today's behavior).
- New serial line at each pulse end: `Recharge ratio <exhaust kPa> <ambient kPa> <ratio>` (new text, no parsed line
  changed), so the first runs give the numbers.
- Numbers **[user]**: min 2 h, ratio 1.25, 3 pulses, plateau = less than 5% fall in 60 min (starting points), and
  `RECHARGE_MAX_MS` **16 h** (was 6 h; the 2026-12-03 runs were still at 2.0 after about 13 h 50 min hot). The max
  is one `config.h` value, so it applies to the 4.3 build too (the 24 h TEST env still overrides it).
- "The 15% rule" (today's end rule): the hot phase ends when the To-Engine probe reads `RECHARGE_TARGET_RH` (15%)
  or less at `RECHARGE_GOOD_CYCLES` (3) pulse ends in a row (`src/statemachine.cpp` PULSE_ON). The safety samples
  after the cool down use the same 15% and do not change.

## 7. RO6 panel power reset
- No panel request for `PANEL_LOSS_MS` (30 s): E01 as built, then RO6 on for `PANEL_RESET_OFF_MS` (3 s), off,
  event **E02 PANEL_POWER_RESET**; next try no sooner than `PANEL_RESET_RETRY_MS` (2 min). Cycle carries on.
- `src/panel_power.cpp`, the only writer of RO6. Adds a writer to safety rule 9 **[user]** (RO6 is not a load).
- Seen on 2026-12-10 (A wire pulled): the 8DI-8RO was getting requests again about 9 s before the panel got any
  reply. A half-connected pair can be one-way: requests (and so STOP) get through, the controller sees a live
  panel and does not reset it, while the screen shows NO LINK. Unverified cause; see the test notes.

## 8. Server on Serial1
- `controller_main.cpp`: `Serial1.setRxBufferSize`, `begin(115200, 8N1, RX 18, TX 17)`, write callback,
  feed bytes, `panelServerUpdate()` every pass (pattern from `panel_main.cpp`). `panel_direct.cpp` compiled in.
- DIAG relay text becomes RO1-RO8. STATUS gains ambient RH / temp, chamber F, vent Pa: **a layout change** (bump
  `PANEL_LINK_VERSION`, both boards reflashed together): **in step 4 [user]**.
- Not in step 4: Admin relay test RO1-RO8 over ADMIN, controller watchdog test.

## 9. Host simulation
- A second host build with the board macro: fakes on two buses for the TCA9554 (0x20), PCF85063 (0x51), mux
  (0x70), SHT40 x3, ADS1115 and SEN0343; the `Plant` model feeds them instead of ESP-NOW packets. The same
  safety invariants run on both builds.
- New scenarios (each must fail with its fix reverted): relays off before config at boot; relay read-back fault
  -> S23 and all off; RTC oscillator flag -> fallback; mux gone -> S24; ambient gone -> E03 and the 15% rule;
  switch-on spike -> no S20, blocked vent -> S20, no step -> S09 (median); purge live median; ratio end, plateau
  end, max end; RO6 timing, retry, E02; no loop pass longer than a set bound with every sensor answering slowly.

## 10. Commits (refactor apart from behavior; narrowest check first; nothing flashed)
1. Refactor: RTC register code behind `readRtc/writeRtc` (DS3231). Host sim, both 4.3 builds.
2. Median vent judging + scenarios (both boards). PROJECT_NOTES.
3. Recharge end rule + ratio line + 16 h max + scenarios. PROJECT_NOTES.
4. Board header, TCA9554 driver, PCF85063, I2C sensors, local probe heater, second host build and its scenarios.
5. RO6 panel power reset, E02/E03/S23/S24 in `docs/ERROR_CODES.md`.
6. `controller_main.cpp`, env `controller-8di8ro`, Serial1 server, DIAG names. All builds.
7. STATUS layout + version bump, panel screen fields.
8. Docs: safety and hardware instruction files (8DI-8RO lines), NEXT_SESSION, PROJECT_NOTES.

Then, each only on the user's word: back up COM11, flash the controller; panel-43 stays (or is reflashed with 7);
no AC: sensors, link, a Purge with relays clicking and no loads; then the first AC test for vent pulse data.

## 11. Open, not in step 4
- GPIO 21: mux reset vs the TF card CS (community template) when SD logging comes.
- Termination and ground reference on a long cable (bench length only so far).
