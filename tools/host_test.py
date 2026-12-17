"""Build and run the host simulation of the controller logic.

Compiles the real src/statemachine.cpp, sensors.cpp, relay.cpp, radio_link.cpp
and logging.cpp with the stubs in test/host/stubs, links the plant model in
test/host/test_controller.cpp, and runs it. No board is needed.

The compiler is PlatformIO's MinGW package. Install it once with:
    pio pkg install -g --tool "platformio/toolchain-gccmingw32"

Usage:
    python tools/host_test.py          # build and run, print failures only
    python tools/host_test.py -v       # also print the controller's serial log
    python tools/host_test.py --board 8di8ro   # the 8DI-8RO build (test/host/test_8di8ro.cpp)
"""
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCES = [
    "src/statemachine.cpp",
    "src/engine_heat.cpp",
    "src/sd_log.cpp",
    "src/sensors.cpp",
    "src/espnow_rx.cpp",
    "src/sensor_ready.cpp",
    "src/relay.cpp",
    "src/radio_link.cpp",
    "src/logging.cpp",
    "src/probe_care.cpp",
    "src/panel_direct.cpp",
    "src/panel_server.cpp",
    "src/panel_client.cpp",
    "test/host/fakes.cpp",
    "test/host/test_controller.cpp",
]
# The 8DI-8RO controller build (2026-12-10): the same state machine and panel code with the board's
# I2C sensors, TCA9554 relays, PCF85063 RTC and RO6 panel power, against register-level fakes.
SOURCES_8DI8RO = [
    "src/statemachine.cpp",
    "src/engine_heat.cpp",
    "src/sd_log.cpp",
    "test/host/fakes_sd.cpp",
    "src/sensors_i2c.cpp",
    "src/sensor_ready.cpp",
    "src/espnow_rx.cpp",
    "src/relay_tca9554.cpp",
    "src/rtc_pcf85063.cpp",
    "src/radio_link.cpp",
    "src/logging.cpp",
    "src/probe_care.cpp",
    "src/panel_direct.cpp",
    "src/panel_server.cpp",
    "src/panel_power.cpp",
    "src/panel_client.cpp",
    "test/host/fakes.cpp",
    "test/host/fakes_8di8ro.cpp",
    "test/host/test_8di8ro.cpp",
]


def board_args(argv):
    """(board, the rest of argv). --board 8di8ro selects the 8DI-8RO build; the rest goes to the test."""
    rest = list(argv)
    if "--board" in rest:
        at = rest.index("--board")
        board = rest[at + 1] if at + 1 < len(rest) else ""
        del rest[at:at + 2]
        return board, rest
    return "4.3", rest


def find_compiler():
    home = Path(os.environ.get("PLATFORMIO_CORE_DIR", Path.home() / ".platformio"))
    candidate = home / "packages" / "toolchain-gccmingw32" / "bin" / "g++.exe"
    if candidate.is_file():
        return candidate
    for name in ("g++", "clang++"):
        for folder in os.environ.get("PATH", "").split(os.pathsep):
            path = Path(folder) / (name + (".exe" if os.name == "nt" else ""))
            if path.is_file():
                return path
    return None


def main():
    compiler = find_compiler()
    if compiler is None:
        print("No host C++ compiler found. Run:")
        print('  pio pkg install -g --tool "platformio/toolchain-gccmingw32"')
        return 2
    # A folder per run: two runs at once (or a leftover exe still locked) cannot collide on one fixed path.
    out_dir = Path(tempfile.mkdtemp(prefix="aerosentry-host-test-"))
    exe = out_dir / ("host_test.exe" if os.name == "nt" else "host_test")
    env = dict(os.environ)
    env["PATH"] = str(compiler.parent) + os.pathsep + env.get("PATH", "")
    board, rest = board_args(sys.argv[1:])
    if board not in ("4.3", "8di8ro"):
        print("Unknown --board", board, "(use 8di8ro)")
        return 2
    sources = SOURCES_8DI8RO if board == "8di8ro" else SOURCES
    defines = ["-DAEROSENTRY_BOARD_8DI8RO"] if board == "8di8ro" else []
    command = [
        str(compiler), "-std=gnu++14", "-O2", "-Wall", "-Wextra", "-Wno-unused-parameter", *defines,
        "-I", str(ROOT / "test/host/stubs"),
        "-I", str(ROOT / "include"),
        "-I", str(ROOT / "common"),
        *[str(ROOT / source) for source in sources],
        "-o", str(exe),
    ]
    try:
        print("Building host test with", compiler.name)
        build = subprocess.run(command, env=env)
        if build.returncode != 0:
            return build.returncode
        run = subprocess.run([str(exe), *rest], env=env)
        return run.returncode
    finally:
        shutil.rmtree(out_dir, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
