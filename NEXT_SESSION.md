# Where we left off (2026-12-16)

Current state only. Rules live in `.github/copilot-instructions.md` and `.github/instructions/`; history and numbers in `docs/PROJECT_NOTES.md`
(read the 2026-12-13 to 2026-12-15 entries at the end, nothing older unless needed). Branch `v1-beta` (main is older; not touched).

## State: Recharge rework flashed and the graceful end proven on hardware
- Both boards run commit 59e3dd9 (controller env `controller-8di8ro`, COM11, USB serial E8:F6:0A:D7:15:A4; panel env `panel-43`, COM4, 94:A9:90:DF:BB:54; link version 2).
  Backups before this flash: Documents\AeroSentry firmware backups\2026-12-15-before-recharge-rework (controller 4 MB, panel 8 MB, RESTORE.txt, hashes).
- **What the build does** (details in PROJECT_NOTES 2026-12-15): the hot phase always runs the full 16 h (`RECHARGE_MAX_MS`; the ratio rules only log,
  `RECHARGE_EARLY_END 0`). Target 245 F (on at 240), soft trip 260 F, fuse 266 F. At temperature: one 10 s vent-check pulse, 15 min heat soak (pump off), then
  10 s pulses with OFF 60/50/40/30 s, one stage per hour, 30 s holds. A Stop (screen or remote) or Admin "Force cool down" ends gracefully: cool down to ambient + 30 F
  (3 h cap; 120 F with no ambient reading and in every fault cool down), 15 min line purge, then 2 safety samples at 25% judged as RH at the ambient temperature;
  a pass clears the desiccant lock (S16, or S01/S02 for a Stop), a fail is S15 and the lock stays. Faults stay cool-down-only. Probe burn-off: every 5 min hot,
  every cycle while within 15 C of the dew point, every 2 min in cool down/purge/checks. One `Recharge cycle` log line per pulse (kPa). Recovery reset (E03):
  sensors lost 15 s on the 8DI-8RO means save the cycle, restart, resume (max 2 per cycle; a resumed hot Recharge gets no heat until a vent-check pulse is OK).
- **Proven on hardware 2026-12-15/16** (captures/recharge-snubbers-20261215.txt): Force cool down about 5 min into a Recharge: peak 249.6 F at the 245 target, cool down 107 min to
  94 F (ambient + 30), 15 min purge, samples 10.0% and 9.1% at ambient, S16, lock cleared, 91 cool-down pulses all OK. The system then read bone dry at idle (To-Engine 5.3% at 13 C).
  **Not yet seen on hardware:** the soak and the stage table over hours, the recovery reset/resume (bench it: unplug the mux board SDA 20 s in a Purge), the panel button layout (user used it; no complaint), a full 16 h run on this build.
- **Snubbers** were installed on the heater relay 2026-12-15. The next long Recharge is the comparison: before them the sensor bus produced 7-12 dropouts and 15-70 `Wire.cpp` errors an hour,
  about 60% right after a heater relay switch; the bus was lost for good twice (S08 at 3.8 h and 13.9 h hot). Compare dropouts/Wire errors per hour and count mux losses.

## Built 2026-12-16, NOT flashed (see PROJECT_NOTES 2026-12-16)
- Purge 1 h maximum (S25) is flashed on the controller only. **Engine Heat** (RO7, S26, link version 3, new main-screen row of four buttons and Engine Heat page, remote on/off, Heltec bridge firmware and web page) is built and host-tested but NOT flashed:
  flash controller, panel (controller AC off, its USB unplugged) and the Heltec together (no backups since 2026-12-16: commit, push and tag each flash). The old firmware on the Heltec would make the new bridge script drop every STATUS line.
- Remote link still not diagnosed (code read, nothing found): capture the controller and the bridge with the Heltec plugged in.
- Engine Heat to-do on hardware: the heater on RO7 with the 15 A circuit, ambient reading in the enclosure, panel page layout.

- SD logger built (controller TF slot, per-run and per-day files, PROJECT_NOTES 2026-12-16), NOT flashed, no card yet: pins 45/47/48 in SD-MMC 1-bit mode are unverified; flash the controller with a card in and check the E04/E05 lines.

