# Where we left off (2026-12-11)

Current state only. Rules live in `.github/copilot-instructions.md` and `.github/instructions/`.
Branch `v1-beta` (main is older; not touched). Everything pushed 2026-12-11 (user's go). Read this, then the 2026-12-09 and 2026-12-10 entries at the end of `docs/PROJECT_NOTES.md`,
`docs/RS485_PANEL_LINK.md`, and the 2026-12-04 / 2026-12-10 sections of `docs/HARDWARE_MIGRATION_NOTES.md`.

## Built 2026-12-15, NOT flashed (PROJECT_NOTES 2026-12-15 has the details)
Graceful Stop/force cool down with lock cleared on a pass, 25% gate at ambient temperature, cool down to ambient + 30 F (3 h cap), 245 F target and
260 F soft trip, 15 min heat soak, pump stages 60/50/40/30 s OFF, probe burn-off schedule, one `Recharge cycle` line per pulse, recovery reset with
resume (E03), Admin "Force cool down" button. Flash BOTH boards (controller env controller-8di8ro on COM11, panel env panel-43 on COM4), backups first (COM11 current
image is already in Documents\AeroSentry firmware backups\2026-12-14-before-bus-clear; the fixed-time build running now is NOT backed up separately).
Before trusting it: bench the reset path (unplug the mux board SDA for 20 s during a Purge), watch the first Recharge heat-up peak (target 245, trip 260), and check the Admin button.
Two runs of the old build (captures/recharge-fixed16h-20261213.txt, recharge-busclear-20261214.txt, recharge-run4-20261215.txt) show the sensor bus was lost for good at the heater relay's switching (S08 twice).
Snubbers for the heater relay arrive 12/15; second-thermistor and other to-dos are further down.

## Now: 8DI-8RO changeover, RS485 panel link
- User decisions (2026-12-10): the 4.3 stays as the screen, over RS485 (no headless control: sensors may be checked
  over serial, but no control until the display is in). A lost panel is event E01, not a stop. The panel's 12 V runs
  through RO6 on its NC contact (reset after 30 s, built in step 4). E-stop kills all power in hardware (no input).
- Relay map (user, 2026-12-10): RO1 pump, RO2 heater, RO3 fan, RO4 To-Engine valve, RO5 From-Engine valve,
  RO6 panel power (NC), RO7 AUX engine heater, RO8 AUX accessory.
- Panel link pieces (now all on hardware): panel API (`include/panel_api.h`, `src/panel_direct.cpp`), link frames
  (`common/panel_link.h`), controller-side server (`src/panel_server.cpp`), panel client (`src/panel_client.cpp`),
  panel build env `panel-43` (`src/panel_main.cpp`), link-test responder in `bringup/8di8ro`.
- On hardware since 2026-12-10/11 (commit 5975738 flashed, notes in cad8fe8 and later): COM11 `controller-8di8ro`,
  COM4 `panel-43`, link version 2. Backups (verified) in Documents\AeroSentry firmware backups: 2026-12-10-before-link-test,
  2026-12-10-before-controller-flash (4.3-COM4 and 8DI8RO-COM11, RESTORE.txt). Always flash both boards together.
- Verified 2026-12-11 (PROJECT_NOTES 2026-12-11): boot, sensors, `P` lines, link, ambient line on the main screen,
  Admin data (after the uiShowAdmin fix), Purge = RO1 pump + RO3 fan + RO5 From valve open to atmosphere, RO4 off;
  RO6 panel power reset (E01 at 30 s, E02, 3 s cut; the panel really rebooted on 12 V only); first AC runs: Purge
  with the pump, then a Recharge heat-up with the heater load (user stopped it after 10 min): 59 F to 240 F in about
  6 min, peak 244.8 F, 7 vent pulses all OK (median steps 221-345 in 0.1 Pa vs min step 50), cool-down to 120 F in
  16 min with its own pump pulse. No S19, S23, S24.
- Next test (user, tonight): a FULL Recharge with the chamber VERTICAL, exit end down, so condensate from the
  uninsulated PPA-CF exit cap runs out the vent line instead of back into the beads (user's idea; the user does not
  want hotter caps, so no cap insulation). Keep the SEN0343 tee and the valves above any water path, or add a drip
  leg. Capture the whole run to captures/ with `tools/capture_serial_stamped.py --seconds <full run>`; the background
  wrapper exits at once, so a "completed" notification does not mean the capture is done.
- Open from the AC runs: (1) the water-ratio end rule on beads that start dry: ratio was 0.16 at the start and 1.14 at
  7 min hot, "low" counted early; confirm the minimum hot time covers it; (2) `Wire.cpp requestFrom() Error -1`, 5 times
  in 10 min of the heater run, mostly within 16 ms after a Heater ON (switching noise on the sensor bus; no stop,
  mux ok); (3) a user Stop in a Recharge takes the failure path: cool-down only, no 3 dryness samples, desiccant lock
  stays set; (4) vent thresholds (min step 50, blocked 4500 in 0.1 Pa) untouched, blocked-tube test (finger over the
  vent) still to do; (5) the web app / ESP-NOW bridge does not appear to work with this controller (user,
  2026-12-11), not investigated, the bridge Heltec 10:BD:A3:5A:7C:94 may still be unplugged; (6) no sanity check at
  Purge/Dry start (user doubts it is worth a new failure path).
- TO-DO (2026-12-14): side-by-side From vs ambient probe check after a cool-down (SHT40 offset or real moisture, see
  PROJECT_NOTES 2026-12-14); decide the one-clean-measurement-an-hour idea; snubbers go on the heater relay 12/15 if the bus
  noise remains (zero-cross SSR next); valve coil rating (they run too hot to hold); full 4.3 host sim not yet re-run since
  the fixed-time change (use --only per scenario, a full run is very slow now).
- TO-DO (user, 2026-12-11, likely to do; REMIND the user when we look for outstanding items): add a second chamber
  thermistor under the mat on a spare ADS1115 channel (log-only first; later maybe the cool-down end on the hotter of
  the two, plus a disagreement/overtemp check = safety decision). Optional bench-only probe in the bead center for data.
- Open: GPIO 21 may be the TF card CS (community template): mux RESET vs SD logging later. SEN0343 reads about 3.1x
  low against the water column (PROJECT_NOTES 2026-12-09), vent scale not calibrated; the full 4.3 host sim was not
  re-run after the valve split (the new scenario and the 8DI-8RO sim pass).

## Boards and wiring (as built)
- 8DI-8RO: COM11, USB serial E8:F6:0A:D7:15:A4, runs the bring-up (fc54245 + later bring-up commits once
  reflashed). Backup before the first bring-up flash: Documents\AeroSentry firmware backups\2026-12-09-8di8ro-before-bringup.
- Sensor bus SDA GPIO 1 (header 23), SCL GPIO 2 (header 25), mux RESET GPIO 21 (header 22). Mux TCA9548A at 0x70
  (address pads A0-A2 bridged to L). Channels: ch0 To-Engine SHT40, ch1 From-Engine SHT40, ch2 ambient SHT40,
  ch3 SEN0343 (0x00, alone), ch4 ADS1115 (0x48). All read on 2026-12-09.
- ADS1115 (Adafruit): A- (AGND) - NTC - A0 - 10k - A+ (AVDD); NTC on the low side, A1 jumpered to A+.
  SEN0343: high port = the one closer to its connector, to the tee.
- RTC battery holds time through a power cut (2026-12-09).
- RS485: 8DI-8RO A+/B- to the 4.3's A/B; PE not on the pair; terminations off.

## Recharge findings to carry into the port (details in PROJECT_NOTES 2026-12-03)
- Run 1 ended S09: the inlet end cap pushed off (PPA-CF caps loose when hot). User will redesign with a tie rod
  between the caps. Run 2 ended S20 from ONE pressure spike at pump switch-on (23 spikes in 39k packets on the old
  HX711 node). Fix agreed in principle, to build with the new sensor: judge each vent pulse (and the purge's running
  check) on the median of its readings, not the peak.
- About 13 h 50 min hot in total on the new chamber; exhaust water fell from 4x to 2x the incoming air and was still
  falling. Cool loop air read 11% and 7%. Heater relay about 1 switch a minute once heat-soaked.
- The 15% RH target at the hot exhaust depends on the weather. Plan (user likes it, numbers to be found): minimum
  time, stop the hot phase when exhaust water is within about 1.2-1.3x the ambient sensor's (or stops falling),
  maximum time as a backstop, then the cool-down safety check decides. User wants one uninterrupted 24 h run on the
  new hardware.
- Old vent sensor scale (water dip, depths unconfirmed): about 700-1,300 counts per Pa, so normal vent pulses were
  about 35-115 Pa, inside the SEN0343's +/-500 Pa. A blocked vent goes far above 500 Pa (no rating published).
  Update 2026-12-09: the water column says the SEN0343 reads about 3.1x low, so its real range may be about
  +/-1,550 Pa (unverified; hand-measured depths).

## Other boards
- Controller (Waveshare 4.3, COM4, 94:A9:90:DF:BB:54) still runs the **24 h TEST build**
  (env waveshare-esp32-s3-touch-lcd-43-24h). Flash the normal env before any real use. Desiccant lock is set.
- Sensor node F8:5B:1B:BF:3F:EC unchanged. Bridge Heltec 10:BD:A3:5A:7C:94 was unplugged for USB room.
- Backups: Documents\AeroSentry firmware backups (2026-12-03-before-clear-lock, -before-24h-test, -8di8ro-factory).

## Picking up on another computer
`git clone https://github.com/Shawnson333/aerosentry-controller.git`, `git checkout v1-beta`, install PlatformIO.
Host sim needs `pio pkg install -g --tool "platformio/toolchain-gccmingw32"`. Serial captures live in `captures/` (every
`captures/*.txt` is git-ignored, copy one in on purpose); firmware backups live in Documents, not in git.
