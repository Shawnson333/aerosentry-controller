# Where we left off (2026-12-18)

Current state only. Rules live in `.github/copilot-instructions.md` and `.github/instructions/`; history and numbers in `docs/PROJECT_NOTES.md`
(read the entries dated 2026-12-16 at the end, nothing older unless needed). Branch `v1-beta` (main is older; not touched). Everything below is committed and pushed.

## State: all three boards flashed with this session's work (tags flash-controller-2026-12-16, flash-panel-2026-12-17, flash-heltec-bridge-2026-12-16)
- **Controller** (env `controller-8di8ro`, COM11, USB serial E8:F6:0A:D7:15:A4), **panel** (env `panel-43`, COM4, 94:A9:90:DF:BB:54), **Heltec bridge** (`nodes/heltec-radio`, COM6, 10:BD:A3:5A:7C:94; the board on COM10, F8:5B:..., is a different Heltec). Link version 3.
- **Rules of the session:** never flash, upload or start a test unless told. No firmware backups any more: before each flash commit, push and tag (`flash-<board>-<date>`). Flashing the panel needs the controller's AC off and its USB unplugged (RO6 otherwise resets the panel). Capture with `tools/capture_serial_stamped.py` as a hidden Start-Process, read only when told. Keep chat short (user asked to condense).
- **Built and flashed, NOT yet tested on hardware** (details in PROJECT_NOTES 2026-12-16):
  - Purge 1 h maximum (S25).
  - **Engine Heat**: RO7 drives a dumb heater, modes "On and hold" 1-24 h and "Below temperature" 32-55 F (on below, off at +2 F, 1-10 days or until stopped), independent of the cycles, sensor loss 2 min restart / 5 min S26, resumes from NVS, Recharge blocked while on (one 15 A circuit). Panel page, remote on/off (REMOTE_ENGINE_HEAT_ON/OFF, on uses the settings saved at the unit), web page buttons. Needs a bench test (RO7 clicks, the heater on the circuit, ambient reading in the enclosure).
  - Recharge cycle log line now ends with `dKpa peak/base` (outlet minus ambient) and `From air N F` (the arriving pre-heated air). Logging only.
  - **SD logger** on the controller TF slot: serial tee, `/idle`, `/runs`, `/data` (readings CSV), `/events.csv`, events E04 no usable card / E05 write failed / E06 full. A 256 GB card is in but unformatted: the mount fails after the card answered (`mount_to_vfs failed`), so the pins 45/47/48 in SD-MMC 1-bit mode are very likely right. **Needs a FAT32 card (smaller, 8-32 GB) to test.** The framework's `Wire.cpp` errors may bypass the log capture (unverified).
  - Main screen redone: 2x2 grid (Purge, Dryer / Recharge, Engine Heat), From Engine top left and To Engine top right with the percent centred under the name, no diag or idle sensor-status line; Admin diag toggle removed. User confirmed the layout looks good.
- **Remote link:** the first Heltec plugged in was the wrong one. The controller hears the bridge (beacons) and the bridge prints STATUS lines with the new keys. The phone page needs `tools/remote_bridge.py` running on the PC (it was started hidden tonight with `python -u tools/remote_bridge.py`; logs `captures/remote_bridge_out.txt`; restart it after a PC restart). Phone URL (Tailscale): http://100.110.107.102:8080/ . The command path (start/stop from the phone) is still untested.

