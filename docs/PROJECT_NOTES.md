# AeroSentry Project Notes

> **CURRENT V1-BETA TARGET | JANUARY 31, 2027**
>
> [January 1 controller overhaul and release criteria](#v1-beta-january-2027). Read this before using earlier Recharge tuning notes.
> Success means verified dry air after cooling, repeatable recovery and safe fault handling, not maximum heat time.
> This is a development target, not clearance for aircraft use.

Newest sections are at the end. Several older sections are stale;
`docs/HANDOFF.md` section 4 lists them, and where a note and the code disagree, the code wins.

## Audit restoration — 2026-11-20 (logger disabled + display restored)

Restored the garbled commit to the bench-tested state (`bench-2026-11-18` / `35cd9ad`), then kept only the final confirmed rules. The previous notes claimed both "pulsing the pump with ambient air" and "valves closed so no ambient air" at the same time; both cannot be true. The restored cooldown keeps the valves OPEN (ambient air) and the pump ON, exactly as in the validated HEAD (`35cd9ad`/`accffcb`) behavior.

- **SD logger DISABLED** (user request): `src/logging.cpp` now returns false without calling `SD.begin()`, and `main.cpp` prints "SD logger disabled". The Waveshare Type B has no TF slot on the default pins — `f_mount (3)` is the real error — and the open/print/close stalled the LVGL flush thread. Build no longer links `<SD.h>` / `<SPI.h>`.
- **Recharge cooldown (restored)**: pump ON, case fan ON, valves OPEN; exits early when `chamberTemp <= 120 F`? — NO: the validated bench image has NO early 120 F exit. Recharge cooldown is `(phaseElapsed() >= RECHARGE_COOLDOWN_MS)` only, then the 2 safety pulses. The loose 10 s / 10 min pulse defines are NOT present in the bench tree — they were added only in the garbled diff and are now removed. Do not re-enable them without bench validation.
- **Failed recharge fan-hold**: the validated `rechargeFailureCooldown()` does NOT have the 120 F / 2 h fan-hold. That logic was part of the garbled rewrite and is now reverted. Failure keeps venting outside and cools for the full `RECHARGE_COOLDOWN_MS` before closing valves.
- **Display flicker**: `UI_BG_COLOR` (0x0A1628) unchanged. Restored `displayWritePixels()` byte-for-byte to bench-2026-11-18 (small-update vsync guard `<400 && <80`, large windows ungated). The magenta/yellow flashes were the partial `0x00` RAW bytes path in that good build — not a regression. If flicker persists, it is the panel, not the vsync flag.
- **Admin pressure tap (2026-11-20)**: `uiUpdateAdmin()` now shows `Vent press` (raw), `Vent avg` (running ambient average, pulse peak, step, OK/NO FLOW), and `Pulses good/bad`. If the step never reaches 20,000, the safety path is provably armed. Serial `capture_serial.py` on COM4 will print the same `Vent ambient sample` lines per 30 s and `Vent pressure raw ... peak ... step` per pulse.
- **Blocked test note (2026-11-20)**: the previous test reported the safety catch never tripped with the air line disconnected. That is consistent with `VENT_PRESSURE_SAMPLES=6` and `_ventGoodPulses==0` gating: a bad count of 1–5 without a fault will not stop the cycle. The fix is to judge the *first* pump pulse — see `evaluateVentPressure()`.
- **2026-11-20 safety fix**: `evaluateVentPressure()` now treats a single 10 s pulse with no `+20,000` over the ambient average as a safety shutdown (`stopWith(VALVE_SUSPECT)`). Any good pulse does NOT hide a later bad pulse — each pulse is judged independently. Watch `Vent pressure raw ... peak ... step ... NO FLOW` then `Vent pressure fault - pulse did not rise 20,000 over ambient` on COM4. Admin page now shows the same `Vent avg` / `Pulses good/bad`. Note: `_ventPulsePeak` is reset after judging each pulse, so the next 10 s window starts clean.



- **Reserved for full bench test**: validate the loose cooldown pulses against the 120 F heat-soak curve; do not run the 3-round 120 V test on the garbled binary.

## Where we are — 2026-11-18, bench test

Mostly successful all-up run. Sensors, radio, display, touch, clock, relays, heater cap, and the recharge state machine all worked. The valves did not. They are the wrong part. Replacement requirements are in the recharge valve section below. Do not tune `VENT_PRESSURE_MIN_STEP` from tonight's counts.

**Known-good firmware is git `35cd9ad`, "Add vent pressure check, two valves, and bench test mode."** Tag `bench-2026-11-18` points at that commit. Both boards are running that tree:

- Waveshare was already on `35cd9ad`. It was not reflashed. Boot line is `XL9535 outputs OFF (K1 unused)`. COM4 during the test.
- Sensor node was still on the older image at the start, so the controller ignored its packets. Flashed `nodes/heltec-sensor` to COM10 from `35cd9ad`. MAC `F8:5B:1B:BF:3F:EC`. Boot line is `Vent pressure DOUT 48 SCK 47 ready`.
- Later commits may enable the unused aux relay channels and update these notes. That does not change pump, heater, fan, or valve bits. Do not reflash the Waveshare just to pick that up. The image on the board is the tested one.

What passed, with AC on:

- Packet v3, flags `0x0F`. To-Engine about 27% RH at idle. From-Engine about 14% at idle, higher once recharge moved air. Chamber about 59 F at rest after the 10k was moved to ground. It had been on 3.3 V, which held GPIO 4 at 3119 mV and the firmware rejected it.
- HX711 on 3.3 V. Module `OUT` is GPIO 48, `SCK` is GPIO 47. Idle raw about 1,199,000. Quiet wander about 560 counts.
- XL9535 and DS3231M ACK. Display and touch came up. GT911 at 0x5D.
- Bench recharge cap is 120 F (`RECHARGE_TEST_MODE` 1). The heater reached it and cycled off. Pump stayed off until the pulse, then ran with both valve bits set (`0x3A` = pump + fan + K5 + K6).
- First recharge learned baseline 1,199,286. End-of-pulse steps were +5,901 and +5,434. A later pulse, after the valve plumbing was reworked, was +19,253. The firmware called them OK against the placeholder gate of 8. That gate is inside the noise. The steps themselves are choked-orifice pressure, not a divert.
- Valve-current check and the humidity ladder stayed compiled out. The `valveMv` print sat near 280 mV all night, including with the relays off. Ignore it.

What failed:

- USS-PSV00033 clicks and the relay LED lights, and purge (valves at rest) sends the air the right way. Energized, most of the flow still goes to the engine and the dump only gets a wisp. It is a 1/8 inch pneumatic pilot valve, not a diverter. See the replacement spec below.
- Early purge, manual, and auto starts were stopped immediately. The first relay wiring was wrong and was corrected before the recharge runs. Do not treat those short starts as a program failure.

Next: replacement valves, then one recharge with a real divert, then set the pressure step from that run. The pressure log from tonight is `%TEMP%\aerosentry-pressure-watch.log` on this PC. It is not in the repo.

## Where we are — 2026-11-11, end of session

Saved locally on `main` at `86a51b5` ("Serve the remote page on the Tailscale address."). Not pushed. `main` is ahead of `origin/main`. Working tree was clean before this note.

Phone path that works today, with the relay board still at home:

- Phone browser, Tailscale connected, opens `http://100.110.107.102:8080/`. History sample is `/history.html`. Do not open the HTML files directly.
- This computer runs `tools/remote_bridge.py`. It must stay awake. It talks USB to the Heltec, which forwards on ESP-NOW channel 1 to the Waveshare.
- Stop was acknowledged: "Already idle. Outputs off." Purge was refused: relay board not connected. Starts stay refused until the XL9535 is back.
- Live humidity can appear when the XIAO is in range. Charts on the history page are sample drawings, not hangar logs.
- Tailscale address can change. If the phone URL fails, run `tailscale ip -4` on this computer. Do not forward port 8080.

Next session, in this order. Do not redo the radio discovery.

1. Done 2026-11-13. The XL9535 and DS3231M are connected. A purge start was accepted, then Stop was accepted. The pump may have run for a moment. The missing-relay refusal is gone.
2. Next: the second V4 is already flashed with MeshCore companion. Test that radio hop before replacing the USB stand-in. Do not flash the stock MeshCore ESP-NOW bridge. Do not join the Heltec to Wi-Fi. Stay on channel 1.
3. Move `tools/remote_bridge.py` to a small always-on computer later. A Chromebox is fine. The phone still uses Tailscale, not a public port.

To resume without rereading the whole chat: read this section and the wiring list below. Do not rebuild or reflash until the new sensors are on the bench.

## Sensor move — bench confirmed

The no-display Heltec WiFi LoRa 32 V4.3 has replaced the XIAO on the bench. Firmware is `nodes/heltec-sensor`. It reads both SHT40 probes and the chamber thermistor, then sends the existing sensor packet on ESP-NOW channel 1. The Waveshare received the packets with all three validity flags set. The XIAO was disconnected. The OLED V4 boards stay the repeater and home node. The Waveshare still owns the relays.

New node MAC: `F8:5B:1B:BF:3F:EC`. Both SHT40 probes answer at `0x44` on their separate buses. Bench readings were about 47% / 45% RH and 21C chamber. Thermistor spread was about 3-16 mV. The 150 mV gate is a starting value, not a final heater-mat proof.

The stainless SHT40 probes use high-precision command `0xFD`. Their addresses cannot be changed, so the two buses stay separate. Runs are about 12 inches inside the same enclosure.

## Wiring — no-display Heltec V4.3

Power every sensor from a side-header 3V3 pin and a side-header GND pin. Do not use 5V. Do not use the Ve pins. Do not add pull-up resistors.

Probe wire key used for the working bench wiring: **red = 3V3, black = GND, yellow = SCL, green = SDA**. The supplied probe diagram labels green as SCL as well as yellow. That is a documentation typo. Green is the data line.

With the board component-side up and USB-C at the bottom, the four positions on the small top connector are, left to right: **GPIO 15, GPIO 16, GPIO 17, GPIO 18**. That connector has no power or ground pins.

To-Engine SHT40, top connector:

| Location | Heltec pin | Probe wire |
| --- | --- | --- |
| Top connector, third from left | GPIO 17 | Green, SDA |
| Top connector, fourth from left | GPIO 18 | Yellow, SCL |
| Side header J3, pin 2 or 3 | 3V3 | Red, VCC |
| Side header J3, pin 1 | GND | Black |

From-Engine SHT40, same top connector:

| Location | Heltec pin | Probe wire |
| --- | --- | --- |
| Top connector, first from left | GPIO 15 | Green, SDA |
| Top connector, second from left | GPIO 16 | Yellow, SCL |
| Side header J3, pin 2 or 3 | 3V3 | Red, VCC |
| Side header J3, pin 1 | GND | Black |

GPIO 26 and 33 are not used.

Chamber thermistor, side header J3:

| Location | Connection |
| --- | --- |
| J3 pin 2 or 3, 3V3 | One thermistor lead |
| J3 pin 15, GPIO 4 | Other thermistor lead, and one side of the 10k resistor |
| J3 pin 1, GND | Other side of the 10k resistor |

The thermistor and resistor are not polarized.

Do not use GPIO 2, 5, or 7. Those are the power amplifier. Do not use GPIO 8 through 14. Those are LoRa. Do not use GPIO 19 or 20. Those are USB. Do not use GPIO 36. That pin switches peripheral power. Do not use GPIO 1. That pin reads the battery.

Bench-confirmed and in the saved firmware:

- Waveshare ESP32-S3 4.3-inch Type B, 800x480. Touch, main controls, clock screen, and the navy AeroSentry splash work. The upload port used so far is COM4.
- XL9535 at 0x21, active-high, two data bytes (port 0 then port 1). K2 pump, K3 heater, and K4 case fan are the confirmed outputs. K5 is the To-Engine valve and K6 the From-Engine valve, both energized together during recharge. K1, K7 and K8 are aux outputs and are enabled in the driver mask, but no cycle drives them. The bench relay board has a faulty K1 channel, so leave bit 0 alone until the custom carrier board replaces it.
- XIAO ESP32-C3 on ESP-NOW channel 1, MAC `AC:27:6E:FC:EF:A8`. Known-good image: `firmware/xiao-sensor-known-good.bin`. To-Engine is D4/D5, From-Engine is D8/D9, both at `0x44`. The chamber 10k divider is installed and `CHAMBER_DIVIDER_INSTALLED` is 1. Spread reject is 150 mV. A dual-port capture showed packets about once a second with no missing sequence numbers.
- Cycle rules below are implemented: 40% To-Engine stop, 60-second purge qualification, purge reminder, 260F / 250F thermal stops, and admin (ten title taps). The recharge chamber retry window is in the same firmware, but it is not yet a finished heater-mat proof. See the next list.

Coded in that same commit, not yet written up as a finished bench proof:

- DS3231M driver at 0x68. It is read at startup, refreshed once a minute, and written from Set Clock and from Done. First installation still needs Set Clock, then Done, with the coin cell installed. Power-loss hold of the purge age has not been recorded as confirmed.
- Chamber retry: after a valid chamber sample, a brief invalid reading holds the previous heater command for up to 6 seconds and cannot newly enable heat. The real heater mat is not in this test yet. When it arrives, watch K3 switching EMI on the thermistor lead and whether a 6-second heat hold near 240F overshoots toward 260F.

Still deferred, on purpose:

- SD card logging. `src/logging.cpp` is a stub. The intended file is `/hangar.csv`.
- History web page. About 30 days, both humidities about once a minute. Charts stay off the operator screen.
- Unattended recharge valves. Do not assign K6-K8 until that sequence exists.
- Heltec WiFi LoRa 32 V4.3, GPS unplugged, no wires to the Waveshare. MAC `10:BD:A3:5A:7C:94`. Waveshare MAC `94:A9:90:DF:BB:54`. Firmware in `nodes/heltec-radio` forwards page commands and returns status. It cannot drive relays.

Do not reopen these while adding the radio: the XL9535 is not a PCF8574, K1 does not drive, the XIAO stays on ESP-NOW channel 1, and a remote command must not become a second state machine.

## Next: Heltec V4

The board in hand is a Heltec WiFi LoRa 32 **V4.3** with the 0.96-inch OLED. GPS has been unplugged. Listing facts that still apply: ESP32-S3R2, 2MB PSRAM, 16MB flash, SX1262, about 27 dBm. It is not wired and not in `platformio.ini`. Flash option for this revision is `USE_KCT8103L_PA`, not the V4.2 GC1109 option. MeshCore's OLED target is `heltec_v4_oled` in [meshcore-dev/MeshCore](https://github.com/meshcore-dev/MeshCore) `variants/heltec_v4/platformio.ini`. Do not flash Meshtastic. LoRa SPI there is SCLK 9, MOSI 10, MISO 11, NSS 8, RESET 12, BUSY 13, DIO1 14. On V4.3 the PA controls are GPIO 2 (CSD), GPIO 5 (CTX), and GPIO 7 (VFEM power). Leave those alone.

Role, already decided: the Heltec is the LoRa coprocessor. MeshCore carries start, stop, and mode actions, plus warnings, status, and periodic log packets, so the phone page can stay current away from the unit. It does not drive relays. Remote start and stop must call the existing `StateMachine::command()` path so the sensor, saturation, and thermal checks still apply. If the local link is down, ignore remote starts. The touch screen still stops the cycle.

Link, revised 2026-11-11: no extra module, and no wires from the Heltec to the Waveshare. Use ESP-NOW channel 1.

- An RS485 adapter is not required. It was only needed to translate the Waveshare RS485 socket. That socket stays unused. GPIO 43 and 44 already go to the onboard RS485 chip, so they are not a plain serial port either. There is no free serial header to land a 3-wire cable on.
- I2C needs no adapter, only SDA, SCL, and GND, and it is still the wrong bus. Those wires already run the touch controller and the relay chip. If the Heltec locks them, the screen and the relays stop together, including the button that turns the heater off. Do not put the Heltec there to avoid a small board.
- USB-C to USB-C still does not work. Both ports are programming ports.
- ESP-NOW does work. The earlier "do not copy the XIAO" note was too strong. The Heltec can be a second peer on channel 1. Its packet must not look like the XIAO sensor packet. A missed humidity reading is harmless. A missed stop is not, so a command is acknowledged, a stop is repeated until acknowledged, and a quiet link cannot start a cycle. The touch screen still stops the unit. The Heltec stays on channel 1 and does not join Wi-Fi. The phone path is the SX1262 LoRa radio, which is a separate radio and can run at the same time. Do not flash MeshCore's stock ESP-NOW bridge.

No Heltec pins are wired for this link. Power it, leave USB-C for flashing, and leave the GNSS connector empty.

The remote path is web page, then MeshCore over LoRa, then the Heltec, then ESP-NOW, then `StateMachine::command()` on the Waveshare. The page does not talk to the controller directly, and the Heltec does not energize a relay. A command is only a request. The controller still applies the sensor, saturation, and thermal checks. If the ESP-NOW link is quiet, remote starts are ignored. The touch screen can still stop the cycle.

The basic operator page is `web/index.html`, and the sample history drawing is `web/history.html`. Do not open those files directly. Run `tools/remote_bridge.py` and open `http://127.0.0.1:8080/`. That server is this computer standing in for the future home computer. It talks USB to the Heltec, and the Heltec talks ESP-NOW to the Waveshare. It is bound to this machine only. It is not on the internet.

A phone away from home opens that same page through Tailscale, not through an open public port. This computer's Tailscale address is `100.110.107.102`. The phone URL is `http://100.110.107.102:8080/`. Do not forward port 8080 on the router. The home computer will have its own V4 on USB. LoRa repeaters carry the mesh between that home V4 and the hangar V4. MeshCore firmware is not on either radio yet, so this bench uses the USB cable in place of that mesh hop.

On 2026-11-11 the page sent Stop and the controller answered "Already idle. Outputs off." Purge was refused because the relay board is not connected. Starts stay refused until that board is back. Humidity can still appear if the XIAO is in radio range.

OLED stays. It is the radio's own status display: link, last command accepted or rejected. It is not a second operator screen.

GPS is unplugged. Leave the GNSS pins unused: RX 38, TX 39, EN 34, RESET 42. A map pin later can be a typed-in hangar coordinate. Time already comes from the DS3231M.

## No Heltec wiring for the controller link

Nothing on the Heltec header connects to the Waveshare. The hear test is in `nodes/heltec-radio`. It broadcasts `LinkBeacon` once a second. The controller prints it and does not treat it as a sensor reading or a command.

Ports last seen: Waveshare COM4, Heltec COM6. Both are native USB, so those numbers can swap. Confirm by the boot line. The controller says `AeroSentry Controller Starting`. The Heltec says `AeroSentry Heltec V4.3 link`.

On that same USB-only session the XL9535 and DS3231M did not ACK. That was already true before the beacon firmware was flashed. The display, touch, and ESP-NOW listener still started, and no relay writes were made.

Leave these alone:

- Do not move the XIAO off channel 1.
- Do not host the remote page on the Heltec. Its Wi-Fi radio must stay on channel 1. The 30-day history page and SD logger are still deferred. The operator page shell is `web/index.html` and is not connected.

## Cycle rules

*Superseded. Current values: 245 F target, 255 F trip, 6 h from first reaching target, 30 s sensor-loss grace,
10 s sample settle, vent check fails closed. See `README.md` and `docs/ERROR_CODES.md`.*

These setpoints are best guesses and will be tuned after testing. All sensors are logged during every cycle. Only the sensor a mode uses for control can stop that mode.

- **Purge:** pump on until the user stops it. Watch To-Engine only. Above 40% for 30 continuous seconds while pumping stops the cycle: "Desiccant saturated. Recharge cycle recommended."
- **Manual dryer:** pump on for the selected minutes, off for the selected hours, then repeat. Same 40% To-Engine stop. From-Engine is logged but not required.
- **Auto dryer:** the only mode that controls from both sensors. Pump runs until From-Engine is at or below the user target. Then once an hour the pump runs 10 seconds, pauses 30 seconds, and samples. Over target starts drying again; under target waits another hour. The 40% To-Engine stop still applies.
- **Recharge:** 40% stop does not apply. Heaters run until the XIAO chamber thermistor reaches 240F, then the pump pulses 10 seconds on and 1 minute off. Three consecutive To-Engine humidity readings at or below 15% complete the cycle. Otherwise it stops at 3 hours or when the user stops it.
- A missing required sensor blocks Start and, if it drops mid-cycle, stops the cycle with a warning instead of silently returning to Idle. Recharge has one deliberate exception: after the chamber has been valid, a brief invalid sample starts a 6-second retry window measured from the last valid chamber sample. The heater holds its previous command during this window but cannot be newly enabled; normal control only allows it to be on below the target temperature. Recovery resumes regulation; exceeding the window stops Recharge and all outputs. The XIAO revalidates isolated one- or two-sample faults on the next good sample, while three consecutive faults require three good samples. A currently valid chamber reading is always required to start.
- Starting Dryer or Auto without a qualified purge in the previous hour asks the user to purge first. A purge counts only after the pump has run for 60 seconds. Purge opens the normal purge prompt. Continue to Dryer opens the normal dryer prompt. The qualified time is saved with the system clock. The DS3231M preserves that age across power loss; the software fallback does not count time spent powered off.
- Recharge and any other cycle stop if the chamber thermistor exceeds 260F, or if either SHT31 temperature exceeds 250F. Those SHT31 limits are a redundant catch because they should stay well below chamber temperature. A start is also blocked while a limit is exceeded.
- Tap the AeroSentry title ten times within a few seconds to open Admin. It shows both humidities, all three temperatures, the chip temperature, and the live state of K1-K8. The main-screen relay line can be hidden there. It stays visible by default for bench work.

## Confirmed during first Type B hardware test

- The display is **800x480**, not 480x272 as stated in the original handover.
- RGB initialization, PSRAM, GT911 touch, main-screen rendering, mode navigation, and Stop Cycle were observed working.
- The relay board is marked **XL9535** and answers at 0x21. The Google Drive samples supplied with it describe a different PCF8574 board with no USB-C or dual-power jumper. Do not use those samples or that schematic for this hardware.
- The user's board has dual power: 3.3V logic and a separate 5V relay supply. The matching XL9535 register protocol is two data bytes after the register: port 0 then port 1.

## Relay bench notes

The first XL9535-style sequence (`0x06, 0x00`, then `0x02, 0xFF`) energized K2-K8 and left K1 off. That was a real output-register write, not evidence for the PCF8574 protocol. Single-byte PCF8574 commands do not address an XL9535 output register and must not be used to clear it.

The current initialization follows the public XL9535 example at https://github.com/mcauser/micropython-xl9535-kxv5-relay:

1. Register 0x04 <= 0x00, 0x00: no polarity inversion on either port.
2. Register 0x02 <= 0x00, 0x00: both output ports off. This board is active-high.
3. Register 0x06 <= 0x00, 0x00: both ports are outputs.

K1 stays unused. K2 is the pump, K3 the heater, K4 the case fan, and K5 AUX stays off. K6-K8 stay reserved. The driver rejects K1 and K6-K8. K2 was confirmed on P0.1. Later bench work confirmed K3 heater and K4 case fan on the following bits. K5 AUX remains unused and was not given a separate click test.

K4 runs while the pump is on, for the entire recharge cycle, and also when the Waveshare chip temperature stays at or above 65C. It turns off at 55C if the pump is off and recharge is not running. That chip reading is the ESP32-S3 die, not the air in the case, so the thresholds are a starting guess.

During recharge the heater holds 240F. It turns off at 240F and back on at 235F so the relay does not chatter. The pump still waits for the first time the chamber reaches 240F, then pulses.

The XL9535 itself needs no firmware. The USB-C port's purpose is unconfirmed until it is connected or the exact board documentation is found. P1 and J3 may be parallel I2C connections, but that is not confirmed for this board.
- The saturation hard-stop applies outside Recharge only.
- Missing sensor data must produce a warning, not a brief mode entry followed by an unexplained return to Idle.

## Known-good controller

Recorded after the bench confirmed touch, live humidity, the 40% stop, and the cycle screens. The splash mark was enlarged and its near-black background was replaced with the UI navy `0x0A1628` so it does not look pasted on.

What is working at this point:

- Waveshare touch, main controls, clock, and the AeroSentry splash.
- XIAO on channel 1. To-Engine D4/D5 and From-Engine D8/D9, both at factory address `0x44`. Saved image: `firmware/xiao-sensor-known-good.bin`, MAC `AC:27:6E:FC:EF:A8`.
- K2 pump, K3 heater, K4 case fan. K1 unused. K5 AUX off. K6-K8 reserved.
- 40% To-Engine stop, purge reminder, 60-second purge qualification, and the 260F / 250F thermal stops.
- Admin is ten taps on the title. The relay line stays visible unless hidden there.

## Known-good XIAO firmware

Saved as `firmware/xiao-sensor-known-good.bin`. Flashed to the XIAO ESP32-C3 at MAC `AC:27:6E:FC:EF:A8` on 2026-04-09 and confirmed on the bench.

Why the wiring is split:

- The ESP32-C3 has one I2C controller, so both SHT31 boards cannot share a bus if they use the same address.
- To-Engine is D4 SDA / D5 SCL. From-Engine is D8 SDA / D9 SCL. Firmware switches the controller between those pin pairs.
- Both boards were left at the factory ADDR pin and both answered at `0x44`. Do not jumper ADDR unless a board stops answering. The firmware also accepts `0x45`.
- Readings at the bench were about 50% on both sensors, which is a plausible room value. Packets went out on ESP-NOW channel 1 with flags `0x03`.
- The chamber flag stays clear until the 10k from D1 to GND is installed. A missing pulldown can look like a real temperature, so Recharge stays blocked on purpose.

## Waveshare touch and screen

GT911 reset is EXIO1 on the onboard CH422G, not a direct ESP32 pin. INT is GPIO 4. Holding INT low through that reset selects address `0x5D`. If that reset is skipped, the touch controller does not ACK and every button is dead while the picture still updates.

The clock has no seconds, so its text changes once a minute. That small RGB update can tear. Those small copies wait for the end of a frame before they are written.

The AeroSentry mark is shown for a few seconds at boot and again after three idle minutes when no cycle is running. Tap it to return to the controls. A fuller card-style layout can wait until the controls are proven. Keep the cyan-on-navy palette. Do not copy the gold home-automation sample.

## XIAO wiring

No extra I2C pull-ups. The SHT31 modules already have them. Power both modules from the XIAO 3V3 pin, not 5V, so their pull-ups cannot put 5V on the XIAO pins.

- D4 SDA and D5 SCL: To-Engine SHT31 only.
- D8 SDA and D9 SCL: From-Engine SHT31 only.
- Leave both ADDR pins as they came. On the bench that was address 0x44 on both buses. A jumper is not required.
- Chamber thermistor: one lead to 3V3, the other lead to D1. A separate 10k resistor goes from D1 to GND. A 100nF capacitor from D1 to GND is optional but helps on the 1m cable.
- The thermistor needs that external resistor. The XIAO's internal pull-up is not accurate enough and must stay off.
- The 10k divider is installed and `CHAMBER_DIVIDER_INSTALLED` is enabled in the XIAO firmware. A dual-port capture showed the radio itself was reliable: packets arrived about once a second with no missing sequence numbers. The chamber flag was being cleared by a 12 mV ADC spread gate. Quiet spread was 1-12 mV, and finger contact reached 36 mV while the averaged voltage still represented a valid temperature. The XIAO now uses an 8-sample trimmed mean (dropping the highest and lowest) and rejects only a spread above 150 mV. Initial qualification requires three consecutive in-range samples.
- **Noise limit vs real heater ramp rate:** The 150 mV spread check measures ADC jitter across a 16 ms sample window (8 samples with 2 ms delays), NOT rate-of-change across seconds or minutes. Even with a powerful heating mat, thermal mass of the thermistor bead prevents a 150 mV (~10°C) jump within 16 ms. The noise limit will therefore remain valid during fast temperature rises.
- **Real heater mat test items when hardware arrives:**
  1. *Relay switching EMI:* High-current switching of the heater relay could induce transient electrical spikes onto the 1m thermistor lead. Watch the `spread` diagnostic when K3 switches. If spikes exceed 150 mV, install the optional 100 nF capacitor between D1 and GND.
  2. *Thermal overshoot & retry hold:* During any brief sensor dropouts, the controller holds the prior heater state for up to 6 seconds before aborting. With the real mat's wattage known, verify whether a 6-second heat hold near 240°F causes overshoot toward the 260°F safety cutoff. If so, tighten the hold or drop power near target.

## V1 boundaries

- Local touch-screen operation is the priority.
- One wired XIAO ESP32-C3 supplies both humidity readings by ESP-NOW.
- The history viewer is a web page, not a native phone app, so iPhone and Android use the same page. Target is about 30 days, with both humidity readings about once a minute. Charts stay off the operator screen.
- MeshCore on the Heltec WiFi LoRa 32 V4.3 is the remote-control path, not only a monitor. The board has the OLED. GPS is unplugged. The local link is ESP-NOW channel 1, not I2C and not an RS485 adapter. See "Next: Heltec V4" above.
- SD logging is still deferred. The clock module is the DS3231 described below.

## Future feature — direct Wi-Fi control, bypassing the mesh

Not implemented. To be built later as a user setting on the app or on the control screen.

Both the Waveshare and the Heltec can join a Wi-Fi network, and the phone could then talk to the unit directly over the internet instead of through the LoRa mesh. The blocker is not the radio, it is channel alignment: ESP-NOW and Wi-Fi share the same 2.4 GHz radio, so the Wi-Fi access point and the ESP-NOW link must sit on the same channel. Our link is on channel 1 (`AEROSENTRY_ESPNOW_CHANNEL`), so the hangar AP must also be on channel 1, or the channel define is changed and every ESP-NOW peer is reflashed. With Starlink or a phone hotspot the channel often cannot be forced, so the practical lever is "match ESP-NOW to the AP channel".

The Heltec is the right board for the internet path, not the Waveshare. The Waveshare is the control brain with LVGL, the I2C bus, and the state machine on it; adding network duty there is a reliability risk. Two workable patterns:

- **MQTT to a cloud broker.** The hangar Heltec joins Wi-Fi, publishes status and subscribes to commands; the phone app talks to the same broker. No home computer, no port forwarding, and it works behind Starlink's carrier-grade NAT. The SX1262 is a separate radio, so LoRa can stay as a fallback alongside it.
- **Tailscale at the hangar.** Run the existing bridge on a small always-on box at the hangar, or put Tailscale directly on a device there. The phone reaches it over Tailscale exactly as it does from home today.

Both need authentication. A Wi-Fi path that can energize the pump and heater must never be an open port on the public internet. "Bypass the mesh" also means re-pointing the web app's data source from the home bridge to the broker or tunnel feed, which is a real change to the app, not a flag.

## Recharge valve logic — revised 2026-11-15, two valves

**K5 (P0.4) = To-Engine valve**, energized dumps the regen exhaust to atmosphere (the vent line the pressure sensor watches). **K6 (P0.5) = From-Engine valve**, energized pulls fresh ambient air into the chamber for recharge, so no engine air is drawn in. Both are energized together for recharge and both are de-energized otherwise. K7 and K8 are reserved aux (future engine heater, future user accessory) and are masked off. K1 is unused.

**USS-PSV00033 is the wrong valve. Do not buy it again.** Bench test 2026-11-18: the coils clicked and the relay LEDs lit, and purge (valves at rest) sent the air the right way. Energized, the To-Engine valve only passed a wisp to the dump and most of the pump flow still went to the engine. The part is a 1/8 inch 3-way pneumatic pilot valve. Two of its threaded ports are the same outlet, and the real exhaust is a top diffuser, not a third plumbed port. The vent sensor rose anyway (+5,500 counts, then +19,253) because it sits upstream of that pinhole. Those steps are choked-orifice pressure, not a diversion. Do not tune `VENT_PRESSURE_MIN_STEP` from them.

Replacement, two of the same valve:

- 3-way, 2-position, spring-return normally closed. Power loss must put the engine loop back. No latching valve, no motorized ball that stays where it was.
- Direct acting, zero minimum pressure. A pilot valve that needs 20 PSI will not shift on this pump, and it will not seal on the suction side at all.
- Three real ports of one passage: common, engine port, divert port. Reject any valve whose "third port" is a muffler, or whose two side ports are the same gallery.
- Port and orifice at least the air-hose inside diameter. If the hose is 1/4 inch, that means 1/4 inch NPT and an orifice of 4 mm or larger, stated on the datasheet before purchase. Another 1/8 inch body repeats tonight.
- 12 V DC coil, under 1 A, with the flyback diode across the coil, stripe to +12 V. The bench relay contacts are only rated 3 A inductive.

Because recharge pulls fresh ambient air rather than engine air, the From-Engine probe is no longer the valve sentinel and the humidity-based position check was dropped as too sensitive to ambient conditions.

Recharge flow: heat to target, pulse until three good To-Engine samples, then **cool down** — up to 2 hours (ends early at 120 F), heater off, pump running, still venting — then a **safety check**: two rounds of 10-second pulse plus 1-minute sample. Both samples at or below 15% closes the valves and completes. A sample above 15% fails safe: error, idle.

**Vent pressure check (new).** A one-port gauge pressure module sits on the dump line upstream of the vent, reached through a 2.5 mm tube off a 1/4 in tee with a 1/4-to-2.5 mm barb reducer. It is not an I2C device: it is an HX711 load-cell ADC behind a pressure die, so it needs two plain GPIOs — **GPIO 48 (DOUT / the module's OUT pin) and GPIO 47 (SCK)**, physically adjacent on header J2. An older sentence in this paragraph had those two swapped; the firmware in `nodes/heltec-sensor/include/config.h` is the assignment. The library is `bogde/HX711`. The sensor node reads it and reports `ventPressureRaw` in the packet (version 3). The Waveshare learns an idle baseline **while the pump is off** (lowest quiet reading over 30 s), then each end-of-pulse sample is compared against it. A step of at least `VENT_PRESSURE_MIN_STEP` counts as flow. Six bad pulses with no good pulse at all is a valve fault: pump off, error, idle. This is a positive check on the mechanical valve position and does not depend on humidity at all. The raw value is logged every packet and shown on the admin screen.

**Coil current sense (built, disabled).** A 1-ohm 1 W shunt in the valve 12 V return: valve(-) — GPIO 3 tap — 1 ohm — 12 V(-). The 4 W coil draws about 0.33 A, so GPIO 3 reads about 330 mV energized, ~0 mV off; fault threshold 150 mV. A 1N4007 flyback diode goes across the valve coil, stripe to the + side. The 12 V supply negative must be common with the logic ground. GPIO 3 is an ESP32-S3 strapping pin, but at boot the relay is still open so the node sits at 0 V — the default strap state. `VALVE_CURRENT_CHECK_ENABLED` is **0** for the first all-up test because the shunt is not wired yet. Set it to 1 once the shunt and common ground are in place.

**Retired humidity trend check.** `VALVE_TREND_CHECK_ENABLED` is **0**. The code is kept in `statemachine.cpp` with its own local constants so it still compiles if re-enabled, but the vent pressure check replaced it.

**Failure policy.** Valve-related failures (vent pressure fault, coil fault) stop the pump immediately and idle — continued pumping is what pushes moisture at the engine. **Sensor loss with a trusted valve** keeps the venting cool down: 1 hour with the heater off, then valves closed, then idle.

**Bench test mode.** `RECHARGE_TEST_MODE` is **1**, which caps the chamber at 120F instead of 240F with 10F hysteresis (heat to 120, off at 110, back on at 120). Everything else about recharge is unchanged. Set it to 0 for production; the 240F / 5F values are preserved in the `#else` branch.

If saturation stops a manual or auto cycle and "Allow Auto Recharge Cycles" is checked, recharge starts automatically and the previous cycle resumes after the safety checks pass. Start and end times are logged. A manual recharge never resumes a cycle.

The old unattended-recharge provision is now implemented: the valves reroute to an open circuit vented to atmosphere, position confirmation is the vent pressure step, the fail-safe paths are as above, and power loss returns the normally-closed valves to the engine loop.

## Clock

The module on hand is a DS3231M with an AT24C32 EEPROM. The clock chip is I2C address `0x68`. It can share the Waveshare bus. No new ESP32 pin is required.

The relay board's second I2C header is in parallel with the first, so the module can connect there if the four names match. Do not assume the connector pin order matches the module pin order. Connect label to label:

- SCL to SCL
- SDA to SDA
- GND to GND
- VCC only to the 3.3V logic rail, the same rail as the Waveshare I2C pull-ups

Do not power the module from the 5V coil supply. The board has pull-up resistors from SDA and SCL to its VCC pin. A 5V VCC would put 5V on GPIO 8 and 9 and can damage the ESP32-S3. Leave SQW and 32K unconnected. Install the coin cell so the clock runs while the panel is unplugged.

The AT24C32 is not needed for timekeeping. If the bus becomes unreliable after the module is added, tie A0, A1, and A2 to ground so the EEPROM has a fixed address and stays unused.

The DS3231M driver is active. The firmware reads it at startup and refreshes the software cache once a minute. Clock-screen adjustments are written to the RTC, and Done commits the displayed time even when no field was changed; both paths clear the oscillator-stop flag and enable the backup oscillator. On first installation, open Set Clock, correct any fields that need it, and tap Done. If the RTC is absent, unreadable, or has invalid/stopped time, the firmware keeps the saved software-clock fallback and reports the fallback on the serial console. The AT24C32 remains unused.

## Custom carrier board design — 2026-11-18

Two-board custom carrier replacing the loose bench wiring. Two existing modules stay as plug-in units: the Waveshare ESP32-S3 4.3-inch Type B (control) and the no-display Heltec WiFi LoRa 32 V4.3 (sensor node).

**Board A — power/AC.** 120V 15A input with fuse and MOV, unswitched neutral/ground bus bars, 120V->12V and 120V->5V supplies, and all eight relays with the XL9535 at `0x21` and a ULN2803A-type coil driver. **Board B — control/DC.** Heltec V4.3 header, all sensor connectors, thermistor divider, HX711 pressure input, DS3231M RTC, and the Waveshare I2C + 5V JSTs. The boards join with one short keyed low-voltage bridge (5V, GND, SDA, SCL, VALVE_SENSE, AGND). No mains crosses the bridge. The split exists for noise as much as safety: the HX711 ADC and the LoRa radio are the sensitive parts, the switchers and relay coils are the noisy parts.

**Relay map on the new board — grouped by supply domain, not by bench history:**

| Channel | Bit | Function | Supply |
|---|---|---|---|
| K1 | P0.0 | Pump (~18W) | 120V AC |
| K2 | P0.1 | Heater mat (~500W) | 120V AC |
| K3 | P0.2 | AUX AC 1 (future engine heater) | 120V AC |
| K4 | P0.3 | AUX AC 2 (future accessory) | 120V AC |
| K5 | P0.4 | Case fan | 12V DC |
| K6 | P0.5 | To-Engine valve | 12V DC |
| K7 | P0.6 | From-Engine valve | 12V DC |
| K8 | P0.7 | AUX DC (switched output) | 12V DC |

The XL9535 wires straight down in order (P0.0 -> K1 coil ... P0.7 -> K8 coil), so the board reads top to bottom in supply groups. The bench board keeps its historical map (K2 pump, K3 heater, K4 fan, K5/K6 valves, K7/K8 aux) because that is what the current wiring and the working firmware assume. The remap is a constant swap in `include/config.h` when the custom board is built and the bench relay board is retired. The driver calls every relay through a named constant, so only the `RELAY_BIT_*` values change; the helper names in `relay.h` are voltage-scoped (`aux12v`, `auxAc1`, `auxAc2`) rather than channel-scoped, so each keeps pointing at the same function.

**Power budget (sizing the supplies), from verified part data:**

| Rail | Load | Max current |
|---|---|---|
| 12 V | valve coil (K6), 4 W solenoid | 0.42 A |
| 12 V | valve coil (K7), 4 W solenoid | 0.42 A |
| 12 V | case fan (K5) | 0.60 A |
| 12 V | K8 aux DC output (reserved) | 3.00 A |
| 12 V | **total** | **4.44 A** |
| 5 V | 8 relay coils at 71.4 mA (Songle datasheet) | 0.57 A |
| 5 V | Waveshare ESP32-S3 + 4.3" RGB LCD | 1.00 A |
| 5 V | Heltec V4.3 (LoRa TX at 28 dBm) | 0.35 A |
| 5 V | Board B 3.3 V rail + sensors | 0.15 A |
| 5 V | **total** | **2.07 A** |

The original 12 V @ 2 A supply was too small once a several-amp 12 V aux output was added alongside the valves and fan. The 12 V supply is now specified at 12 V @ 5 A, and the K8 aux output gets its own 3 A fuse so a fault in a future accessory cannot brown out the valves and fan. The 5 V supply is specified at 5 V @ 4 A for margin over the 2.07 A worst case.

**Source verification results (do not accept these from a draft):**

- **Songle SRD-05VDC-SL-C, from the manufacturer datasheet (electrobot.gr mirror):** coil 05 = 5 V nominal, 71.4 mA, 70 ohm, 0.36 W, pull-in 75% max, drop-out 10% min, max allowable voltage 110% of nominal. Contacts are Form C (SPDT): **resistive 10 A at 125 VAC, 7 A at 240 VAC, 10 A at 28 VDC; inductive (cos F 0.4) only 3 A at 120 VAC / 3 A at 28 VDC.** Max allowable power for Form C is 800 VA. Max allowable voltage 250 VAC / 110 VDC. The commonly quoted "10 A 250 VAC" is a marketing figure, not the datasheet rating. Our loads are comfortably inside it: heater 500 W = 4.2 A resistive, pump 18 W = 0.15 A inductive.
- **Heltec WiFi LoRa 32 V4.3 schematic (Altium source, meshcorepolska.org mirror):** USB VBUS reaches `VDD_5V` through fuse F1 (JSMD0805-300L) and P-channel MOSFET Q4 (Si2302CDS-T1-GE3) with R8 100K / R10 1K gate network, not a direct connection. Heltec's own documentation says to power from USB or the 5 V pin, never both. **GPIO 8 through 14 are not broken out to either header** — they carry the SX1262 LoRa SPI bus and the SPI flash. The board exposes 28 GPIOs total, matching the header silkscreen.
- **I2C topology: the Waveshare is the only master on the shared bus.** The Heltec cannot join it, because GPIO 8-14 are unavailable on the V4.3. The Heltec's firmware uses two private hardware I2C peripherals: `TwoWire(0)` on GPIO 17 (SDA) / 18 (SCL) for the To-Engine SHT40, and `TwoWire(1)` on GPIO 15 (SDA) / 16 (SCL) for the From-Engine SHT40, both at 100 kHz. Heltec-to-Waveshare communication is ESP-NOW, not I2C. The shared bus (Waveshare GPIO 8/9) carries only the GT911 touch, the CH422G, the XL9535 at `0x21`, and the DS3231M at `0x68`.

**Waveshare ESP32-S3 4.3-inch Type B GPIO map (from our own firmware, `src/display.cpp`):**

LCD RGB bus (all consumed): GPIO 14, 38, 18, 17, 10 (B0-B4); 39, 0, 45, 48, 47, 21 (G0-G5); 1, 2, 42, 41, 40 (R0-R4). Control: hsync 46, vsync 3, de 5, pclk 7.

So the LCD alone eats: 0, 1, 2, 3, 5, 7, 10, 14, 17, 18, 21, 38, 39, 40, 41, 42, 45, 46, 47, 48 - twenty pins.

Other board use: GPIO 8 = SDA, GPIO 9 = SCL (shared I2C bus, confirmed in `include/config.h`). GPIO 4 = GT911 INT. GPIO 43/44 go to the onboard CH422G (RS485 + touch reset), so they are not a plain UART.

**Free GPIOs on the Waveshare, for the Board A UART link:** GPIO 11, 12, 13, 15, 16, 19, 20, 33, 34, 35, 36, 37, 43, 44 (43/44 only via the CH422G, so not directly usable as a plain UART). Practically free and directly available: **11, 12, 13, 15, 16, 19, 20, 33, 34, 35, 36, 37**. Note GPIO 19/20 are the native USB D-/D+ and are used by USB CDC for flashing and serial logs, so they are not a good choice for a permanent link. GPIO 35 drives the onboard white LED. GPIO 36 is the Vext control on the Heltec, not relevant here.

**Chosen UART assignment:** **GPIO 15 = Waveshare TX (to Board A RX), GPIO 16 = Waveshare RX (from Board A TX).** Both are free, both are on the Waveshare's header breakouts, and neither is a strapping pin for the S3 in a way that matters here. This changes the Waveshare connector from the old 4-pin I2C + 2-pin power scheme.

**Revised Waveshare to Board B connection:**

| Connector | Pins | Carries |
|---|---|---|
| JST, 8-pin | 5V, GND, TX (GPIO15), RX (GPIO16), plus 4 spare/ID | power and UART |
| JST, 4-pin | SDA (GPIO8), SCL (GPIO9), 3V3, GND | I2C bus for GT911 + DS3231M |

The I2C connector stays because the GT911 touch and the DS3231M RTC still live on the Waveshare's I2C bus. The XL9535 moves to Board A, so it leaves the Waveshare's bus entirely.

**Note on GPIO 19/20:** they are the native USB pins and the firmware uses USB CDC for flash and serial logging. They must stay on USB.

**Note on the CH422G:** GPIO 43/44 reach the onboard CH422G, which drives the RS485 transceiver and the GT911 reset. They cannot be used as a direct UART to Board A without disrupting the touch reset sequence, which would kill the touch interface. The onboard RS485 connector is therefore not usable for this link.

**RS-485 upgrade path:** the protocol layer is transport-independent (CRC16 on every frame). If the cable ever needs to be longer than a few metres or needs galvanic isolation, swap the UART electrical layer for RS-485 with a transceiver on each end; the message format does not change.


**Corrections found during the design review, worth keeping in mind:**
- Songle SRD-05VDC-SL-C pinout is 1=coil+, 2=coil-, 3=COM, **4=NO, 5=NC**. Every load wires COM -> NO so it is dead when the coil is off. NO and NC swapped is a silent fail-dangerous error.
- The HX711 pressure module must be powered from **3.3V, not 5V**. Its DOUT pull-up follows the module VCC, so 5V would drive ~5V into a 3.3V ESP32-S3 pin, and its SCK high-threshold (0.8 x DVDD) at 5V would reject the 3.3V clock. "Fine with either" refers to the module's power input only.
- The vent pressure pins are **DOUT = GPIO 48, SCK = GPIO 47** (from the code). An earlier note in these docs had them swapped.
- The Heltec V4.3 silkscreen gives header pin numbers only, not GPIO names. Confirmed map: J2 = GND, 5V, Ve, Ve, 44, 43, RST, 0, 36, 35, 34, 33, 47, 48, 26, 21, 20, 19 with top pair 17 (inner) / 18 (outer); J3 = GND, 3V3, 3V3, 37, 46, 45, 42, 41, 40, 39, 38, 1, 2, 3, 4, 5, 6, 7 with top pair 15 (outer) / 16 (inner).
- `VALVE_CURRENT_MIN_MV` is 150 mV. With both valve coils on the shared 1 ohm shunt the reading is about 660 mV, one coil about 330 mV. Both clear the threshold, so no firmware change was needed.

### Heater thermal control (decided 2026-11-18)

**The external thermistor stays the primary control sensor.** It sits in the seam where the mat edges meet, on the outside of the tube near the middle of its length, reading tube-wall temperature. Firmware regulates it to 240 F (120 F in bench test mode). It stays where it is.

Reasoning: the desiccant sits against the inner wall, so inner-wall temperature is what protects it, and the inner wall is *cooler* than the outer wall (heat flows inward to the desiccant and outward to ambient). The seam thermistor reads the outer wall, so holding it at 240 F bounds the desiccant with margin. Waiting for centre-air to reach 240 F would instead require driving the mat harder, and the wall-adjacent desiccant would see that overshoot first. Stagnant air in a desiccant chamber makes the lag worse, not better.

**The seam reading IS representative of the tube wall.** An earlier concern that the seam would under-read the mat-covered hot zones was wrong and is retracted. The tube is aluminium and conducts well along its length, the gap is only 8 mm, the seam is covered with thermal kapton tape, and an aluminium-fiberglass insulation layer wraps the assembly. The axial gradient (seam versus covered) is therefore small. The gradient that actually matters is radial: mat surface, outer wall, inner wall, desiccant. This means:
- The external cutoff belongs in the seam area with the control sensor. Same location is correct, not a compromise.
- If the seam is later found to read unrepresentatively, the mat can be pulled back and the sensor tucked under it. That is a bench-time physical adjustment, and it changes calibration, not validity.

**Silica gel:** the desiccant is silica beads. 240 F sits inside the commonly quoted 200-250 F regeneration range, with some sources extending to 300 F for standard beads. 240 F is a sound operating point; exceeding a bead's maximum regeneration temperature degrades it, which is why the hardware cutoff exists.

**The mat NTC is a LIMIT on the mat itself, not a second control sensor.** Two jobs:
1. It bounds the mat's own maximum service temperature, which the wall sensor cannot see.
2. It catches loss of mat-to-tube contact. If the mat lifts locally, that region runs hotter while the tube reading stays at target, so the controller drives harder and the gap widens. The NTC sees this directly.

It is a redundancy against the wall sensor, not a correction for a large seam offset. It still belongs in the centre of the mat's width at mid-length, the true hot zone, and the two sensors stay in different places on purpose so a single local failure cannot fool both.

**No thermistor inside the tube for now.** A penetration into the desiccant vessel is a mechanical and seal change with real consequences - a leak ruins the desiccant and a slow air leak defeats the drying. Desiccant temperature is well approximated by the inner wall, which is below the wall temperature already measured from outside. The mat NTC covers the mat's own temperature with no penetration. If chamber air temperature is wanted later for cycle timing, the SHT40 probes already report temperature.

**Measurement plan:** the v2 mat NTC and the seam thermistor logged together during heat-up quantify the mat-versus-wall offset, which is the number that sets the NTC limit and validates the cutoff set point. A thermal camera is a good spatial check for hot spots and for spotting the mat losing contact, but note the emissivity asymmetry: silicone has high emissivity and reads accurately, while bare aluminium has very low emissivity and reads badly. Put a small matte high-emissivity tape patch on the tube wherever an IR reading is wanted.

**Mat v2 spec, to request from the manufacturer:**

- 120 VAC, 500 W confirmed. 18 AWG stranded leads to a connector.
- Embedded 100K ohm beta 3950 NTC with its own 2-wire lead to a separate connector, positioned in the centre of the mat's width at mid-length (the hot zone).
- Factory-set, non-user-adjustable high-limit cutoff in the mat's internal wiring, in series with the element, rated 250 VAC and 15 A. Latching self-hold preferred over a one-shot fuse so a trip cannot be silently replaced in the field.
- No buttons and no display on the mat. If a thermostat is included, only its dry contact is exposed.
- Uniform watt density, no hot spots. State watts per square inch, maximum service surface temperature, and element resistance in ohms.
- Insulation class, moisture rating, and UL or CE listing for the assembly.

**Optional firmware idea, no hardware:** near target, shorten the heater on-window instead of full on/off (duty limiting) to reduce overshoot and element stress. Same relay, same fail-safe character.

### Temperature safety ladder

Four rungs, each with a different sensor and a different failure mode:

| Rung | Set point | Sensor | Action |
|---|---|---|---|
| Control | 240 F | seam thermistor (external) | normal heater cycling |
| Firmware abort | 260 F | seam thermistor (external) | cycle stops, all outputs off |
| External cutoff | 270 F | bimetal or fuse at the chamber | whole AC feed drops, latches |
| Mat internal cutoff | per mat service temp | inside the mat | element drops |

Note the gap: the firmware abort at 260 F and the hardware cutoff at 270 F are both driven by the *same* seam sensor. If that sensor fails low, the controller drives the mat continuously and neither of the first two rungs can act - only the external cutoff and the mat's own cutoff remain. That is precisely why the mat NTC has to be an independent path into the Board A MCU rather than another firmware check on the same reading.

**Select the cutoff on hold current, not just trip temperature.** A cutoff or fuse mounted in a hot enclosure must have a hold current rating above the actual line current at the ambient temperature it will see, or it nuisance-trips during a normal cycle. The line carries the heater plus converter input, roughly 5 A total. Confirm Ih at the mounting temperature.

### Independent overtemperature layers (decided 2026-11-18)

Three layers, deliberately independent of each other:

1. **External cutoff at the chamber**, in series with the entire 120 VAC feed so a trip kills heater, pump, valves and converters. Latching, resettable only by opening the enclosure. Set point around 280 F, pending mat surface temperature data. It remains the last thermal layer if current sense fails, if K9 itself welds, or if the mat runs away on current that was commanded. It is not the only protection against a hung controller or a welded heater relay; that electrical class is K9, below.
2. **Mat NTC into the Board A MCU**, independent of the Waveshare. Board A drops the heater on its own if mat temperature exceeds the limit derived from the mat's maximum service temperature.
3. **The mat's own internal cutoff**, manufacturer-fitted.

Board A should also provision one spare analog input for a second wall thermistor near the heater's end, for gradient monitoring later.

**Accepted consequence:** a trip of the external cutoff kills the controller, so there is no on-screen record of that fault. A K9 drop does not kill the controller; Board A should report it.

### K9 heater disconnect and fault-response gate (decided 2026-11-18)

K9 is a ninth relay. It is not an XL9535 channel and must not be added to the K1-K8 map above. It sits in series with the heater only. K2 still does the bang-bang cycling. K9 stays energized while the heater is armed and drops on a fault, so it rarely switches.

It covers two electrical faults the temperature ladder does not: heater current flowing while the command says the heater is off (welded K2 contact or a stuck driver), and the controller going quiet while the heater was left on (hung MCU, lost UART heartbeat).

**K9 is not short-circuit protection.** The proposed AC acquisition takes at least 0.8 s for four channels, plus processing and relay release. That cannot catch a dead short. Hard shorts are the branch fuse's job and open in milliseconds. Do not describe K9, or the AC scan, as fast heater-current protection.

**Response-time requirement, thermal class only:**

- Maximum time from (a) loss of a valid heartbeat while the heater is armed, or (b) detection of heater current while the heater command is de-energised, to full interruption by K9, shall not exceed 5 seconds. Design target 1 second.
- Why that number is enough: 500 W into the aluminium tube and silica bed climbs on the order of tens of degrees F per minute. One second of extra on-time adds well under 1 F. Five seconds is still inside the margin between 240 F control, the 270 F seam cutoff, and desiccant tolerance. The control loop already runs at 1 Hz. The safety path does not need to be faster than the control path. It needs to be independent of it.
- The 0.8 s four-channel AC scan is acceptable for this class. It is diagnostic monitoring, not fast protection. This is a closed safety-review gate. Do not reopen it as if the scan speed were still undecided.

**Constraints that make the requirement real:**

- K9's coil driver is independent of the XL9535 that drives K2. The same expander for both is theater: one fault takes out the normal path and the safety path together.
- K9 is de-energised, heater disconnected, during every power-up and every brownout, until a permission latch is satisfied: rail OK, and MCU heartbeat present, and no fault latch. The watchdog alone is not sufficient. This has to be proven across the rail ramp and the rail collapse, not asserted.
- The permission latch lives on Board A. The Waveshare still decides when the heater should be on. Board A owns the bounds and can drop K9 without the Waveshare.
- Coil voltage and driver part are not chosen yet. Do not fold the K9 coil into the 5 V budget table until the part is real. Whatever the coil voltage, its enable must not come from an XL9535 pin.

### What the earlier paragraphs in this section no longer say

Path B is the architecture. Board A has its own MCU and owns the bounds: current, time, mat temperature, link loss, and the hardware gate that drops K9. The Waveshare still decides when. Where the Board A / Board B paragraph above conflicts, this list wins:

- The bridge is UART plus power, not shared I2C. Waveshare GPIO 15 is TX to Board A RX. Waveshare GPIO 16 is RX from Board A TX. CRC16 stays on every frame so RS-485 can replace the electrical layer later without a message change. Do not use the onboard RS485 connector. GPIO 43/44 are the CH422G.
- The XL9535 moves to Board A's private I2C and leaves the Waveshare bus. GT911 and the DS3231M stay on Waveshare GPIO 8/9.
- Coil drivers are discrete logic-level MOSFETs, not a ULN2803A.
- The shared valve shunt and the bridge VALVE_SENSE / AGND pins are dropped. Per-channel sense on Board A replaces both. K6 and K7 are separate channels, so each valve coil gets its own shunt.
- Relay class is HF115F / G5LE, not the bench Songle, once the custom board exists. The bench board and its firmware map stay as they are until that board is retired.
- Supplies stay 12 V at 5 A and 5 V at 4 A.

### Still open before a schematic is committed

These are engineering gates, not approval to energize mains. Heater diagnostic pulses stay disabled until an allowable test-energy budget is written down. Do not guess footprints, and do not treat a differential connector terminal as raw UART.

| Item | Who | What is still missing |
|---|---|---|
| AC current sensor | board design | A real CT, not a placeholder. Resolution must tell 0 mA from heater-on. Response and recovery are open. |
| Permission latch | board design | Prove K9 is OFF through power-up and brownout, not only while the watchdog is running. |
| Seam cutoff | mat vendor, then us | Hot continuous-current rating at mounting temperature, about 5 A line near 240 F. Trip behavior. Mixed-load interruption: heater resistive, pump inductive, converters on the same feed. |
| Seam cutoff aux contact | board design | Isolate it before it touches a Board A GPIO. |
| Mat NTC | mat vendor | Curve (expect 100K beta 3950), insulation, 2-wire vs 3-wire, maximum service temperature. Spare gradient input stays a separate analog channel. |
| Waveshare GPIO 15/16 | board design | Firmware assignment is settled. Physical raw-pin access on the module is not verified. |
| Heltec headers | board design | Mating geometry, and proof that USB and the 5 V pin are never both sources. Schematic already says never both. |
| Branch fuse | us, then board design | Pump locked-rotor inrush and any aux inrush. Coordination waits on those numbers. |
| Test energy | us | How long the heater may be pulsed before the safety path is proven. Gates the first heater test on the new board, not tonight's bench. |

### Tooling (2026-11-18)

Flux's trial was 1000 credits. Those were used in about two hours, still in discussion, before a schematic existed. The $100/month plan includes 1200 credits. Do not use Flux as the workhorse to the finish line. The written spec in this file is the deliverable and does not belong to any tool. Flux is useful as a checkpoint reviewer. Schematic capture can move to KiCad or EasyEDA, with a one-time human review of the mains layout if that is wanted. Nothing about this board blocks the bench test. Do not reflash the Waveshare before that test.



## 2026-11-20 full-runtime update

**Flash (Waveshare only, Heltec unchanged):**
- 1,855,024 B, hash verified, `[SUCCESS]` on COM4 (auto-detected, build in `include/config.h`).
- Superseded on 2026-11-21 (see the section below): target is now 245 °F, software trip 255 °F, max run 6 hours.

**Vent-pressure rework (per 2026-11-20 discussion):**
- Ambient baseline is now a **running average of pump-OFF samples every 30 s** during heating and between pulses, re-learned on every recharge (not a single 30 s lowest, not carried over from a previous cycle).
- Gate is **20,000 counts above that average**, judged on the **peak** seen at any point during each 10 s pump pulse, not just the last packet before the phase timer.
- Calibration: on the 2026-11-20 bench run, a real divert produced `step 72,274 OK` (4528782 → 4599846). A truly disconnected HX711 ambient produced `step -2238 NO FLOW` and the safety stopped immediately (`Vent pressure fault - pulse did not rise 20,000 over ambient` → `Stop: Valve position suspect.`).
- `_ventPulsePeak` is owned by the PULSE_ON phase and reset at end-of-pulse, so each subsequent pump pulse stands on its own 10 s window — a prior good pulse does not hide a later disconnect.

**Recharge max / cooldown:**
- `RECHARGE_MAX_MS` was 3 hours (10,800,000). A 3-hour run with the chamber still pushing 100% humidity hit that and **hard-stopped without a proper cooldown**.
- Superseded 2026-11-21 by the 6 hour limit below. At the 4 hour limit, the code now prints `Recharge 4h max - cooldown, no resume` and enters `COOLDOWN` (fan ON, valves OPEN, pump pulsed 10 s / 10 min) for the safety pulses before idle. If already in COOLDOWN, it stops cleanly.
- Loose cooldown pulse: **10 s ON / 10 min OFF**, valves OPEN, early exit when chamber ≤ 120 °F (`RECHARGE_FAILED_FAN_TEMP_F`) or after 1 h.

**Sensor-loss holdout (2026-11-20):**
- `toEngineReady()` / `fromEngineReady()` now require a fresh *per-sensor* timestamp within `SAMPLE_MAX_AGE_MS` (3 s), not just any packet with the flag set.
- `SENSOR_LOST_HOLDOUT 1` and `HOLDOUT_RETRY_MS 6000` add a 6 s grace: a brief humidity/chamber dropout holds heat and keeps the last sample instead of ending recharge instantly. **Superseded 2026-11-23:** that grace was written wrong. See the sensor dropout section below.
- Heltec flags (`0x0F` = all valid) dropped to `0x0B` (chamber retry) several times in the live run; those dropouts no longer kill the cycle instantly.

**Admin pressure panel:**
- `uiUpdateAdmin()` now shows raw pressure, running ambient average, pulse peak, step, OK/NO FLOW, and `good/bad` counts. Tap the AeroSentry title 10 times to open it. Serial `capture_serial.py` on COM4 prints `Vent ambient sample ...` every 30 s and `Vent pressure raw ... peak ... step` per pulse.

**Test checkpoint (2026-11-20 PM):**
- Disconnected-from-start run: correctly stopped on the **first** pulse (step -2,238, fault asserted).
- Connected run: `step 72,274 OK` — passed.
- After this flash, run a full 4-hour / 240 °F run and verify `Recharge 4h max - cooldown` appears, then the safety pulses run.

## 2026-11-21 recharge tuning (flashed to the Waveshare, not yet run on the bench; first-hour start and max-run start corrected 2026-11-22)

**Settings, all in `include/config.h`:**
- Max run time: **6 hours at temperature** (`RECHARGE_MAX_MS` 21,600,000). The clock starts when the chamber first reaches target. Heat-up time does not count.
- Chamber target **245 F**, 5 F hysteresis: heater off at 245 F, back on at 240 F.
- Software thermal trip **255 F**. `THERMAL_CHAMBER_F` now takes this value from `RECHARGE_SOFT_OVERTEMP_F`, so there is one number. It was 260 F before, which was above the 255 F you asked for.
- Mechanical thermal fuse **266 F**. Hardware only, nothing in firmware reads it.
- The humidity-sensor trip (`THERMAL_SENSOR_F`, 250 F) was not changed.

**Heat-up ramp:** while the recharge is in its heating phase, the heater runs 30 s on / 15 s off (`RECHARGE_RAMP_ON_MS`, `RECHARGE_RAMP_OFF_MS`), and stays off once the chamber is at or above target. When the target is first reached the normal hold takes over. The ramp runs once per recharge.

**Pump timing:**
- First hour: 10 s on, 1 min off.
- After the first hour the pulse length is `RECHARGE_LONG_PULSE_ON_MS`, now 10 s, the same as the first hour (2026-11-23). It was 30 s, then 15 s. The value stays adjustable in `config.h`.
- The first hour starts when the chamber first reaches target (`_chamberReachedMs`). Heat-up time does not count. Corrected 2026-11-22; the first flash counted from the start of the recharge.
- The 6 hour max run time also counts from the chamber first reaching target (changed 2026-11-22).
- Because that clock only starts at target, there is a heat-up backstop: if the chamber has not reached target within 1 hour of the start (`RECHARGE_HEATUP_MAX_MS`), the recharge stops with `HEATUP_TIMEOUT` and the message "Chamber did not reach target temperature." Without it, a dead heater or a bad thermistor would run with no time limit. The 1 hour value is my choice, not yours. Change it if heat-up can legitimately take longer.
- The 20,000 count vent check still judges every pulse against the ambient average, including the long ones.

**Vent peak tracking was wrong before this build.** The notes above say the pulse is judged on the peak at any point in the 10 s. That was not true. The peak was only updated at the end of the pulse, so the check saw one reading, not the whole pulse. This build tracks the highest reading on every loop while the pump is on, and the end-of-pulse check uses that.

**Max run time behavior:**
- At the limit, if the recharge is pulsing, it prints `Recharge 6h max at temperature - cool down, then safety check, no resume`, runs the cool down and the safety check, then stops with the "6 hours at temperature" message.
- It is latched, so it cannot fire twice. The earlier 4 hour version had no latch.
- If the cycle is already in cool down or the safety check at the limit, it finishes normally and reports complete.

**Housekeeping:** the 2026-11-20 sections of this file had been saved with broken characters (`â€”` for dashes, `Â°` for the degree sign). I repaired them. The file keeps CRLF line endings and now has no byte order mark. The text is otherwise unchanged apart from the two lines marked superseded above.

**Not verified:** none of this has run on the heater. Watch the first ramp: the ramp timing, the chamber overshoot past 245 F, and the 30 s pulse step after the first hour.

## 2026-11-22 recharge stopped about an hour after reaching temperature

**Cause: a false saturation stop, not the pressure sensor.** `checkSaturation()` stops any running cycle when To-Engine stays above 40% for 30 s with the pump on. It had no exclusion for recharge, although `config.h` and the boot line both say recharge ignores 40%. During recharge To-Engine reads near 100% because it sits in the regeneration exhaust. With 10 s pulses the pump was never on for 30 s, so it never fired. After the first hour the pulse became 30 s, the same length as the timer, so it eventually fired.

**Evidence from the serial log of the stopped run:**
- Heat-up took about 12.6 min. The first pump pulse was at 12.6 min, and the stop came 64.2 min after it, about 4 min into the 30 s pulses.
- All 55 vent checks passed (`good 55 bad 0`). The steps I read were roughly 83,000 to 133,000 against the 20,000 gate.
- The last 30 s pulse ended normally (vent check OK, phase advanced to the wait). In the same pass the cycle stopped with `Stop: Desiccant saturated`. There is no `Pump OFF` line before it.
- The first two 30 s pulses ended a few milliseconds before the 30 s timer and got away with it. The third did not.

**Fix:** `checkSaturation()` now returns early in recharge. Purge, manual and auto are unchanged.

**Error messages stay until acknowledged.** The stop message was shown once, then the idle logo replaced it after 3 minutes without a touch, and touching the logo went to the main screen. The message was lost. Now `uiShowWarning()` marks a message as waiting (`uiWarningActive()`) and the idle logo never starts while one is. It is cleared only by pressing OK. A message that arrives while the logo is up replaces the logo, and the logo can return after OK. This was a separate bug from the false stop above. Before the fix no message could be read once the screen saver started.

**Not changed, worth watching:** the ambient average used by the vent check drifted from 4,721,935 at the start to about 4,745,000 an hour later. That is small against the 20,000 gate and the steps are far above it.

## 2026-11-22 long pulse cut from 30 s to 15 s

After the saturation fix the cycle ran past the one-hour mark. With 30 s pulses the chamber cooled too much and noticeably less moisture came out of the line. `RECHARGE_LONG_PULSE_ON_MS` is now 15,000 ms. Everything else is unchanged: the first hour counted from reaching temperature is 10 s on / 1 min off, then 15 s on / 1 min off. Not yet run on the bench. Check whether the chamber holds 240 to 245 F and whether moisture keeps coming out at 15 s.

## 2026-11-23 cool down bug, pulse back to 10 s, and what the run7 recharge showed

**Cool down was skipped on every run (bug).** The cool down exit compared `sensors.chamberTemp` to 120 directly. That value is in Celsius, and 120 C is 248 F. The chamber holds 240 to 245 F, so the test was true on the first pass. In the run7 log the cool down phase and the safety pulse phase print on consecutive lines with no sensor packet between them, and the safety sample was taken about 70 s after the 6 hour latch with the chamber near 248 F. It now converts to Fahrenheit first. The same code runs when a recharge ends normally, so no earlier run had the one hour fan cool down either.

**The run7 "failed" recharge probably was not a real failure.** It ended at the 6 hour limit with To-Engine at 43%, and the safety check failed ("Sample above 15%"). That sample was taken hot, with the beads still releasing moisture. With the fixed cool down the beads reach 120 F first, stop releasing, and can start absorbing, so the safety sample may pass. Cooling to 120 F was chosen on purpose, because a hangar can be that hot in summer and the system should not wait on a temperature it may never reach.

**Pulse length.** To-Engine exit air temperature read about 150 F with 10 s pulses and about 130 F with longer ones (watched on the display, not in the serial log). The goal is to heat the beads, not the chamber wall, and more airflow cools the beads. Pulses are 10 s before and after the first hour for now. The chamber thermistor did not show this: the dip after each pulse was about 5 to 6 F for 10, 15 and 30 s pulses.

**Drying rate in run7 (To-Engine RH at the pulses):** 93% at 71 min after reaching temperature, 75% at 161, 54% at 281, 43% at 360. It was falling about 0.13 to 0.18 points per minute. At that rate 15% needs several more hours with 4 lb of beads.

**Desiccant amount.** About 4 lb now. Halving it was discussed and is not being done yet. 2 lb may last 2 to 4 weeks between recharges, which may be enough.

**Not yet verified:** the cool down fix has not run on the heater. Watch the first cool down. It should take a while to fall from 245 F to 120 F with the fan on, then run the two safety pulses. The cool down is capped at 2 hours (raised from 1 hour on 2026-11-23).

## 2026-11-23 cool down cap raised to 2 hours

`RECHARGE_COOLDOWN_MS` is now 7,200,000 ms (2 hours), up from 1 hour. Falling from about 245 F to 120 F with the fan on and 10 s pulses every 10 minutes may take more than an hour, and at the old cap the safety check would have run with the beads still warm. The cool down still ends early the moment the chamber reads 120 F or lower. The same constant is the cap for the failed-recharge cool down. Not yet run on the heater.

## First system operating test: auto dryer, no auto recharge (started 2026-11-23)

First run of the whole system in its normal operating mode: an **Auto Dryer** cycle with **Allow Auto Recharge Cycles unchecked**. If the desiccant saturates, the cycle stops and shows the saturation message. It does not start a recharge.

**Started:** about 11:10 on 2026-11-23, by the user at the touch screen. The serial capture started a minute or two later, so the first part of the cycle is not in the log.

**Firmware under test:** the build flashed on 2026-11-23 to the Waveshare, COM4, MAC `94:a9:90:df:bb:54`, 1,855,680 bytes, SHA-256 `6A71D55C...A9347`. It includes the cool down Celsius fix, the 2 hour cool down cap, 10 s pulses before and after the first hour, the recharge exclusion from the 40% saturation stop, and error messages that stay up until acknowledged. The Heltec radio (MAC `10:BD:A3:5A:7C:94`) and the sensor node (MAC `F8:5B:1B:BF:3F:EC`) were not touched.

**Desiccant:** about 4 lb. The last recharge (run7) did not finish drying it. It ended hot at the 6 hour limit with To-Engine at 43%, and the safety check failed. The beads were dried further by a closed loop purge after that, where To-Engine held steady at about 10% once the chamber had cooled (user observation, not in a log). Whether the beads are fully dry is what this test starts to answer.

**Starting conditions seen in the log:** chamber about 58 F, vent pressure about 4,685,000 counts, all three sensor flags valid (0x0F).

**Serial log:** `C:/Users/sjohn/AppData/Local/Temp/aerosentry-first-system-test-auto-dryer.log`, 12 hour capture. Not being polled. Review it after the run.

**What to look for in the review:**
- Whether To-Engine and From-Engine stay low, and how the From-Engine target (20%) is being met.
- The quick-sample and sample-wait cycle: pump on/off timing, and whether a quick cycle ever ends early.
- Any stop, and the stop message. A saturation stop (To-Engine above 40% for 30 s with the pump on) would mean the beads are not holding.
- Vent pressure readings, if any pump pulses run with the valve open. Auto dryer is a closed loop, so the valves should stay de-energized.
- Anything that should not happen: sensor-lost stops, a screen message that disappears, or a reboot (the millisecond counter going backwards).

**Result:** run 1 was ended twice by sensor-dropout stops (fixed by the 30 s grace). Run 2 ran 10.3 h with
no stop; the capture ended because the user unplugged the board (2026-11-24). Neither run had the auto dryer
sample fix, so the first reading of each cycle was old chamber air.

## 2026-11-23 sensor dropouts stopped the first auto dryer test (my bug)

**What happened.** The auto dryer cycle stopped twice with "To-Engine sensor lost", about 22 min and about 6 min into two cycles. The To-Engine sensor was not the problem.

**What the serial log shows (`aerosentry-first-system-test-auto-dryer.log`):**
- Every sensor packet has flags `0x0F`. The To-Engine flag was never clear in any packet. The sensor read fine every time.
- Both stops came right after a gap of about 3.17 s with two packets in a row never received (sequence 48430 to 48433, and 49796 to 49799). The ESP-NOW link dropped two frames in a row.
- Gaps of about 2.0 to 2.1 s (one frame lost) happened several more times and did not stop anything. The stop threshold was crossed exactly when two frames in a row were lost.
- The Heltec link beacons from the other radio were received normally during those gaps. The receiver and the channel were fine. Only the sensor node's frames went missing.

**The cause is my 2026-11-20 change.** Before it, the dryer modes only needed a packet within 15 s. I changed the readiness test to require each sensor to have a reading within `SAMPLE_MAX_AGE_MS` (3.0 s), with no grace outside recharge. Two lost frames is 3.17 s, so it stopped the cycle. I only exercised that change in recharge, never in a dryer cycle.

**A second flaw in my grace code.** The grace I added for recharge had `!toEngineReady()` in its hold condition. Whenever To-Engine was not ready in recharge, that was true, so the hold never ended and the cycle never stopped. With the sensor node silent the chamber reading goes stale too, so the thermal check cannot run, and the heater would have stayed on whatever it was last commanded. The mechanical fuse was the only backstop. This was in the firmware flashed for the 11-22 runs and would have been in tonight's recharge.

**Fix (2026-11-23):**
- One grace for every mode. When a required sensor is missing the cycle holds for `SENSOR_LOSS_GRACE_MS` (30 s), then stops as before. The 30 s is my choice. The longest gap in any log I have is 3.24 s, so it is about ten times that. Change it in `config.h`.
- While holding: no new decisions. In recharge the heater is regulated only if the chamber reading is fresh, otherwise it is off. The pump and fan hold their state, so an auto dryer pump that was on stays on for up to 30 s.
- Two serial prints, `Sensor dropout - holding` and `Sensors back after N ms`, make dropouts visible in logs from now on.
- In recharge, a missing From-Engine reading at the end of a pump pulse no longer fails the cycle at once. The pump turns off and waits up to the same grace.
- When the sensor node is silent the stop message now says "Sensor node not responding" instead of naming a sensor.
- Removed `HOLDOUT_RETRY_MS`, `SENSOR_LOST_HOLDOUT` and `chamberHoldoutPending()`.

**Why the radio is dropping frames is not established.** In the dryer test log 12 of 3,107 frames never arrived (about 0.4%) over 0.9 h. In the 8 hour run7 recharge log, 3 of 27,246 (about 0.01%). That is roughly 35 times worse now. Two of the six gaps fell at the start of a cycle, when the pump and fan relays switched, but that is too few to call it a cause. The sensor node sends broadcast frames with no acknowledgement and no retry, so one fix on that side would be to send each reading twice, or faster. Not done.

**Noticed, not changed:** if a sensor is lost mid-recharge after the chamber has reached temperature, `rechargeFailureCooldown()` runs on every pass while the sensor stays missing. It resets the phase each time, so the failure cool down does not advance until the sensor returns. The heater is off but the pump stays in its last state. This existed before today.

**Not yet run on the heater or in a dryer cycle.** Watch for `Sensor dropout - holding` followed by `Sensors back after` in the log.

## 2026-11-23 evening state before the handoff to GitHub Copilot (nothing flashed in this step)

**Firmware on the Waveshare right now (COM4):** the 30 s sensor-loss grace build. `SENSOR_LOSS_GRACE_MS` is 30,000 in every mode and replaces the broken holdout code. It prints `Sensor dropout - holding` and `Sensors back after N ms`. It was flashed to COM4. Whether the esptool verify_flash read-back was run on this particular flash is not recorded here, so treat the image as flashed but not independently verified. It does NOT have the auto dryer sample fix below.

**Built, not flashed: auto dryer sampling fix.** The flash is on hold until the user says dryer run 2 is over.
- The cycle now starts in `SAMPLE_RUN` (printed as `Auto phase 4`). The pump runs 10 s, the air settles for 10 s, then the sensor is read. Before this, the cycle started in `DRYING` and read From-Engine 13 to 15.7% from old chamber air within about 1 s of pump start. That showed in both dryer logs.
- `DRYING` ignores readings for the first 10 s of pump time.
- `QUICK_SAMPLE` now pumps 10 s, settles, then reads. It used to wait with the pump off and read stale chamber air.
- `AUTO_SAMPLE_SETTLE_MS` is 10 s (was 30 s, which let the air mix with dry chamber air and read falsely low). `AUTO_SAMPLE_RUN_MS` is 10 s.
- Build: 1,855,920 bytes, SHA-256 `C5A921598D85F755FBF08E8DFFB9D1AC3D7043A0804FC5177BE5D677D9EBAEFD`, made by `pio run` with no warnings printed (incremental build, not a clean build).
- Not verified on hardware. The first thing to check after the flash is `Auto phase 4`, about 10 s of pump, then a settle, before any decision.

**Auto dryer run 2 (grace-30 build, no sample fix):** serial capture `C:\Users\sjohn\AppData\Local\Temp\aerosentry-auto-dryer-run2-grace30.log`, started 12:26:59 for 12 h. The capture holds COM4, so stop `capture_serial.py` before any flash. The user is away. Not polled. **Checked at 23:08 on 2026-11-23: the capture file ends at 22:46:15 with `[serial disconnected; waiting for reconnect]`, about 37,215 s (10.3 h) into the run, and COM4 is no longer present in Windows (only COM6 is).** The last log lines are ordinary sensor packets (flags 0x0F, chamber 52 F) and Heltec beacons. There is no `Stop:` line and no second `AeroSentry Controller Starting` banner, so the log shows neither a firmware stop nor a reboot. Why the Waveshare left USB is NOT known: unplugged or loose cable, loss of power, or a crash that never re-enumerated are all possible and none was checked. Check the unit physically. What the log does show before it ended: 10 hourly `Auto phase 4` sample cycles about 1.01 h apart (3600 s wait plus the 10 s pump and the old 30 s settle), no stop, three `Sensor dropout - holding` events that recovered in 105, 171 and 167 ms, at 37,152 s To-Engine 27.8% and From-Engine 10.7% with the chamber at 52 F. The 30 s grace has not yet run to its limit. The two capture processes (PIDs 9992 and 24636) were still waiting to reconnect at 23:08.

**First system test result:** there is no completed run. Run 1 was ended twice by sensor-dropout stops (my readiness bug, fixed by the grace above), so it says nothing yet about whether the desiccant is dry. Run 2 is the repeat. The only content finding from run 1 is the stale-air first reading described above.

**Open, unexplained:**
- Radio frame loss: about 0.4% in the dryer log against about 0.01% in the run7 recharge log. Cause unknown.
- The warning message vanishing after the screen saver was seen again in run7. The fix (`uiWarningActive()`, `uiLogoHide()`) has been compiled and flashed but never seen working on the display.
- Magenta/yellow flicker on about 1 in 10 page changes. The background is navy 0x0A1628 in every build.
- The bridge `/api/status` keeps reporting a stale `Recharge` mode. Do not trust it for controller state.

**Handoff:** `docs/HANDOFF.md` and `.github/copilot-instructions.md` were written from an audit of the files on disk. No firmware source, header or `platformio.ini` was changed for them. Nothing from the 2026-11-20 to 2026-11-23 work is committed: 16 files are modified and `tools/peek_port.py` and `tools/reset_and_peek.py` are untracked on `main` at `accffcb`.

## 2026-11-24 v1 beta build (nothing flashed)

Built on branch `v1-beta` from `9a518b9`, one commit per step, every step building with no warnings. Firmware
`1.0.0-beta.1`. **Nothing here has run on the hardware.** What to prove, in order, is in
`docs/BENCH_TEST_CHECKLIST.md`. Stop codes are in `docs/ERROR_CODES.md`.

**Auto dryer run 2 result.** The COM4 disconnect at 22:46:15 on 2026-11-23 was the user unplugging the board.
Run 2 ran 10.3 h with no stop and no crash (grace-30 build, without the sample fix). That closes the
"possible USB drop" item.

**Decisions made by the user on 2026-11-24:**
- Vent pressure check fails closed, with its own message. Every error state gets its own message, and the
  future SD logger uses the same codes.
- During a sensor-loss cool down the pump may run only while the vent pressure confirms the air goes outside;
  without pressure, no pump.
- No remote Recharge. A remote user cannot confirm the unit is somewhere safe.
- Watchdog: add it if it cannot cause stoppages from sensor dropouts (it cannot; see below).
- Recharge prompt reworded (safe location, gets hot, expels water from the discharge port; the "disconnect the
  engine lines" text predates the valves). Starting a dryer with Auto Recharge on shows the same warning.

**What changed (see `git log 9a518b9..v1-beta` for the detail):**
- Stop codes S01-S18: specific cause (which sensor, which thermal limit, remote stop), the reading behind it,
  what to do, and `<mode> ended. Code Sxx`. One serial line per stop: `Stop: S09 VALVE_SUSPECT mode=Recharge | ...`.
  The format after `Stop:` changed; the saved analysis scripts only match the prefix. Admin lists the last 3.
- Loop watchdog: the core's 5 s task watchdog did not watch `loop()` (only the core 0 idle task). It does now.
  `setup()` turns the relays off before the 1 s console wait. A restart mid-cycle, or any watchdog / crash /
  brownout reset, shows S18 with the cause at boot (a flag in NVS, written only at cycle start and stop).
  Admin > Relay test > Watchdog test freezes `loop()` on purpose to prove it on the bench. Sensor dropouts are
  handled inside `loop()`, so they cannot trip it.
- Recharge sensor loss: the old failure cool down was re-entered on every pass, so its timer never ran out, and
  the pump stayed in whatever state it had, which could mean on for good. Now: the pump stops at once, a cut
  pulse is re-run (not judged), the failure cool down is entered once and advances on time even if the sensors
  never return, and a failure during the safety check stops at once. Heat-up timeout cools down before
  stopping.
- Vent pressure: required to start a recharge (also an automatic one), a required reading during the recharge
  (S08 after the grace), the first pulse waits for the baseline, and cool down and safety pulses are judged
  too (they were not checked at all). A pulse with no pressure sample is not judged and does not count.
- Readiness: To-Engine, From-Engine and pressure count as ready when a valid sample arrived within 3 s. One bad
  read used to make a sensor "missing" at once; the host simulation showed one bad pressure read in five
  stalled a recharge forever. The chamber keeps the stricter rule. The From-Engine wait at pulse end is gone
  (it only fed the retired trend check).
- Remote: Recharge refused; starts only from the bridge MAC `10:BD:A3:5A:7C:94` (sender of all 37,165 beacons
  in the run 2 log); Stop from anyone; Auto Recharge armed per cycle only for a dryer started at the screen;
  remote commands no longer overwrite settings. Phone page and bridge updated; the bridge now marks status stale
  after 6 s (the stale "Recharge" report) and parses "Dryer Manual".
- Screens: new Recharge prompt with Back; unattended-recharge warning; the two Auto Recharge checkboxes stay in
  sync (each read the setting only once); valves shown on the main screen; long messages use the 20 px font.
- Display: pixel clock 16 -> 14 MHz (`DISPLAY_PCLK_HZ`). The flash colors are byte-swapped frames: navy 0x08A5
  swapped is gold 0xA508, panel blue 0x1969 swapped is magenta 0x6919. The LCD DMA slipped a byte because
  PSRAM (shared with flash) could not keep up. IDF 4.4 has no bounce buffer, so this lowers the demand. The
  full fix is Arduino core 3.x with bounce buffers.
- K1: no software cause found. The driver matches the reference XL9535 driver byte for byte, and no firmware has
  driven K1 since the first raw sweep. Admin > Relay test pulses any P0/P1 pin and reads the pin back. Boot
  prints an I2C bus scan.
- Sensor node sends every packet twice, 30 ms apart; the controller keeps the first copy (same sequence
  number). Packet layout unchanged.
- Auto dryer start now prints `Auto phase 4`. It did not before, so the post-flash check in `docs/HANDOFF.md` would
  have looked like a failure.
- Cleanup: retired trend check, unused members and defines, `RECHARGE_TEST_MODE`, initializer order, named
  colors, stale comments. Tools take ports and paths as arguments. The XIAO node moved to `archive/`.
- Platform pinned to `espressif32@6.11.0`.
- `tools/host_test.py` builds the real controller logic for the PC with simulated sensors, relays, radio and
  a chamber, and runs 27 scenarios (124 checks) with safety invariants checked at every step.

**Not verified:** everything above on the hardware; the 14 MHz panel; the bridge MAC filter with the real
bridge; the watchdog reset timing and relay drop; the XL9535 holding its outputs through a reset; cool down
and safety pulses showing the step on a cold chamber.

## 2026-11-24 afternoon: flashed and first bench findings

Flashed with the user's go-ahead. Rollback images first: `Documents\AeroSentry firmware backups\2026-11-24-before-v1-beta`
(both app images validate). Controller COM4, sensor node COM10 (their USB serial numbers are their MACs); the
radio bridge was not connected. Both flashes read back and verified.

**Sensor node lost vent pressure after every reset (fixed).** `readPressure()` latched the boot-time
`is_ready()` result; after a reset the HX711 is still waking (SCK floats high during the ESP32 reset), so pressure
stayed off until a lucky reboot. The fail-closed vent check exposed it at once (a recharge would have been refused).
Now every read waits up to 150 ms for a conversion. Flags 0x0F from the first packet across two resets.

**K1: the relay board shares its address with the Waveshare's CH422G (proven).** The boot I2C scan shows the
CH422G answering 0x20-0x27 and 0x30-0x3F: every XL9535 and PCF8574 address, and every PCF8574A address. A read-back
test on the XL9535 polarity register (no effect on outputs) gives wrote A5 5A read 24 58, wrote FF FF read 26 FD,
identical on every boot: each read at 0x21 is ANDed with the CH422G's `26 FD`. Port-0 bits 0, 3, 4, 6 and 7 always
read 0. Writes are clean. So K1 (bit 0) reads as off whatever it really is, and any read-modify-write driver would
keep clearing it. That fits "K1 does not latch" on three boards from two makers: the common part was the Waveshare.
The firmware only writes the relay board; Admin now shows the commanded state. Still to do on the bench: drive
P0.0 from Admin > Relay test and see whether K1 clicks.

**Heater response check (user idea).** S19 HEATER_NO_RISE: 4 min of heater-on time without a 10 F rise (or reaching
target) stops the recharge through the failure cool down, in heat-up or hold. From the logs: cold start 82 F rose 53 F
in 2 min and 104 F in 5 min; 175 F start rose 43 F in 2 min; 222 F start rose 17 F in 2 min. The 1 h backstop stays.

**Not verified yet:** everything in `docs/BENCH_TEST_CHECKLIST.md` from section 2 on.


## 2026-11-24 evening: probe heater policy, Admin buttons, scenarios (nothing flashed)

- SHT40 heater burn-off: the controller asks (`probe_care.cpp`), the node enforces the hard limits
  (`common/probe_heat.h`). Packet version 4, so controller and node must be flashed together.
- Admin screen now shows each probe's raw reading, heater state and dried age, plus "Dry To" and "Dry From" buttons.
- Host scenarios added: saturation confirmed on a dried probe, wet probe not causing a false S03, probe too hot to
  heat, post-recharge series, idle condensation zone, display hold. Saturation waits raised to 150 s.
- **Unverified:** the six new scenarios had not been run when this was written; the heater work has not been on a bench.
- Bench checks are section 10 of `docs/BENCH_TEST_CHECKLIST.md`.
- Display flash, **hypothesis, not verified**: the idle whole-screen flashes may be the 60 s software-clock write to
  flash (`systemClockSave()`, NVS, no DS3231M on the bench). A flash write stops the cache, and the panel scans its
  framebuffer from PSRAM. That write is now every 30 min and logs `Clock fallback saved to flash`; after flashing,
  check whether the flashes line up with that line. If they still happen at idle, the cause is something else.
- UI restyle: cyan accent (0x00E5FF), outlined buttons with a dark fill, solid red Stop. Background left unchanged so
  it does not confuse the flash investigation. Builds; not seen on the panel.
- Display flash, update 2026-11-24 night: the clock-write hypothesis above is **not supported**. In the stamped capture
  (`captures/glitch-stamped.txt`, RTC present so no clock flash writes) the screen still dimmed 30+ times in 2 minutes,
  and the log shows no event near them (only ESP-NOW packets every 1.085 s, which do not match the irregular dims).
  A dim that sweeps top to bottom on video is most likely one bad frame seen through the camera's rolling shutter,
  i.e. a PSRAM-bandwidth underrun of the RGB panel. Cause still unknown. Next test: `DISPLAY_PCLK_HZ` 12 MHz.

## 2026-11-25 vent check: reference before every pulse, S20 and S21 (nothing flashed yet)

- Live recharge on 2026-11-24/25 stopped twice with S09 (steps 10,185 and 14,649). Real rise of each pulse against the
  reading just before it was 21,000-28,000 (earlier runs 70,000-130,000). The learned average baseline had come from one
  sample and sat below the true idle level, so steps looked even smaller.
- Now: each pulse is judged against the median of the pump-off readings from the last 6 s (needs 3, agreeing within 8,000).
  No steady reference means the pump does not run (S21 after 2 min, failure cool down). A rise of 500,000 or more is S20
  VENT_BLOCKED (the finger test gave 1.65 million). The 20,000 limit is unchanged.
- **Unverified:** not run on hardware. Flow being ~3x weaker than before is unexplained.
- 2026-11-25 later: the first run of the new check passed 12 pulses at a steady 21,000 and then stopped at 19,556 (S09) with
  the soft silicone vent line. Signal is a plateau, not noise, so the minimum step was lowered 20,000 to 10,000 (user decision).
  Known no-flow signature is about 2,000 and idle noise under 1,000. User also put the old stiff tubing back; the next run
  shows whether the rise returns to 70,000+. **Unverified:** sim was not re-run after this constant change.
- **2026-11-25 cause found by the user (low vent pressure rise): the vent tube.** The line used in the first tests was a
  random bench piece about 2 ft long with a full 360-degree memory coil; the replacement was cut at 1 ft and ran straight
  to the floor. A 2 ft silicone piece restored the rise to about 60,000 at the first pulse, drifting down to about 47,000.
  The pressure rise at the sensor depends strongly on the tube length, coil and material (back pressure against the pump's
  flow). **For the enclosure: fix the final vent tube length and routing, then calibrate** (record the steps over a few
  recharges, set `VENT_PRESSURE_MIN_STEP` at about a third of the typical rise and keep it well above the ~2,000 wrong-valve
  signature and the ~1,000 idle noise). Any later change of tube length or routing needs a re-check. Also note the slow
  60,000 to 47,000 drift as the line warms.
- 2026-11-25: recharge target lowered from 245 F to 240 F (user decision): heater off at 240, on at 235 (hysteresis 5 F
  unchanged), thermal trip still 255 F. Reason: the 245 F hold overshot to 254.5 F on the bench (18% of samples above 250 F,
  half a degree from the S11 trip). Overnight run (captures/recharge3): 321 of 321 vent pulses good (44,000-78,000), ended S17
  after 6 h; To-Engine RH at pulse end fell 42.5% to 26.1% and was still falling about 1.6 points an hour; cool-down safety
  samples read about 13%. **Unverified:** whether 240 F changes the drying rate or the overshoot (sim not a measure of that).
- 2026-11-25 (user decision): a passed cool down safety check is a pass even when the 6 h limit ended the hot phase. The cycle
  now ends S16 RECHARGE_COMPLETE with a note ("The 6 h limit ended the hot phase, and the cool down safety check passed.").
  S17 is no longer produced and stays reserved. A time-limited recharge still never resumes an earlier dryer cycle.
  Sim 187 checks pass. Not flashed (a dryer test was running on the board).
- Observed after the recharge (user, closed-loop dryer): To-Engine 6-7%, From-Engine spiked above 30% and fell to ~17%
  after one full pump run. Probable cause (unverified): condensate left in the line between the chamber end and the valve
  evaporating into the loop. Idea: a longer vent purge after a recharge. Not decided or built.
- 2026-11-25 (user decisions): after a passed cool down safety check the recharge vents outside for 15 min (valves open, pump
  in 30 s segments, vent check judged per segment, new phase PURGE = 7), then seals. A passed safety check also lets the
  dryer cycle that asked for the recharge resume, even after the 6 h limit. Planned test: an unlimited-time recharge
  from saturation to measure the real drying time (checklist 8.6). Sim 195 checks pass; not flashed, not bench tested.
- 2026-11-25 (user): purge segments lengthened from 30 s to 5 min for steady airflow (3 segments in 15 min). Because a long
  segment would hide a moving valve until its end, the running pressure is watched from 15 s in: below reference + 10,000
  for 10 s is S09, at or above reference + 500,000 is S20. Sim 201 checks pass; not flashed, not bench tested.

## 2026-12-02: new chamber short test, Stop cools down, desiccant lock (nothing flashed)

- New half-size chamber: about 10 in usable, 500 W mat (old 590 W on about 22 in), mat thermistor 100K 3950 bonded to
  the mat. Short recharge on the old hardware (captures/recharge-short-20261202-2307.txt, 7 min 45 s, ended by the user):
  68 F to 240 F in 1 min 55 s (old chamber: 104 F rise in 5 min). Hold peak 245.7 F, mean 238.6 F, low 233.0 F
  (old chamber overshot to 254.5 F). Heater relay about 4.3 s on, 15 s off in the hold: about 3 switches a minute.
  The user expects fewer once the chamber heat-soaks; the long test will show it. Rejected chamber readings 6 of 495
  (1.2%, old chamber 0.02-0.1%), several within seconds of heater switching; the user suspects bench wiring (mains next
  to the thermistor leads). Vent pulses 5/5 good, 51.8k falling to 47.6k.
- Stop during a recharge (user decision): heater off, the chamber cools with the valves venting outside to 120 F, then
  S01 (S02 from the remote page). No second, faster stop: in an emergency the user unplugs the unit, and the thermal trip
  and fuse stay. A Stop when only the safety check or purge was left (chamber already cool) stops at once.
- Desiccant lock (user decision): set in NVS when a recharge starts, cleared when its cool down safety check passes. While
  set: purge refused, remote dryer refused, a dryer started at the screen shows a notice and runs a full recharge first,
  then starts by itself. Idle status shows "Sensors ready, Recharge needed". The recharge safety prompt says that
  stopping early keeps the dryer locked.
- LOG line now has toF and fromF (probe air temperature; in a recharge toF is the chamber exit air).
- Sim 235 checks, 0 failures. Builds. **Unverified:** not flashed; the new prompts not seen on the panel.
- I2C sensor plan for the 8DI-8RO (user, 2026-12-02): TCA9548A mux, ADS1115 for the NTC, DFRobot SEN0343 (LWLP5000-5XD)
  for vent pressure, spare channel for an ambient sensor. SEN0343: range only +/-500 Pa, I2C address 0x00 (general
  call), no overpressure rating in the datasheet. Measure the real vent rise (water U-tube) before relying on it.
- 2026-12-03 (user): Admin > End cycle (red, top right) ends any cycle at once for bench tests: everything off, valves
  closed, no cool down, no message, logged S22 ADMIN_STOP. A recharge ended this way leaves the desiccant lock set.
  Admin scenario 7 checks pass (run alone; the full sim was not re-run after this).
- bringup/8di8ro: standalone serial bring-up firmware for the Waveshare ESP32-S3-ETH-8DI-8RO (relays on command only,
  RTC, direct-wired probes, HX711, NTC). Builds; never flashed. Its sensor part predates the I2C sensor plan.
- 2026-12-03 (user): Admin > Clear lock (next to End cycle) clears the desiccant lock for bench tests, idle only, logged.
  Admin now shows a "Desiccant" line (ok / LOCKED). Not seen on the panel; the extra line may crowd the buttons.
  Backup before this flash: Documents\AeroSentry firmware backups\2026-12-03-before-clear-lock (36b719f rebuilt, and a
  full flash read with settings).

## 2026-12-03: 8DI-8RO first power-up, bring-up firmware (no loads)

- Board: USB serial = MAC E8:F6:0A:D7:15:A4 (COM11 here). Type-C is native USB (303A:1001), so GPIO 43/44 are free.
  ESP32-S3 rev v0.2, 16 MB quad flash, no PSRAM in the chip features. Factory partition table: nvs, otadata,
  app0 3M, app1 3M, ffat ~10M, coredump. Factory backup (boot area + app0, the active slot):
  Documents\AeroSentry firmware backups\2026-12-03-8di8ro-factory.
- Onboard I2C confirmed: SDA 42, SCL 41. TCA9554 at 0x20, PCF85063 at 0x51, nothing else.
- Relays confirmed (user heard 8 clicks in order): TCA9554 bit 0-7 = RO1-RO8, active high. Read-back of the output
  register and the pins matched every write.
- Real power-up state (USB unplugged 10 s): config 0xFF (all inputs), output 0xFF, pins 0x00; no relay clicked (user).
  The output register starts at 0xFF, so the firmware must write output 0x00 BEFORE making the pins outputs, or all
  eight relays pull in at once. The bring-up does it in that order; the full firmware must too.
- RTC: loses the time when unpowered (no backup battery yet): reads 2000-01-01 with the oscillator-stopped flag set.
  Setting it clears the flag and it keeps time while powered.
- Open thermistor pin (GPIO 1, nothing wired) floats: once read 220 mV (a believable 18 C), after the power cycle 34 mV
  (rejected). A floating input can pass as a room temperature; the fitted 10k divider pulls an open NTC to 0 mV.
- tools/bringup_session.py: scripted serial session (commands with a colon need an explicit ":N" wait suffix).
- Still unverified: the DC input range on the label, header pin numbers (nothing wired to the header yet).

## 2026-12-03: long recharge on the new chamber ended S09 in the cool down (captures/recharge-long-20261203-0021.txt)

- Started 00:24:41 at 91 F; reached 240 F in 1 min 43 s. Hold 234-245 F every hour. Heater ON switches per hour:
  84, 86, 75, 69, 67, 64 (heat-soak lowers it about a quarter; about 1 a minute, not 3 as the short test suggested).
- Exit air (toF, 30 s log average): about 150 F all the way through the hold.
- To-Engine at pulse end, last sample each hour: 89, 89, 85, 79, 68, 59, 55% at 06:26. No good samples (target 15%).
- **Not an unlimited run (my miss):** checklist 8.6 needs a build with a very large RECHARGE_MAX_MS; this ran the normal
  6 h limit, which ended the hot phase at 06:26:24 and started the cool down.
- Cool down pulses every 10 min: steps 64.6k, 54.7k, 58.1k, 50.7k, then at 07:06 the pulse rose 45k and collapsed to
  about +3,500 seven seconds in, with the pump and both valves still commanded on (no relay write in between). The
  07:16 pulse rose only 2,965 -> S09 VALVE_SUSPECT at 07:16:34, chamber 163 F. Idle pressure steady at about 4.50 M
  throughout, so not a reference shift. Cause unknown: pump stopped, a valve dropped back (the known wrong-valve
  signature is about 2,000), or a hose off upstream of the sensor tee. Needs a look at the hardware.
- Chamber readings rejected 65 of 24,198 (0.27%, short test 1.2%); no sensor dropouts; 314 good vent pulses before it.
- **Cause found (user, 2026-12-03 08:30):** a chamber end cap had pushed off. The new short-chamber caps are printed in
  PPA-CF (the old ones were PA6-CF); their O-rings are loose when the cap is hot and tight when cold. The vent check
  did its job: the 07:06 mid-pulse collapse and both S09 stops were this leak. Water-dip check of the vent sensor
  (08:19-08:21) read +640k and +535k counts with the tube under water: the sensor is fine. Rough scale 700-1,300
  counts per Pa (depths not confirmed), so normal vent pulses are only about 35-115 Pa.
  Inlet-side cap (pump side, highest pressure). Secured temporarily; the user will redesign with a tie between the
  two caps so the O-rings only seal. The 24 h test restarts with the same build and capture.

## 2026-12-03 evening: 24 h run ended S20 on one bad pressure reading; what "dry" means at temperature

- Restarted 08:51:21 (24 h test build). S20 VENT_BLOCKED at 16:43:05: one packet 64 ms after Pump ON read +1.63M;
  the rest of that pulse was a normal +53k (403 good pulses before it). 23 single-reading spikes in 39,026 packets:
  near-zero reads with nothing switching (HX711 read errors on the node), and 2-6M jumps within 0.06-1.2 s of the
  pump switching, twice with the node's shunt input spiking too (pump electrical noise at the node, unverified).
  Judging a pulse by its peak lets one spike fake S20 (or hide a NO FLOW). Proposed fix: judge on the median of the
  pulse readings. User decision: wait until the new pressure sensor (SEN0343) is in. tools/find_pressure_spikes.py.
- Moisture (tools/recharge_moisture.py, LOG lines with the pump on): exhaust vapour pressure 8.55 kPa (dew 109 F) at
  10:00 falling to 4.26 kPa (dew 86 F) at 16:00; From-Engine probe 2.1 kPa (dew 65 F) all day. Exhaust/intake ratio
  4.06, 3.61, 3.09, 2.76, 2.43, 2.24, 2.00: the beads were still giving off water, more slowly each hour.
- The 15% RH target is read at the hot exhaust (about 125 F). RH there is relative to 125 F, not to the room. Fully
  dry beads give exhaust air with the same water as the incoming air, which at 125 F is about 6% RH for 70 F / 30%
  room air but about 15.5% RH for the From-Engine probe's 2.1 kPa. So the target depends on the weather and can be
  unreachable on a humid day. **Unverified:** what air the From-Engine probe really sees during a recharge.
- After cooling the user read 11% and 7% (both probes): the beads were dry enough to dry the loop.

## 2026-12-04: recharge testing paused, 8DI-8RO I2C sensor bus planned

- User decision: pause recharge tests; the next one runs on the new hardware with the new sensors and calibrations.
  Wanted then: one uninterrupted 24 h run; a hot-phase stop rule from exhaust vs ambient moisture plus a max time;
  the cool-down check stays the real proof (cool loop air 11% and 7% after about 14 h hot).
- Sensor bus moved off GPIO 47/48 (SD card kept for logging): SDA 1, SCL 2, mux RESET 21. Mux: TCA9548A "I2C
  Expansion Board" (RESET pin, 10k pull-ups on the input side only). Channel pull-ups not fitted for now (user).
  Full plan in HARDWARE_MIGRATION_NOTES (2026-12-04).
- bringup/8di8ro rewritten for the I2C plan (bf67fd2): mux scan per channel (including 0x00 on the pressure channel),
  SHT40/SHT31 auto-detect, dew points, ADS1115 ratiometric NTC, SEN0343 in Pa with a fast "press" stream for the
  water-column calibration. Builds; not flashed; nothing wired yet.

## 2026-12-09: restore point before the 8DI-8RO port (nothing flashed)

- User decisions: recharge target stays 240 F (off at 240, on at 235). `VENT_PRESSURE_MIN_STEP` back to 20,000 counts
  (it was 10,000 since 2026-11-25 over a suspected problem). This commit is tagged `pre-8di8ro-port` as the rollback
  point for the Waveshare 4.3 + Heltec HX711 hardware. The SEN0343 (Pa) replaces the HX711 counts in the port, so a
  new threshold gets picked there.
- Host simulation passes at 20,000 (see the commit). **Unverified on hardware:** pulse rises on 2026-11-25 were only
  21,000-28,000 (2026-12-03 runs about 53,000), and the purge's running check uses the same 20,000 for a whole 5 min
  segment. On the old hardware, check one recharge's pulse and purge steps before trusting this build.
- The controller on COM4 still runs the 24 h TEST build from before this change.

## 2026-12-09: bring-up SHT reads can no longer fire the SHT40 heater (nothing flashed)

- Bug (audit): `readHumidity()` in `bringup/8di8ro` sent the SHT3x measurement 0x24 0x00 after any failed SHT4x read.
  On an SHT4x 0x24 is the 110 mW heater command, so one CRC error heated the probe and spoiled the next reading.
- Fix: the probe code moved to `common/sht_probe.h`, shared with the host simulation. The chip kind is found once with
  heater-free commands (SHT4x 0x89 / 0xFD, SHT3x serial 0x37 0x80); 0x24 0x00 goes only to a chip that answered as
  an SHT3x; a failed read never changes the kind; a probe that stops answering is forgotten and found again.
- Host simulation: 5 new SHT scenarios (CRC, short read, NACK, swap); with the old fallback put back they fail
  (heater fired 20 times). Bring-up uses `dewPointC(tempC, rh)` from `common/probe_heat.h` (its own copy had the
  arguments reversed). Header comment fixed: codes B01-B17, B10 = sensor bus did not start.
- **Unverified on hardware:** that a real SHT31 answers 0x37 0x80 and that an SHT40 ignores it (datasheets only).
- User decision (later 2026-12-09): **every humidity sensor is an SHT40**, ambient included. The SHT31 path in
  `common/sht_probe.h` is no longer needed; remove it in the dead-code cleanup, keeping the heater guard tests.

## 2026-12-09: state machine audit fixes (nothing flashed)

- S21: the 2 min wait for a steady vent reference kept its old start time through a sensor dropout, so the next
  pulse could stop S21 at once. `resetVentPulse()` now restarts the wait; a reference that never steadies still
  ends S21.
- S16 that resumes a dryer (Auto Recharge) now prints its `Stop: S16 ... | Resuming the <mode> cycle.` line and logs
  the same text; still no screen message. A dryer resumes only with the sensors its start needs; otherwise the
  recharge ends S16 with "could not resume" (before: an Auto dryer resumed without From-Engine and stopped S06).
- Recharge start no longer switches the heater on or writes the valves itself: `applyOutputs()` opens the valves in
  the same pass and the heat-up ramp starts from `regulateHeater()` one pass later.
- Purge age uses 64-bit milliseconds (32-bit wrapped at 49.7 days and could show a very old purge as recent).
- Message and log numbers now come from config.h (`SAT_LIMIT_RH`, `SAT_HOLD_MS`, `PURGE_QUALIFY_MS`,
  `RECHARGE_FAILED_FAN_TEMP_F`, `RECHARGE_TARGET_RH`, `RELAY_TEST_PULSE_MS`, new `CHIP_TEMP_READ_MS`); same text today.
- Host simulation: 7 new scenarios (S21 restart, S16 Stop: line, resume gate, recharge and dryer across the millis()
  wrap, old purge, recharge entry). Each fails with its fix reverted. The harness loops and the fake RTC are now
  wrap-safe. **Not verified on hardware.**

## 2026-12-09: instruction files restructured (docs only, nothing flashed)

- `.github/copilot-instructions.md` is now the only always-loaded rules file (working budget, repo map, stop-and-ask
  rules). Path-scoped rules moved to `.github/instructions/` (safety, hardware, ui, tools), each with a narrow `applyTo`.
- `HANDOFF.md` moved to `docs/HANDOFF.md` as design history (pin tables, file tree, command list, rules and
  environment sections removed; the code, `platformio.ini` and `README.md` are the sources). `NEXT_SESSION.md` keeps
  state only. `CLAUDE.md` is a one-line pointer. `.gitattributes` added (`* text=auto`).
- The old always-loaded text is in git history (commit before this one). Nothing in the rules was relaxed; values the
  rules quoted are now named by their `config.h` constant.

## 2026-12-09: firmware small fixes from the audit (nothing flashed)

- Idle logo: `loop()` runs `uiLoop()` only when LVGL started. Without a display the logo timer would have created
  LVGL objects 3 minutes after boot, before `lv_init()`. **Build only; no way to test it in the simulation.**
- ESP-NOW peer (`src/radio_link.cpp`): the bridge's MAC and state are written from the receive callback, so every
  access now goes through `linkMux` and the main loop works on a copy (`esp_now_add_peer` stays outside the lock).
  Same behavior, no race. **Build only.**
- Probe heat requests: a request number equal to the sensor node's last acknowledgement is skipped. After a controller
  restart the node still holds the old number, which the node ignored while the controller read it as acknowledged,
  so the probe was not dried. Chosen over seeding a random start, which still collides 1 time in 255.
- Software clock (`include/clock_anchor.h`, used by `src/system_clock.cpp`): the 60 s re-anchor dropped the
  sub-second part and ran about 0.5 s a minute slow (about 12 min/day) when the RTC is missing or invalid. It now
  keeps the remainder. Only matters without a working DS3231M. **Build only for `system_clock.cpp`; the anchor
  arithmetic itself is tested, including across the millis() wrap.**
- Relay test: a case fan (or any `setChannel` call) during an Admin relay test pulse no longer writes the cycle
  outputs over the pin under test; the pulse ends on time and restores them.
- UI: Manual Dryer and Auto Cycle screens read and write `stateMachine.config` directly (they kept private copies, so a
  value changed by a remote start was not shown and the next +/- overwrote it). Admin counts as visible only while its
  screen is the active one, so it stops refreshing under a stop message or the logo. **Build only; nothing here has
  been seen on the display.**
- Not changed: Admin still reads the `sensors` globals directly (diagnostics only, no getter exists) and its
  buttons call `probeDry` / `runStateSetBeadsWet` (bench actions); the relay test screen still runs four I2C reads a
  second while it is shown.
- Host simulation: 3 new scenarios (clock re-anchor across the wrap, relay test pulse vs the fan, stale heat-request
  number). Each fails with its fix reverted.

## 2026-12-09: tools fixes from the audit (nothing flashed, no port opened)

- `tools/find_pressure_spikes.py`: packets whose pressure flag is clear ("press 0") are skipped instead of read as
  spikes; stamps with or without milliseconds are read (`watch_pressure.py` now writes milliseconds too);
  `--from/--to` work across midnight (new `tools/logtime.py`). On the 24 h capture it still finds the same 28 spikes in
  59,772 packets as before.
- `tools/recharge_moisture.py`: LOG lines with an RH of 0 or below (or above 100) are skipped and counted, so a probe
  that was not reading no longer crashes `log` or divides by zero; hours after midnight are kept apart (the 24 h run
  was folded onto 12 hours); the exhaust/intake table for the 24 h capture is unchanged (4.06 ... 2.00).
- `tools/remote_bridge.py`: the request path is resolved and checked against the web folder (`resolve_request_file`).
  Before, a `..` path could read a `.csv` outside the repo, and a sibling folder starting with the same name passed.
  Only `.csv` files in the repo root (the history page's `/hangar.csv`) are served from outside `web/`.
- `tools/host_test.py`: each run builds in its own temp folder and removes it; two runs at once, or an exe still
  locked, no longer collide on one fixed path.
- `tools/bringup_session.py`: `--cmd "text@N"` is an unambiguous wait. `time 12:30` and `settime ... 12:30:00` are now
  sent whole (they used to be cut at the colon and wait 30 s or 0 s); `settime ... 12:30:00:3` and `sweep:20` still
  work. A port that does not open, does not come back after `--reset`, or drops mid-session ends the session with a
  note and a non-zero exit instead of a traceback.
- `tools/capture_serial.py`, `peek_port.py`, `reset_and_peek.py` open the port with DTR/RTS low (new
  `tools/serialutil.py`), and reconnect when the native-USB port drops. `capture_serial.py` used to open it with the
  default lines, which can reset the board. **Not tried on a board:** no serial port was opened in this batch.
- New `tools/test_tools.py` (29 tests, standard library). Each fix's test fails with the fix removed. `.gitignore` now
  ignores `__pycache__/`. Not done: folding `capture_serial.py` into the stamped version and `peek_port.py` into
  `reset_and_peek.py`; the command lines stay as documented.

## 2026-12-09: dead code removed, SHT40 only, repo hygiene (nothing flashed)

- Removed, each with no caller anywhere in `src/`, `include/`, `common/`, `nodes/`, `bringup/`, `test/`, `tools/`:
  `StateMachine::autoRechargeAllowed()`, the write-only members `_stopReason`, `_rechargeStartEpoch` and
  `_rechargeEndEpoch`, the unreachable S17 message case, a stray `//` in the `StopReason` enum, `duplicateCount`
  (sensors.cpp), `Logger::ready()`, `uiLogoVisible()`, `uiSetDiagnosticsVisible()`, the relay driver's
  `aux12vOn/Off` and `auxAc1/2On/Off` wrappers (the host test uses `setChannel` for K1) and the `writePair` pass-through.
  S17 stays in the enum and in `STOP_TEXTS` as a reserved code. No behavior change; the host simulation is unchanged
  except for the SHT tests below.
- `common/sht_probe.h` is SHT40 only (user decision: every humidity sensor is an SHT40). The SHT31 path and
  `ShtKind::SHT3X` are gone. The heater guard is stronger: `shtWords()` refuses every SHT4x heater command
  (0x39, 0x32, 0x2F, 0x24, 0x1E, 0x15), not only the old `0x24 0x00` fallback. The 0x24 guard tests stay (bad first
  read, 20 failed reads), plus a new one that sends every heater command and checks nothing reaches the bus. With
  the guard removed or the old fallback put back, those tests fail (heater fired 7 and 20 times).
- **Not removed: `-mfix-esp32-psram-cache-issue`** in `platformio.ini`. The audit called it a leftover for the original
  ESP32. Built without it, the image is 15,216 bytes smaller (1,864,368 against 1,879,584), so the compiler does emit
  code for it on the S3. It concerns PSRAM access, and the display flashes are a PSRAM problem, so it stays until
  someone can try it with the display in front of them.
- `captures/*.txt` is now git-ignored (one capture, `glitch-stamped.txt`, was already tracked and stays; use
  `git add -f` for a finished one). The sub-project `.gitignore` and `.vscode/extensions.json` files are committed.
  The template READMEs in `include/`, `lib/` and `test/` are deleted.
- Left for the user: `nodes/heltec-sensor-test` (retired by the I2C plan; still builds), and the "SHT31s" comment at
  `include/config.h:216` (config.h comment edits were not allowed in this batch).

## 2026-12-09: 8DI-8RO bring-up flashed, sensors read, SEN0343 water column (no loads, USB power)
- Backup before flashing: `Documents\AeroSentry firmware backups\2026-12-09-8di8ro-before-bringup` (flash 0x0-0x400000,
  verify_flash OK; the board reads at about 9 KB/s, so the full 16 MB was not read). Flashed bring-up abfc193, then
  fc54245, to COM11 after checking USB serial E8:F6:0A:D7:15:A4. No relay command sent; relays read 0x00 throughout.
- First boot after flashing hung in the sensor-bus main-side scan (no output at all). After adding the idle-level
  print (abfc193) it booted fully three times; both lines idle high, mux at 0x70. Cause of the first hang unknown.
- Scan: ch0/1/2 SHT40 at 0x44 (serials 1223353A To-Engine, 0D303B81 From-Engine, 0EA06BD3 ambient), ch3 SEN0343 at
  0x00, ch4 ADS1115 at 0x48. All read sensibly at about 61-63 F.
- Chamber NTC: the Adafruit ADS1115 is wired A- (AGND) - NTC - A0 - 10k - A+ (AVDD), NTC on the low side. User chose to
  keep it; the formula was flipped (fc54245). A1 jumpered to A+. Reads 61.3-61.9 F against the SHT40s' 60.8-63.0 F.
  On USB power the rail read 3.33 V, once 3.40 V; the ratio cancels most of it (0.6 F step).
- RTC: B05 (oscillator stopped) at boot although a new rechargeable battery is fitted; set at 23:46. After a USB
  unplug (reset cause "power on") it kept time (23:58:28, same second as the PC) with no B05: the battery holds now.
  The earlier B05 was most likely the battery arriving flat. Capture `2026-12-10-rtc-powercycle.txt`.
- SEN0343 protocol checked against DFRobot_LWLP (GitHub): same address 0x00, command AA 00 80, 30 ms, 7 bytes,
  14-bit pressure. Their scale is +/-600 Pa (raw/16384*1200-600) against the datasheet's +/-500; their begin() takes a
  5-sample filtered zero and subtracts it. Bring-up still uses the datasheet scale.
- Water column (captures `2026-12-09-sen0343-water*.txt`, depths by hand, tube blown clear between dunks), in
  bring-up (datasheet) Pa: 2.5 cm about 75-83, 5 cm about 165-178, 10 cm about 310-313. Linear through zero, about
  31.7 bring-up Pa per cm of water against 98.1 Pa per cm physical: the sensor reads about 3.1x low on the datasheet
  scale (2.6x on DFRobot's). If the water column is right, full scale is about +/-1,550 Pa (about 16 cm of water).
  First run (tube on the other port) gave the same size with the sign reversed. The ports are unlabelled: the HIGH
  port (positive reading) is the one closer to the board's connector (user, 2026-12-09). Vent tube goes there.
- A drop left in the tube end shifted the zero by about -20 bring-up Pa for a minute or more (the pump-off reference
  covers this in the vent check, as with the HX711).
- Unverified: the 3.1x factor (hand depths, about +/-10% between dunks), and the vent
  thresholds (need pump pulses on the real vent, with AC power, when the user says so).

## 2026-12-10: panel API (RS485 step 1, refactor only, nothing flashed)
- The screens no longer call the controller directly. `include/panel_api.h` is the one interface (status snapshot,
  admin diag lines, start with a result callback, stop, settings, End cycle, Clear lock, Dry probe, clock editor);
  `src/panel_direct.cpp` answers it on the same chip with the code the screens used to run. The loop's screen
  refresh moved from `main.cpp` to `uiService()` in `ui.cpp`; `systemClockSave()` stays in `main.cpp` on its own
  1 s tick (it rate-limits itself to 60 s, as before).
- Single-board only, unchanged: the Admin relay test page (`ui_relay_test.cpp`, old XL9535 board).
- Differences to know: `panelUpdate()` runs every loop pass (it formats the clock and status text each pass, before
  only once a second); a small CPU cost, not measured on the board. Image +385 bytes.
- Checked: host sim 868 checks 0 failures, with two new panel scenarios (start accepted / refused with a reason,
  STOP in a hot recharge cools first and gives the screen its message, S01; settings reach the controller and echo
  back; Clear lock refused while running; End cycle S22). Tools tests OK. Both 4.3 envs build. Not run on a board.
- Design decisions recorded in `docs/RS485_PANEL_LINK.md` section 7: a lost panel is a logged event, not a stop; a
  panel power reset after 30 s (RO6 on its NC contact, relay map changed by the user 2026-12-10); the e-stop
  kills all power in hardware (no input, no new code).

## 2026-12-10: RS485 panel link, step 2: frames and controller-side server (nothing flashed)
- `common/panel_link.h` (header-only, so the bring-up can use it): 0x00-delimited COBS frames with version, type,
  seq, length, payload and CRC-16/CCITT-FALSE; message layouts (POLL, STOP, START, SETTINGS, ADMIN; STATUS, EVENT,
  DIAG).
- `src/panel_server.cpp`: requests go through the panel API (`panel_direct.cpp`). Each command id is applied once
  and its result (with the refusal reason) rides in every STATUS. STOP is acted on whatever the version; other
  requests with a wrong version are not. A stop message is resent until the panel reports it seen. DIAG only
  when asked, at most every `PANEL_DIAG_INTERVAL_MS`. Settings are clamped to the setup screens' limits.
- New event code family in docs/ERROR_CODES.md: E01 PANEL_LINK_LOST, logged once per loss after `PANEL_LOSS_MS`
  (30 s); the cycle carries on (user decision). The RO6 panel power reset is not built yet (needs the 8DI-8RO
  relay driver).
- Not yet: the panel-side client (the 4.3 build talking over Serial1), the UART wiring of the server into a
  controller build, and anything on hardware.
- Checked: host sim 903 checks 0 failures, with three new scenarios (frames: round trip, bad CRC, split, joined,
  boot text, overlong garbage, oversize payload; commands: status per request, start applied once, refusal reason,
  wrong version refused but STOP acted on, settings clamped, corrupted request ignored; events and loss: message
  resent until seen, diag interval, E01 once and the cool down carries on, link back). Two deliberate breaks
  (apply-once removed; STOP gated on version) were caught by the scenarios. Tools tests OK; both 4.3 envs and the
  bring-up build.

## 2026-12-10: RS485 panel link, step 3: panel client, panel build, link-test responder (nothing flashed)
- Pins checked against code: the 4.3B's own demo (waveshareteam/ESP32-S3-Touch-LCD-4.3B, 02_RS485_Test) uses
  Serial1, RX 43, TX 44, no direction pin. The 8DI-8RO: TX 17, RX 18, no direction pin (Waveshare wiki and the
  rh1rich ESPHome template). Automatic direction on both is inferred from "no direction pin", not measured.
- The same ESPHome template lists GPIO 21 as the TF card CS (and header pin 22). The mux RESET uses GPIO 21, so SD
  logging and the mux reset cannot share it later. Unverified (community file); decide when SD logging comes.
- Server: remembers the last `PANEL_CMD_HISTORY` (8) applied command ids with their results. Remembering only the
  last id let START (reply lost), STOP, START resent restart the cycle after the stop; a scenario covers it.
- `src/panel_client.cpp` (PanelClient): the panel API over the link. One request every `PANEL_POLL_MS`; STOP goes
  first, is resent until confirmed, and cancels a waiting START; other commands queue and time out after
  `PANEL_CMD_TIMEOUT_MS`. No STATUS for `PANEL_LINK_LOST_MS`: status text "No link to the controller", values
  invalid, starts refused at once; mode and running stay as last reported so the STOP button stays. Settings show
  at once and the echo takes over once confirmed. The clock editor keeps a local copy and sends each press; fast
  presses on one field are merged so none is lost.
- New env `panel-43` (`src/panel_main.cpp`): the screens plus the client on Serial1 (4 kB RX buffer), loop watchdog
  on, no state machine, relays, sensors or ESP-NOW (1.42 MB). The Admin relay test page says it is not in the panel
  build yet. The single-board envs leave the panel files out (`build_src_filter`).
- Bring-up: link-test responder on Serial1 (TX 17, RX 18). Answers with real To/From RH, the chip temperature and
  the RTC time; accepts STOP (nothing to stop), refuses every other command, logs each command, counts requests
  and bad frames on the status line. Answers only the newest waiting request.
- Checked: host sim with three client scenarios (commands, START with a lost reply then STOP, cable cut); three
  deliberate breaks (history of one id, no "no link" override, no clock merge) were caught. Builds below.
- Not checked: anything on hardware. The link bench test (backup both boards, flash bring-up to COM11 and panel-43
  to COM4, capture both logs) waits for the user.
- Flashed 2026-12-10 about 10:20 (user's go): bring-up 2ab68d6 to COM11 (E8:F6:0A:D7:15:A4), panel-43 18cd4a5 to
  COM4 (94:A9:90:DF:BB:54), after verified backups (Documents\AeroSentry firmware backups\2026-12-10-before-link-test).
  The 4.3 no longer runs the controller (the 24 h TEST build is in that backup). Bring-up boot checked; the link
  test itself not started.

## 2026-12-10: RS485 link bench test passed (step 3; no loads, no AC, nothing flashed)
- Boards checked by USB serial: COM11 E8:F6:0A:D7:15:A4 (bring-up 2ab68d6 with the link responder), COM4
  94:A9:90:DF:BB:54 (panel-43 18cd4a5). Captures `captures/2026-12-10-linktest-com11.txt` (bring-up_session, no
  commands) and `captures/2026-12-10-linktest-com4.txt` (stamped), 10:24:40-10:39:40. Bench length, terminations
  off, PE not on the pair, both boards on USB from the same PC.
- Link already UP when the capture started. Over 15 min: 6,288 requests counted on the 8DI-8RO, 6,281 good replies
  on the panel, **0 bad frames on either side**, about 5 requests a second (the 200 ms poll). Relays 0x00 in all
  450 status lines, no bring-up fault codes.
- Screen (user): "LINK TEST: 8DI-8RO bring-up, no control" and real To/From RH. Clock edits on Admin: 4 ADMIN
  commands, all refused, the clock snapped back (the responder refuses every ADMIN). Purge: `Link: START id 59929
  refused` and "Link test: the bring-up does not control anything." on the screen.
- A wire pulled for about 5 s (user): panel DOWN at 10:38:03 ("No link to the controller"), UP at 10:38:16. The
  8DI-8RO showed "(no panel)" only 10:38:02-10:38:07 and counted requests again from about 10:38:07, while the panel
  counted no frame at all, good or bad, until 10:38:16 (the counters are in the frame reader, before any seq check).
  Not explained: the reconnect time is not known to the second. If A was still open at 10:38:07, the 8DI-8RO decoded
  the panel's requests on B alone (probably against the shared USB ground) while the panel could not decode the
  replies: a half-connected pair can be one-way (STOP still arrives; the controller sees a live panel).
- The 8DI-8RO's RTC ran a steady 3.9-4.2 s behind the PC for the whole capture (it matched to the second on 12-09).
  Cause unknown; compare again before trusting it.
- Not checked: long cable, termination, the ground reference between the isolated and non-isolated sides.
- Step 4 plan agreed with changes (docs/CONTROLLER_8DI8RO_PLAN.md): S23 relay driver fault, median vent judging,
  first-AC-test vent thresholds, recharge end rule (min 2 h, ratio 1.25 x 3, plateau 5%/60 min) with
  `RECHARGE_MAX_MS` 16 h, RO6 reset, probe drying ported (my first draft left it out by mistake), new STATUS
  fields now.

## 2026-12-10: vent pulses judged on the median, not the peak (step 4 commit 2; nothing flashed)
- User decision: one bad reading must neither stop the cycle nor hide a fault. Each pump pulse (recharge, cool
  down, safety, purge segment) now stores its readings (the newest 64) and is judged on their median minus the
  pump-off reference. The peak is still logged. The purge's running check uses the median of the newest
  `VENT_LIVE_MEDIAN_SAMPLES` (5) readings instead of the newest one. Reference rule unchanged.
- Log line: `Vent pressure raw R peak P step S ...` keeps its fields; `step` is now the median step and
  `(median of N, peak step X)` is added at the end. No tool parses this line (checked `tools/`).
- Host simulation, 3 new scenarios: a spike at every pump switch-on (above the blocked limit) no longer ends the
  recharge with S20; a stuck valve with one high reading per pulse stops S09 at the first pulse (the peak rule let
  it pass 77 pulses); one stray high reading mid-purge does not stop the purge. All three fail with the peak rule
  put back. Safety rule 3 (`.github/instructions/safety.instructions.md`) updated.
- Applies to both builds (shared state machine). On the 4.3 (1 packet a second) a 10 s pulse has about 10
  readings. **Not verified on hardware.** A pulse with very few readings (1 or 2) is judged on those, as before.

## 2026-12-10: recharge end rule on the water ratio; max time 16 h (step 4 commit 3; nothing flashed)
- User decisions: `RECHARGE_MAX_MS` 16 h (was 6 h; the 2026-12-03 runs were still drying after about 14 h hot).
  One config value, so the 4.3 build gets it too; the 24 h TEST env still overrides it.
- With a fresh ambient reading (the 8DI-8RO's ambient SHT40; new `SensorReading` ambient fields and
  `ambientReady()`), each counted pulse end computes the water ratio: vapour pressure at the hot exhaust (To-Engine)
  over the ambient's, the Magnus formula of `tools/recharge_moisture.py`. After `RECHARGE_MIN_HOT_MS` (2 h) at
  temperature the hot phase ends when the ratio is `RECHARGE_END_RATIO` (1.25) or less, or it fell less than
  `RECHARGE_PLATEAU_FALL` (5%) since `RECHARGE_PLATEAU_MS` (60 min) ago, for `RECHARGE_GOOD_CYCLES` (3) pulses in
  a row. One ratio is kept every 5 min for that comparison. Cool down, safety samples (15%) and purge unchanged.
- Without a fresh ambient reading the 15% rule decides, exactly as before (`Recharge sample ... good n/3` is still
  printed every pulse). The 4.3 has no ambient sensor, so its behavior is unchanged except the 16 h max.
- New serial lines: `Recharge ratio R exhaust E kPa ambient A kPa | low n/3 flat n/3 | fall F% in M min | H min hot`
  every counted pulse, and `Recharge end: water ratio ...` when it ends the hot phase. The screen shows
  `water ratio R` instead of `n/3 dry` while the ratio rule is in use.
- Host simulation, 4 new scenarios (low ratio waits for the 2 h minimum then ends; ratio stuck at 2.0 ends as a
  plateau at 2 h; a ratio falling 18% an hour is not a plateau and ends near 5.8 h; ambient lost after 20 min falls
  back to the 15% rule) and the max-time scenario now checks 16 h. The first two fail with the ratio rule disabled.
- **Not verified on hardware.** The numbers are starting points (user): tune them from the ratio lines.

## 2026-12-10: 8DI-8RO controller build, env controller-8di8ro (step 4 commit 4b; built, host-tested, NOT flashed)
- New env `controller-8di8ro` (`-DAEROSENTRY_BOARD_8DI8RO`, flash 4 MB dio as the bring-up; 802 KB of 1.31 MB,
  15.7% RAM). `src/controller_main.cpp`: relays off first, sensors and ESP-NOW (bridge only), logger, clock, run
  state (S18), state machine, RS485 panel server on Serial1 (TX 17, RX 18), RO6 watch, loop watchdog. No LVGL.
- `include/board_8di8ro.h`: pins, addresses, relay map (RO1 pump, RO2 heater, RO3 fan, RO4/RO5 valves, RO6 panel
  power, RO7/RO8 never), bus timings. `config.h` includes it in place of its 4.3 section; vent thresholds per
  board (8DI-8RO in 0.1 Pa: min step 50, blocked 4500, reference spread 30, user: confirm on the first AC test).
- `src/relay_tca9554.cpp`: output 0x00 before config at begin; every write read back (output and config), one
  retry, then the fault latch; a check every `RELAY_VERIFY_MS` catches a chip that reset on its own (restored, no
  stop) or lost its outputs. New stop **S23 RELAY_DRIVER_FAULT**: immediate stop, starts refused until the chip
  confirms all off (rewritten every `RELAY_FAULT_RETRY_MS`). It cannot see a failed relay coil or contact.
- `src/rtc_pcf85063.cpp` behind `include/rtc_chip.h`: OS flag or STOP bit = time not trusted (NVS fallback, as the
  DS3231 OSF); a write clears both and keeps 24 h mode.
- `src/sensors_i2c.cpp`: non-blocking start/collect jobs on Wire1 through the mux (pressure every 200 ms, the rest
  every 1 s; `ShtProbe::start/collect` added, still only 0xFD). Pressure stored as 0.1 Pa (datasheet scale, no
  3.1x correction), one `P <ms> <0.1 Pa>` line per reading and a `Sensors` line a second. New stop
  **S24 SENSOR_BUS_FAILED** when the mux is silent (replaces S04 on this board). Probe drying runs here with the
  same `ProbeHeater` limits as the sensor node; `heaterPulseStart()` is the only heater command path.
- `src/panel_power.cpp`: RO6 cuts the panel's 12 V for 3 s after E01 (event **E02 PANEL_POWER_RESET**), retried
  every 2 min while the link stays down; `allOff()` also powers the panel.
- Shared code, no 4.3 behavior change except texts: `relay.faulted()` (always false on the 4.3), S19's relay name
  per board, Admin relay line `RO1..RO8` on the 8DI-8RO, vent reference ring 32 (the 6 s window still limits the
  4.3 to about 6 readings).
- Host sim: `tools/host_test.py --board 8di8ro` builds the 8DI-8RO sources against register-level fakes of the
  TCA9554, PCF85063, mux, three SHT40s (NACK a read before 8.3 ms, count heater commands), SEN0343 and ADS1115
  (`test/host/fakes_8di8ro.cpp`). 11 scenarios, 76 checks, 0 failures: boot order, readings scaled with no early
  read and no waiting pass, S23, chip self-reset, S24, local probe drying and the hot-probe refusal, PCF85063,
  RO6/E02 timing, S20 and S09 in Pa, a full recharge ended by the water ratio. Four deliberate breaks (config
  before output, no read-back check, pressure read too early, RO6 ignoring the link) were each caught.
- **Not verified on hardware: all of it.** Also unverified: the PCF85063 Control_1 bits (datasheet memory, not
  read on the chip), the 20 ms Wire timeouts on the real buses, the SHT40 heater driven from this board, the RS485
  reply time with this loop, and five `P` lines a second on the USB log. GPIO 21 (mux reset) vs the TF card CS is
  still open.

## 2026-12-10: panel link version 2: ambient, chamber and vent on the screen (step 4 commit 5; nothing flashed)
- User decision: in step 4. STATUS carries ambient RH and temperature, chamber F and vent pressure (0.1 Pa), each
  with a valid flag (`PANEL_ST_AMBIENT_OK`, `_CHAMBER_OK`, `_VENT_OK`); 215 bytes. `PANEL_LINK_VERSION` 2: the
  8DI-8RO controller and the 4.3 panel must be flashed together. A version-1 panel drops the longer STATUS (size
  check) and shows "No link to the controller"; its STOP is still acted on (any version) but never confirmed. The bring-up responder is rebuilt with it (its new fields stay invalid).
- Main screen: one line under the buttons, `Ambient 55 %  64 F     Chamber 240 F     Vent 12.3 Pa`, only the valid
  ones, hidden when none (so the 4.3 single board looks as before). The vent value is on the sensor's datasheet
  scale (about 3.1x low). The panel greys them with the rest when the link is lost.
- Host sim (8DI-8RO): a real PanelClient on the link shows the three readings and drops them when the sensor bus
  goes; caught with the ambient flag removed.
- **Not seen on the display.** The line's position (y 438, below the buttons) is from the layout code only.

## 2026-12-11: first flash of the 8DI-8RO controller + panel; Purge opens the From-Engine valve (user decisions; NOT flashed)
- Flashed 2026-12-10 (user's go): COM11 `controller-8di8ro`, COM4 `panel-43`, link version 2. COM11 backed up and
  verified first (`...\2026-12-10-before-controller-flash\8DI8RO-COM11`). Boot capture: sensors line a second, `P` lines
  ~5 a second at 0 +/-1 Pa, link UP, 0 bad frames. User at the bench (USB power only): Purge clicked RO1 pump and RO3
  fan (the fan follows the pump, as designed); the new screen line works. No log of the Purge itself (capture missed it).
- Change: in Purge the From-Engine valve (RO5) is energized alone (open to atmosphere, valves wired NC), so the engine's
  hot wet air is pushed out and not pulled into the chamber; the To-Engine valve (RO4) stays closed. Recharge still
  moves both together. `applyOutputs()` tracks the From valve separately (`_appliedValveFrom`); log line
  "From-Engine valve OPEN to atmosphere" / "CLOSED". Host: new 4.3 scenario, 8DI-8RO invariant J3 and restore mask updated.
- Main screen line is now ambient RH and temperature only; chamber and vent are on the Admin screen only (user).
- **Not verified:** RO5 on hardware (needs a Purge on the bench), whether the vent pressure reads sensibly in Purge with
  only the From valve open, the Admin screen over the link (user reports raw data missing; not yet looked at), the full
  4.3 host sim (only the new scenario ran; 8DI-8RO sim 82 checks, 0 failures), RO6 reset by pulling the RS485 pair.
- Admin screen showed only the label default "Text" on the panel (user, 2026-12-11). Cause found in code, not yet seen
  fixed on hardware: `uiShowAdmin()` called `uiUpdateAdmin()` before `lv_scr_load()`, and `uiAdminVisible()` clears
  `adminVisible` while another screen is active, so the refresh never ran again. Now loads first.
- User on a Purge/Dry start sanity check (a few vent samples 2 s in to see the From valve is not stuck open): not built;
  the user doubts it is worth a new failure path. Recommendation recorded: skip it for now.
- Bench 2026-12-11 (USB power only): Admin fixed (user saw it). Purge: RO1, RO3 and RO5 fired, RO4 quiet (user, by ear).
  RS485 pull of the A wire: E01 30 s after the last request (10:21:58), RO6 on in the same instant, E02, RO6 off 3.00 s
  later, link back 10 s after the wire was re-seated; 3 bad frames and a 1 s flicker at re-seating (contact noise).
  **Not verified:** the panel did not power down (it runs from its own USB on the bench, not through RO6's NC contact).

## 2026-12-11: first AC runs on the 8DI-8RO controller (pump, then a Recharge heat-up; user stopped it; nothing changed in code)
- Stage 1, Purge with the pump on AC: relays 0x01 / 0x05 / 0x15 in order, Stop drops the valve then everything; mux ok on
  all 342 Sensors lines, no S23 or S24; `P` baseline about 1.4 (0.1 Pa), pump on -5..+6; the +2 Pa blip at 10:31:14 was the
  user touching the end of the vent line (shows how sensitive the SEN0343 is). RO6 reset repeated under AC: E01 at 30 s,
  E02, 3.00 s cut, link back about 10 s after power returned (panel on 12 V only, so it really rebooted).
- Recharge heat-up, heater load connected (10:40-10:50): chamber 59.8 F to 238 F at 2:30, held 233-245 F (peak 244.8 F,
  target 240, soft stop 255), heater switched 32 times in 10 min. 7 vent pulses, all OK on the median: steps 319, 314,
  328, 290, 345, 221 (0.1 Pa; min step 50, blocked 4500), reference spread 1-3. Water ratio 0.16 (cold start, beads
  already dry) rising to 1.14 at 7 min hot; the `low N/3` counters were full from minute 2. No S19, S23, S24.
- User Stop in a Recharge = failure path: cool-down with the pump pulsing 10 s every 10 min (the one at 10:50:02 was
  skipped, no pump-off reference yet; the next ran at 11:00:02, step 274 OK), ended at 120 F after 16 min, then
  `Stop: S01 USER_STOP`, no safety samples, desiccant lock stays set (this is the designed failure path).
- From-Engine probe read 84% at 23.6 C (about 3.3x the ambient water content) during the cool-down with the pump off.
- User hypothesis for recharges that never get low: moisture condenses on the uninsulated PPA-CF exit cap (dew point of
  the exhaust is near or above hangar air temperature) and runs back into the beads. Next test: full Recharge with the
  chamber vertical, exit down. User does not want hotter caps. Keep the pressure tee and valves above any water path.
- `Wire.cpp requestFrom() Error -1`: 5 in the heater run, 3 of the first 4 within 16 ms after Heater ON, one 7 ms after a
  pump-off. No stop, mux ok. Likely switching noise on the sensor bus; not investigated.
- User: the web app does not appear to work with this controller; not investigated. The full 4.3 host sim was not re-run.
- **Not verified:** a full Recharge on this hardware, the water-ratio end on wet beads, the vent thresholds against a
  blocked tube, the pressure scale, the radio/bridge path.

## 2026-12-11: cool-down pulses now 10 s ON / 60 s OFF (user decision; built, NOT flashed)
- Why: the chamber thermistor now sits outside the mat and reads cooler than the beads (cool-down to 120 F took 16 min),
  so the beads may still be giving off moisture when the mat reads 120 F. Same rhythm as the Recharge pulses.
- Change: `RECHARGE_COOLDOWN_OFF_MS` (60 s) added; `RECHARGE_COOLDOWN_INTERVAL_MS` = ON + OFF (was 10 min). Own constants,
  separate from `RECHARGE_PULSE_*`. Cool-down end rule unchanged: chamber at or below 120 F, or 2 h. Applies to the failure
  cool down too. Max Recharge time confirmed 16 h (`RECHARGE_MAX_MS` 57,600,000, counted from first reaching target; only
  the -24h env overrides it).
- Host: the two cool-down pulse scenarios pass (--only); the full sim was not run. `controller-8di8ro` builds.
- **Not verified:** on hardware; pulse count over a 2 h cool-down (up to about 100 pulses, each judged by the vent check);
  whether 120 F on the mat is cool enough for the beads (the whole point of the capture).

## 2026-12-13: Purge observations on AC (captures/purge-20261213*.txt; for later analysis, nothing changed in code)
- Purge at 9 and 17 min: To-Engine flat 6.2-6.3% RH at 15.8-16.6 C (about 0.8 g/m3, roughly 8x drier than ambient 43% at
  17.5 C, about 6.6 g/m3). Vent pressure 0-3 (0.1 Pa). No stops, mux ok.
- From-Engine drifted 40.3% at 19.2 C to 33.7% at 23.5 C in 13 min, about 6.7 to 7.2 g/m3: constant water content, so the
  drift is warming, not drying. User: the pump is 18-20 in from the probe inlet and gets warm. Rotating the probe face 180
  degrees showed no change. RH-based decisions on From-Engine read optimistic as the pump warms (not checked in code).
- Chamber thermistor (outside the mat) scatters about 57-69 F with no heating; not checked whether the logic smooths it.
- **Not verified:** that the To-Engine probe sees flowing chamber air and not a dead pocket (no pump-off reading taken);
  when the beads were last recharged.
- User, 2026-12-13 (Recharge start): the solenoid valves get hot while energized; by feel a valve can be held 15-20 s
  before it is uncomfortable (no gauge; coil rating and duty not checked). Valve heat, like pump heat, lowers RH at the
  probes without changing water content, so compare water content, not RH. The To-Engine valve may warm the exhaust air
  the ratio rule reads (would make the ratio look optimistic); the From-Engine valve warms the From probe. Not verified:
  which valve, the coil temperature, the coil's continuous-duty rating (check the datasheet or put a thermocouple on it).

## 2026-12-13: first full vertical Recharge on AC (captures/recharge-vertical-20261213.txt) and the fixed-time rule (user decision; built)
- Run 01:21-04:45, ended S15 SAFETY_FAILED. Chamber held 235-246 F (peak 246.2), heater about 1.5 switches a minute,
  173 vent pulses all OK, no S19/S23/S24. The hot phase ended at 120 min on the plateau rule: the water ratio had risen
  from 0.16 to about 15.6 (exhaust 61 C, about 14.7 kPa) and sat flat from about 02:34 ("stopped falling -12.7% in 61
  min"); it fired the moment the 2 h minimum ran out. Cool-down 79 min to 120 F (new 10 s / 60 s pulses ran). First
  safety sample 77.9% at 30 C, run ended S15 (one sample, not three). 83 `Wire.cpp requestFrom() Error -1` in the run
  (mostly hours 01-04, heater cycling). To-Engine reads ambient-like (42% vs 38%) 6 h later.
- User decision: Idea 1, no early end. The hot phase always runs RECHARGE_MAX_MS (16 h, kept at the user's request), then
  cool down (10 s ON / 60 s OFF to 120 F), the 15 min line purge, then the 3 safety samples. The line purge moved BEFORE
  the samples (before: after them) so they read the beads, not the wet exhaust left in the line. Pass: all 3 at 15% or
  less, seal, S16 ("The 16 h limit ended the hot phase"); a sample above 15%: S15.
- `RECHARGE_EARLY_END 0` in config.h turns off the ratio end and the 15% RH end (still logged); 1 restores them (Idea 2).
  Host sim: the three ratio-end scenarios became one (ratio logged, does not end it); recharge limits raised to 20 h.
- **Not verified on hardware:** the new phase order (cool down, line purge, safety samples), a 16 h run, whether the
  15 min purge is enough to dry the line, whether the beads dry in 16 h. The Purge To-Engine 6% reading of this evening
  was probably a dead pocket (no pump-off reading taken).

## 2026-12-14: sensor bus recovery built and flashed; first look at the busclear run (captures/recharge-busclear-20261214.txt; run still going)
- 12/13 fixed-time run (captures/recharge-fixed16h-20261213.txt) died at 03:49 (3 h 50 min hot): within 0.6 s of a Heater ON
  the TCA9548A mux stopped answering and never recovered (mux reset 1/s, 11,000+ resets), S08 VENT_SENSOR_LOST at 05:03, still
  failing hours later with the heater off. A controller reset brought it back (12/14 flash), so a latched bus or a hung chip,
  not a dead part or wire (not proven). Dropouts 4-12/h and `Wire.cpp` errors 30-48/h all run, nearly all just after a heater switch.
- Change (user approved options 1 and 2, no relay power cycle, option 3 heater gating held in the back pocket): in
  `src/sensors_i2c.cpp` a first failed select gets a mux reset and a retry; if still failing the mux counts as missing and each
  look (every SENSOR_BUS_RETRY_MS) does a mux reset, a bus clear (up to 9 SCL pulses until SDA releases, STOP, I2C restarted),
  then one try. Logs: `bus clear N, SDA low/high before, ... after`, `mux answering again after N s missing, M looks, back by
  <step>`, `a failed select recovered by a mux reset`. SENSOR_LOSS_GRACE_MS and S08/S24 unchanged. Host sim (8DI-8RO): 87 checks,
  0 failures; the host fake now counts only GPIO 21 as a mux reset. 4.3 host: two scenarios run with --only, full sim NOT run.
- Busclear run so far (13:39 start, checked at 22:12, 8.5 h hot): mux never lost; 4 failed selects recovered by the first-stage
  mux reset; the bus clear never ran (untested on the real fault). Dropouts 6-14/h, Wire errors 29-76/h (peak 76/h at 17:00), no
  better than 12/13; 244 of 403 events within 1 s after a heater ON/OFF (chance level about 5%). 437 vent pulses OK, none bad.
  Water ratio 0.77 start, peak 11.3 at 14:51, 6.29 at 364 min, 5.03 at 509 min (falling, slowing).
- User hardware plan: snubber boards ordered (arrive 12/15), to go across the heater relay contacts if noise remains. Discussed:
  24 V DC heater is a poor trade (21 A, DC arc, big PSU); zero-cross SSR is the next step if a snubber is not enough. 500 W 120 V resistive heater.
- From-Engine probe reads about 1.4x the ambient sensor's water content all run (1.07 vs 0.75 kPa at 17:00; probe at about 40 C,
  ambient 16 C). User: moisture diffuses up from the bed into the end caps, now the From side is on top so chamber air rises into
  its cap between pulses. Data: From water content dips about 5 s after pump OFF (1.01 kPa) then rises to 1.14 kPa over the 60 s
  wait (+12%), probe +1.6 C; still 1.35x ambient at the best moment. Not separated: real moisture vs SHT40 offset at 40 C / low RH.
  Check later: From vs ambient side by side at one temperature after a cool-down. Consequence: the From probe is not a clean
  inlet reference; ambient stays the denominator, and a ratio threshold (RECHARGE_END_RATIO 1.25) may be unreachable.
- Pump and valve heat also warm the From probe (user: pump 18-20 in away, valves too hot to hold 15-20 s; coil rating unchecked).
- **Design thought, return to later (user, 2026-12-14):** live readings in a Recharge are inconsistent (probe heating, pump on/off,
  rising hot air, response lag); single samples should not decide anything while hot. Trends over hundreds of samples are clean
  (ratio fell smoothly for 8 h). Plan: keep the hot phase time-only, log the ratio, use the cool-down safety samples (cold, after the
  line purge, probe dried, chamber still) as the one live pass/fail, and fit the drying curve offline over several runs. Possible
  later: one clean mid-run measurement an hour (60 s pump run, probe pre-dried).
- **Not verified:** the bus clear on a real stuck bus; whether the falling ratio means dry beads (the end samples are the check).

## 2026-12-15: recharge objective re-thought (user + analysis; nothing changed in code)
- Desiccant is about 2 lb, not 4 (user, 2026-12-15): bed 3 in diameter x 10.5-11 in usable (about 1.27 L). Beads: orange indicating silica gel, COA
  (Dry & Dry, lot 20231220, file in Downloads): capacity at 25 C minimum 8% at 20% RH, 13% at 35%, 21% at 50%; bulk density >750 g/L
  (so about 0.95 kg = 2.1 lb, matches); moisture loss at 160 C for 4 h <1.5% (the "fully dry" reference); 2-5 / 3-5 mm.
- Working capacity from the COA (interpolated, my arithmetic, ESTIMATE): saturation trigger To-Engine 40% RH is about 15-16% loading (about 150 g
  of water in 0.95 kg); delivering 15% RH or less at the exit needs about 6% loading (about 57 g). So a full recharge restores about 95 g of working capacity;
  half of that is still useful. Near-bone-dry beads are not needed (Wikipedia: gel regenerates at about 120 C, 1-2 h oven; Sorbent Systems: 220-245 F,
  slow ramp, up to 24 h; neither asks for fully dry).
- Hypothesis: the recharge is airflow-limited, not heat-limited. Pump about 330 L/h free flow (user: 300-360), 10 s of every 70 s = about 14% duty = about 46 L/h
  average; the chamber's air volume is only about 0.5 L. Water out = airflow x exhaust humidity: about 2.5 g/h early (exhaust dew point 42 C),
  about 0.5 g/h at the 12/14 tail (dew 15-18 C) by my arithmetic. User measured about 1 oz (30 g) of condensate in a cup under the discharge line
  over about half the 12/13-12/14 run (about 4 g/h early): same order of magnitude, not a precise check. Total removed in a 14 h run is perhaps 50 g
  of the 95 g (ESTIMATE). Unverified: real flow through the packed bed (restriction), whether a higher duty or continuous flow cools the bed.
- User point: desiccant conducts heat poorly, the whole chamber must get hot to the centre, so airflow cooling of the inlet end matters more than the
  bulk watt arithmetic (about 20 W for 330 L/h) suggests. Idea: preheat the intake along the hot tube.
- Ideas to try (user open to a second or different pump, a low-flow continuous pump, one pump for drying and one for recharge): measure the pump
  flow; weigh the chamber before and after a recharge (mass lost = water removed); run a higher duty (for example 10 s ON / 20 s OFF) and compare;
  counter-current regeneration (air in the opposite direction to the drying flow, so the exit end dries last) needs plumbing changes.
  Define recharge success by capacity (hours of dryer pumping under 15% RH, or time to the 40% saturation stop), not by an exhaust threshold.
- **Not verified:** all of the above except the COA figures and the user's observations.

## 2026-12-15: Recharge rework built (user decisions; BUILT, NOT FLASHED, not run on hardware)
Commits f26ea48..HEAD on v1-beta (local, not pushed). Panel (COM4) AND controller (COM11) must be flashed together for the Admin button; back both up first.
- **Graceful end (plan A):** a Stop (screen), remote STOP or Admin "Force cool down" in a Recharge no longer aborts. Heater off, cool down with the valves
  venting outside, 15 min line purge, then the safety samples. Pass: the desiccant lock clears (S01/S02 with a message; Admin force ends S16);
  fail: S15 and the lock stays. A Stop during the purge or the samples ends at once (lock stays). Faults (S08, S24, S09...) are unchanged: cool down only, no samples.
  There is no minimum hot time any more (RECHARGE_MIN_HOT_MS only matters if RECHARGE_EARLY_END is set to 1). The lock is still set at Recharge start (user chose plan A; plan B, "lock = beads known bad", not built).
- **Safety gate:** SAFETY_PASS_RH 25% (was 15%), judged as the RH the same air has at the ambient temperature (SAFETY_RH_AT_AMBIENT 1). That is STRICTER than the probe's own RH
  when the probe is warmer than the room: for example 12% at 30 C is about 30% at 15 C. Each sample logs both (`Safety sample N/2: To-Engine X% at Y C = Z% at ambient W C, gate 25%`). Set SAFETY_RH_AT_AMBIENT 0 for the probe's own RH. Untested on hardware.
- **Cool down end:** ambient + 30 F (capped at 140 F), cap 3 h (was 2 h); 120 F with no ambient reading and in every failure cool down. From the 12-13 cooling curve (time constant about 74 min) ambient + 30 F takes about 2.2 h at a 55 F hangar (estimate).
- **Temperature:** target 245 F (heater off at 245, on at 240), soft trip 260 F (THERMAL_CHAMBER_F follows), fuse 266 F. Expected peak about 251 F (the 240 F target peaked at 246.2). Mat rated about 200 C (user).
- **Heat soak and pump stages:** at temperature one 10 s vent-check pulse, 15 min soak with the pump off (new phase 8 SOAK, added last so phase numbers stay), then 10 s pulses with OFF time 60/50/40/30 s, one stage per hour from the end of the soak, the last holds (RECHARGE_STAGE_WAITS_MS). Host test measures periods 70/60/50/40 s.
- **Probe water control:** hot phase burn-off every 5 min plus before a sample while the probe is within 15 C of its dew point; cool down, purge and checks every 2 min, with the pre-sample burn-off kept (PROBE_RECHARGE_*). In a short wait the burn-off starts early (RECHARGE_PROBE_DRY_LEAD_MS). Zoom-in finding (12-15 11:30): probe water content is steady within about 4% over a whole cycle; each burn-off throws the reading to about 13% RH for 4-5 s, and probe burst timing is NOT linked to the bus errors (3 of 221), the chamber relay is (132 of 221).
- **One record per pulse:** `Recharge cycle N: To base .. peak .. last .. kPa (n readings) = X% RH at ambient | From .. Amb .. kPa | probe C | chamber F | off s`. Existing line formats unchanged. Not done: faster than 1 Hz To-Engine reads during pulses.
- **Recovery reset (8DI-8RO, E03):** sensors lost 15 s in a running cycle: outputs off, cycle saved to NVS (mode, phase, hot time, stage, counters), esp_restart(). At boot a planned reset younger than 120 s is resumed (max 2 per cycle, then the normal stops). A hot Recharge returns to its hot phase with the heater held off until one vent-check pulse is judged OK; cool down/purge/samples restart from the cool down; Purge and dryers restart their cycle. Power loss, watchdog and crash still report S18. Host: 8DI-8RO sim 107 checks, 0 failures (includes two reset scenarios; the host cannot reproduce a stuck bus).
- **Admin screen:** "Force cool down" button (top left), panel action 6 (link version unchanged).
- UI Recharge warning now states the timeline (hot time, cool down, purge, checks, Stop behavior).
- **Not verified on hardware:** all of it. In particular: that esp_restart() clears the bus like the 12-14 flash reset did, the resume path, the new cool down end, the stricter ambient-RH gate, the panel button layout (no overlap with the title assumed from the code), 30 s OFF windows with the vent reference and probe timing, the sealed chamber for about 10 s during a reset.
- Host checks (after the changes): full 4.3 sim 1000 checks, 0 failures (about 40 s: the test harness `logHas()` now remembers how far it searched, it rescanned a 40 MB log every step in a 16 h scenario); 8DI-8RO sim 107 checks, 0 failures; `tools/test_tools.py` OK. The sim found a real bug on the way: the Recharge probe schedule stayed on after the Recharge ended (`probeCareUpdate()` now clears it outside a Recharge). Builds: controller-8di8ro, waveshare 4.3, panel-43.

## 2026-12-15 evening: run 4 numbers, and flashing the rework (user comments)
- Run 4 (captures/recharge-run4-20261215.txt, old fixed-time build, 13 h 4 min hot when the user ended it): water ratio against ambient 3.1 at the peak (hot hour 1), 2.5 at hour 4, 2.0 at hour 7, then flat at about 2.0-2.1 for hours 8-13 while the exhaust water itself kept falling slowly (1.93 to 1.51 kPa; the ambient water rose 0.58 to 0.83 kPa, so the ratio stayed level). Exhaust dew point 16.9 C at the peak, 13.1 C at hour 13. Mux never lost, Wire errors 15-30 an hour for the last 7 hours (50-65 early), 673 vent pulses OK, 0 bad.
- User: about 2x ambient is probably as good as this setup gets (end-cap mixing, From probe reads about 1.4x ambient); **3x is a good target value to keep in mind for a future ratio rule, to be proven by more runs** (Idea 2 is not built; RECHARGE_END_RATIO is still 1.25 and RECHARGE_EARLY_END is 0).
- The S09 at 22:12:49 was the user cutting AC power during a cool-down pulse while the board stayed on USB power (the pressure sensor kept reading); not a hardware fault. The pulse steps did drift down in the last pulses before it (204, 171, 123 at 22:08-22:11 against about 390 for most of the run), cause unknown, probably nothing.
- Flashed COM11 (controller-8di8ro, 59e3dd9) 2026-12-15 after a verified backup (Documents\AeroSentry firmware backups\2026-12-15-before-recharge-rework). Panel flash: see below once done.
- Panel (COM4) flashed 2026-12-15 (panel-43, 59e3dd9, Admin force cool down button) after a verified backup (4cea4567..., 8 MB). **Lesson:** reading or flashing the panel over USB while the controller runs makes the controller cut the panel's 12 V (RO6, E01 then E02) every 2 min, which corrupts the esptool read ("Corrupt data" at about 60%, twice). Switch off the controller's AC power and unplug its USB first; the panel runs from its own USB. Backup 16 min.

## 2026-12-16: first run of the reworked build: Force cool down proven end to end (captures/recharge-snubbers-20261215.txt; snubbers installed)
- Both boards on 59e3dd9, snubbers on the heater relay. Recharge started about 23:00, log attached 23:03 (missed the first minutes). Heater cycled about 4 s on per 23 s in the soak; chamber 239.6-249.6 F, **peak 249.6 F at the 245 target** (+4.6), 10 F under the 260 F trip.
- User pressed Admin Force cool down 23:05:47 (about 5 min into the hot phase): `Recharge end requested (Admin force)`; cool down 107 min to 94 F (ambient 63 F + 30), 91 cool-down pulses all OK; line purge 15 min; `Safety sample 1/2: To-Engine 5.0% at 28.8 C = 10.0% at ambient 17.4 C`, `2/2: 5.1% at 27.0 C = 9.1%`, gate 25%; `Safety check passed`, lock cleared, **S16**. The system at idle the next morning: To-Engine 5.3% at 13 C, From-Engine 7.0%, ambient 32.8% (user: bone dry).
- Noise in the cool down (heater off): 24 `Wire.cpp` errors and 1 dropout between 23:06 and 01:12 (about 12 an hour) and 1 mux-reset recovery. This says nothing about the snubbers yet: the heater switched only for about 5 min. The long run is the comparison.
- User observation during the run: the vent line was completely dry all the way to the end after 2+ hours of Recharge at exhaust x2 ambient: the cleanest sign yet that the exhaust is much drier than in the early runs.
- Duplicate log line: `Admin: Force cool down pressed` prints twice (panel_direct.cpp and forceCooldown()).
- **Not verified:** the soak and stage table over hours, the recovery reset/resume on hardware, a 16 h run on this build, whether the snubbers cured the heater-switching noise.

## 2026-12-16: Purge 1 h maximum restored (user decision; host-tested, NOT FLASHED)
- A Purge had no time limit (code and `config.h` said it ran until Stop or saturation); the user expected a 1 h maximum that an older revision had lost. Now `PURGE_MAX_MS` (1 h) ends it with new stop code S25 PURGE_MAX_TIME (normal end, outputs off, valves closed). Manual dryer still has no limit.
- The purge-check minimum is unchanged: `PURGE_QUALIFY_MS` 60 s of pump run, valid for `PURGE_RECENT_MS` 1 h.
- Host: new scenario "Purge ends at its 1 h maximum" 6 checks, 0 failures. Full sim and the controller builds not run. **Not verified on hardware.**

## 2026-12-16: Engine Heat (RO7) built (user design; host-tested, NOT FLASHED, not run on hardware)
- User's idea: the 600 W Typhoon (DBK) enclosure heater as a cheap engine pre-heater, a dumb on/off heater with its own thermal protection, no feedback (any heater can be used). RO7 switches it. Not a SystemMode: `src/engine_heat.cpp` runs beside the cycles (a Stop of a cycle does not touch it; `relay.allOff()` is re-asserted every pass).
- Modes (user decisions): **On and hold** 1-24 h in 1 h steps; **Below temperature** on below 32-55 F (32 = on at any temperature under it), off at set + 2 F, for 1-10 days or until stopped. Ambient is the SHT40 on mux channel 2 (inside the enclosure area: it may read warmer than the hangar; not checked).
- Sensor loss (below-temperature only): the heater keeps its last state; at 2 min one controller restart (resumes from NVS, one per run, re-armed after 10 min of good ambient); at 5 min Engine Heat ends with **S26** ENGINE_HEAT_SENSOR_LOST and a panel message.
- Restart/power loss: the record (settings, running kind, end epoch) is in NVS, written only on start, stop, edit and the one restart. It resumes while the window is open. A timed window with no valid clock or end time ends instead (the software clock does not count time spent off). Indefinite below-temperature mode always resumes.
- Recharge is blocked while Engine Heat is on (screen, remote, a dryer under the desiccant lock, Auto Recharge from saturation: that stops S03 with a message). Reason: one 15 A circuit (the 500 W mat + pump + 600 W heater is about 10 A; relays are 10 A). Engine Heat cannot start in a Recharge either. Purge and dryers may run alongside.
- Panel: link version 3 (STATUS carries Engine Heat; new frame PANEL_ENGINE_HEAT start/stop). Both boards must be flashed together. Main screen is now one row of four buttons (180 x 100; a 2x2 grid does not fit under the readings), Engine Heat stays on screen while a cycle runs and shows ON / armed. New page `src/ui_engine_heat.cpp`; Start saves the settings in the controller.
- Remote: REMOTE_ENGINE_HEAT_ON (6, starts with the settings saved at the unit) and REMOTE_ENGINE_HEAT_OFF (7); REMOTE_STOP does not stop it. Status flags 0x400/0x800 in flags2. The Heltec bridge firmware (STATUS line has two new keys, the python parser requires the exact key set) and the web page changed: flash the Heltec and restart `tools/remote_bridge.py` together with the controller.
- Not on the 4.3 single board (functions refuse there).
- Remote link "does not work with this controller" (code read only, nothing run): radio_link and ESP-NOW are compiled into controller-8di8ro and started in sensorsBegin; nothing found wrong in the code. The status reply needs the controller to have heard the bridge first (a command or a beacon), and the bridge accepts only exact STATUS lines. To find the cause: capture the controller on COM11 for a minute with the bridge plugged in and look for `Heltec beacon seq`, `Remote ack` and `ignored (not the bridge)`, and watch the bridge's own output (needs your say-so).
- Host: 8DI-8RO sim 155 checks, 0 failures (7 Engine Heat scenarios incl. the panel link and the remote link); 4.3 sim 1006 checks, 0 failures; tools tests OK; builds controller-8di8ro, panel-43, waveshare 4.3 and nodes/heltec-radio OK.
- **Not verified:** everything on hardware: RO7 and the heater on one circuit, the ambient reading in the real enclosure, the panel layout and page (never seen on screen), esp_restart resume of Engine Heat, the remote path, the Heltec firmware change.

## 2026-12-16: pump/valve ratings and the aluminum pre-heat wrap idea (user statements; nothing changed in code)
- **Ratings (user, stated several times now):** the pump is rated for 100% duty. The valves run hot but are also rated for 100% duty. Do not raise duty ratings as an open question again.
- Proposal under discussion (physics and hardware ideas, partly theory): 3-4 turns of soft aluminum tube under the blanket to pre-heat the incoming air, then a longer or continuous pump run with a pause every 1-2 min for the vent-check pump-off reference, probe burn-off on a regular cycle in the airflow, and a no-flow probe sample taken during the pause. Differential (outlet kPa minus ambient kPa) to be logged first; the end of the hot phase stays time-only until data exists. User sees no need for a new thermistor (the SHT40 probe): where the From-Engine probe sits relative to the wrap outlet is not known (notes put it at about 40 C), a temporary thermocouple on the wrap outlet would settle it.
- My checks of the proposal (arithmetic, not measurements): 12.6 W to heat 340 L/h from 50 F to 250 F; about 3 g of water per hour of room air; the proposed "+3.5 kPa = 10-12% RH cooled" table and "3.5-5 h" are unsupported; capacity is about 150 g at saturation, about 95 g working (COA), not 250-300 g; removing 150 g in 4 h needs an average of about 35 g/h, about +10 kPa of exhaust excess at 340 L/h.
- To do before building: measure the real pump flow through the finished wrap and bed; weigh the chamber before and after a run; vent-check thresholds (min step 50, blocked 4500) must be recalibrated for continuous flow and the longer tube.

## 2026-12-16: Recharge plan with the pre-heat wrap; step A built (logging only, NOT FLASHED)
- User: 3-4 turns of soft aluminum tube under the blanket, about 8 in of unheated silicone from the heated section to the inlet end cap. The From-Engine probe sits in that end cap, 1.5 in in front of the inlet tube, in line with it: it reads the temperature of the arriving pre-heated air (no extra thermistor needed). My estimate (assumed 6 mm bore, not measured): the silicone section loses about 20-25% of the temperature rise above ambient; the inside air film, not the wall, is the main resistance, so insulating it helps little. Valve and pump duty: see the entry above (rated 100%).
- Plan: A) logging only (built); B) run/pause pump profile: editable on/off stage list (start about 60 s on, 15 s off), vent check judged 10 s into a pulse then re-checked every 10 s (same S09/S20 limits), pump-off pause for the reference, burn-off on its 5 min schedule in the airflow, host scenarios; C) faster cool down: undecided, wait and see (user); later: a hot-phase end rule and the cooled-RH table from data, weighing the chamber before and after. Hot phase stays time-only.
- Step A: the `Recharge cycle` line gets `dKpa peak X base Y` (To-Engine minus ambient kPa; the base is the pump-off reading, the no-flow sample) and `From air N F` (the arriving air). Existing fields unchanged. Host: 4.3 sim 1007 checks, 0 failures; 8DI-8RO sim 155 checks, 0 failures; controller-8di8ro builds. Not run on hardware.
- First run with the wrap: S09 at the first pulse would mean the wrap restricts the flow too much (vent step under 5 Pa; typical so far 30-40 Pa).

## 2026-12-16: SD logger on the controller's TF slot (host-tested, NOT FLASHED, no card tried)
- Pins (Waveshare wiki, 8DI-8RO): TF MISO 45, MOSI 47, SCLK 48, CS "NC", D1/D2 "NC". The wiki does not name the mode. Implemented as the SD-MMC peripheral in 1-bit mode (CLK 48, CMD 47, D0 45) in `src/sd_backend_esp.cpp`: UNVERIFIED until a card is in the slot; if the mount fails with a card present, the mode or the pins are the first suspects. The "GPIO 21 is the TF CS" claim from the community template is wrong per the wiki: the mux RESET stays on GPIO 21, no wiring change.
- Files (user: per run plus a per-day record): `/idle/YYYY-MM-DD.log` whole serial log while idle, `/runs/YYYYMMDD-HHMMSS-<mode>.log` one per cycle, `/data/YYYY-MM-DD.csv` readings row every 60 s idle / 10 s in a cycle (ambient, chamber, To/From, vent Pa, outputs, Engine Heat), `/events.csv` every Stop:/Event:/Engine Heat start/end line. Every log line is stamped HH:MM:SS from the RTC (a clock that is not set gives 1970 file names).
- How: `Serial` in project code (src/, controller env only, `build_src_flags = -include serial_tee.h`) is a tee that forwards to USB and copies lines to a RAM queue (128 lines); a separate priority-1 task on core 0 does all SD work (mount retry every 30 s, flush every 5 s, prune below 200 MB free, run markers travel inside the queue so a cycle's last lines land in its own file). The ESP log hook copies esp_log lines, but the Arduino `Wire.cpp` errors may bypass it (log_printf; UNVERIFIED), so they may be missing from the SD log. No card: boot lines wait (the oldest 128 are kept), nothing else changes. Events E04 missing, E05 write failed, E06 full (docs/ERROR_CODES.md), each logged once.
- E-stop cuts power: the last 5 s may be lost and a file may need a chkdsk; not tested. A big card can take seconds in `usedBytes()` (only in the SD task).
- Host: 8DI-8RO sim 187 checks, 0 failures (5 SD scenarios on an in-memory card); 4.3 sim 1007 checks, 0 failures; builds controller-8di8ro, panel-43, 4.3 OK. Not done: Admin screen status, a tool to graph /data, rotation of /events.csv.
- **Not verified:** everything on hardware: the mount, write speed, the tee under a busy log, the loop timing with the task running.

## 2026-12-16 night: all three boards flashed; first look at the link and the SD card; main screen redone (user)
- Flashed in order: controller (tag flash-controller-2026-12-16), panel (flash-panel-2026-12-16), Heltec bridge on COM6 (flash-heltec-bridge-2026-12-16). No backups from now on (commit, push, tag each flash). The Heltec first plugged in was the wrong one (USB serial F8:5B:1B:BF:3F:EC); the bridge is 10:BD:A3:5A:7C:94 on COM6: that explains the earlier "link not working" at least in part.
- 1 min capture (captures/ctrl-link-20261216.txt, bridge-link-20261216.txt): the controller hears the bridge beacons every second; the bridge prints STATUS lines every 10 s with the new engineHeat keys (no parse problem). The phone page needs `tools/remote_bridge.py` running on the PC (it was not); user reaches the PC over Tailscale at 100.110.107.102:8080. No command was sent in the capture, so the command path is not tested.
- SD card (256 GB, unformatted): `vfs_fat_sdmmc: mount_to_vfs failed (0xffffffff)` at boot and every 30 s. That error comes after the card itself answered, so the pins and the SD-MMC 1-bit mode are very likely right; only the file system is missing (a 256 GB card is exFAT or raw; FAT32 needed). The framework's own log_e lines do appear on the USB serial. E04 wording changed to "no usable card ... not FAT32".
- Main screen redone (user): the Pump/Heat/Fan line and the idle sensor status line are gone from the user screen (idle shows only "Recharge needed" when the lock is set or a link problem; a running cycle still shows its progress line); From Engine top left, To Engine top right (user's choice of sides), ambient where it was, a 2x2 grid Purge, Dryer / Recharge, Engine Heat; while a cycle runs Stop takes the whole left column and Engine Heat stays. Built, NOT flashed, never seen on the screen.

## 2026-12-17: long pump runs (step B) built and host-tested, NOT FLASHED (user decisions; pre-heat wrap installed)
- Data behind it (agent analysis of the old captures, nothing in the repo touched; scripts were in %TEMP%): in run4 (13 h, 10 s pulses every 70 s) the exhaust kPa does not reach a plateau inside a 10 s pulse from hot hour 2 on (still rising when the pump stops; first-order fit about 5 s, plateau about 15 s, my estimate), it falls back in about 3-4 s (dry runs) or 10-13 s (wet runs). Exhaust 1.4-2.0 kPa against ambient 0.6-0.8 (peak minus ambient 1.35 kPa at hour 2 falling to 0.8 at hour 12, ratio 3.2 to 2.0). Water by kPa: run4 7.5 g total (about 0.3-0.45 g/h net, the beads were already nearly dry), busclear 22 g, fixed16h 13 g (about 4 g/h net early, matches the user's 4 g/h condensate figure) but the user's measured 30 g is 1.6-2.5x more: water probably condenses in the line before the sensor in wet runs. Hour 1 dips during the pulse (flowing gas drier than the stagnant). Exit air warms 1-3 C per 10 s pulse (no cooling at 10 s); From-side sensor drops 1.5 C per pulse; chamber thermistor flat. Heater on 12% in hour 1, 7% after. Two SHT40 heater pulses per cycle contaminate the old 'baseline'.
- Built (config.h RECHARGE_STAGES etc., statemachine.cpp): after the 15 min soak the pump runs 30 s on / 20 s off for 20 min, then 60 s on / 20 s off (about 75% duty, 5x the old average flow); the pause is the vent-check pump-off reference. Vent check judged 10 s into a run and every 10 s after (same median rule, limits and stops S09/S20, needs 8 readings); the end-of-run check is unchanged. Cold-front guard (RECHARGE_COLD_FRONT_C 10): a run ends early, logged, not a stop, when the exit air falls more than 10 C below the last clean reading before the run (the probe is still recovering from the pause burn-off at the start of a run, so the start value is the last clean one). SHT40 burn-off (2 pulses) in every pause 1.5 s in, never mid-run; the 5 min hot schedule in probe_care is effectively off (24 h). Cool down uses the same 60 s on / 20 s off runs (with the mid-run check) until ambient + 30 F (estimate: about 20% faster than 107 min, unmeasured). Hot phase 8 h (RECHARGE_MAX_MS), time only (RECHARGE_EARLY_END 0); Force cool down available. The old stage table RECHARGE_STAGE_WAITS_MS is unused.
- The `Recharge cycle` line gains: `run N s plateau X dKpa Y | exit C start A end B | est G g | cold fronts N` (plateau = median of the clean readings of the last 20 s of the run; est = 330 L/h free flow x run time x exhaust humidity ratio above ambient: an ESTIMATE, low when the line condenses). Existing fields unchanged.
- Host: 8DI-8RO sim 208 checks, 0 failures (4 new scenarios: flow lost mid-run S09 within 30 s, blocked mid-run S20, cold front, burn-off and record); 4.3 sim 1007 checks, 0 failures (stage test rewritten to 30/20 then 60/20, limits 8 h). Builds OK.
- **Not verified on hardware:** the flow through the wrap and bed at 60 s runs, whether a 20 s pause gives a steady pump-off reference (S21 if not), the vent-step size with the wrap, heater-response check S19 with 75% airflow, the exit-air behaviour (cold fronts), pump and tube temperatures, the discharge volume of hot condensate in the first hours.


## 2026-12-18: SD writer startup and first append readback
- Previous setup printed ready even if FreeRTOS refused the task. Mount and the free-space query both ran before the success line. The original silence remains unexplained.
- Controller reports task creation or E07, then mount progress before checking space. Once per mount, flush and close the first real log append, read at the original file size, compare every appended byte, and reopen for append. USB reports SD readback PASS with path, offset and length. Failed comparison uses E05 and the existing remount path.
- 8DI-8RO host simulation passed 214 checks including simulated startup failure, readback failure and recovery. Controller build passed. Card verification pending at this commit. No test of power-loss persistence, CSV contents or sustained logging.
- Flashed controller 98c5a48 (flash-controller-2026-12-18) only after idle and MAC checks. 4.3 simulation also passed 1007 checks. The capture script reset pulse did not restart the board (captures/sd-readback-20261218-171035.txt). One idle chamber sample at 17:10:54 was 36.3 F between 74.0 and 75.0 F. Cause unknown.
- Bootloader reset and completed capture captures/sd-readback-20261218-171137.txt confirmed mount, 31243 MB free and SD readback PASS /idle/2026-12-18.log offset 4777558 bytes 907. Bridge reported Idle and Engine Heat off afterward. Earlier silence unexplained.

## 2026-12-22: Engine Heat On and hold until stopped (source only)
- Shared Run until stopped checkbox with Below temperature. Switching modes clears it. Checking it hides the hour controls for Hold. The existing indefinite field uses 2 for Hold and 1 for Below so legacy timed holds cannot inherit the old hidden checkbox. Packet size and NVS layout unchanged.
- Provisional unlimited Hold is local-start only and ends on Stop Heat or restart. Recharge interlock unchanged. Controller and panel changes both needed. Host case added for the legacy flag, unlimited Hold, interlock, status, stop, remote start and restart. Not run, built or flashed. Panel appearance and RO7 behavior unverified.

## 2026-12-22: opt-in SIM7080 controller build and Engine Heat verification
- Checkpoint c13f730 pushed first. Controller-8di8ro-sim7080 uses GPIO43 TX / 44 RX on UART2. Bounded AT state machine with no blocking waits for modem responses. Checks modem identity, SIM, registration and Simbase application profile before requesting activation if needed. No broker or remote actuation. E08-E13 are diagnostic events. Normal controller environment keeps the modem disabled.
- Host subsets Engine Heat 59 and SIM7080 70 checks passed. Full 8DI-8RO 295 and 4.3 1007 checks passed. Both controller environments, panel-43 and waveshare-esp32-s3-touch-lcd-43 built successfully.
- No flashing or hardware interaction. Physical wiring, unattended modem startup, 5 V supply capacity, radio coexistence, UI and output behavior remain unverified. See docs/android/CONNECTIVITY.md.

## 2026-12-26: ambient telemetry for Android (not deployed)
- Owner approved extending only 8DI-8RO status to the Heltec bridge. LinkStatusAmbient preserves the 15-byte base, adds validity in flags2 bit 4 and signed tenths of C plus hundredths of RH. Controller checks ambientReady(), range and finiteness. Heltec handles negative temperatures and legacy packets. Command and sensor packet formats unchanged.
- PC bridge accepts both USB formats and publishes ambientValid, ambientC and ambientRh on ordinary and long-poll status. Invalid or unavailable pairs clear together on receipt, disconnect or 15 s silence. No ambient holdover. No changes to safety or control logic.
- Host results 322 8DI-8RO, 1009 legacy, 32 Python tests passed. Heltec radio, both controllers and legacy display built. No hardware, live bridge, app or sensor verification. Deployment order and secondary gaps in docs/android/HANDOFF.md.

## 2026-12-26 - Panel settings and local network configuration (unflashed)

- Owner approved display-only Wi-Fi, optional RS485 messages and focused offline checks. Idle gear opens local settings. One personal Wi-Fi profile in panel NVS. Date/time, idle logo time, device and SD information. No new remote commands. Controller ESP-NOW remains separate.
- Optional v3 messages 7 and 23 carry policy and status including write counters. Controller declines saves while running. Heltec disabled still accepts STOP and paired heat-off. Cellular defaults off. SIM7080 builds manage context 0, operator and signal, APN edits and optional backup after 30 s without panel Wi-Fi. No cloud service or carrier usage meter.
- 15 connectivity, 106 SIM7080 and 30 panel client checks passed. Corrected a save race by refreshing cycle state before checking it. No full simulations. Touch layout, Wi-Fi, live modem, power, data costs, SD and app transport remain unverified. See docs/android/CONNECTIVITY.md.

## 2026-12-26 - SIM7080 blank profile recovery
- Flashed Heltec, panel and controller at 37fa74f. AT&T LTE-M and 62 ms hostname ping confirmed via USB after restoring factory-empty CNCFG profile 0. Controller boot reported E08.
- Restore only recognized empty profiles automatically with inactive context and mandatory readback. Report UART byte counts on state changes. 138 focused checks and SIM controller build passed. Real wired recovery and unattended power-up unverified.

## 2026-12-26 - Optional cellular service for production units

- Customers may buy AeroSentry without cellular data. Keep the current SIM7080 bench firmware for now.
- Before shipping, document which controller build to flash per order. The existing `controller-8di8ro` build omits modem support and the panel hides cellular controls. Use `controller-8di8ro-sim7080` for modem-equipped units. Distinguish a fitted modem without a data plan from a unit without modem hardware.
- Verify a no-modem unit boots and operates locally with optional Wi-Fi and Heltec, without modem errors or cellular setup prompts.

## 2026-12-27 Local Admin bench Purge and Recharge I2C timing

- Panel Admin +/- selects 1-12 whole hours, defaults to 1. Tap Purge and confirm. RS485 Admin action 7 uses the existing argument and frame layout. No radio or remote command added. Update both panel and controller. Home shows remaining time. Bench runs use standard Purge qualification, wet-bed lock, saturation and fault checks. No Auto Recharge. S25 at deadline even in sensor hold. Required sensor loss at 15 s ends the bench test without recovery restart. Normal and remote Purge still use one hour.
- Focused host checks passed (19 on 8DI, 4 shared deadline, 6 ordinary Purge, 30 panel client). Built panel-43, both 8DI controller variants and legacy 4.3. No flash, full simulation or physical verification. Check pump duty rating and supervise open-air test.
- Dec 27 archived Recharge USB timestamps compared to nearest logged output command in I2C-timing.csv. 387/402 Wire.cpp errors 0-50 ms after switching (264 heater on, 104 pump on, 19 pump off). 399/402 within 0-250 ms. Strong timing association. Serial timestamps cannot isolate interference, supply dips or firmware effects. Compare steady pump operation, then measure supply and bus at transitions. Investigate idle chamber jumps separately. Recharge stays at 8 h hot pending reliable measurements.

## 2026-12-31 Recharge target and open-air measurement plan

- Owner approved 243 F target (previously 245 F). Existing 5 F hysteresis gives 238 F restart. Software limit 260 F and hot maximum 8 h unchanged. No flash or physical verification. 7 target band checks and 5 S11 checks passed offline. Both 8DI variants and the legacy controller built successfully.
- docs/PURGE_BENCH.md covers household flow measurement, sensor scheduling and adaptive evaluation. Keep the relay board. No changes to sensor timing or adaptive termination. Existing disabled plateau logic can accept rising ratios. Assess flow for each valve path independently.
- Final airflow plan uses one bucket and three repeats at the same initial depth with a fixed hose and rising water. Check total head and range first. Pressure data require a separate temporary Purge tap. Use dry bag if uncertain. See docs/PURGE_BENCH.md for the procedure and analysis limits.

## 2027-01-01 Bench deployment

- Owner confirmed Idle and Engine Heat off before shutdown, AC isolated and HAT unpowered. One USB board at a time. Verified USB identities, pushed each tag before upload and verified both upload hashes at v1-beta 1d45eb1.
- flash-panel-2027-01-01: panel-43 COM4 94:A9:90:DF:BB:54. flash-controller-2027-01-01: controller-8di8ro-sim7080 COM11 E8:F6:0A:D7:15:A4. No Heltec or modem flash.
- Authorized COM11 captures completed and reviewed. captures/startup-20270101-002746.txt reset pulse did not reboot. Verified MAC again; esptool read_mac reset succeeded, captures/boot-20270101-002923.txt ended 00:30:25. Idle, outputs 0x00 at boot, RTC ready (accuracy unchecked), SD 30793 MB free, 953-byte readback PASS at offset 53492 in /idle/2027-01-01.log.
- E08 with HAT off; E01/E02 with panel unplugged, RO6 0x20 for 3 s then 0x00. Last ambient 16.4 C / 75.8% RH, chamber 59.1 F. No cycle started.
- After connecting panel USB, owner reported Idle, Engine Heat off, no warnings, 62 F / 76% RH and 00:31 Jan 1. Consistent with earlier controller ambient to display precision; no simultaneous comparison or clock accuracy check.
- 00:36 USB enumeration confirmed Heltec bridge COM6 10:BD:A3:5A:7C:94 alongside panel COM4 and controller COM11. No ports opened. Android telemetry not yet checked.
- Phone page unavailable: PC bridge stopped, Tailscale running. Reverified COM6 and started bridge with approval. PC requests to localhost and Tailscale home pages both returned HTTP 200. At 00:42 owner confirmed phone web app data matches panel. Native Android ambient still pending. No control commands issued.
- 00:43 Owner confirmed native Android ambient comparison looked good with panel showing cellular inactive and HAT isolated. Heltec/PC path only; no cellular or command test.
- 00:44 Owner confirmed Engine Heat RO7 switched on and off separately from panel and phone with AC off. Returned to Idle, Engine Heat off and disarmed. Heater operation under load not verified.
- 00:46 Owner verified AC-off Admin 1 h Purge countdown and manual STOP. RO1, RO3 and RO5 switched on then off. Original dry vent confirmed connected before check. No automatic expiry or powered airflow verified.
- 00:49 Owner reported four jug fills, opening held about 1 inch submerged by hand, tip 2-3 inches inside jug, pump start to bubbles escaping bottom. Times 25.29, 23.98, 23.20, 22.55 s. Assuming 3.83 L: 9.09, 9.58, 9.91, 10.19 L/min; median 9.74 L/min (585 L/h), pooled 9.67 L/min (580 L/h). Possible first-run obstruction, retained all trials. Includes startup, not fixed geometry or verified free flow. Pressure and current hardware state unknown.
- Owner confirmed 100% pump duty, dry open setup, original vent restored and AC off. Earlier quoted free flow 300-360 L/h conflicts with jug estimate. Use separate moisture scenarios pending verification.
- 00:57:14 COM11 passive 14 h capture captures/purge-12h-20270101-005714.txt. First 63 idle samples: median ambient 16.2 C / 77.1%, To 5.7%, From 12.7%, chamber 64.5 F (58.8-69.1 F), pressure 0-2 counts. No Wire.cpp errors or flagged readings. Chamber variation unresolved. No long run started yet.
- 01:01 Panel USB disconnected, AC still off. Owner clarified modem powered only through relay board, previously used with AC and controller USB together. Only 30 min awake supervision available. Deferred 12 h run; passive capture is not safety monitoring. Pump rating conditions unknown; owner suggests hose and stone backpressure may explain discrepancy.
- 01:04 Owner reported starting 12 h Admin Purge locally despite limited supervision. Nominal expiry 13:04 if uninterrupted. No independent start or output verification. Advised STOP before sleep.
- Interim snapshot 01:04:00-02:15:27: start 01:04:19, S01 01:04:23, subsequent Purge elapsed 4230 s at 02:15:07. First 5 min vs last partial 88 samples: To 4.6% both, ambient-equivalent 4.63 to 6.32%, ambient minus outlet ~10 g/m3 at ambient temperature. Approx 3.6-4.3 g at 300-360 L/h vs 6.9 g at 582 L/h assuming continuous flow across window including brief startup gap. Not measured bed mass.
- 4272 sensor lines, none flagged, mux resets stayed at 1. Single Wire.cpp error 01:04:26.892. Chamber median 64.1 to 80.5 F, range 34.2-96.8 F with eight isolated >=20 F jumps vs neighbors within 10 F. Cause unresolved. Latest cycle log heat=0. Advised STOP before sleep.
- Owner reports pump gets warm to hot in use. Pump heat and adsorption may both contribute to gradual warming; neither quantified. Compare From and To temperatures over time. Assess isolated chamber NTC jumps against its own neighboring samples, not against ambient SHT40.
- Authorized snapshot through 02:21:04 confirmed restart 01:04:37. Across active Purge samples chamber minus From ranged -31.4 to +27.0 F, chamber minus To -29.0 to +28.4 F. Largest full-minute median differences +10.2 F vs From and +9.5 F vs To. At 02:20 medians chamber 81.0 F, From 71.1 F, To 72.7 F.

## 2027-01-01 Chamber ADC diagnostics (not flashed)

- Around 02:28 owner confirmed early manual stop, Idle, pump off and AC off. Exact stop time/code pending final capture review. Original USB capture left running; installed firmware cannot log raw ADC values.
- Each completed 8DI-8RO pair adds an NTC line to the existing USB/SD text tee (not CSV). First number is A0 job start in controller ms. A0 and A1 show signed counts and volts. wait0/wait1 are scheduled job start to read attempt in ms, gap is A0 read attempt to A1 job start, not hardware conversion-ready measurements. chamberC=-- valid=0 marks rejected pairs; failed= identifies incomplete acquisition stages.
- No extra bus transactions, filtering, control or threshold changes. 12 focused 8DI-8RO sensor checks passed including invalid rail and acquisition timing; controller-8di8ro-sim7080 built. Actual USB/SD output, loop timing and spike cause unverified.
- 02:32:31 Authorized capture stop after MAC and PID verification; PID 13444 stopped, launcher 7004 exited. Final read confirmed 01:04:37-02:28:45 (84 min 8 s), S01 USER_STOP. 5030 sensor lines, zero flagged, zero Wire.cpp errors during this run, nine isolated chamber jumps. Last To 4.7% / 23.3 C. Panel USB disconnected, unit AC off, modem confirmed unpowered. No flash yet.

## 2027-01-01 Chamber ADC diagnostic deployment

- Controller only, controller-8di8ro-sim7080 COM11 E8:F6:0A:D7:15:A4. Verified origin v1-beta and flash-controller-2027-01-01-2 at 4dfe77b before upload. Upload hash verified, reset by uploader. No post-flash capture, test or live verification yet.
- 02:35:35 Started authorized passive COM11 capture captures/purge-adc-20270101-023535.txt for 14 h, AC off. First minute 61/61 valid ADC pairs, A0 2.998-3.062 V, A1 3.323-3.404 V, wait0 9-11 ms, gap 1-2 ms, wait1 9-10 ms, chamber 76.7-87.3 F. No flagged sensors or Wire errors. E02 with disconnected panel, RO6 released after 3 s. USB diagnostics verified, SD not reverified. Owner confirmed awake operator planned throughout next 12 h run.
- Owner reported AC on, Purge off. Authorized comparison 02:38:20-02:39:20 vs 02:35:36-02:36:36 USB only: median A0 3.314 vs 3.027 V, A1 3.682 vs 3.362 V, chamber 81.2 vs 80.7 F. AC-on A1 range 3.664-3.694 V, 59 valid pairs, zero Wire errors. Both channels shifted ~9.5%. Physical voltage unverified; hold before long test.
- 02:40:07 Owner reported Purge starting. No independent confirmation or additional log read. Recommended stopping and isolating AC pending verification of the indicated rail voltage.
- 02:41 Owner confirmed Purge started and intends to defer rail check. No further log access or hardware actions.
- Authorized 11:36:38 snapshot: 12 h Admin Purge from 02:40:06, no stop or restart, 32076 valid pairs and sensor lines from 02:40:00, zero Wire errors or flagged readings. First/latest ~30 min median To RH 4.7/5.1%, ambient-equivalent 7.1/10.1%. Estimated 24-29 g at 300-360 L/h or 46 g at 582 L/h using ambient as inlet. Not a measured mass.
- 15 isolated chamber jumps >=20 F. Median absolute departures from neighboring average for these samples A0 0.010 V, A1 0.176 V. A0 dipped at 02:47:39 and A1 at 02:58:57; cannot distinguish ADC fault from real voltage changes. Run A1 median 3.632 V. Physical rail check outstanding.

## 2027-01-01 Completed 12 h Admin Purge (4dfe77b)

- Authorized USB snapshot through 14:54:11. 02:40:06.749 to 14:40:07.071 (43200.322 s), S25 PURGE_MAX_TIME, output register 0x15 to 0x05 to 0x00. All 1439 running records pump=1 heat=0 fan=1. 43035 valid sensor lines and ADC pairs, longest sensor interval 1.421 s. No Wire errors during run; mux resets stayed at 1.
- 14:40:07.075 Wire requestFrom error -1 (10 ms after logged 0x00), NTC failed=A0-read at .087, chamber flagged invalid at .341. Later valid again. USB arrival timing suggests switching correlation, not proof. Evaluate bounded retry of failed transactions without refreshing stale data or delaying protection; cannot catch valid-looking spikes alone.
- First/last 30 min medians: ambient 63.0/70.7 F and 74.4/65.5% RH, From 71.2/80.8 F, To 74.8/95.0 F and 4.7/6.1% RH, chamber 81.1/91.6 F. Hourly median To RH at ambient temperature: 7.28, 8.42, 8.90, 9.05, 9.20, 9.36, 9.52, 9.68, 9.96, 10.51, 11.33, 12.90%. Final half hour 13.4%. Raw peak 6.4%. Drying continued, saturation not established.
- Integrated vapor pressure difference at inlet temperature over 43198.64 s. At assumed 582 L/h, 63.66 g using ambient or 66.88 g using From. At 300-360 L/h, 32.81-39.38 or 34.47-41.37 g respectively. Flow unverified, not measured mass or total bed loading.
- 17 isolated chamber jumps >=20 F vs adjacent readings agreeing within 10 F over 1.7-2.6 s. All 16 low jumps coincided with A1 dips 146-189 mV vs neighbor average; one high with A0 dip 177 mV. Waits 9-11 ms on those pairs. Run median A1 3.628 V, post-run 3.6975 V at 14:54:11. Check physical supply independently. SD not read; passive capture still active.

<a id="v1-beta-january-2027"></a>

## 2027-01-01 V1-BETA MILESTONE - corrected RH, relay scheduling and Recharge strategy

**Software ready for review, not deployed.** Controller `a8e6521` shares the existing Magnus calculation, `eafa871` adds telemetry, `2e17b86` adds scheduling. Android `a7db89b` consumes the telemetry. Installed controller remains `4dfe77b`. Do not confuse a passing build with hardware validation.

### What changed and why

The 12 h Purge's final 30 minutes measured 6.1% RH at the warm outlet but 13.4% at ambient temperature. Compare both lines at the same temperature; this is an estimate, not a measurement inside the engine. Preserve the dry closed loop. Dry return air is expected, not a reason to draw in outside moisture. A bed-capacity challenge belongs on the disconnected bench, not in routine drying.

The 12 h run had no Wire errors until shutdown. Separate that switching problem from the ADC excursions during steady running. A timing change cannot establish that the chamber temperature is trustworthy.

### Delivered in code

- On 8DI-8RO, convert each clean line sample to RH at ambient temperature before existing display smoothing. Panel flag 0x8000, additive 23-byte radio status, updated Heltec, bridge/web and separate android-app Monitor. Above 100% shown as >100%. Legacy telemetry remains raw. USB/SD text adds RHambient with instantaneous corrected percentages and vapor pressure in kPa; raw sensor lines, SD CSV and all control decisions unchanged.
- Separate scheduling change: after a verified output transition, defer new routine SHT measurements only, at most 100 ms past due. Never wait on the relay path, hold an active conversion, defer chamber or pressure work or refresh timestamps on failure. No guarantee of error reduction; this does not address the 17 isolated ADC anomalies.
- Offline: 81 focused 8DI checks, 13 legacy checks, 33 Python tests and five web display cases passed. Both controller variants, panel, standalone and Heltec radio built. Android ContractTest 13 passed and debug APK built on android-app. No live deployment, SD validation, actual timing comparison or full simulation.

### Proposed operating strategy - not enabled

| Decision | Candidate for a 20% engine target | Evidence needed |
| --- | --- | --- |
| Recharge needed | Evaluate at 15%, confirm at 17% corrected outlet under representative flow | Compare sustained clean samples and reject stagnant air, invalid ambient or probe recovery. Define hysteresis at the 15% boundary. |
| Heat complete | Retain 243 F target, 238 F restart, 260 F trip, 8 h maximum at temperature. Keep vent checks, 15 min soak, 30/20 s for 20 min then 60/20 s. | Trend excess exhaust vapor pressure, not hot RH. No automatic extension or early termination. |
| Ready for drying | After verified cooling, vented line purge and independent checks, aim for <=12% corrected flowing outlet and evaluate <=15% as the restored bed criterion. | Compare repeatable next-run drying performance. Existing two 25% safety checks and 40% raw saturation protection remain unchanged. No automatic second heat cycle. |

**Power investigation, not a wiring change:** verify the nominal 3.3 V rail, ADC A1 and 5 V pin independently under the intended supply configurations. Verify available current, transients, pull-ups, backfeeding and enclosure temperature. The [ProtoSupplies PWR-25](https://protosupplies.com/product/ams1117-5v-to-3-3v-step-down-regulator-module/) is a three-pin assembled 5 V to 3.3 V linear module for bench evaluation, not a verified fix or a production selection. Do not parallel regulator outputs. Keep sensor logic at 3.3 V.

### 30-day v1-beta progression (target 2027-01-31, not a release authorization)
- Week 1: verify DC rails and ADC against independent measurements. Resolve abnormal voltage, grounding, signal integrity and thermistor spikes. Check 5 V source budget, USB behavior and backfeed before selecting a dedicated regulated 3.3 V sensor supply.
- Week 2: after electrical clearance and separate approvals, validate corrected readings, missing probes, USB/SD, link migration, switching error counts per transition, sample age, STOP and fault handling. Continue supervised open-air loading without intervening Recharge if possible. Track idle gap and 15/17/20% crossings. Check closed-loop performance separately; do not waste dry return air merely to challenge the bed.
- Week 3: only after thermal and vent clearance, qualify repeatable supervised reference Recharge and cooled drying performance. Evaluate <=15% corrected flowing outlet as a post target, 15% evaluation and 17% confirmed need for a 20% engine target. No promise eight hours achieves it. Compare two-minute samples vs existing safety checks. Resolve missing ambient handling, hysteresis, retry eligibility and total heat budget before any control changes.
- Week 4: review evidence, independent protections, loss of sensors/power/comms, valve and vent verification, restart/lockout, alerts and endurance. Require a separate go/no-go and operator approval before any supervised aircraft trial. Defer adaptive termination, longer heat and automated second cycles until validated.
