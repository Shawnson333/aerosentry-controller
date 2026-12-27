# RS485 panel link: 8DI-8RO controller <-> Waveshare 4.3 panel (DRAFT, 2026-12-10)

## Optional v3 connectivity extension (2026-12-26, source only)

Original design below is historical. Current frame definitions live in common/panel_link.h and include/panel_network.h. No change to existing frame sizes, STOP, command IDs, CRC or ESP-NOW. POLL bit 1 requests NETWORK_STATUS (23, 229 bytes) about once a second. Bit 2 reports panel Wi-Fi association with an IP. EVENT and requested DIAG take priority. A legacy controller ignores these bits. An older panel receives the usual replies.

A compatible panel needs a fresh report (under 4 seconds and link up) before issuing NETWORK_SET (7, 69 bytes). Payload is a 16-bit command ID, cell policy, radio and economy bytes and a 64-byte terminated APN. The controller validates and deduplicates it, refuses during cycles and acknowledges in STATUS. The password and idle logo setting stay on the panel. No command from the internet may use the local panel path.

## Original design

## 1. Roles
- **Controller (8DI-8RO)** owns everything that can hurt the hardware: state machine, sensors (I2C), relays
  (TCA9554), RTC (PCF85063), stop codes, logs, desiccant lock, probe care, and the ESP-NOW radio link to the bridge.
- **Panel (4.3)** draws the screen and sends requests. It shows only what the controller reported (acknowledged
  status), never its own guess. It holds no cycle state, drives no relays and has no settings of its own.
- A wired panel is the operator at the unit: it keeps today's LOCAL rights (Recharge allowed, Auto Recharge can be
  armed). Remote (ESP-NOW bridge) rules do not change.

## 2. Wiring and serial settings
| | 8DI-8RO | 4.3 Type B |
|---|---|---|
| UART pins | TX GPIO 17, RX GPIO 18 (wiki + community ESPHome template) | Serial1 RX GPIO 43, TX GPIO 44 (Waveshare's 02_RS485_Test demo) |
| Direction | no direction pin in any code, so automatic [inferred, not measured] | automatic (wiki; the demo sets no RTS) |
| Termination | 120R by jumper, default assumed off | switch, default off |
| Isolation | isolated | not stated |
- A to A+, B to B-, twisted pair, PE not on the pair. Termination off at bench length.
- 115200 baud 8N1 (frame of 200 bytes is about 17 ms).
- GPIO 43 is the ESP32-S3 ROM's boot-text pin. If the 4.3's transceiver transmits from 43, the panel's boot text goes
  onto the bus at every panel reset; the framing and CRC below throw it away.

## 3. Who talks when (half duplex, no collisions)
- The **panel is the only one that starts a frame**. Every `PANEL_POLL_MS` (200 ms) it sends one request: a POLL, or
  a COMMAND / ADMIN / SETTINGS if one is waiting. The controller answers each request with one reply within
  `PANEL_REPLY_MS` (50 ms), then stays silent until the next request.
- This gives both sides a heartbeat: the panel knows the controller is alive from replies, and the controller knows
  the panel is alive from requests.

## 4. Frame (built: `common/panel_link.h`)
`0x00`, COBS-encoded body, `0x00`. Body: `version(1) type(1) seq(2) length(2) payload(length) crc16(2)`, little
endian.
- CRC-16/CCITT-FALSE over version..payload. Bad COBS, bad length or bad CRC: the frame is dropped and counted.
- The 0x00 bytes delimit frames, so noise between frames (boot text, half a frame after a reset) is dropped at the
  next 0x00.
- `version` = `PANEL_LINK_VERSION`. A request with another version is not acted on (STATUS comes back with the
  `PANEL_ST_VERSION_BAD` flag) except STOP, whose payload layout never changes.
- `seq` is the request number from the panel; every reply carries the same seq.

## 5. Messages
Panel -> controller:
| Type | Payload | Notes |
|---|---|---|
| POLL | flags (want diag), last event id seen | every 200 ms when nothing else waits |
| STOP | command id | own type, fixed layout across versions |
| START | command id, command (purge / dryer manual / dryer auto / recharge) | carries nothing else |
| SETTINGS | command id, on minutes, off hours, target RH, auto recharge | applied as today (live, not saved); clamped on the controller |
| ADMIN | command id, action, argument | Built: End cycle (S22), Clear lock, Dry probe (0 To / 1 From), Clock adjust (field, delta), Clock commit. Planned: relay test RO1-RO8 (idle only), controller watchdog test |

Controller -> panel:
| Type | Payload |
|---|---|
| STATUS (reply to every request) | Built: flags (running, pump, heater, fan, valves, lock, purge recent, To/From/chip valid, auto recharge setting, version bad), mode, settings echo, To/From RH (smoothed, centi), chip C x10, RTC epoch, clock text, status text (79 chars), newest event id, last command id + result + 79-char refusal reason. Version 2 (2026-12-10): ambient RH and temperature, chamber F, vent 0.1 Pa, each with a valid flag (8DI-8RO; never valid on the 4.3 single board). Version 3 (2026-12-16): Engine Heat state, saved settings, time left and a text line; new request frame PANEL_ENGINE_HEAT (6): start with settings, or stop |
| DIAG (only when the panel asks, Admin screen open) | probe state text, vent baseline / last step / pulse counts, relay port, recent 3 stops, loop max ms, firmware version |
| EVENT (stop message) | event id, text (359 chars). Repeated in replies until the panel reports that event id as seen, so a stop message is never lost |

Sizes (built): STATUS 215 bytes (version 2; about 290 with version 3), EVENT 362, DIAG 709 (max payload 768). `PANEL_LINK_VERSION` 3 since 2026-12-16 (2 since 2026-12-10): the controller and the panel must be flashed together. One STATUS per request, then at most one EVENT (while one is unseen) or one DIAG (when asked, at most every `PANEL_DIAG_INTERVAL_MS`).

## 6. Commands, retries, STOP
- Each command has a command id (panel counter). The panel resends it on every poll until a STATUS shows that id
  with a result, up to `PANEL_CMD_TIMEOUT_MS` (2 s); then it shows "No answer from the controller".
- The controller applies a command id once. A repeat of the same id only re-reports the result. So a resent STOP
  is not a second STOP (a second STOP in a recharge cool-down shows its own message today; only a new press does
  that).
- STOP is accepted from the panel in every state, with no start checks, exactly like today's touchscreen STOP
  (`stopRecharge(USER)` in a recharge, `stopWith(USER)` otherwise, code S01). A STOP whose frame version does not
  match is still accepted.
- Starts go through the same `startBlockReason()` and `command()` with `CommandSource::LOCAL` as today; the refusal
  text comes back in the result.
- Settings: the panel shows the controller's echo, not its own edit; a +/- press sends SETTINGS and the number moves
  when the echo comes back (about 200 ms).

## 7. Link loss
- Panel: no valid reply for `PANEL_LINK_LOST_MS` (2 s) -> full-width "NO LINK TO CONTROLLER" banner, start buttons
  disabled, values greyed, STOP button always shown and still sent. Recovers on its own.
- Controller (user decision 2026-12-10): a lost panel is NOT a cycle ender. No valid request for `PANEL_LOSS_MS`
  (30 s) -> a logged event code (new "E" family in docs/ERROR_CODES.md, not a stop code) and a `Panel link lost`
  serial line; the cycle carries on with every safety check, and remote STOP via the bridge still works.
- Panel power reset (user decision 2026-12-10): the panel has its own 5 s loop watchdog for a firmware hang. For a
  panel that is dead or locked up in hardware, the 4.3's 12 V runs through **RO6 on its NC contact** (relay off =
  panel powered, so a dead or unpowered controller never cuts the panel). After `PANEL_LOSS_MS` (30 s) the
  controller switches RO6 on for `PANEL_RESET_OFF_MS` (3 s), logs it (event code), then waits `PANEL_RESET_RETRY_MS`
  (2 min) before another try. RO6 never touches a load. Relay map in docs/HARDWARE_MIGRATION_NOTES.md (2026-12-10).
