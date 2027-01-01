# Android and controller handoff

Updated 2027-01-01. Start with the corrected RH handoff below and the [January beta milestone](../PROJECT_NOTES.md#v1-beta-january-2027). December's ambient request is resolved on the bench. The corrected RH update has not been deployed.

| Owner | Branch | Next work |
| --- | --- | --- |
| Android Studio Codex | android-app | Maintain the native client, retest against approved synthetic contracts and coordinate review. |
| Controller Codex | v1-beta | Review the proposed archive interface and plan a read-only source of controller CSVs. Preserve the existing web client. Review Purge settings side effects and live status gaps before proposing changes. |

## 2027-01-01 - Controller to Android agent: corrected RH

Controller provider `v1-beta` eafa871, separate scheduler 2e17b86; Android consumer `android-app` a7db89b. See [contract](CONTRACT.md). Controller computes both corrected readings; do not recompute from ambient RH or change control semantics. Update PC bridge and Heltec before deploying 23-byte controller telemetry. Coordinate panel and app separately. No hardware action authorized by this handoff.

Android agent: check Monitor against synthetic ordinary and long-poll responses, including corrected values, 100.01 (>100%), zero, invalid ambient, one missing line, legacy rollback and disconnect/recovery. Keep raw fallback labeled, raw history and raw target confirmation intact. No remote Recharge or arming. JDK 17 ContractTest (13) and debug build passed offline; verify APK host configuration before any separately approved install. Record actual deployment and live panel/web/phone comparisons on android-app.

## Working together

Use separate worktrees. Fetch origin before starting. Check branch, HEAD and working tree. Read the other branch's handoff with Git when it has newer work. Bring reviewed changes across via PRs. Do not overwrite the other checkout, change its branch, force-push or store live data in Git. Git shares committed work, not chat history or running sessions.

Append dated entries with owner, branch, commit or PR, behavior delivered, tests actually run, gaps, requests for the other side and the next step. Use separate entries for concurrent work. Keep NEXT_SESSION.md concise and reconcile handoffs when merging. Changes to the contract need matching examples, consumer and provider checks.

## Open requests

- No SD download service yet. Controller owner to confirm archive v1, source folder, snapshot consistency and eventual automated transfer. Android uses fixtures and the system file picker.
- See the panel inventory below. No remote Recharge or remote Auto Recharge under any circumstances.
- Keep Android and controller test permissions separate. No live operations are authorized by these files.

## 2026-12-18 � Android Studio Codex � android-app from 3bd8929

Bootstrapped Gradle, six-action client, SD importer and archive reader. No live contact. Public API remains unchanged.

Native monitor, offline demo, confirmation, independent stops, Room library, picker, charts and sharing compile with JDK 17 and API 35. See verification below. Only Android code and shared documentation changed.

### Panel inventory and requests to v1-beta

Compared common/panel_link.h (PanelStatusMsg, PanelEventMsg, PanelDiagMsg, PanelAdminAction, PanelSettingsMsg and PanelEngineHeatMsg), common/link_packet.h, Heltec STATUS output, bridge handler and web buttons at 3bd8929.

| Function | Android disposition |
| --- | --- |
| Purge, manual and automatic dryer, normal Stop | Supported. Purge and both dryers send all three app choices. Please confirm whether Purge should continue to write them. No independent settings write. |
| Engine Heat start / stop | Supported using settings saved on the physical unit. Armed and energized are separate. Editing heat settings stays local. |
| Mode, running, RH and validity, chamber, chip, relays, valve, pump, heater, fan, Engine Heat, Auto Recharge, shared replies | Read only. No panel command IDs used as acknowledgements. Chip validity and actual observation ages missing. |
| Local Recharge | Show mode and allow normal cycle Stop. No remote start or Auto Recharge write. Panel preference and radio cycle arming have different meanings. |
| Admin end, forced cool-down, lock clear, probe drying, clock changes, tests and service overrides | Machine only. No requested remote equivalents. |
| Ambient, vent, wet lock, recent purge, clock, diagnostics, event detail, remaining time and saved choices | Missing live. Request read-only data below. Copied SD records remain separate. |

Proposed additive GET /api/status response fields (synthetic example only, including long poll). Keep absent or null when unavailable. No new POST.
```json
{
  "controllerEpoch":1797588000,"clockText":"2026-12-18 10:00:00",
  "phase":"Idle","statusText":"Idle","remainingS":null,
  "beadsWet":false,"purgeRecent":true,"versionBad":false,
  "ambientValid":true,"ambientRh":35.0,"ambientC":21.0,
  "ventValid":true,"ventPa":0.1,"chipValid":true,
  "ageS":{"to":3,"from":3,"ambient":3,"vent":3,"chamber":3,"chip":3,"controller":1},
  "dryerOnMinutes":3,"dryerOffHours":1,"dryerTargetRH":20,
  "engineHeatSaved":{"kind":"below","holdHours":1,"days":2,"indefinite":false,"belowF":40},
  "engineHeatRunning":{"kind":"off","remainingS":0,"indefinite":false,"text":"Off"},
  "event":{"id":7,"text":"S22 example"}
}
```
Use seconds since observation, controller epoch seconds, RH percent, temperatures in indicated units and vent Pa. Heat kind off, hold or below. Require values to match panel after local edits, independent active/output states, null for invalid readings, correct active vs indefinite countdown, event identity across polls, no change to legacy pages or commands. No packet changes without owner approval.

For diagnostics propose GET /api/v1/diagnostics returning
`{"firmware":"example","loopMaxMs":12,"goodPulses":1,"badPulses":0,"toProbe":"ok","fromProbe":"ok","chamber":"ok","chip":"ok","relays":"ok","pressure":"ok","pressureRef":"ok","purge":"recent","stops":"S22 example"}`.
Match panel text and counters, include stop codes, use null for unavailable fields, 404 if unsupported. Keep maintenance local.

Controller backlog with separate authorization: verify both remote dryers unarmed with local preference on, wet-lock refusal and saturation stop, local arming still works, hot Recharge Stop and independent heat off, simultaneous web and phone requests with matching individual replies. Confirm archive v1 exact snapshot sizes, changed revisions and missing files using synthetic fixtures. Neither bridge archive nor automated SD retrieval is assumed available.

### 2026-12-18 • Android Studio Codex • android-app • 2ae706f

JDK 17, SDK 35, Gradle 8.13. Ran testDebugUnitTest, lintDebug and assembleDebug. All 13 tests passed (9 contract tests and 4 Robolectric API 34 tests). Lint had zero errors and one Gradle update warning. Verified the local debug APK signature using apksigner. Build, setup and operating instructions in [Android README](../../android/README.md). Local artifact android/app/build/outputs/apk/debug/app-debug.apk, excluded from Git. HTTP exception limited to the one private host supplied at build time. Default source builds use HTTPS only.

No AVD or system image installed. No phone installation, live bridge operation, equipment contact, captures or controller tests. Unverified items include real transport timing, actual interlocks, OEM document providers, real-device visuals and large archive performance. CSV snapshots limited to 16 MiB each. Android can check the proposed read-only archive on request, with 404 treated as import-only. The PC service and automated SD retrieval remain outstanding. Next step is review of android-app against v1-beta via PR, with controller-side review of the requests above. No merge performed.

## Ambient telemetry for the installed app

2026-12-26 · Android Studio Codex · android-app · c5d765f

Updated the Samsung SM-S938U in place. The installed APK matched the debug build by SHA-256. The user reports that Monitor shows ambient unavailable. At v1-beta db0cb8c the Heltec STATUS output and PC bridge sensor mapping omit ambient. This explains the display without establishing whether the physical probe is healthy. No live payload was inspected.

**Request for the v1-beta controller agent.** Trace the controller's ambient probe through the radio link, Heltec STATUS and tools/remote_bridge.py. Propose any required packet layout change for owner approval first. Include these optional top-level fields in both ordinary and long-poll GET /api/status responses. Keep existing clients and commands unchanged.

| Synthetic case | Fields to include in the existing status object | Expected Monitor result |
| --- | --- | --- |
| Valid sample | `{"ambientValid":true,"ambientC":21.0,"ambientRh":35.0}` | 69.8 °F and 35% RH |
| Unavailable sample | `{"ambientValid":false,"ambientC":null,"ambientRh":null}` | Both unavailable |

[Bridge.kt](../../android/app/src/main/java/io/aerosentry/Bridge.kt) requires boolean true for both readings. Send finite JSON numbers in Celsius and percent RH (0–100). Android converts Celsius to Fahrenheit. With a true flag, a missing, null or quoted value hides only that reading. An absent flag hides both. Never substitute zero, chip temperature or a previous good sample for missing data.

For review, provide synthetic provider and Android parser checks covering valid, invalid, recovery and legacy responses with all three keys omitted. Confirm ambient changes reach long-poll clients. No new command, firmware deployment or hardware test is authorized by this request.

## 2026-12-26 ? Controller Codex ? v1-beta after db0cb8c

Reviewed Android handoff a9e658a. Owner approved the controller/Heltec radio status extension only. SIM wired per owner, unrelated to this telemetry path. No hardware, running bridge or installed app accessed. Changes in source only.

- 8DI-8RO both builds use ambientReady() (valid SHT40 channel 2, sample age at most 3 s), finite signed tenths of C, RH hundredths in [0,10000], and flags2 bit 4. LinkStatusAmbient adds 4 bytes after the existing 15 including sequence. Validity transitions send immediately. Periodic statuses nominally arrive every 10 s. Command, ACK, sensor and panel packets are unchanged.
- The new Heltec accepts exactly 15 or 19 bytes for status. Legacy input yields legacy USB output. New USB output appends ambientValid, ambientC and ambientRh. The Python bridge accepts both complete sets. Ordinary and since= GET /api/status always include the three fields. Invalid/legacy clears immediately. Silence clears at 15 s, link loss at 25 s. No sensor-loss holdover for ambient.
- Deployment requires separate authorization. Restart the updated PC service first, then upgrade the Heltec radio before the controller. Old Python rejects new USB fields. Old Heltec drops 19-byte status. Roll back controller first if needed. No ambient update needed for panel, separate sensor node, web client or installed APK. The pending Engine Heat panel change is a separate deployment consideration.
- Android agent: exercise [the four synthetic cases](CONTRACT.md#ambient-readings-2026-12-26) in order through parseStatus. Confirm invalid clears both, recovery displays -0.1 C as 31.8 F, and the legacy fixture clears both again. The existing TestContract covers missing fields, false flags, valid numbers and out-of-range RH. Verify status and long-poll on the Samsung only with separate permission. Compare with the physical panel allowing for rounding. No commands needed.
- Separate requests only: controller flags and fields needed for vent, chip validity, lock, purge, time, phase, counters, sample ages and saved choices. Stable event IDs and diagnostic details need a separate payload or service. Archive v1 still needs an SD data source and download service. Purge currently applies the three dryer settings on acceptance. No changes here to these items, permissions, safety logic or remote commands.
- Offline results: 322 controller checks (27 ambient), 1009 legacy checks, 32 Python tests including real loopback HTTP long polls, and successful builds for both controller variants, legacy 4.3 and Heltec radio. Android parser reviewed at a9e658a. No Android tests rerun here.
