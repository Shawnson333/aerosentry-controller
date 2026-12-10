# Where we left off (2026-12-10)

Current state only. Rules live in `.github/copilot-instructions.md` and `.github/instructions/`.
Branch `v1-beta` (main is older; not touched). All of step 4 pushed 2026-12-10 (user's go). Read this, then the 2026-12-09 and 2026-12-10 entries at the end of `docs/PROJECT_NOTES.md`,
`docs/RS485_PANEL_LINK.md`, and the 2026-12-04 / 2026-12-10 sections of `docs/HARDWARE_MIGRATION_NOTES.md`.

## Now: 8DI-8RO changeover, RS485 panel link
- User decisions (2026-12-10): the 4.3 stays as the screen, over RS485 (no headless control: sensors may be checked
  over serial, but no control until the display is in). A lost panel is event E01, not a stop. The panel's 12 V runs
  through RO6 on its NC contact (reset after 30 s, built in step 4). E-stop kills all power in hardware (no input).
- Relay map (user, 2026-12-10): RO1 pump, RO2 heater, RO3 fan, RO4 To-Engine valve, RO5 From-Engine valve,
  RO6 panel power (NC), RO7 AUX engine heater, RO8 AUX accessory.
- Built, host-tested, NOT on hardware: panel API (`include/panel_api.h`, `src/panel_direct.cpp`), link frames
  (`common/panel_link.h`), controller-side server (`src/panel_server.cpp`), panel client (`src/panel_client.cpp`),
  panel build env `panel-43` (`src/panel_main.cpp`), link-test responder in `bringup/8di8ro`.
- FLASHED 2026-12-10 ~10:20 (user's go): COM11 8DI-8RO = bring-up with the link responder (2ab68d6); COM4 4.3 =
  env panel-43 (18cd4a5), so the 4.3 is a panel now, no longer a controller. Backups of both, verified, in
  Documents\AeroSentry firmware backups\2026-12-10-before-link-test (RESTORE.txt). The bring-up booted fine
  (captures/2026-12-10-bringup-responder-boot.txt: all sensors, RTC, relays 0x00, "link ... (no panel)").
- Link bench test PASSED 2026-12-10 (PROJECT_NOTES 2026-12-10): 0 bad frames in about 6,300 each way over 15 min,
  Purge and clock edits refused as designed, recovery after an A-wire pull. Open from it: the link looked one-way
  for about 9 s during the reconnect; the 8DI-8RO RTC ran 4 s behind the PC.
- Step 4 BUILT and host-tested 2026-12-10, NOT flashed (`docs/CONTROLLER_8DI8RO_PLAN.md`, PROJECT_NOTES 2026-12-10):
  env `controller-8di8ro` (TCA9554 relays with read-back S23, PCF85063, non-blocking I2C sensors S24, local probe
  drying, RO6 reset E02, RS485 server on Serial1), median vent judging, water-ratio recharge end with
  `RECHARGE_MAX_MS` 16 h, panel link version 2 (ambient, chamber, vent on the screen). Checks: 4.3 sim and
  `tools/host_test.py --board 8di8ro`.
- FLASH NOT DONE (user had said flash if all good, 2026-12-10): COM11 was locked by Windows ("Access is denied", no
  process holding it; the Garmin Aviation Database Manager was running and may have grabbed it when esptool reset
  the board; pnputil restart needs admin). Fix: unplug/replug the 8DI-8RO USB (or close Garmin first). COM4 backup
  done and verified (Documents\AeroSentry firmware backups\2026-12-10-before-controller-flash); COM11 still to back
  up (esptool read_flash 0x0 0x400000, then verify_flash).
- Next: back up COM11, flash `controller-8di8ro` to COM11 and `panel-43` (link version 2) to COM4 together (never
  one without the other: a version-1 panel shows "No link"); no AC: sensors, link, the new screen line, a Purge with relays clicking and no loads (check
  the RO map by ear), RO6 by pulling the panel's RS485 for 30 s; then the first AC test for the vent thresholds
  (`P` lines) and the water ratio (`Recharge ratio` lines). The boards still run the link test until then.
- Open: GPIO 21 may be the TF card CS (community template): mux RESET vs SD logging later. SEN0343 reads about 3.1x
  low against the water column (PROJECT_NOTES 2026-12-09); vent thresholds wait for pump pulses on the first AC test.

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
