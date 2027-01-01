# Where we left off (2027-01-01)

Android agent: begin with [corrected RH acceptance checks](docs/android/HANDOFF.md). Monitor a7db89b is built but not installed. Provider v1-beta eafa871 is not deployed. See the Jan 31 beta milestone in `origin/v1-beta:docs/PROJECT_NOTES.md` and the current v1-beta handoff instead of the historical board notes below.

Current state only. Rules live in `.github/copilot-instructions.md` and `.github/instructions/`; history and numbers in `docs/PROJECT_NOTES.md`
(read only the 2026-12-16 and 2026-12-17 entries unless more is needed). Android work is on `android-app`. Controller notes refer to `v1-beta`. Check git status and HEAD for local changes. No hardware action is authorized by this handoff.

## State: all three boards flashed (tags flash-controller-2026-12-18, flash-panel-2026-12-17, flash-heltec-bridge-2026-12-16)
- **Controller** (env `controller-8di8ro`, COM11, USB serial E8:F6:0A:D7:15:A4), **panel** (env `panel-43`, COM4, 94:A9:90:DF:BB:54), **Heltec bridge** (`nodes/heltec-radio`, COM6, 10:BD:A3:5A:7C:94; the board on COM10, F8:5B:..., is a different Heltec). Link version 3.
- **Flashed features and verification status** (details in PROJECT_NOTES 2026-12-16):
  - Purge 1 h maximum (S25).
  - **Engine Heat**: RO7 drives a dumb heater, modes "On and hold" 1-24 h and "Below temperature" 32-55 F (on below, off at +2 F, 1-10 days or until stopped), independent of the cycles, sensor loss 2 min restart / 5 min S26, resumes from NVS, Recharge blocked while on (one 15 A circuit). Panel page, remote on/off (REMOTE_ENGINE_HEAT_ON/OFF, on uses the settings saved at the unit), web page buttons. Needs a bench test (RO7 clicks, the heater on the circuit, ambient reading in the enclosure).
  - Recharge cycle log line now ends with `dKpa peak/base` (outlet minus ambient) and `From air N F` (the arriving pre-heated air). Logging only.
  - **SD logger** on the controller TF slot: serial tee, `/idle`, `/runs`, `/data` (readings CSV), `/events.csv` (created on a qualifying event), E04 no usable card / E05 write failed / E06 full. The framework's `Wire.cpp` errors may bypass the log capture (unverified).
  - Main screen redone: 2x2 grid (Purge, Dryer / Recharge, Engine Heat), From Engine top left and To Engine top right with the percent centred under the name, no diag or idle sensor-status line; Admin diag toggle removed. User confirmed the layout looks good.
- **Remote link:** the first Heltec plugged in was the wrong one. The controller hears the bridge (beacons) and the bridge prints STATUS lines with the new keys. The phone page needs `tools/remote_bridge.py` running on the PC (it was started hidden tonight with `python -u tools/remote_bridge.py`; logs `captures/remote_bridge_out.txt`; restart it after a PC restart). Phone URL (Tailscale): http://100.110.107.102:8080/ . The command path (start/stop from the phone) is still untested.