- E-stop (user decision 2026-12-10): a hardware e-stop that kills all power, AC and DC, controller included. No
  input on the 8DI-8RO and no new stop code: at the next boot it reads as a power loss (S18 if a cycle was running).

## 8. What moves where (firmware)
- New `common/panel_link.h/.cpp`: framing, CRC, encode/decode. Pure C++, tested in the host sim.
- The UI today reads and writes the state machine directly (about 40 calls). Step 1 puts those behind one panel
  API (`include/panel_api.h`): a status struct, a diag struct, and start / stop / settings / admin calls. The
  current single-board build implements it directly, so nothing changes in behavior; host tests and builds prove it.
- Panel build (4.3): UI + display + RS485 client implementing the panel API. No state machine, no relay driver,
  no ESP-NOW.
- Controller build (8DI-8RO): state machine, I2C sensors, TCA9554 relays, PCF85063 RTC, ESP-NOW bridge link, RS485
  server. No LVGL.
- The current single-board env stays buildable as the restore path until the new pair has passed its 24 h run.
- Admin screen: the XL9535/CH422G relay-test page becomes "pulse RO1-RO8 (idle only)" over ADMIN. The I2C scan /
  read-back test of the old relay board is dropped from the panel build.

## 9. Order of work (each a small commit, narrowest check first)
1. Panel API refactor in the current firmware (no behavior change). Check: host sim, both current builds.
2. `panel_link` frames + host tests: good frame, bad CRC, split / joined frames, boot-text noise, version mismatch,
   command id resent once applied once, STOP accepted on version mismatch, event repeated until seen.
3. (Code built 2026-12-10: `src/panel_client.cpp`, env `panel-43`, responder in the bring-up.) Link bench test (no loads, no control): a panel build talking to a link-test responder in `bringup/8di8ro` that
   sends fake status and prints received commands. Proves pins, direction, termination, error rate. Flash only
   when told.
4. Controller build on the 8DI-8RO (relay driver, RTC, I2C sensors, median vent judge, recharge end rule), with host
   scenarios (built and host-tested 2026-12-10, env `controller-8di8ro`, not flashed); then the panel against it,
   still without AC; then the first AC test (vent pulse data).

## 10. Open
- Decided 2026-12-10: link loss = event code only, panel power reset on RO6 (NC), e-stop kills all power in
  hardware (section 7); the 4.3's old XL9535 relay board is gone (kept on the shelf for tests), so the panel build
  drops its driver.
- **[unverified]** RS485 pins and direction on both boards (demo code not read yet), the 8DI-8RO's automatic
  direction, termination defaults, and whether the non-isolated 4.3 needs a ground reference to the 8DI-8RO's
  isolated side on a longer cable.

## Admin action 6: force cool down (2026-12-15)
`PANEL_ADMIN_FORCE_COOLDOWN = 6` (arg unused): a running Recharge goes to cool down, line purge and the safety samples now (the Admin screen button "Force cool down"). Link version unchanged: an old controller ignores the action, an old panel simply has no button. Flash both boards to use it.
