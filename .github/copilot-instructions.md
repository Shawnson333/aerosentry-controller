# AeroSentry Controller
ESP32-S3 Arduino/PlatformIO controller for a hangar engine dehumidifier (mains heater, pump, two valves). A wrong change can overheat the heater or push wet air into an engine. Code wins over docs. Start with `NEXT_SESSION.md` (current state, boards, MACs).

## Stop and ask
- Never flash, upload, or start/stop a bench test unless told. Pin `--upload-port`; confirm the board by USB serial number (= MAC, listed in `NEXT_SESSION.md`). No firmware backups (user, 2026-12-16): before each flash commit, push and tag the tree (`flash-<board>-<date>`); the image rebuilds from git.
- No change to a safety value, thermal limit, relay map, pin or packet layout without the user's decision. Say plainly what is unverified; never present a guess as fact.
- Capture serial logs, never poll them. Keep replies short. Every failure gets its own stop code (`docs/ERROR_CODES.md`), never renumbered.
- Do not refactor and change behavior in one commit. After a behavior change add a dated section to `docs/PROJECT_NOTES.md`: what changed, what was not verified.

## Checks (PowerShell, repo root; $pio / $py = %USERPROFILE%\.platformio\penv\Scripts\pio.exe / python.exe)
- Fast: `& $py tools/host_test.py [--only <title>]` after any logic change; add a scenario in `test/host/test_controller.cpp`.
- Tools: `& $py tools/test_tools.py` after changing anything in `tools/` (no board, no port).
- Builds: `& $pio run` (controller), `-d nodes/heltec-sensor`, `-d nodes/heltec-radio`, `-d bringup/8di8ro`.
- Path-scoped rules load from `.github/instructions/`: safety, hardware, ui, tools.

## Working Budget
- Do not scan the whole repo. Start with search (symbol/filename/grep), then read only the matched section.
- Read at most 3 files before forming a plan; ask or state the gap if more context is needed.
- Never re-read a file you already read in this session unless it changed.
- Keep diffs scoped to the task. Do not refactor adjacent code while fixing something else.
- Run the narrowest check first; run the full build only after edits are done.
- Do not write narrative recaps of files you read. Cite `path:line` and act.

## Repo Map (read on demand only)
- `src/main.cpp` - setup() and loop() order; `platformio.ini` - controller envs (normal + 24 h TEST)
- `include/config.h` - every controller pin, address, threshold, timing
- `src/statemachine.cpp` - all cycles; recharge = `updateRecharge`/`regulateHeater`, vent check = `judgeVentPulse`
- `src/sensors.cpp`, `src/radio_link.cpp` - ESP-NOW in/out; `common/*.h` - packets shared by every board
- `bringup/8di8ro/` - 8DI-8RO + I2C sensor bus bring-up (current hardware work)
- `test/host/test_controller.cpp` - host sim scenarios; `tools/` - serial capture, analysis, remote bridge
- `common/sht_probe.h` - SHT40 probe + heater guard (bring-up, host sim)
- `test/host/fakes.cpp` - host fakes (clock, run state, ESP-NOW)
- `include/clock_anchor.h` - software clock anchor for `src/system_clock.cpp`
- `tools/logtime.py` - --from/--to stamp window (tested by `tools/test_tools.py`)
- `docs/ERROR_CODES.md` - stop codes; `docs/BENCH_TEST_CHECKLIST.md` - read when planning a bench test
- `docs/HANDOFF.md` - read only for design history and dead ends (roadmap = section 5.4)
- `docs/PROJECT_NOTES.md` - grep `^## `, read one section; never load whole
- `src/logo_img.c` - generated 4.7 MB image: never open it
