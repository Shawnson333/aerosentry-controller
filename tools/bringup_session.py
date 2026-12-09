"""Scripted session with the 8DI-8RO bring-up firmware: reset, capture the boot banner, send commands, save the log.

Usage: python tools/bringup_session.py --port COM11 --out captures/bringup.txt [--cmd "scan" --cmd "sweep@20" ...]
A command "text@N" waits N seconds after sending (default 3); this form always works. The older "text:N" is still
read for single-word commands ("sweep:20") and for a time argument followed by a wait ("settime 2026-12-04
12:30:00:3"). Any other colon belongs to the command: "time 12:30" and "settime 2026-12-04 12:30:00" are sent
whole with the default wait. Opening the port never resets the board; --reset does.
"""
import argparse
import re
import sys
import time
from datetime import datetime

import serial

DEFAULT_WAIT_S = 3.0
RECONNECT_S = 10.0
_NUMBER = r"\d+(?:\.\d+)?"
_TIME_THEN_WAIT = re.compile(r"(.*\d{1,2}:\d\d:\d\d):(%s)" % _NUMBER)


def _number(text):
    return float(text) if re.fullmatch(_NUMBER, text.strip()) else None


def split_command(item, default=DEFAULT_WAIT_S):
    """'text@N', 'text:N' or 'text' -> (text, wait seconds). See the module docstring for the rules."""
    text, at, wait = item.rpartition("@")
    if at and text.strip() and _number(wait) is not None:
        return text.strip(), float(wait)
    m = _TIME_THEN_WAIT.fullmatch(item)
    if m:
        return m.group(1).strip(), float(m.group(2))
    text, colon, wait = item.rpartition(":")
    if colon and text.strip() and " " not in text.strip() and _number(wait) is not None:
        return text.strip(), float(wait)
    return item.strip(), default


class Session:
    def __init__(self, port_name, out):
        self.out = out
        self.buffer = b""
        self.port = serial.Serial()
        self.port.port = port_name
        self.port.baudrate = 115200
        self.port.timeout = 0.2
        self.port.dtr = False
        self.port.rts = False
        self.lost = False

    def emit(self, text):
        self.out.write("%s %s\n" % (datetime.now().strftime("%H:%M:%S.%f")[:-3], text))
        self.out.flush()

    def read_for(self, seconds):
        end = time.monotonic() + seconds
        while time.monotonic() < end and not self.lost:
            try:
                data = self.port.read(512)
            except (serial.SerialException, OSError):
                self.emit("[serial lost]")
                self.lost = True
                return
            if data:
                self.buffer += data
                while b"\n" in self.buffer:
                    line, self.buffer = self.buffer.split(b"\n", 1)
                    self.emit(line.decode("utf-8", "replace").rstrip("\r"))

    def reset_and_reconnect(self):
        self.port.rts = True
        time.sleep(0.1)
        self.port.rts = False
        self.emit("[reset pulsed]")
        self.port.close()  # native USB drops on reset; reopen until the board is back
        deadline = time.monotonic() + RECONNECT_S
        while time.monotonic() < deadline:
            time.sleep(0.3)
            try:
                self.port.open()
                self.emit("[serial reconnected]")
                return True
            except (serial.SerialException, OSError):
                continue
        self.emit("[serial did not come back after the reset: giving up]")
        return False

    def send(self, text):
        self.emit("[send] " + text)
        try:
            self.port.write((text + "\n").encode("ascii"))
        except (serial.SerialException, OSError, UnicodeEncodeError) as error:
            self.emit("[command not sent: %s]" % error)
            self.lost = True


def main(argv=None):
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--reset", action="store_true")
    parser.add_argument("--boot-wait", type=float, default=12.0)
    parser.add_argument("--cmd", action="append", default=[])
    args = parser.parse_args(argv)
    commands = [split_command(item) for item in args.cmd]
    with open(args.out, "w", encoding="utf-8") as out:
        session = Session(args.port, out)
        try:
            session.port.open()
        except (serial.SerialException, OSError) as error:
            session.emit("[could not open %s: %s]" % (args.port, error))
            return 1
        session.emit("[serial connected]")
        if args.reset and not session.reset_and_reconnect():
            return 1
        session.read_for(args.boot_wait)
        for text, wait_s in commands:
            if session.lost:
                break
            session.send(text)
            session.read_for(wait_s)
        session.emit("[done]" if not session.lost else "[ended early: serial lost]")
        try:
            session.port.close()
        except (serial.SerialException, OSError):
            pass
        return 1 if session.lost else 0


if __name__ == "__main__":
    sys.exit(main())
