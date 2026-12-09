"""Read a few seconds from a USB serial port without pulsing DTR/RTS.

Usage: python tools/peek_port.py COM4 [seconds=5]
Reconnects if the port drops. Never resets the board.
"""
import sys

from serialutil import stream

if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit("usage: peek_port.py PORT [seconds]")
    ok = stream(sys.argv[1], float(sys.argv[2]) if len(sys.argv) > 2 else 5)
    if not ok:
        print("Could not open %s." % sys.argv[1], file=sys.stderr)
    sys.exit(0 if ok else 1)
