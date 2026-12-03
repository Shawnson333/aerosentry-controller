# Where we left off (2026-12-03, about 01:25)

Branch `v1-beta` on GitHub (main is older; not touched). Read this, then the last two entries of
`docs/PROJECT_NOTES.md` (2026-12-02 and 2026-12-03), then the 2026-11-29 section of `docs/HARDWARE_MIGRATION_NOTES.md`.

## Running when the session ended: the long recharge test (do not lose it)
- Unlimited-time recharge (checklist 8.6) on the NEW half-size chamber, saturated beads, started on the screen
  2026-12-03 00:24:41. The user wants it to end on its own (S16 after the cool down safety check and the 15 min purge).
- Controller (Waveshare 4.3, COM4, MAC 94:A9:90:DF:BB:54) runs e87102d.
- Capture: `captures/recharge-long-20261203-0021.txt`, a detached `capture_serial_stamped.py` process, 24 h limit
  (stops by itself about 00:21 on 2026-12-04). At 56 min: chamber 239 F, exit air (toF) 151 F, To-Engine 79%.
- If the PC restarted, the capture is gone: start a new one, no reset:
  `~/.platformio/penv/Scripts/python.exe tools/capture_serial_stamped.py --port COM4 --seconds 86400 --out captures/recharge-long2-<date>.txt`
  (system Python has no pyserial; use PlatformIO's.)
- Read the log ONCE when the user says it ended. Report: heat-up time, overshoot and hold spread, heater switches per
  hour over time (did they drop as the chamber heat-soaked?), exit-air temperature trend, To-Engine RH trend at pulse
  end, time to 3 good samples, cool down time, safety samples, purge, total time, stop code, vent pulse steps and any
  rejected chamber readings (flags 0x0B). These are the reference numbers the user wants.
- The bridge Heltec (10:BD:A3:5A:7C:94) was unplugged for USB room; remote page is offline until it is back.

## Done 2026-12-02/03 (pushed)
- Short recharge on the new chamber: peak 245.7 F, hold mean 238.6 F, 68 to 240 F in 1 min 55 s; heater relay about
  3 switches a minute in the hold; rejected chamber readings 1.2% (bench wiring suspected).
- Stop during a recharge now cools down venting outside first (S01/S02 at the end). Desiccant lock (NVS): purge and
  remote dryer refused; local dryer runs a full recharge first, then starts. Admin: End cycle (S22, instant, test only)
  and Clear lock. LOG line has toF/fromF. Sim 235 checks before the Admin buttons; Admin scenarios run alone.
- 8DI-8RO bring-up (bringup/8di8ro, COM11, MAC E8:F6:0A:D7:15:A4): native USB, onboard I2C SDA 42 / SCL 41,
  TCA9554 0x20 + PCF85063 0x51, relays RO1-RO8 = bits 0-7 active high (8 clicks heard), no relay at power-up
  (TCA9554 starts config 0xFF, output 0xFF: write output 0x00 BEFORE config), RTC needs its battery. DC input label
  7-36 V; the user will feed 12 V. Factory backup in Documents\AeroSentry firmware backups\2026-12-03-8di8ro-factory.

## Next
1. Long-test results (above). Then decide: heater switching (min on/off time, wider hysteresis or an SSR), whether
   240 F suits the new chamber, intake pre-heat (user is thinking about it; insulation first was my suggestion).
2. 8DI-8RO sensors on I2C (user plan, parts on order): TCA9548A mux, two SHT40, ADS1115 for the NTC, DFRobot SEN0343
   pressure, a spare channel for an ambient sensor. My advice: sensors on the SECOND I2C controller (header pins), not
   the relay/RTC bus, so a damaged sensor cable cannot block heater-off; SEN0343 alone on its own mux channel (its
   address is 0x00, the general call); measure the real vent rise with a water U-tube first (SEN0343 is only
   +/-500 Pa and has no published overpressure rating). Vent limits must be recalibrated in Pa.
3. Port the controller firmware to the 8DI-8RO (headless first, serial + remote page). Remove the valve shunt code.
4. Still open from before: purge check 8.5, From-Engine jump after a purge, stop codes in the radio status packet,
   checklist results column and HANDOFF.md.

## Working rules the user set
- Never flash, start or stop a bench test without being told; always pin the upload port (check the USB serial number:
  controller 94:A9:90:DF:BB:54, node F8:5B:1B:BF:3F:EC, bridge 10:BD:A3:5A:7C:94, 8DI-8RO E8:F6:0A:D7:15:A4).
  Back up a board before flashing it (a full 16 MB read takes about 30 min over native USB; the boot area plus the
  active app is the quick option).
- Capture serial logs, do not poll them. Run the full sim once (about 4 min), read once. Kill leftover host_test.exe
  if a run was interrupted.
- Say plainly what is unverified. Every distinct error state gets its own message and code.
- Keep replies short. Edit scripts: no backslashes through a heredoc (they collapse), long heredocs fail (write in
  chunks), check that every replace matched.

## Picking up on another computer
`git clone https://github.com/Shawnson333/aerosentry-controller.git`, `git checkout v1-beta`, install PlatformIO.
Host sim needs `pio pkg install -g --tool "platformio/toolchain-gccmingw32"`. Serial captures in `captures/` are
git-ignored; firmware backups live in Documents, not in git.
