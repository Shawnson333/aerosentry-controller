"""Scripted session with the 8DI-8RO bring-up firmware: reset, capture the boot banner, send commands, save the log.

Usage: python tools/bringup_session.py --port COM11 --out captures/bringup.txt [--cmd "scan" --cmd "sweep:20" ...]
A command "text:N" waits N seconds after sending (default 3). Opening the port never resets the board; --reset does.
"""
import argparse
import time
from datetime import datetime
import serial

parser = argparse.ArgumentParser()
parser.add_argument("--port", required=True)
parser.add_argument("--out", required=True)
parser.add_argument("--reset", action="store_true")
parser.add_argument("--boot-wait", type=float, default=12.0)
parser.add_argument("--cmd", action="append", default=[])
args = parser.parse_args()

out = open(args.out, "w", encoding="utf-8")


def stamp():
    return datetime.now().strftime("%H:%M:%S.%f")[:-3]


def emit(text):
    out.write(f"{stamp()} {text}\n")
    out.flush()


port = serial.Serial()
port.port = args.port
port.baudrate = 115200
port.timeout = 0.2
port.dtr = False
port.rts = False
port.open()
emit("[serial connected]")
if args.reset:
    port.rts = True
    time.sleep(0.1)
    port.rts = False
    emit("[reset pulsed]")
    # Native USB drops on reset; reopen until the board is back.
    port.close()
    deadline = time.monotonic() + 10
    while time.monotonic() < deadline:
        time.sleep(0.3)
        try:
            port.open()
            emit("[serial reconnected]")
            break
        except (serial.SerialException, OSError):
            continue

buffer = b""


def read_for(seconds):
    global buffer
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        try:
            data = port.read(512)
        except (serial.SerialException, OSError):
            emit("[serial lost]")
            return
        if data:
            buffer += data
            while b"\n" in buffer:
                line, buffer = buffer.split(b"\n", 1)
                emit(line.decode("utf-8", "replace").rstrip("\r"))


read_for(args.boot_wait)
for item in args.cmd:
    text, _, wait = item.rpartition(":")
    try:
        wait_s = float(wait)
    except ValueError:  # no ":N" suffix (or a colon inside the command, e.g. a time)
        text, wait_s = item, 3.0
    if not text:
        text, wait_s = item, 3.0
    emit(f"[send] {text}")
    port.write((text + "\n").encode("ascii"))
    read_for(wait_s)
emit("[done]")
port.close()
