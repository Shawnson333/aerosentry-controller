# Stop codes

Every way a cycle can end has a permanent code. The touch screen shows it on the last line of the
message ("Recharge ended. Code S09"). The serial log prints one line per stop:

```
Stop: S09 VALVE_SUSPECT mode=Recharge | Valve position suspect. | Pump pulse raised the vent pressure 2238 counts. It needs 20000. | ...
```

The Admin page lists the last three stops. The future SD event log uses the same code and name
(`epoch,code,name,mode,message`, see `src/logging.cpp`). Codes are never renumbered or reused. A new
cause takes the next free number. The source of truth is `enum class StopReason` in
`include/statemachine.h` and the text table in `src/statemachine.cpp`. Numbers in the text (limits, times, steps) are the `#define`s in
`include/config.h`; this table names them instead of repeating them.

"Failure cool down" means the heater is off, the valves stay open (venting outside), the case fan runs,
and the pump pulses (`RECHARGE_COOLDOWN_PULSE_ON_MS` every `RECHARGE_COOLDOWN_INTERVAL_MS`) only while the vent
pressure check can confirm each pulse. It ends at `RECHARGE_FAILED_FAN_TEMP_F` or after `RECHARGE_COOLDOWN_MS` (a normal or graceful end cools to ambient + `RECHARGE_COOLDOWN_ABOVE_AMBIENT_F` instead, then purges the line and takes the samples). Then the valves close and the cycle stops with the code. The message adds "The chamber
was cooled first".

