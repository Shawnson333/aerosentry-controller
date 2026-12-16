---
applyTo: "src/statemachine.cpp,include/statemachine.h,src/relay.cpp,src/relay_tca9554.cpp,include/relay.h,src/sensors.cpp,src/sensors_i2c.cpp,src/panel_power.cpp,src/radio_link.cpp,include/config.h,include/board_8di8ro.h"
---
# Safety and logic rules
A mistake here can overheat the heater or push wet air into an engine. Values live in `include/config.h`; this file names them.

## Must not weaken
- Software thermal trips: `THERMAL_CHAMBER_F`, `THERMAL_SENSOR_F`. The mechanical fuse (`RECHARGE_HARD_OVERTEMP_F`) is hardware only: never move it into firmware.
- The heater is never newly turned on without a fresh chamber reading (only the previous command may be held for `CHAMBER_RETRY_MS`). Off in every cool down and safety phase.
- Vent check fails closed: no recharge start and no pump pulse (recharge, cool down, safety, purge) without a fresh pressure reading and a steady pump-off reference (`freezeVentReference()`). Each pulse is judged on the median of its readings (user, 2026-12-10; not the peak): it must rise `VENT_PRESSURE_MIN_STEP` or the cycle stops (S09), and `VENT_PRESSURE_BLOCKED_STEP` or more stops it S20. The purge running check uses the median of the newest `VENT_LIVE_MEDIAN_SAMPLES`. The reference uses pump-OFF samples only; store every new pressure packet while the pump runs.
- Recovery reset (8DI-8RO, E03): after `SENSOR_RESET_AFTER_MS` of lost sensors a running cycle is saved, outputs off, the chip restarts and the cycle resumes (max `SENSOR_RESET_MAX_PER_CYCLE`, only a planned reset younger than `RESUME_MAX_AGE_S`); a resumed hot Recharge gets no heat until one vent-check pulse is judged OK.
- Sensor loss: `SENSOR_LOSS_GRACE_MS`. Dryers stop; recharge stops the pump at once and enters the failure cool down once, which advances on time with no sensors. Readiness = a valid sample within `SAMPLE_MAX_AGE_MS`. Do not bring back a per-sensor 3 s stop, `SENSOR_LOST_HOLDOUT`, `HOLDOUT_RETRY_MS` or `chamberHoldoutPending()`.
- Recharge (user, 2026-12-15): target `RECHARGE_TARGET_TEMP_F` (245 F) with `RECHARGE_TEMP_HYSTERESIS_F`, soft trip `RECHARGE_SOFT_OVERTEMP_F` (260 F, fuse 266 F). At temperature: one vent-check pulse, `RECHARGE_SOAK_MS` heat soak with the pump off, then pulses whose OFF time follows `RECHARGE_STAGE_WAITS_MS` (one stage per `RECHARGE_STAGE_MS`). The hot phase runs the full `RECHARGE_MAX_MS` (16 h, from first reaching the target): the ratio rules are logged only while `RECHARGE_EARLY_END` is 0. Then cool down with valves open to ambient + `RECHARGE_COOLDOWN_ABOVE_AMBIENT_F` (or `RECHARGE_FAILED_FAN_TEMP_F` with no ambient reading and in every failure cool down), up to `RECHARGE_COOLDOWN_MS`; then the line purge (`RECHARGE_PURGE_MS`); then `SAFETY_SAMPLE_COUNT` samples at or below `SAFETY_PASS_RH` (judged at the ambient temperature when `SAFETY_RH_AT_AMBIENT`). A Stop, remote Stop or Admin force cool down ends the hot phase this way too, and a pass clears the desiccant lock; a fault is cool down only, lock stays. `RECHARGE_HEATUP_MAX_MS` backstop.
- Recharge ignores the saturation stop (`SAT_LIMIT_RH`); purge, manual and auto keep it.
- Remote: no remote Recharge, starts only from the bridge MAC, remote dryer starts never arm Auto Recharge, remote commands never change settings unless a start is accepted. STOP is accepted from any sender.
- The loop watchdog stays on (`LOOP_WATCHDOG_ENABLED`). `setup()` turns the relays off before anything else (8DI-8RO: TCA9554 output 0x00 written before the pins become outputs).
- STOP always works. Every stop path ends in `relay.allOff()`. Only `applyOutputs()`, the stop paths and the idle-only Admin relay test write relays; mode code sets intent flags. On the 8DI-8RO, `src/panel_power.cpp` also writes RO6 (panel power, NC contact, no load; user 2026-12-10), only through `relay.setPanelPowerCut()`; cycles can never drive RO6, RO7 or RO8 (`RELAY_ALLOWED_MASK`).
- 8DI-8RO relay faults (S23): every TCA9554 write is read back; a fault stops the cycle at once and refuses starts until the chip confirms all off. Never trust outputs that did not read back.
- 8DI-8RO sensors: no loop pass waits for a conversion (`src/sensors_i2c.cpp` start/collect jobs; the RS485 reply deadline is 50 ms). The SHT40 heater is sent only by `heaterPulseStart()` when `ProbeHeater` says a pulse is due; `shtWords()` keeps refusing every heater command.

## Stop codes
- Every failure has its own `StopReason`, never renumbered or reused. A new cause takes the next free number, gets a `STOP_TEXTS` entry, a `Stop:` serial line and a log entry, and a row in `docs/ERROR_CODES.md`.

## Conventions
- Pins, addresses, thresholds, timings: `#define` in `include/config.h` with a unit suffix (`_MS`, `_F`, `_C`, `_MV`). No literal numbers in `src/statemachine.cpp`, message text included: format them from the defines.
- `SensorReading` temperatures are Celsius; names ending `_F` are Fahrenheit. Convert with `celsiusToFahrenheit()`.
- Naming: classes PascalCase, functions camelCase, members `_underscore`, macros UPPER_SNAKE.
- Single-threaded loop: no new FreeRTOS tasks, no blocking waits, `millis()` deltas with unsigned subtraction (wrap-safe). Only the ESP-NOW callback runs on another thread, and it copies data under a critical section.
- Never write NVS from a periodic path: a flash write blocks the PSRAM bus and glitches the display.
- Tools parse these Serial lines; do not reword them: `Auto phase`, `Recharge phase`, `Vent pressure raw`, `Sensor dropout - holding`, `Sensors back after`, `Stop:`, `ESP-NOW seq`, `LOG`.

## Tried and rejected
- Recharge pulses longer than 10 s cooled the beads. `RECHARGE_LONG_PULSE_ON_MS` stays as it is unless the user decides.
- Auto dryer sampling is pump (`AUTO_SAMPLE_RUN_MS`), settle (`AUTO_SAMPLE_SETTLE_MS`), then read. Reading at pump start returns old chamber air; a long pump-off wait reads falsely low.
- The humidity-trend valve check was removed: do not bring it back. `VALVE_CURRENT_CHECK_ENABLED` stays 0 until the shunt is wired.