## Android handoff (2026-12-26)
- On 2026-12-26, updated io.aerosentry in place on Samsung SM-S938U with adb install -r from android-app at c5d765f. Installed base APK and local debug APK matched SHA-256 a9ce32e55992fe4b4611b6824620ee978b4ff5def6171903ddcac97231eac103. Previously, 17 offline checks passed and idle and active previews rendered.
- Build from android/ with JDK 17 and `.\gradlew.bat :app:assembleDebug "-PaeroHttpHost=100.110.107.102"`. The packaged HTTP exception for http://100.110.107.102:8080 was verified. Next, review Monitor, Setup and History with the user. App not launched by the agent. Saved data and live functionality remain unverified. No hardware tests, controller commands or captures started.
- Controller agent (v1-beta) — User reports ambient unavailable on the installed app. Heltec STATUS and the PC bridge at db0cb8c omit ambient readings. Please review the read-only GET /api/status request in [Android handoff](docs/android/HANDOFF.md#ambient-telemetry-for-the-installed-app) on android-app. Android already consumes ambientValid, ambientC and ambientRh. Get owner approval before changing packet layout. No hardware work authorized.
- See `docs/android/CONTRACT.md` for command limits. No remote Recharge or remote Auto Recharge arming. No SD download API yet. Review through a PR before integration.

## Next test (user) and plan
- **SD verified at idle 2026-12-18:** Controller 98c5a48 flashed on COM11. Installed 32 GB FAT32 mounted with 31,243 MB free. All 907 bytes appended at offset 4,777,558 in /idle/2026-12-18.log matched after flush, close and reopen (captures/sd-readback-20261218-171137.txt). Idle and Engine Heat off confirmed after boot. No captures running.
- **SD diagnostics:** E07 for writer task creation failure, USB mount progress and first real log append readback per mount (E05 on failure). Earlier silence unexplained. CSV, run logs, sustained writes and power-loss durability unverified. One idle chamber reading jumped to 36.3 F between readings around 74 F, cause unknown. Check before heating.
- **Recharge deferred until saturation.** Copper wrap installed. User has been running one-hour Purges open to atmosphere. On the first saturated Step B run report S09/S21/S19 at startup, peak chamber vs 245 F target / 260 F trip, soak and stage table, heater duty, dropouts / `Wire.cpp` errors / mux losses per hour (old: 7-12 dropouts and 15-70 Wire errors an hour), hourly water ratio and dKpa (x2 about the floor, x3 reference), From air temperature, run records below, end of hot phase, cool down, purge, both safety samples and what remains unverified.
- **Step B (long pump runs) is FLASHED on the controller (introduced in flash-controller-2026-12-17, commit 9f1d6c3), not yet run on a wet bed** (PROJECT_NOTES 2026-12-17): 30 s on / 20 s off for 20 min then 60 s on / 20 s off after the 15 min soak, vent check judged 10 s into a run and every 10 s (S09/S20 as before), cold-front guard 10 C (run ends early, logged, not a stop; the To-Engine probe sits in the end cap, cooler than the chamber, the real size of a cold front is unknown), SHT40 burn-off in every pause only, cool down with the same runs to ambient + 30 F, hot phase 8 h time-only. The record line shows run length, plateau dKpa, exit C start/end, est g, cold fronts.
- **Pre-heat wrap baseline (user: almost 5 ft of copper tube wrapped around the tube; captures/preheat-quick-20261217.txt, old firmware, dry bed, 4 pulses):** From-Engine probe (end cap, in line with the inlet) rose 0.1-0.4 C per 10 s pulse (the old runs fell 1.5 C), cap 36.7 to 39.6 C against a 240-249 F chamber and 19.8 C ambient; To-Engine in the soak 24-29 C. Vent reference unchanged at 1 raw (0.1 Pa); pump-on step median 280 (old 235), peak step about 440-500 (old 540-550): the longer line did not hurt the vent check.
- Other pending benches: Engine Heat from panel and phone, then recovery reset (mux board SDA disconnected for 20 s in a Purge).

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
- Host checks: `& $py tools/host_test.py` (full 4.3 sim, about 40 s, 1007 checks), `--board 8di8ro` (214 checks), `--only <title>`, `tools/test_tools.py`; builds `pio run -e controller-8di8ro -e waveshare-esp32-s3-touch-lcd-43 -e panel-43` and `-d nodes/heltec-radio`.
- Shell note for tools: backslashes through bash heredocs get collapsed; write C++ or Python with escapes via files, not heredocs.

## Picking up on another computer
`git clone https://github.com/Shawnson333/aerosentry-controller.git`, `git checkout v1-beta`, install PlatformIO.
Host sim needs `pio pkg install -g --tool "platformio/toolchain-gccmingw32"`. Serial captures live in `captures/` (every
`captures/*.txt` is git-ignored, copy one in on purpose). Old firmware backups (up to 2026-12-16) are in Documents\AeroSentry firmware backups, not in git; newer flashes are tags in git.
