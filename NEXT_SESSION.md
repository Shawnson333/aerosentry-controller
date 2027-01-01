# Where we left off (2027-01-01)

## Current - v1-beta target Jan 31, not cleared for aircraft testing
- Installed: controller 4dfe77b, panel 1d45eb1, Heltec 37fa74f. No new flash, Android install or bridge restart. Last ADC capture scheduled to end ~16:35; end not verified. Earlier PID references are historical, not permission to access anything.
- Start with [January v1-beta milestone](docs/PROJECT_NOTES.md#v1-beta-january-2027). Code: eafa871 corrected line RH for display/logging only, 23-byte radio status, panel flag, bridge/web; android-app a7db89b. Raw control inputs preserved. 2e17b86 adds 100 ms bounded deferral for new routine SHT jobs only. Five firmware builds, 94 focused host checks, 33 Python tests, five web cases, 13 Android contract tests and debug build passed. No full simulations or live verification. Update bridge and Heltec before controller; coordinate panel and Android. See docs/android/HANDOFF.md.
- Next: verify physical supply and ADC anomalies before any powered testing. Keep Recharge off. Jan 31 release gates and open decisions in docs/PROJECT_NOTES.md. No automatic retry, threshold, thermal, relay map or pump profile changes approved.

## Jan 1 - both boards flashed at 1d45eb1
- Verified USB identities and upload hashes, panel-43 COM4 then controller-8di8ro-sim7080 COM11. Both Jan 1 flash tags verified on origin. No Heltec or modem flash.
- Authorized controller reboot: Idle, outputs 0x00 at boot, RTC ready, SD readback PASS. E08 and E01/E02 while HAT and panel off. Both captures finished and reviewed; none active.
- Panel COM4 and controller COM11 USB powered, AC off, HAT isolated. Owner reports panel Idle, Engine Heat off, no link warning, 62 F / 76%, 00:31 Jan 1. Heltec bridge verified COM6 10:BD:A3:5A:7C:94 by USB enumeration only. Next: verify PC bridge and compare Android ambient. Keep Recharge off.

- PC bridge was stopped. Started hidden with approval (PID 14184, listener child 20164). Both localhost and http://100.110.107.102:8080/ returned HTTP 200 from PC. Owner confirmed web data and native Android ambient match panel with cellular inactive via Heltec/PC.
- Owner confirmed RO7 switched on and off from both panel and phone with AC off. Heater load untested. Owner verified short Admin 1 h Purge countdown and manual STOP, RO1/RO3/RO5 on then off. Automatic expiry untested.
- Four owner-run jug fills: estimated median 9.74 L/min (585 L/h) assuming 3.83 L, including startup, not unrestricted flow. See PROJECT_NOTES. Reconfirm power, pump, Engine Heat and original dry vent connection before further tests.

## Jan 1 - 12 h Admin Purge COMPLETE; diagnostic capture last seen at 14:54
- USB confirmed S25 at 14:40:07 after 12 h, outputs 0x00. Zero Wire errors during run; one A0 read failed just after shutdown. 16 low spikes with A1 dips and one high with A0 dip. Post-run A1 indicated 3.6975 V. Physical rail check outstanding before further operation. No Recharge. SD not independently reviewed. See PROJECT_NOTES for hourly results.
- Active captures/purge-adc-20270101-023535.txt COM11 PID 8992 child 2040 until ~16:35:35. Authorized post-run snapshot through 14:54:11. Final read authorized after capture completion. No polling.

## Jan 1 - earlier diagnostic checkpoints
- Authorized interim snapshot 11:36:38 confirmed start 02:40:06, nominal expiry 14:40:06. Owner reports no warnings. Both capture PIDs verified. 15 isolated chamber jumps, ADC voltage excursions on either channel, zero Wire errors. Elevated A1 not independently verified; recommend stopping pending check. Final read authorized after completion, no further interim reads without permission.
- Controller COM11 E8:F6:0A:D7:15:A4, captures/purge-adc-20270101-023535.txt, PID 8992 (Python child 2040), 02:35:35 to ~16:35:35 local, passive no reset. One authorized baseline read complete; final read authorized after completion, no polling. Owner confirmed awake operator for 12 h. AC off at baseline. Confirm idle, Engine Heat disarmed and dry open path before supervised local run. No Recharge.
- 61 valid NTC lines, no flagged samples or Wire errors. A1 indicated 3.323-3.404 V, not independent supply measurement. SD after flash unverified.

- 02:38 owner reported AC on, Idle, Heat disarmed, setup confirmed. Additional authorized snapshot 02:38:20-02:39:20: A1 median 3.682 V vs USB 3.362 V. Unexpected on nominal 3.3 V rail; hold Purge pending independent verification. No new run confirmed. Final read still authorized after completion.

- 02:41 owner confirmed Purge started around 02:40 and plans rail check after run. Treat as active until confirmed otherwise. Exact start, duration setting and outputs not independently verified. Recommended STOP CYCLE and AC off pending rail verification. Capture left untouched.

## Jan 1 - controller diagnostics flashed
- Controller only: controller-8di8ro-sim7080 COM11 verified, 4dfe77b pushed and tagged flash-controller-2027-01-01-2, upload hash verified. Panel remains 1d45eb1. AC off, panel USB disconnected, modem unpowered at upload. Next: separately authorize passive capture and read to check NTC output. Boot, SD and live diagnostics not yet verified on this revision.

## Jan 1 - before diagnostic flash: Purge and capture stopped
- Final read confirmed 01:04:37-02:28:45 S01 USER_STOP. Owner confirmed Idle, pump off, unit AC off, panel USB disconnected, modem unpowered. Controller COM11 MAC verified. Authorized capture stop at 02:32:31; PIDs 13444 and 7004 exited. No active capture. Installed firmware remains 1d45eb1.
- Prepared unflashed 8DI-8RO NTC diagnostics (paired ADC counts, volts, timing and validity in USB/SD text). 12 focused sensor checks and controller-8di8ro-sim7080 build passed. No live verification. Before a future approved controller flash, arrange capture release separately and recheck isolation including relay-board modem power. No unattended run or Recharge.
- Account for possible pump warming in final analysis. Separate gradual temperature trends and cross-sensor offsets from isolated chamber jumps relative to adjacent NTC readings.
- Authorized interim reads: first start 01:04:19 stopped S01 01:04:23, restart confirmed 01:04:37 (nominal expiry ~13:04:37). Through 02:15:27 eight isolated chamber jumps >=20 F, one Wire error, no flagged samples. Through 02:21:04 largest minute-median chamber offsets +10.2 F vs From, +9.5 F vs To. Owner intends to sleep; advised STOP before sleep. Final read only after completion unless separately authorized.
- Closed capture captures/purge-12h-20270101-005714.txt, controller COM11 E8:F6:0A:D7:15:A4. Final run 5030 sensor lines, no flags or Wire errors, nine isolated chamber jumps.
- Owner confirmed pump 100% duty, AC off, Idle, Heat disarmed, engine disconnected, chamber cool, water removed, dry open path and original vent restored, SD installed, PC plugged in. Confirm supervision and power setup before local start. Prior rating 300-360 L/h conflicts with jug estimate; report scenarios. No Recharge.

- 01:01 Before start: panel USB unplugged, controller USB and Heltec connected, unit AC off. Owner confirms modem powered from relay board only, previously used with AC and controller USB together.

## Dec 31 preparation (superseded by Jan 1 flashes)
- Use v1-beta. Confirm clean tree, HEAD and origin before flashing. Last known installed panel 37fa74f, controller 16fc246. No new captures started. Dec 27 capture schedule is historical. Confirm current setup and idle with Engine Heat off. Get explicit approval per board. Push flash tags for the actual date and revision before each upload. Verify USB MAC and pin the actual port.
- First panel-43 (94:A9:90:DF:BB:54, previously COM4). Confirm controller AC off AND controller USB unplugged. Then unplug panel USB, keep AC off, confirm HAT power isolated and connect controller-8di8ro-sim7080 (E8:F6:0A:D7:15:A4, previously COM11). No Heltec, sensor node or modem flash.
- Follow docs/PURGE_BENCH.md. Three identical rising-water trials in one 5-gallon bucket replace the earlier fixed-depth plan. Check final immersion before deciding if pressure measurement is feasible. Original pressure tap sees Recharge only. Restore and verify before any other operation. Confirm SD and separately authorize USB logging and reading for the supervised 12 h run. No remote Recharge or Auto Recharge. No full simulations.
- Scheduling and adaptive Recharge remain evaluation plans. No change to 8 h hot maximum. Investigate idle chamber jumps before heating.

## Dec 31 review
- Owner confirmed standalone Purge bypasses the vent tap. No pressure interlock in standalone Purge. Dec 9 SEN0343 water test reached 10 cm (~4 in), indicated ~3.1x low, correction unverified. No relocation confirmed. Ensure original vent sensing restored before any Recharge.
- Owner plans open-air bench Purge after panel and controller update. Still unflashed. For I2C comparison request separate USB capture permission before start, since SD may omit Wire.cpp lines.
- Keep existing relay board and 260 F cutoff. Source now targets 243 F with 238 F restart, hardware still targets 245 F. See docs/PURGE_BENCH.md for flow worksheet, sensor scheduling and adaptive endpoint evaluation. 12 focused heater checks and all three controller builds passed. Investigate bounded retries near switching without extending safety deadlines or accepting stale readings.
- Fetched origin. Both Android Studio worktree (clean) and origin/android-app still a9e658a. Ambient request covered on v1-beta, live check pending. Ask for any newer app handoff location or commit.

## Local Admin bench Purge 2026-12-27 (unflashed)
- Panel Admin bottom left. Select 1-12 whole hours with +/- and tap Purge, then confirm. Controller enforces deadline, saturation and STOP. No automatic Recharge. At 15 s required sensor loss this test stops instead of restarting. Normal and remote Purge stay at 1 h. No Recharge changes.
- 59 focused checks and four firmware builds passed. No live test or flash. Needs panel-43 and controller-8di8ro-sim7080 together after approval. Verify pump continuous-duty rating before a supervised open-air run. Compare steady pump I2C errors against switching.
- Dec 27 Recharge I2C-timing.csv beside Recharge.log. 387 of 402 Wire errors within 0-50 ms of switching, 399 within 0-250 ms. Investigate switching and idle chamber spikes before considering longer heating.

## Completed local Recharge 2026-12-27
- S16 at 11:51:25 after 8 h hot, 74 min cooldown, line purge and both safety samples (16.8%, 15.6% ambient-equivalent against 25%). Hot peak 254.1 F, 12.3% heater command duty, 418 good vent pulses / 0 bad through safety, one skipped cooldown start without steady reference. 402 Wire.cpp error lines, 7 mux recoveries, 157 flagged sensor lines including 9 chamber. No isolated 20 F chamber spikes in the Recharge window. Prior faults unresolved.
- Peak vapor pressure ratio 27.81 at minute 37, last 6.23. Estimated 141.08 g across 350 of 358 runs using free flow, inconsistent with modeled 49 g recent uptake. Do not infer actual mass or change limits. Extracted local C:\Users\sjohn\AeroSentry-Logs\2026-12-27\Recharge-021528\Recharge.log, Hourly.csv and Pulses.csv. Separate Purge began 13:56:57. Extended capture still writing at 13:58.
- Local start confirmed 02:15:28 in baseline file. First chamber sample >=245 F at 02:18:08. Soak ended 02:33:18. Baseline ended 02:37:42.451. Extended capture connected 02:37:42.840 COM11 captures/chamber-extended-20261227-0237.txt PID 22184 (child 30132), scheduled through ~16:37. Passive only. No remote actuation.
- Through 02:45:50 peak 249.6 F, 16 good vent pulses, 0 bad. No recorded stop, 18 Wire.cpp errors and 14 flagged sensor lines (12 pressure, 1 To, 1 ambient). Last valid ratio 19.90 at 02:44:38. Some pulse estimates missing. Prior chamber anomalies unresolved. Recheck status before assuming still running.

## Earlier baseline setup 2026-12-27
- Owner requested full-length logging. Hidden PowerShell PID 19844 waits for the first capture to finish, rechecks COM11 MAC, then starts a separate 14-hour capture at captures/chamber-extended-20261227-0237.txt without reset. Brief handoff gap possible. Second capture not yet confirmed. Logging only, no active safety monitoring. No remote Recharge.
- Controller verified COM11 E8:F6:0A:D7:15:A4. Passive 30-minute capture started at 02:07:42 local, scheduled end 02:37:42, PID 11912, captures/chamber-baseline-20261227-020742.txt. Owner requested the numbers. First 300 readings through 02:12:44 showed 56.0–64.8 F, median 60.7 F, no isolated 20 F jumps. No reset or cycle started by agent. Owner reported 59 F and Engine Heat off and intends local Recharge. Advised against heating pending temperature investigation. No local start confirmed at this point.

## SD archive 2026-12-27
- Owner wants a monitored full Recharge from partial loading. Chamber installed permanently, no weighing available. Hold heat pending investigation of temperature artifacts. Idle originals also show 1,466 isolated chamber jumps (971 low and 495 high, at least 20 F vs both neighbors agreeing within 10 F over 1.7–2.6 seconds). At 00:11:05 the sequence was 63.1, 22.3, 65.0 F.
- Bed-performance.html in the same local archive compares raw vs ambient-adjusted outlet RH and estimates airflow scenarios. Owner notes early test bed sat open for weeks. Treat as a separate starting condition. No Recharge on this card. Candidate 10% trigger under discussion only, no threshold change. Zero raw Purge CSV readings reached 10%, but 226 ambient-adjusted readings exceeded it in two Dec 21 runs. Need installed flow and cooled weights to quantify capacity recovery.
- Owner connected card via D: reader. Copied 47 originals (213,769,043 bytes) and verified SHA-256 against source. Local C:\Users\sjohn\AeroSentry-Logs\2026-12-27\Purge-review.html links to originals, manifest and derived CSVs. Card reinsertion and current hardware state unknown.
- Check Engine Heat before restoring AC. Last CSV 00:11:06 Dec 27 shows cycle Idle but Engine Heat active and commanded on after a 3 h hold started at 23:48:21 Dec 26. Actual heater power and present state unknown.
- 27 Purges Dec 18–26, 21 S25, 5 S01 and 1 S02. Final five-minute To RH medians for first vs last five full runs 5.0% vs 6.0%. Saturation unproven. Investigate chamber probe before Recharge. 153 isolated jumps of at least 20 F vs both neighbors in 24 runs (neighbors agree within 10 F). Dec 26 21:13:10 showed 64.1, 10.1, 65.1 F. Five missing chamber CSV readings. Three idle CSV gaps over 100 seconds. SD sustained writes demonstrated, no durability test.

## Latest bench - 2026-12-26
- Owner reports home Wi-Fi connected on panel at 192.168.1.129, -44 dBm with hotspot off. Intermittent empty scans before joining. Firmware currently conflates failed scans, zero results and filtered results. Cause unresolved. After the Wi-Fi preference step owner reported "cell ready". SIM readiness alone does not verify standby or fallback.
- Cellular data is optional for production orders. Keep SIM7080 firmware on the bench. See the Dec 26 production note in docs/PROJECT_NOTES.md for the existing no-modem build and shipping checks.
- Controller ONLY reflashed 16fc246 (flash-controller-2026-12-26-2). Heltec and panel remain at 37fa74f. Post-flash authorized capture captures/sim-boot-20261226-224218.txt finished, no captures running. Controller idle, relays off, SD ready. HAT 40-pin UART verified TX 63 RX 460 bytes. Data Off correctly released profile 0. COM7 confirmed inactive context, simbase APN retained, AT&T LTE-M registered. USB ping verified before this flash. Earlier E08 cause unresolved. No changes to wiring.
- Owner photos confirmed touchscreen activation from Data off to Cellular on. Panel reported SIM ready, AT&T, -51 dBm, active data context, simbase APN and Low data on. No cloud check or new internet probe. Last setup AC off, panel COM4, controller COM11, HAT USB COM7 with 5 V lead disconnected, Heltec unplugged to free a USB port.
- Pending hardware verification includes Wi-Fi fallback and return, saved policy after reboot, empty-profile recovery after HAT power loss, unattended PWRKEY and cloud/app transport. Wait for explicit approval before further bench operations.

## SIM7080 follow-up 2026-12-26
- Owner confirmed HAT 40-pin header and USB-only HAT power, panel USB unplugged, AC off. Controller USB COM11. Initial capture reset pulse did not restart it. USB reset via esptool read_mac succeeded. Captures sim-boot-20261226-223829 and -223911 ended. Idle, relays off, SD ready, E08 UART no reply. E01/E02 as expected with panel disconnected.
- COM7 confirmed SIM ready. Restored empty application profile 0 to IPv4 simbase and activated it via modem USB. AT&T LTE-M, successful 16-byte ping to example.com 62 ms. UART autobaud, no flow control. Controller data policy remains Off and will release the context when UART works.
- New SIM firmware restores factory-empty profile 0 after checking inactive context and verifies readback. Logs byte counts on state changes. 138 focused checks and controller-8di8ro-sim7080 build passed. No full sims. Controller-only flash and startup capture completed.

## SIM bench 2026-12-26 after flashing
- Owner connected HAT USB and used PWRKEY. AC off, controller USB COM11, panel USB unplugged, HAT 5 V lead disconnected per last setup. COM7 read-only queries found SIM ready, initially NO SERVICE then AT&T LTE CAT-M1 roaming CEREG 0,5 and CGATT 1. All CNACT contexts inactive. CGDCONT 1 IP simbase retained but CNCFG 0 blank (0,0,""). The initial build only wrote on APN edits. Superseded by 16fc246. No settings changes, activation or reset in this check.
- Authorized COM11 capture captures/sim-uart-20261226-223101.txt ended after 45 s, read, no modem transition. UART unverified. Check Settings > Connectivity > Cellular for SIM ready and Data off before enabling. No captures running. Further operations need authorization.

## Deployment 2026-12-26
- All three flashed at 37fa74f, USB identities checked, upload hashes verified and devices re-enumerated. Pushed tags flash-heltec-bridge-2026-12-26 (COM6), flash-panel-2026-12-26 (COM4), flash-controller-2026-12-26 (COM11, controller-8di8ro-sim7080). No HAT or sensor node firmware change.
- PC bridge restarted hidden after Heltec update, listener PID 14692 on loopback and Tailscale port 8080 at last check. No captures started. HAT was unpowered during flash. See subsequent SIM bench above.

## Touchscreen settings (2026-12-26, flashed)
- Owner approved optional RS485 settings/status frames, display-only Wi-Fi joins and focused offline tests/builds. No full simulations. No access to hardware, logs or captures. Wait for explicit permission before flashing, testing or running the live bridge.
- Idle gear opens Settings. Panel saves one personal Wi-Fi profile locally after obtaining an IP (ordinary NVS, no encryption configured). Controller saves Heltec and cellular policy. Wi-Fi and cellular data default off, Heltec on. Select controller-8di8ro-sim7080 for the wired HAT. Data off deactivates application context 0 only. Backup uses 30 s without panel Wi-Fi, not internet reachability. No internet app link yet. See docs/android/CONNECTIVITY.md.
- Offline results: 151 focused checks passed (Connectivity 15, SIM7080 106, Panel client 30). Built panel-43, both 8DI-8RO variants and the standalone 4.3. No hardware verification.
- Verify display, network provisioning, fallback, modem and SD counters on the bench later. Keep bed saturation, Engine Heat and reset checks pending.

## Android ambient status (flashed, live verification pending)
- Reviewed origin/android-app a9e658a. Samsung SM-S938U installed per Android handoff. User reports the SIM HAT is now wired, not verified here. No hardware access, bridge restart or flashing in this session.
- Owner approved extending controller-to-Heltec radio status only. 19-byte 8DI-8RO status carries fresh SHT40 temperature/RH and validity. Updated Heltec accepts legacy 15 and new 19 bytes. Updated tools/remote_bridge.py publishes ambientValid, ambientC and ambientRh in immediate and long-poll GET /api/status. No command or safety changes.
- Pending verification of Android against panel. See docs/android/HANDOFF.md. Physical probe and end-to-end live transport unverified.
- Offline passed 322 8DI-8RO checks, 1009 legacy checks, 32 Python tests and four firmware builds including Heltec radio and both 8DI-8RO variants.

- Connectivity decision 2026-12-22: standalone, optional Heltec, display Wi-Fi, and SIM7080 directly on relay controller without an adapter. Owner approved GPIO43 TX / GPIO44 RX for the opt-in controller-8di8ro-sim7080 build and host checks only. Controller header 13 to H1 pin 5 RXD, 15 to H1 pin 6 TXD, 11 GND to H1 pin 4. HAT translator 3.3 V. First bench use HAT USB power alone, no controller 5 V wire. No hardware operations or flashing authorized. Check power and unattended startup. See docs/android/CONNECTIVITY.md.

Current state only. Rules live in `.github/copilot-instructions.md` and `.github/instructions/`; history and numbers in `docs/PROJECT_NOTES.md`
(read only the 2026-12-16 and 2026-12-17 entries unless more is needed). Branch `v1-beta`; check git status and HEAD for local changes. No hardware action is authorized by this handoff.

## Previous verified baseline (Dec 16-18, superseded by Dec 26 flash above)
- **Controller** (env `controller-8di8ro`, COM11, USB serial E8:F6:0A:D7:15:A4), **panel** (env `panel-43`, COM4, 94:A9:90:DF:BB:54), **Heltec bridge** (`nodes/heltec-radio`, COM6, 10:BD:A3:5A:7C:94; the board on COM10, F8:5B:..., is a different Heltec). Link version 3.
- **Flashed features and verification status** (details in PROJECT_NOTES 2026-12-16):
  - Purge 1 h maximum (S25).
  - **Engine Heat**: RO7 drives a dumb heater, modes "On and hold" 1-24 h and "Below temperature" 32-55 F (on below, off at +2 F, 1-10 days or until stopped), independent of the cycles, sensor loss 2 min restart / 5 min S26, resumes from NVS, Recharge blocked while on (one 15 A circuit). Panel page, remote on/off (REMOTE_ENGINE_HEAT_ON/OFF, on uses the settings saved at the unit), web page buttons. Needs a bench test (RO7 clicks, the heater on the circuit, ambient reading in the enclosure).
  - Recharge cycle log line now ends with `dKpa peak/base` (outlet minus ambient) and `From air N F` (the arriving pre-heated air). Logging only.
  - **SD logger** on the controller TF slot: serial tee, `/idle`, `/runs`, `/data` (readings CSV), `/events.csv` (created on a qualifying event), E04 no usable card / E05 write failed / E06 full. The framework's `Wire.cpp` errors may bypass the log capture (unverified).
  - Main screen redone: 2x2 grid (Purge, Dryer / Recharge, Engine Heat), From Engine top left and To Engine top right with the percent centred under the name, no diag or idle sensor-status line; Admin diag toggle removed. User confirmed the layout looks good.
- **Remote link:** the first Heltec plugged in was the wrong one. The controller hears the bridge (beacons) and the bridge prints STATUS lines with the new keys. The phone page needs `tools/remote_bridge.py` running on the PC (it was started hidden tonight with `python -u tools/remote_bridge.py`; logs `captures/remote_bridge_out.txt`; restart it after a PC restart). Phone URL (Tailscale): http://100.110.107.102:8080/ . The command path (start/stop from the phone) is still untested.

## Engine Heat update (flashed Dec 26, bench pending)
- User confirmed the 42 F armed behavior was correct. On and hold now offers Run until stopped. Existing 1-24 h choice remains. The provisional unlimited hold requires a local start and ends on restart or Stop Heat. Confirm restart and remote preferences. A separate value in the existing indefinite byte prevents old hidden Below flags from enabling unlimited hold. Update both panel and controller together before use. Engine Heat subset passed 59 checks and the full 8DI-8RO simulation passed. Both flashed Dec 26.

## Direct SIM7080 (controller flashed Dec 26, HAT unpowered)
- Separate controller-8di8ro-sim7080 environment uses Serial2 at 115200. Polls for SIM7080 identity, SIM ready, registration, profile 0 (Simbase IPv4) and context state. Can activate inactive profile 0. No operator override, modem power control, broker traffic or cloud commands. Modem events E08-E13. The regular controller build leaves these pins alone. Host checks passed (70 modem, 295 full 8DI-8RO, 1007 single board). Standard and SIM7080 controllers, panel-43 and waveshare-esp32-s3-touch-lcd-43 built successfully.
- Bench pending after owner authorization. Verify actual header revision and modem UART first. Check boot output, PWRKEY after power loss, operator retention, data session, relay and sensor timing. Verify controller 5 V budget separately. No AWS account provisioned here. Hardware status still as listed above.

## Connectivity (2026-12-21)
- Simbase SIM7080, firmware 1951B16SIM7080, USB 1E0E:9205. Installed signed serial driver only. AT COM7, NMEA COM12, Diagnostics COM13. Two unused interfaces unconfigured. SIM ready. Changed NB-IoT only to LTE-M (CMNB=1), IPv4 APN simbase (CGDCONT 1 and CNCFG 0). Auto registration denied, manual AT&T 310410 succeeded on band 12 (roaming). CNACT=0,1 active, DNS and three pings verified 2026-12-21. Left modem connected with manual AT&T selection, COM7 closed. No laptop network routing. Recheck confirmed LTE CAT-M1 and two more DNS-name pings (353/107 ms). User reports US-only Simbase selection and LTE warning contradicted by live data. MQTT and TLS configuration commands available, no broker session. Only panel and HAT detected via USB. Reconnect, carrier fallback, cost and app integration unverified.
- See docs/android/CONNECTIVITY.md for proposed cellular and panel Wi-Fi options alongside Heltec. PANEL_START is LOCAL and must never carry internet commands. Display-only Wi-Fi and optional RS485 network messages approved on 2026-12-26. Keep controller ESP-NOW on channel 1.
- Laptop probe passed both directions via COM7 LTE-M and public test MQTT over verified TLS 1.3 with synthetic data only. Existing loopback /api/status and web page served, local Recharge rejection confirmed. 5,425 cellular TCP payload bytes per trial. Disconnected after two trials. No real controls or private server deployed. See docs/android/CONNECTIVITY.md.
- Android branch f15972b reports a debug APK built and host checks passed, no live verification. See android-app:docs/android/HANDOFF.md for pending review.

## Android collaboration (2026-12-18)
- Native app work belongs on android-app under android/ in a separate checkout. See android/START_HERE.md and docs/android/HANDOFF.md for the shared contract and requests. Keep web for computers and iPhones. No SD download API yet. No remote Recharge or remote arming of Auto Recharge, including automatic dryer starts. Only a locally started dryer may arm it from the unit setting.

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
- Host checks: `& $py tools/host_test.py` (full 4.3 sim, about 40 s, 1009 checks), `--board 8di8ro` (322 checks), `--only <title>`, `tools/test_tools.py`; builds `pio run -e controller-8di8ro -e waveshare-esp32-s3-touch-lcd-43 -e panel-43` and `-d nodes/heltec-radio`.
- Shell note for tools: backslashes through bash heredocs get collapsed; write C++ or Python with escapes via files, not heredocs.

## Picking up on another computer
`git clone https://github.com/Shawnson333/aerosentry-controller.git`, `git checkout v1-beta`, install PlatformIO.
Host sim needs `pio pkg install -g --tool "platformio/toolchain-gccmingw32"`. Serial captures live in `captures/` (every
`captures/*.txt` is git-ignored, copy one in on purpose). Old firmware backups (up to 2026-12-16) are in Documents\AeroSentry firmware backups, not in git; newer flashes are tags in git.
