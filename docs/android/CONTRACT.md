# AeroSentry Android integration

Baseline is controller firmware `98c5a48` and handoff `e69ab9c`. Check the implementation when changing this document. Git carries source, synthetic fixtures and decisions. Keep real logs, addresses, credentials, signing keys and APKs out of new commits.

## Existing bridge

Android and web → private Tailscale connection → PC running `tools/remote_bridge.py` → Heltec → controller. Use the same private origin as the phone page, port 8080 by default. The existing bridge uses HTTP and has no app login endpoint. Never publish it on the internet. Do not invent a login screen that implies server authentication. Keep the endpoint user-configured, reject redirects to other origins and avoid globally enabling cleartext traffic. Prefer a private HTTPS endpoint for distribution. Document any private HTTP development configuration and the need for Tailscale access. No public proxy or cloud telemetry.

### Live status

GET `/api/status` returns a JSON snapshot. Use GET `/api/status?since=<version>` for the next update. Long polls wait up to 25 seconds. Use a longer read timeout, cancel on backgrounding and fetch a fresh snapshot on resume. Accept a lower version after bridge restart. Version is a change counter. Show time since last response separately from sensor freshness. Readings can update every 10 seconds. The bridge marks sensor loss after 15 seconds and link loss after 25 seconds. Distinguish transport failure, disconnected controller, unavailable sensor and unknown outcome.

See [synthetic status](fixtures/status.json). Display mode, running, relay readiness, valve, pump, chamber heater, fan, To/From RH, chamber °F, chip °C, Engine Heat active and actual output. Treat validity flags and nulls as authoritative. No live vent, phase, remaining time, SD file index or detailed stop history is guaranteed. Do not infer an alarm from a missing field. `autoRecharge` while idle is the local preference. During a cycle it indicates arming for that cycle. It is always read-only.

### Ambient readings (2026-12-26)

Both GET /api/status and its since= long poll use the same top-level fields. Treat missing fields from older servers as unavailable. These readings come from the ambient SHT40, independent of chipC. The phone converts Celsius to Fahrenheit.

| Synthetic input | JSON fields | Monitor |
| --- | --- | --- |
| Fresh | {"ambientValid":true,"ambientC":21.0,"ambientRh":35.0} | 69.8 F and 35% |
| Invalid, expired, disconnected or legacy serial | {"ambientValid":false,"ambientC":null,"ambientRh":null} | Both unavailable |
| Recovery below freezing | {"ambientValid":true,"ambientC":-0.1,"ambientRh":100.0} | 31.8 F and 100% |
| Legacy API | Omit all three keys as in fixtures/status.json | Both unavailable |

The bridge accepts the exact legacy USB STATUS fields or that same set plus ambientValid, ambientC and ambientRh. An explicit invalid sample immediately clears both numbers. A valid pair requires finite Celsius and RH in [0,100]. Missing radio updates expire ambient after 15 seconds of serial silence, separately from the 25-second link timeout. Ambient-only changes advance version and wake long polls. There is no ambient command.

### Corrected line humidity (2027-01-01)

The 23-byte controller status retains the 19-byte prefix and appends signed To/From centi-percent at ambient temperature. The updated Heltec accepts 15, 19 or 23 bytes. Only the last adds both `toAtAmbientCenti` and `fromAtAmbientCenti` to the ambient STATUS line. Values: -1 missing, 0..10000 percent x 100, 10001 above 100%. Upgrade the Python bridge and Heltec before the controller.

Both status endpoints add nullable `toAtAmbient` and `fromAtAmbient` in percent. Display 100.01 as `>100%`, not a precise value. Legacy status, loss of ambient or line validity, ambient expiry or disconnect clears the relevant corrections. Raw `toRh`/`fromRh` remain unchanged. Label raw fallback explicitly. Dryer targets and safety controls have not changed.

### Commands

POST `/api/command` with JSON. Use a closed set of command types. Example for an automatic dryer start with Auto Recharge disabled by design

```json
{"command":"auto","dryerOnMinutes":3,"dryerOffHours":1,"dryerTargetRH":20}
```

| command | Expected behavior |
| --- | --- |
| purge | Start Purge. The controller enforces the time limit. |
| manual | Start manual dryer. On time 1–5 minutes and off time 1–3 hours. |
| auto | Start automatic dryer. From-Engine target 15, 20, 25 or 30% RH. |
| stop | Stop the cycle. A hot Recharge enters controlled cool-down. Engine Heat remains independent. |
| heaton | Start Engine Heat using the settings saved at the unit. Show this before confirmation. |
| heatoff | Stop Engine Heat only. |

Include all three dryer numbers on Purge and dryer starts. The current controller can apply all three on an accepted start, even Purge. Show the values before sending. The bridge defaults to 3, 1 and 20 and cannot read the unit's saved dryer settings. Label app choices accordingly. Send just the command for stop and Engine Heat actions.