## Findings to carry (PROJECT_NOTES has the numbers)
- 13 h hot on the old build: water ratio against ambient 3.1 peak, about 2.0 flat from hour 8; exhaust dew point 17 C to 13 C. User: about 2x is probably as good as this setup gets;
  **3x is the value to keep in mind for a future ratio rule** (Idea 2 not built). From probe reads about 1.4x ambient (chamber moisture diffusing into the end caps); ambient is the reference.
- Desiccant is about 2 lb (3 in x 10.5-11 in), orange indicating silica gel (COA: 8% at 20% RH, 13% at 35%, 21% at 50%). Working capacity of about 95 g; a partial recharge is useful.
  Airflow (14% duty, about 46 L/h average) is the likely limit of the drying speed; ideas in PROJECT_NOTES (weigh the chamber, measure pump flow, higher duty, counter-current, a second pump).
- The cold exhaust reads dry whether the beads are partly or fully recharged, so a dry reading means the system delivers dry air now, not how long it lasts. Log the dryer's run time to saturation as a capacity measure.
- Valves run too hot to hold (continuous coil duty, rating unchecked). Heating mat rated about 200 C.
- Reading or flashing COM4 while the controller runs makes RO6 cut the panel's 12 V (E01/E02) and corrupts the read: switch off the controller's AC and unplug its USB first.

## Open items / to-do (remind the user when reviewing outstanding items)
- Second chamber thermistor under the mat (spare ADS1115 channel; log-only first; a bench center-of-bed probe for data).
- Side-by-side From vs ambient probe check after a cool down (SHT40 offset or real moisture).
- Decide the one-clean-measurement-an-hour idea; pump options (flow measurement, higher duty, second pump); valve coil rating; zero-cross SSR if the snubbers are not enough; heater gating during sensor reads (option 3, held back).
- Lock plan B ("lock means beads known bad", never set by starting a Recharge) was not built.
- Web app / ESP-NOW bridge does not appear to work with this controller (not investigated); bridge Heltec 10:BD:A3:5A:7C:94 may be unplugged.
- Blocked-tube test (finger over the vent) still to do; vent thresholds untouched (min step 50, blocked 4500, 0.1 Pa). GPIO 21 may be the TF card CS.
- The `Admin: Force cool down pressed` line prints twice (panel_direct and the state machine): cosmetic.

## Boards and wiring (as built)
- 8DI-8RO relay map: RO1 pump, RO2 heater, RO3 fan, RO4 To-Engine valve, RO5 From-Engine valve, RO6 panel power (NC, reset after 30 s link loss), RO7 AUX engine heater, RO8 AUX accessory. E-stop kills all power in hardware.
- Sensor bus SDA GPIO 1, SCL GPIO 2, mux RESET GPIO 21 (3.3 V for the mux board and sensors comes from the header, not switchable). Mux TCA9548A 0x70: ch0 To-Engine SHT40, ch1 From-Engine, ch2 ambient,
  ch3 SEN0343 pressure, ch4 ADS1115 (0x48, chamber NTC on the outside of the mat). RS485: 8DI-8RO A+/B- to the 4.3's A/B; terminations off.
- Backups of older images (2026-12-03 .. 2026-12-14) are in Documents\AeroSentry firmware backups. Always flash both boards together after backing both up.
- Host checks: `& $py tools/host_test.py` (full 4.3 sim, about 40 s), `--board 8di8ro` (107 checks), `--only <title>`; builds `pio run -e controller-8di8ro -e waveshare-esp32-s3-touch-lcd-43 -e panel-43`.

## Picking up on another computer
`git clone https://github.com/Shawnson333/aerosentry-controller.git`, `git checkout v1-beta`, install PlatformIO.
Host sim needs `pio pkg install -g --tool "platformio/toolchain-gccmingw32"`. Serial captures live in `captures/` (every
`captures/*.txt` is git-ignored, copy one in on purpose); firmware backups live in Documents, not in git.
