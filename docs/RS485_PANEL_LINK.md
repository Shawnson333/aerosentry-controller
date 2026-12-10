# RS485 panel link: 8DI-8RO controller <-> Waveshare 4.3 panel (DRAFT, 2026-12-10)

Status: design for the user's OK. Nothing built, nothing flashed. Items marked **[decide]** need the user;
**[unverified]** items are from Waveshare's wikis only and are checked on the first link bench test.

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
| UART pins | TX GPIO 17, RX GPIO 18 [unverified] | GPIO 43 / 44 (wiki: 43 = RS485_RXD, 44 = RS485_TXD) [unverified which is the ESP's RX] |
| Direction | none listed, assumed automatic [unverified] | automatic (wiki) |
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

## 4. Frame
`0x7E` start, then COBS-encoded bytes: `version(1) type(1) seq(2) length(2) payload(length) crc16(2)`, then `0x00`.
- CRC-16/CCITT-FALSE over version..payload. Bad CRC, bad length or unknown type: the frame is dropped and counted.
- `version` = protocol version. On a mismatch the panel shows "Controller firmware does not match" and blocks
  starts; STOP is still sent (see 6).
- `seq` is the request number from the panel; the reply carries the same seq.

## 5. Messages
Panel -> controller:
| Type | Payload | Notes |
|---|---|---|
| POLL | flags (want diag), last event id seen | every 200 ms when nothing else waits |
| STOP | command id | own type, fixed layout across versions |
| START | command id, command (purge / dryer manual / dryer auto / recharge) | carries nothing else |
| SETTINGS | command id, on minutes, off hours, target RH, auto recharge | applied as today (live, not saved); clamped on the controller |
| ADMIN | command id, action, argument | End cycle (S22), Clear lock, Dry probe N, Relay test RO N, Set clock (epoch), Watchdog test |

Controller -> panel:
| Type | Payload |
|---|---|
| STATUS (reply to every request) | mode, running, outputs (pump/heater/fan/valves), lock, purge recent, auto recharge armed, settings echo, To/From/ambient RH and temperature (smoothed, with valid bits), chamber F, vent pressure Pa, chip temperature, RTC epoch, status text (79 chars), last event id, last command id + result (accepted / refused + 79-char reason) |
| DIAG (only when the panel asks, Admin screen open) | probe state text, vent baseline / last step / pulse counts, relay port, recent 3 stops, loop max ms, firmware version |
| EVENT (stop message) | event id, text (359 chars). Repeated in replies until the panel reports that event id as seen, so a stop message is never lost |

Size: STATUS about 180 bytes, EVENT about 370, DIAG about 300.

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
- Controller: no valid request for `PANEL_LOSS_MS` -> logged once ("Panel link lost") and shown in the next status.
  **[decide]** what a running cycle does:
  - (a) keep running (all safety checks are on the controller; remote STOP via the bridge still works); or
  - (b) stop with its own new stop code (dryers stop; a recharge goes to its normal cool down), after
    `PANEL_LOSS_MS` = 30 s so a brief glitch does not end a 24 h run.
  Recommendation: (b), with the physical STOP below. The cable is short and inside the enclosure, so a lost link
  means something broke.
- **[decide]** Physical STOP on the 8DI-8RO: a normally-closed button on DI1 (GPIO 4). Open circuit = STOP, so a
  broken wire also stops. Own stop code. Recommended: independent of the panel, the radio and the cable.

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
3. Link bench test (no loads, no control): a panel build talking to a link-test responder in `bringup/8di8ro` that
   sends fake status and prints received commands. Proves pins, direction, termination, error rate. Flash only
   when told.
4. Controller build on the 8DI-8RO (relay driver, RTC, I2C sensors, median vent judge, recharge end rule), with host
   scenarios; then the panel against it, still without AC; then the first AC test (vent pulse data).

## 10. Open
- **[decide]** link loss behavior (7a or 7b) and the physical STOP button.
- **[decide]** Is the 4.3's old XL9535 relay board still attached? If yes, the panel build keeps writing it all-off
  at boot; if no, the panel build drops it.
- **[unverified]** RS485 pins and direction on both boards (demo code not read yet), the 8DI-8RO's automatic
  direction, termination defaults, and whether the non-isolated 4.3 needs a ground reference to the 8DI-8RO's
  isolated side on a longer cable.
