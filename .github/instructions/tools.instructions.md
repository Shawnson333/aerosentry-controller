---
applyTo: "tools/**,test/host/**"
---
# Tools and host simulation rules
- Run Python with the PlatformIO interpreter (system Python has no pyserial): `& $py tools/...`.
- A running `capture_serial.py` or `watch_pressure.py` holds the COM port: stop it before flashing. The native-USB port vanishes on every reset, so captures must reconnect.
- Serial tools open the port with DTR/RTS low (`tools/serialutil.py`): opening must never reset the board. Only `--reset` or `reset_and_peek.py` do, on purpose.
- Log analysis uses `tools/logtime.py` for stamps, day rollover and `--from/--to`. Tests: `& $py tools/test_tools.py` (standard library only).
- Tools parse firmware Serial lines (list in `safety.instructions.md`). Match the exact strings in `src/`.
- `tools/host_test.py` compiles the real `statemachine.cpp`, `sensors.cpp`, `relay.cpp`, `radio_link.cpp`, `logging.cpp` and `probe_care.cpp` against `test/host/stubs`. It needs PlatformIO's MinGW once: `& $pio pkg install -g --tool "platformio/toolchain-gccmingw32"`.
- It checks the safety invariants at every simulated step. Add a scenario for each behavior change, and keep time loops `millis()`-wrap-safe.
- Run the full simulation once (about 4 min) and read the result once; use `--only <title>` for a single scenario.