Use the individual POST response `{"ok":true,"accepted":true,"text":"Start accepted."}`. Show refusal text. An HTTP success alone is insufficient. On timeout report unknown outcome and refresh status. The shared lastReply and ackSeq can belong to another client. Do not replay starts after disconnect, rotation, background work, process death or HTTP retry. Keep stop paths independent of long polls and start requests. The bridge already retries STOP and HEATOFF up to three times. Allow time for three 3-second waits. A disconnected phone cannot confirm a stop. Show local intervention guidance.

### Recharge boundary

- No remote Recharge start. Never send a Recharge command or an Auto Recharge field. Never chain Purge, dryer or stop into Recharge. Only a dryer started at the physical machine with local permission may arm Auto Recharge. Leave that local preference unchanged.
- Both remote dryer modes must remain unarmed even with the local preference on. Saturation must stop the remote dryer. A wet-bed lock must refuse it. Show the controller response and direct the operator to the machine.
- Preserve independent enforcement in `tools/remote_bridge.py`, `include/config.h` (REMOTE_RECHARGE_ALLOWED = 0), `src/radio_link.cpp` and `src/statemachine.cpp` (LOCAL-only arming and remote lock refusal). Never impersonate a panel. No remote lock clearing, relay tests, clock edits, probe drying or service overrides through this API.
- Compare `common/panel_link.h`, `common/link_packet.h`, `nodes/heltec-radio/src/main.cpp` and `web/index.html` for feature coverage. The panel has additional telemetry, diagnostics and Engine Heat settings. Track unsupported capabilities explicitly. Any future control extension requires owner review and controller-side enforcement.

## Historical data

The current bridge cannot retrieve controller SD files. The web history page's legacy `/hangar.csv` and its sample view are not a live SD archive. First deliver import of copied files through Android's document picker. The controller produces `/data/YYYY-MM-DD.csv` and, on qualifying events, `/events.csv`. The idle and run .log files are text. Use `src/sd_log.cpp` as the schema authority. Fixtures below are synthetic.

- [Daily readings](fixtures/2026-12-18.csv) have one row per minute at idle and approximately every 10 seconds during cycles. Empty sensor fields mean missing. RH is percent, probe and ambient temperatures are °C, chamber is °F, vent is Pa. Outputs are 0/1. Keep Engine Heat active separate from energized.
- [Events](fixtures/events.csv) use date, time and quoted text. Use a real CSV parser. Preserve event codes, commas, missing readings and original timestamps. Record device identity and provenance. Keep the controller's wall clock and epoch. Flag clock resets, 1970 dates, duplicate times and incomplete trailing records. Do not assume the handset time zone. Reimporting an overlapping or growing file must not duplicate rows or lose distinct same-time events.
- Offer 1 h, 24 h, 7 d and custom windows, mode and inferred cycle filters, zoom, pan, cursor values, min/max, event markers and an accessible table. Separate units and show gaps. Plot To/From/ambient RH and temperatures, chamber temperature, vent pressure and stepped output states. Preserve spikes when downsampling. Label inferred boundaries and offer °F/°C display without changing raw exports.
- Download original files, save a filtered CSV via the system file picker, and share user-selected CSVs via the Android Sharesheet with temporary read permission. No automatic sending. Keep private app storage and support deletion. Distinguish full source files from filtered exports.

### Proposed archive v1, pending implementation

Controller-side Codex owns the PC service and any SD transfer work. First index a dedicated directory of copied CSVs. Automated SD retrieval requires a separate approved transport design. Keep history traffic independent of control and stop operations. Do not expose arbitrary filesystem paths. Do not scrape captures or present sampled live status as SD data.

- GET `/api/v1/history/files` → `{"schema":1,"files":[{"id":"example-1","name":"2026-12-18.csv","kind":"readings","bytes":1234,"revision":"r1"}]}`. Kind is readings or events. IDs are opaque. Revision changes when content changes.
- GET `/api/v1/history/files/{id}?revision=r1` → exact CSV snapshot with text/csv. Use 409 for changed revision and refresh the index. Handle missing files, interrupted transfers and empty lists. Validate size before replacing cached files. Treat absent index (404) as import-only. Never fall back to generic filesystem URLs.
- Agree on changes in Git before enabling sync. No endpoint here exists yet.

## Acceptance checks

Use fakes for all Android checks. Cover six command bodies, malformed status, stale link, refusal, missing acknowledgement, concurrent web replies, restart, duplicate taps, no replay and both stop actions. With local Auto Recharge on, verify neither dryer request can arm it. Simulate lock refusal, saturation with no follow-up command and a locally started Recharge with Stop available. No Recharge or Auto Recharge action may exist in navigation, notifications, background tasks or serialized requests.

Cover import/reimport, missing fields, quoted events, partial rows, clock changes, gaps, unit conversion, graph spikes, offline navigation, selected-range export, share permissions and interrupted archive sync. Keep a separate controller test backlog for end-to-end interlocks and concurrent web/Android use. Mock tests cannot verify physical behavior.