| Code | Name | When | What the controller does | What to check |
|---|---|---|---|---|
| S01 | USER_STOP | Stop pressed on the screen | Everything off, valves closed. In a recharge (user, 2026-12-15) the Stop is a graceful end: heater off, the chamber cools with the valves venting outside to ambient + `RECHARGE_COOLDOWN_ABOVE_AMBIENT_F` (up to `RECHARGE_COOLDOWN_MS`; `RECHARGE_FAILED_FAN_TEMP_F` with no ambient reading), then the line purge and the safety samples. A pass clears the desiccant lock and ends S01 with a message; a fail ends S15 and the lock stays. A Stop during the line purge or the samples ends at once, lock still set. A second Stop does not cut the cool down. | |
| S02 | REMOTE_STOP | Stop from the phone page (any sender is accepted) | Everything off, valves closed. In a recharge it ends gracefully like S01 (cool down, line purge, samples); the log line says S02. | |
| S03 | SATURATED | To-Engine above `SAT_LIMIT_RH` for `SAT_HOLD_MS` with the pump on (Purge, Manual, Auto) | Everything off. With Auto Recharge armed it starts a recharge instead; if a recharge sensor is missing it stops and says so. | Run a Recharge. |
| S04 | SENSOR_NODE_SILENT | No packets from the sensor node for `SENSOR_LOSS_GRACE_MS` | Purge and dryers: stop. Recharge: failure cool down, pump off (no pressure to confirm it). | Sensor node power, antenna, USB cable. |
| S05 | TO_ENGINE_LOST | No valid To-Engine reading for `SENSOR_LOSS_GRACE_MS` | Same as S04. In recharge the cool down still pulses if vent pressure is present. | To-Engine probe and cable. |
| S06 | FROM_ENGINE_LOST | No valid From-Engine reading for `SENSOR_LOSS_GRACE_MS` (Auto dryer only) | Stop. | From-Engine probe and cable. |
| S07 | CHAMBER_LOST | No valid chamber temperature for `SENSOR_LOSS_GRACE_MS` (Recharge) | Failure cool down. The heater is never newly turned on without a fresh reading and is off within 6 s of the last good one (`CHAMBER_RETRY_MS`). | Thermistor, 10k resistor, cable. |
| S08 | VENT_SENSOR_LOST | No vent pressure reading for `SENSOR_LOSS_GRACE_MS` during a recharge | Failure cool down with the pump OFF: the valve position cannot be confirmed. A recharge will not start without it. | HX711 module (3.3 V), DOUT 48 / SCK 47, the 2.5 mm tube. |
| S09 | VALVE_SUSPECT | A recharge, cool down or safety pump pulse did not raise the vent pressure `VENT_PRESSURE_MIN_STEP` counts over the pump-off reading taken just before it (median of the last `VENT_REF_WINDOW_MS`) | Immediate stop: pump, heater and valves off. Moisture may have reached the engine. | Both valves, their 12 V supply, the vent line. |
| S10 | VALVE_NO_CURRENT | Valve coil current below `VALVE_CURRENT_MIN_MV` while energized | Immediate stop. Disabled until the shunt is wired (`VALVE_CURRENT_CHECK_ENABLED`). | Valve wiring and 12 V. |
| S11 | THERMAL_CHAMBER | Chamber above `THERMAL_CHAMBER_F` | Immediate stop, everything off, starts refused until it cools. Also while idle. | Heater control, thermistor placement. The mechanical fuse (`RECHARGE_HARD_OVERTEMP_F`) is the hardware backstop. |
| S12 | THERMAL_TO_PROBE | To-Engine probe above `THERMAL_SENSOR_F` | Same as S11. | Where the probe is mounted. |
| S13 | THERMAL_FROM_PROBE | From-Engine probe above `THERMAL_SENSOR_F` | Same as S11. | Where the probe is mounted. |
| S14 | HEATUP_TIMEOUT | Chamber not at `RECHARGE_TARGET_TEMP_F` within `RECHARGE_HEATUP_MAX_MS` of starting | Failure cool down, then stop. | Heater mat, its fuse, its relay (K3), the thermistor. |
| S15 | SAFETY_FAILED | A safety sample after the cool down and line purge was above `SAFETY_PASS_RH` (judged as the RH the air has at the ambient temperature when `SAFETY_RH_AT_AMBIENT` is 1) | Stop, valves closed, desiccant lock stays set. | The desiccant is still wet. Run another Recharge. |
| S16 | RECHARGE_COMPLETE | The hot phase ended (with an ambient reading: the water ratio rule, `RECHARGE_END_RATIO` / plateau after `RECHARGE_MIN_HOT_MS`; without one: `RECHARGE_GOOD_CYCLES` dry samples; or `RECHARGE_MAX_MS`), cool down, `SAFETY_SAMPLE_COUNT` safety samples at or below `RECHARGE_TARGET_RH`, then the vent purge (`RECHARGE_PURGE_MS`) | Normal end. With a dryer cycle waiting (Auto Recharge) it resumes that cycle instead. | |
| S17 | RECHARGE_MAX_TIME | **No longer produced** (2026-11-25). A recharge that reaches the `RECHARGE_MAX_MS` limit now runs the cool down and safety check, and if both safety samples pass it ends as S16 with a note. Reserved, never reuse. | | |
| S18 | CONTROLLER_RESTART | At boot: power was lost during a cycle, or the last reset was a watchdog, crash or brownout (even when idle) | Everything was turned off at boot. The message gives the reset cause. | Power supply, then the serial log around the reset. |
| S19 | HEATER_NO_RISE | In a recharge, `HEATER_RESPONSE_MS` of heater-on time without the chamber rising `HEATER_MIN_RISE_F` (or reaching `RECHARGE_TARGET_TEMP_F`). Works during heat-up and the hold. | Failure cool down, then stop. A working heater rose 53 F in 2 min from cold on the bench. | Heater mat, its fuse, its relay (K3 on the 4.3, RO2 on the 8DI-8RO), the thermistor (a loose thermistor reads low and steady). |
| S20 | VENT_BLOCKED | A recharge, cool down or safety pump pulse raised the vent pressure `VENT_PRESSURE_BLOCKED_STEP` counts or more over the reference (a finger over the tube gave 1.65 million) | Immediate stop: pump, heater and valves off. The line is blocked or a valve is closed and the pump is dead-heading. | Vent line and outlet for a blockage, pinched hose, closed valve. |
| S21 | VENT_UNSTABLE | In a recharge, the vent pressure stayed too unsteady (readings more than `VENT_REF_MAX_SPREAD` counts apart, or fewer than `VENT_REF_MIN_SAMPLES` in `VENT_REF_WINDOW_MS`) for `VENT_REF_WAIT_MAX_MS` before a pulse | No pump pulse is run. Failure cool down, then stop. | Pressure module, its tube and cable, draughts or a moving vent line. |
| S22 | ADMIN_STOP | Admin > End cycle (bench tests only, user 2026-12-03) | Everything off and valves closed at once, in any mode and phase. No cool down, no message. A recharge ended this way leaves the desiccant lock set. | Test use only. Never for a hot, wet chamber that should vent. |
| S23 | RELAY_DRIVER_FAULT | 8DI-8RO only (2026-12-10): a write to the TCA9554 relay chip failed, or its output or config register did not read back what was written, twice in a row (`src/relay_tca9554.cpp`; checked at every write and every `RELAY_VERIFY_MS`) | Immediate stop, no cool down (the outputs could not be set). The driver rewrites all off every `RELAY_FAULT_RETRY_MS` until the chip confirms. Starts are refused while it lasts. It cannot see a failed relay coil or contact (no feedback on the board): S19, S11 and S09 catch those by their effects. | The 8DI-8RO itself, its power. Cut the power if a load stays on. |
| S24 | SENSOR_BUS_FAILED | 8DI-8RO only (2026-12-10): the TCA9548A mux on the sensor bus did not answer, even after a reset, for `SENSOR_LOSS_GRACE_MS` (it replaces S04, which needs the sensor node) | Same as any sensor loss: purge and the dryers stop; a recharge runs its failure cool down. | Sensor bus cable (GPIO 1/2), the mux board and its 3.3 V, the mux RESET line (GPIO 21). |
| S25 | PURGE_MAX_TIME | Ordinary Purge reached 1 h or local Admin bench Purge reached its selected 1-12 h limit | Normal completion. Pump stops and valves close. | |
| S26 | ENGINE_HEAT_SENSOR_LOST | Engine Heat in below-temperature mode: no ambient reading for `ENGINE_HEAT_SENSOR_LOSS_MS` (5 min; one controller restart at `ENGINE_HEAT_SENSOR_RESET_MS` first) | Engine Heat ends, RO7 off, message on the panel. Cycles are not touched. | Sensor bus cable (GPIO 1/2), the mux board; start Engine Heat again. |