## Next test (user) and plan
- Pre-heat wrap: the user is adding 3-4 turns of soft aluminum tube under the blanket and about 8 in of unheated silicone to the inlet end cap (the From-Engine probe sits 1.5 in in front of the inlet, in line: it reads the arriving air). Then a full 16 h Recharge (needs the chamber saturated again) as the snubber and wrap comparison. Report: peak chamber vs the 245 F target and 260 F trip, soak and stage table, dropouts / `Wire.cpp` errors / mux losses per hour (old: 7-12 dropouts and 15-70 Wire errors an hour, bus lost for good twice before the snubbers), water ratio and dKpa hourly (x2 is about the floor, x3 the user's reference), From air temperature, end of the hot phase, cool down, purge, the two safety samples, then what is unverified. S09 at the first pulse would mean the wrap restricts the flow too much.
- **Step B (long pump runs) is FLASHED on the controller (tag flash-controller-2026-12-17, commit 9f1d6c3), not yet run on a wet bed** (PROJECT_NOTES 2026-12-17): 30 s on / 20 s off for 20 min then 60 s on / 20 s off after the 15 min soak, vent check judged 10 s into a run and every 10 s (S09/S20 as before), cold-front guard 10 C (run ends early, logged, not a stop; the To-Engine probe sits in the end cap, cooler than the chamber, the real size of a cold front is unknown), SHT40 burn-off in every pause only, cool down with the same runs to ambient + 30 F, hot phase 8 h time-only. The record line shows run length, plateau dKpa, exit C start/end, est g, cold fronts.
- **Pre-heat wrap baseline (user: almost 5 ft of copper tube wrapped around the tube; captures/preheat-quick-20261217.txt, old firmware, dry bed, 4 pulses):** From-Engine probe (end cap, in line with the inlet) rose 0.1-0.4 C per 10 s pulse (the old runs fell 1.5 C), cap 36.7 to 39.6 C against a 240-249 F chamber and 19.8 C ambient; To-Engine in the soak 24-29 C. Vent reference unchanged at 1 raw (0.1 Pa); pump-on step median 280 (old 235), peak step about 440-500 (old 540-550): the longer line did not hurt the vent check.
- **SD card:** a new 32 GB FAT32 card was installed 2026-12-18; the controller (already flashed with the logger) should say `SD card ready` within 30 s and start `/idle`, `/data`, `/events.csv`. Not yet checked: look for E04/E05 and the files first thing; the 256 GB card failed `mount_to_vfs` (raw/exFAT).
- Then: bench the recovery reset (unplug the mux board SDA for 20 s in a Purge); Engine Heat bench; SD card test; remote command test.

## Findings to carry (PROJECT_NOTES has the numbers)
- 13 h hot on the old build: water ratio against ambient 3.1 peak, about 2.0 flat from hour 8; exhaust dew point 17 C to 13 C. User: about 2x is probably as good as this setup gets; **3x is the value to keep in mind for a future ratio rule** (not built).
- Desiccant about 2 lb, orange indicating silica gel (COA: 8% at 20% RH, 13% at 35%, 21% at 50%): working capacity about 95 g, saturation about 150 g. Airflow (14% duty) is the likely limit of the drying speed.
- The cold exhaust reads dry whether the beads are partly or fully recharged. The proposed "+3.5 kPa = 10-12% cooled RH" table and "3.5-5 h" are unsupported: build the cooled-RH table from data (Force cool down at different dKpa values) and weigh the chamber before and after a run.
- Force cool down proven on hardware 2026-12-15/16 (peak 249.6 F at the 245 target, S16, samples 10.0% and 9.1% at ambient).

## Open items / to-do (remind the user when reviewing outstanding items)
- Second chamber thermistor under the mat (spare ADS1115 channel; log-only first).
- Side-by-side From vs ambient probe check after a cool down.
- Pump flow measurement through the finished wrap and bed; zero-cross SSR if the snubbers are not enough; heater gating during sensor reads (option 3, held back).
- Lock plan B ("lock means beads known bad", never set by starting a Recharge) was not built.
- Blocked-tube test (finger over the vent) still to do; vent thresholds untouched (min step 50, blocked 4500, 0.1 Pa); they must be recalibrated for continuous flow and the longer tube.
- SD logger extras not done: Admin card status, a graphing tool for `/data`, rotating `/events.csv`.
- The `Admin: Force cool down pressed` line prints twice: cosmetic.

## Boards and wiring (as built)
- 8DI-8RO relay map: RO1 pump, RO2 heater, RO3 fan, RO4 To-Engine valve, RO5 From-Engine valve, RO6 panel power (NC, reset after 30 s link loss), RO7 Engine Heat (the Typhoon 600 W heater), RO8 AUX accessory. E-stop kills all power in hardware. Snubbers are on the heater relay.
- Sensor bus SDA GPIO 1, SCL GPIO 2, mux RESET GPIO 21 (the TF slot is on GPIO 45/47/48, CS not connected: no conflict). Mux TCA9548A 0x70: ch0 To-Engine SHT40, ch1 From-Engine, ch2 ambient,
  ch3 SEN0343 pressure, ch4 ADS1115 (0x48, chamber NTC on the outside of the mat). RS485: 8DI-8RO A+/B- to the 4.3's A/B; terminations off.
- Host checks: `& $py tools/host_test.py` (full 4.3 sim, about 40 s, 1007 checks), `--board 8di8ro` (187 checks), `--only <title>`, `tools/test_tools.py`; builds `pio run -e controller-8di8ro -e waveshare-esp32-s3-touch-lcd-43 -e panel-43` and `-d nodes/heltec-radio`.
- Shell note for tools: backslashes through bash heredocs get collapsed; write C++ or Python with escapes via files, not heredocs.

## Picking up on another computer
`git clone https://github.com/Shawnson333/aerosentry-controller.git`, `git checkout v1-beta`, install PlatformIO.
Host sim needs `pio pkg install -g --tool "platformio/toolchain-gccmingw32"`. Serial captures live in `captures/` (every
`captures/*.txt` is git-ignored, copy one in on purpose). Old firmware backups (up to 2026-12-16) are in Documents\AeroSentry firmware backups, not in git; newer flashes are tags in git.
