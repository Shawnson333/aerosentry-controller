# Where we left off (2026-12-04)

Current state only. Rules live in `.github/copilot-instructions.md` and `.github/instructions/`.
Branch `v1-beta` on GitHub (main is older; not touched). Read this, then the 2026-12-03 and 2026-12-04 entries at the
end of `docs/PROJECT_NOTES.md`, then the 2026-12-04 sections at the end of `docs/HARDWARE_MIGRATION_NOTES.md`.

## Now: 8DI-8RO hardware changeover (recharge testing paused by the user)
- The user is wiring the I2C sensor bus to the Waveshare ESP32-S3-ETH-8DI-8RO (COM11, MAC E8:F6:0A:D7:15:A4).
  A few parts are still in the mail (a day or two).
- Wiring (agreed): sensor bus SDA GPIO 1 (header 23), SCL GPIO 2 (header 25), mux RESET GPIO 21 (header 22).
  GPIO 47/48 stay with the SD card (logging later). Free: 3, 43, 44. Header pin numbers are from Waveshare's image.
- Mux: "I2C Expansion Board" TCA9548A, VCC from 3V3, A0-A2 switches to GND (0x70), RESET has its own 10k.
  Channels: J1 ch0 To-Engine SHT40, J2 ch1 From-Engine SHT40, J3 ch2 ambient (SHT40, all humidity sensors are SHT40;
  mount away from the unit's heat), J4 ch3 DFRobot SEN0343 alone (address 0x00), J5 ch4 ADS1115 (0x48).
- No pull-ups on the mux channels (user: keep it simple; the probes likely carry them). If a channel is unreliable,
  first fix is 10k SDA/SCL to 3V3 on that channel.
- ADS1115 (Adafruit, as built 2026-12-09): A- (AGND) - NTC - A0 - 10k - A+ (AVDD); NTC on the low side, A1 to A+. SEN0343 on 3V3, high port (the one closer to its connector) to the tee, sensor above the tee.
  Flyback diodes across the pump and valve coils (pump switching is the suspect for the pressure spikes).
- Bring-up firmware for this plan: `bringup/8di8ro` (bf67fd2). Builds; NOT flashed (the board still runs the
  12-03 bring-up). Commands: scan, serials, press [s] (pressure stream ~10/s for the water-column calibration),
  muxreset, p N, sweep, off, time, settime, banner. Codes B01-B17 (B08 retired; B10 = sensor bus did not start).
  Unverified: SEN0343 protocol (datasheet only, not checked against DFRobot's library; ESP32 addressing 0x00),
  header pins.
- Next steps with the user: flash the bring-up when told (check the USB serial number first), scan, read every sensor,
  water-column calibration of the SEN0343 (5 cm and 10 cm of water = about 490 and 980 Pa), then port the controller
  firmware to the 8DI-8RO.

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

## Boards and firmware
- Controller (Waveshare 4.3, COM4, 94:A9:90:DF:BB:54) still runs the **24 h TEST build**
  (env waveshare-esp32-s3-touch-lcd-43-24h). Flash the normal env before any real use. Desiccant lock is set.
- Sensor node F8:5B:1B:BF:3F:EC unchanged. Bridge Heltec 10:BD:A3:5A:7C:94 was unplugged for USB room.
- Backups: Documents\AeroSentry firmware backups (2026-12-03-before-clear-lock, -before-24h-test, -8di8ro-factory).

## Picking up on another computer
`git clone https://github.com/Shawnson333/aerosentry-controller.git`, `git checkout v1-beta`, install PlatformIO.
Host sim needs `pio pkg install -g --tool "platformio/toolchain-gccmingw32"`. Serial captures live in `captures/` (every
`captures/*.txt` is git-ignored, copy one in on purpose); firmware backups live in Documents, not in git.