Starts that are refused (missing sensor, thermal limit, relay test running, remote Recharge) are not stops.
They show their reason at the moment of the request and have no code.

# Event codes

Events are logged faults that do **not** end a cycle (user, 2026-12-10). Serial line:
`Event: E01 PANEL_LINK_LOST - ...`. Same rules as stop codes: never renumbered or reused, a new event takes the
next free number.

| Code | Name | When | What the controller does | What to check |
|---|---|---|---|---|
| E01 | PANEL_LINK_LOST | No valid request from the RS485 panel for `PANEL_LOSS_MS` (`src/panel_server.cpp`) | Logs once per loss and keeps running every cycle and safety check. Remote STOP through the bridge still works. `Panel link back` when requests return. On the 8DI-8RO, E02 follows. | RS485 A/B wiring, the panel's 12 V, the panel itself. |
| E02 | PANEL_POWER_RESET | 8DI-8RO only: the link is lost (E01) and no reset was tried in the last `PANEL_RESET_RETRY_MS` (`src/panel_power.cpp`) | Cuts the panel's 12 V with RO6 (NC contact) for `PANEL_RESET_OFF_MS`, then powers it again (`Panel power back on`). The cycle carries on. A stop's all-off also powers the panel. | As E01. If it repeats every `PANEL_RESET_RETRY_MS`, the panel does not come back after a power cycle. |
| E03 | CONTROLLER_RESET | 8DI-8RO only (2026-12-15): required sensors stayed lost for `SENSOR_RESET_AFTER_MS` in a running cycle and fewer than `SENSOR_RESET_MAX_PER_CYCLE` recovery resets were used (`src/statemachine.cpp`, `planRecoveryReset()`) | Saves the cycle (mode, phase, hot time, pump stage, counters) to NVS, turns every output off, restarts the chip. At boot a planned reset younger than `RESUME_MAX_AGE_S` is resumed: a hot Recharge returns to its hot phase with its time, with no heat until one vent-check pulse is judged OK; the cool down, line purge and samples start again from the cool down; ordinary Purge and the dryers start their cycle again. Local Admin bench Purge instead stops with S05 or S24 at the 15 s reset threshold so the timer cannot restart. Logs `Event: E03 ... resumed`. A power loss, watchdog or crash still reports S18. After the limit the normal stops (S08, S24, S04...) apply. | Sensor bus wiring, the heater relay noise, the pressure sensor (the 12-14 loss followed heater switching). |
| E04 | SD_CARD_MISSING | 8DI-8RO only (2026-12-16): no usable card in the controller TF slot: none inserted, not FAT32 (an exFAT or unformatted card gives the same code) or unreadable (looked for again every `SD_LOG_REMOUNT_MS`) | Logged once per loss. Nothing else changes; serial lines wait in a small RAM queue. | Put a FAT32 card in the controller slot. |
| E05 | SD_WRITE_FAILED | First log append failed readback, the card refused a write or a file could not be opened (card pulled, bad or locked card) | Logged once per failure; logging to the card pauses and the card is looked for again every 30 s. Cycles are not affected. | Reseat or replace the card. |
| E06 | SD_FULL | Free space under `SD_LOG_MIN_FREE_BYTES` and nothing left to delete (the oldest idle logs, then run logs, then daily readings are deleted first) | Logged once; no writes until space returns. Cycles are not affected. | Clear the card. |
| E07 | SD_TASK_FAILED | FreeRTOS could not create the SD writer task at startup | SD logging is unavailable until restart. Cycles are unaffected. | Check controller heap and task allocation. |
| E08 | MODEM_NO_REPLY | Modem command timed out or returned an error | Modem retries only. Cycles unaffected. | Check power, PWRKEY and UART. |
| E09 | MODEM_ID | Unexpected modem identity | Modem retries only. Cycles unaffected. | Check the connected device and CGMM reply. |
| E10 | SIM_NOT_READY | SIM did not report READY | Modem retries only. Cycles unaffected. | Check SIM seating, activation and PIN. |
| E11 | LTE_DENIED | LTE registration denied | Modem retries only. Cycles unaffected. | Check carrier coverage and Simbase plan. |
| E12 | MODEM_PROFILE | Application profile 0 does not match | Modem retries only. Cycles unaffected. | Check the Simbase IPv4 APN. |
| E13 | MODEM_DATA_DOWN | Modem reset, lost context or failed activation | Modem retries only. Cycles unaffected. | Check registration and data plan. |
