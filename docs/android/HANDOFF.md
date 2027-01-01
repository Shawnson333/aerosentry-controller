# Android and controller handoff

Updated 2027-01-01. Android agent: start here. December's ambient request was verified on the bench. Corrected line RH is a separate update and is not installed. See [contract](CONTRACT.md) and the January milestone in `origin/v1-beta:docs/PROJECT_NOTES.md`.

| Owner | Branch | Next work |
| --- | --- | --- |
| Android Studio Codex | android-app | Maintain the native client, retest against approved synthetic contracts and coordinate review. |
| Controller Codex | v1-beta | Review the proposed archive interface and plan a read-only source of controller CSVs. Preserve the existing web client. Review Purge settings side effects and live status gaps before proposing changes. |

## 2027-01-01 - Monitor RH at ambient, pending deployment

Android `android-app` a7db89b consumes controller `v1-beta` eafa871. The 100 ms scheduler in 2e17b86 does not change the app contract. JDK 17 ContractTest (13) and debug APK build passed offline. No install or live check. Target Jan 31, not clearance for aircraft use.

1. Fetch origin, confirm `android-app` and preserve local edits. The controller owns the correction. Do not calculate it from ambient RH or apply it twice. Keep raw history, target controls and remote command restrictions intact.
2. Verify Monitor with fake ordinary and long-poll status. With valid line and ambient flags, numeric raw readings and ambient temperature, add `"toAtAmbient":13.4,"fromAtAmbient":100.01` and expect `13.4 % RH` and `>100% RH` at ambient. Exercise zero, missing or invalid fields, disconnect, recovery and legacy rollback. Confirm fallback is labeled raw and stale corrected values disappear.
3. Check small-screen layout and large text. Use JDK 17 and the Gradle wrapper from `android/`. The default debug build does not prove private HTTP connectivity; follow [README](../../android/README.md) for the approved private host setting. Never commit the host or APK. Preserve signing and app data.
4. Wait for explicit approval before installing or contacting hardware. Confirm updated PC bridge, Heltec, controller and panel are deployed first. Compare the phone with panel and web at stable readings, including warmed air; allow display rounding and update delay. Do not send control commands as part of a display check. Record actual results and remaining gaps here.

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
