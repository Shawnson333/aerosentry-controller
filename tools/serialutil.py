"""Shared serial helpers for the tools that must never reset the board by merely opening the port.

Opening a native-USB ESP32-S3 with DTR/RTS asserted can reset it (a restart in the middle of a cycle is reported as
S18), so the port is opened with both held low. The native-USB port also drops and re-enumerates on every reset,
so reading reconnects instead of raising.
"""
import sys
import time

import serial


def open_quiet(name, baud=115200, timeout=0.3):
    port = serial.Serial()
    port.port = name
    port.baudrate = baud
    port.timeout = timeout
    port.dtr = False
    port.rts = False
    port.open()
    port.dtr = False
    port.rts = False
    return port


def pulse_reset(port):
    """Reset the board with RTS/DTR (the ESP32-S3 auto-reset sequence), leaving both low."""
    port.dtr = False
    port.rts = True
    time.sleep(0.05)
    port.dtr = True
    time.sleep(0.05)
    port.dtr = False
    port.rts = False


def stream(name, seconds, reset=False, out=sys.stdout):
    """Print the port's lines for `seconds`, reconnecting across resets. True if the port was ever opened."""
    deadline = time.monotonic() + seconds
    port = None
    connected = False
    reset_pending = reset
    try:
        while time.monotonic() < deadline:
            if port is None:
                try:
                    port = open_quiet(name)
                except (serial.SerialException, OSError):
                    time.sleep(0.3)
                    continue
                connected = True
                if reset_pending:
                    reset_pending = False
                    pulse_reset(port)
            try:
                raw = port.readline()
            except (serial.SerialException, OSError):
                try:
                    port.close()
                except (serial.SerialException, OSError):
                    pass
                port = None  # dropped (a reset): wait for it to come back
                continue
            if raw:
                out.write(raw.decode("utf-8", "replace"))
                out.flush()
    finally:
        if port is not None:
            port.close()
    return connected
