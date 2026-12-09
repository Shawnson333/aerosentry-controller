"""Pulse DTR/RTS to reset an ESP32-S3, then print the boot log.

Usage: python tools/reset_and_peek.py COM4 [seconds=8]
The native-USB port drops on the reset; this reconnects and keeps printing. This script RESETS the board:
run it only when a reset is wanted.
"""
import sys

from serialutil import stream

if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit("usage: reset_and_peek.py PORT [seconds]")
    ok = stream(sys.argv[1], float(sys.argv[2]) if len(sys.argv) > 2 else 8, reset=True)
    if not ok:
        print("Could not open %s." % sys.argv[1], file=sys.stderr)
    sys.exit(0 if ok else 1)
