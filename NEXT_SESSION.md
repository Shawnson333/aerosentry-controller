# Where we left off (2026-11-29, late)

Branch `v1-beta` on GitHub (main is older; not touched). Read this, then `docs/HARDWARE_MIGRATION_NOTES.md`
(the 2026-11-29 section is the wiring plan), then the last entries of `docs/PROJECT_NOTES.md`.

## Tomorrow: the Waveshare ESP32-S3-ETH-8DI-8RO arrives (user decision: go all in)
- The user wires the sensors straight to the 8DI-8RO header (pin table in the migration notes, section 2026-11-29).
  Relay order confirmed: RO1 pump, RO2 heater, RO3 fan, RO4 To-Engine valve (dump), RO5 From-Engine valve (intake),
  RO6/RO7 AUX, RO8 spare, every load COM -> NO.
- No firmware for the 8DI-8RO exists yet. Writing it is the job: relay driver for the TCA9554 (0x20, onboard I2C on
  GPIO 41/42), PCF85063 RTC instead of the DS3231, sensor reading moved from the Heltec node into the controller
  (two SHT40 buses sharing the second I2C controller by re-pinning, HX711, NTC on ADC1), probe heater logic from the
  node (must not block STOP or the safety loop), and a decision on the display (RS485 screen later; first build can
  run headless with serial and the remote page).
- First flash of the new board: no loads connected. Check relay state at power-up and the DC input range on the label.
- Unverified: header pin numbers (from the Waveshare header image only), native USB on the Type-C, SD lines 47/48 with
  no card, GPIO 43 carries ROM boot text at reset.
- Valve shunt dropped for good (user): the vent pressure check covers every valve failure. Remove the shunt code and
  the checklist line when porting.
- The existing radio bridge Heltec (10:BD:A3:5A:7C:94) keeps the radio role. A spare Heltec exists if needed.

## New desiccant chamber (not in code or tests)
3 in x 12 in, about 10 in usable, about 2 lb silica gel beads, 500 W mat (old one was about 600 W on 24 in, so about
1.7x the heat per inch on half the mass: expect faster heat-up and more overshoot; 240 F target, 255 F trip).
Plan: unlimited-time recharge (checklist 8.6) from beads left out for weeks. Estimate (mine, unverified): 2 lb holds
60-110 g of water usefully, so 2-3 weeks between recharges means under about 0.35-0.9 m3 of humid air leaking into the
engine per day; boiling off about 250 g needs only about 25 min of the mat, so drying time is set by vapour removal and
heat getting into the bed, not by heater power.

## Restore point
Git tag `v1-beta-restore-20261129` (commit a6d69e5) was flashed to the Waveshare 4.3 (COM4) and the sensor node
(F8:5B:1B:BF:3F:EC) on 2026-11-29 23:04. Images and RESTORE.txt in
`Documents\AeroSentry firmware backups\2026-11-29-restore-point-v1-beta-a6d69e5`; pre-flash images with settings in
`...\2026-11-29-before-flash`.

## Done 2026-11-29 (all on GitHub, v1-beta)
- Flashed: the Waveshare 4.3 (COM4) runs the latest v1-beta (36b719f): 240 F target, purge after the safety check,
  S16 rule, 10 s remote status, remote Stop back to Idle with no message (S02 in the log). Sensor node runs packet v4.
  Bridge Heltec (COM6 when plugged in) runs the whole-line build. Sim 201 checks, 0 failures.
- Remote page fixed. The page flicker was the bridge Heltec printing STATUS lines in pieces from the radio task while
  loop() printed a beacon line every second (torn lines read as sensors offline). Now: whole lines from loop(), no beacon
  print, the bridge script drops any malformed line, holds readings through gaps (offline only after 15 s), publishes
  readings every 10 s and changes, replies and losses at once, link lost after 25 s, page long-polls, STOP resent up to
  3 times, a missing ack never leaves an older reply showing. Bridge script opens only the bridge Heltec by USB serial
  number and reconnects by itself. Checked live: 0 torn lines, updates every 10 s, Purge then Stop acknowledged.
- The bridge script runs in a minimized window on this PC (`tools/remote_bridge.py`, port 8080, localhost + Tailscale).
- A loose power cable on the sensor node looked like a radio fault: the controller heard bridge beacons but no node
  packets. Check power first when the node goes silent.

## Still open (v1 on the old hardware)
1. Live recharge on the new chamber, unlimited time (8.6) and the purge check (8.5). After a short purge From-Engine
   still jumps from about 14% to 30% (condensate in the line, seen 11-25).
2. Screen glitches on the Waveshare 4.3 (may become moot with the migration; 12 MHz pixel clock never tried).
3. Stop codes and warnings are not in the radio status packet; the page only sees the mode go to Idle. Candidate for
   the 8DI-8RO firmware.
4. Vent tube calibration once the enclosure exists (`VENT_PRESSURE_MIN_STEP` is 10,000).
5. Checklist results column and HANDOFF.md still not updated for the heater work.

## Working rules the user set
- Never flash, start or stop a bench test without being told; always pin the upload port (check the USB serial number:
  controller 94:A9:90:DF:BB:54, node F8:5B:1B:BF:3F:EC, bridge 10:BD:A3:5A:7C:94). The node and the bridge cannot be
  on this PC USB at the same time.
- Capture serial logs, do not poll them. Run the full sim once (about 4 min), read once. Kill leftover host_test.exe
  if a run was interrupted (it locks the exe and the next link fails).
- Say plainly what is unverified. Every distinct error state gets its own message and code.
- Keep replies short. Edit scripts: no backslashes through a heredoc, long heredocs fail (write in chunks), check that
  every replace matched.

## Picking up on another computer
`git clone https://github.com/Shawnson333/aerosentry-controller.git`, `git checkout v1-beta`, install PlatformIO.
Host sim needs `pio pkg install -g --tool "platformio/toolchain-gccmingw32"`. Serial captures in `captures/` are
git-ignored; firmware backups live in Documents, not in git.
