"""List single-reading vent pressure spikes in a controller capture and what switched just before each.

Usage: python tools/find_pressure_spikes.py captures/<file>.txt [--from HH:MM:SS] [--limit 300000]
A spike is one packet that differs from BOTH neighbours by more than the limit, while the neighbours agree.
"""
import argparse
import re

parser = argparse.ArgumentParser()
parser.add_argument("file")
parser.add_argument("--from", dest="start", default="00:00:00")
parser.add_argument("--limit", type=int, default=300000)
args = parser.parse_args()

packet = re.compile(r"^(\d\d:\d\d:\d\d\.\d+) .*ESP-NOW seq (\d+) .*valve (\d+) mV press (-?\d+)")
switch = re.compile(r"^(\d\d:\d\d:\d\d\.\d+) (Heater ON|Heater OFF|Pump ON|Pump OFF|Case fan ON|Case fan OFF)")


def secs(stamp):
    h, m, s = stamp.split(":")
    return int(h) * 3600 + int(m) * 60 + float(s)


packets = []
switches = []
with open(args.file, encoding="utf-8", errors="replace") as f:
    for line in f:
        if line[:8] < args.start:
            continue
        m = packet.match(line)
        if m:
            packets.append((m.group(1), int(m.group(2)), int(m.group(3)), int(m.group(4))))
            continue
        m = switch.match(line)
        if m:
            switches.append((secs(m.group(1)), m.group(2)))

count = 0
for i in range(1, len(packets) - 1):
    t, seq, valve, p = packets[i]
    before, after = packets[i - 1][3], packets[i + 1][3]
    if abs(p - before) > args.limit and abs(p - after) > args.limit and abs(before - after) < args.limit:
        count += 1
        now = secs(t)
        recent = [f"{name} {now - when:.2f}s" for when, name in switches if 0 <= now - when <= 2.5]
        print(f"{t} seq {seq} press {p} (neighbours {before}, {after}) valve {valve} mV"
              f" (neighbours {packets[i - 1][2]}, {packets[i + 1][2]}) | switched within 2.5 s: {', '.join(recent) or 'nothing'}")
print(f"{count} single-reading spikes in {len(packets)} packets")
