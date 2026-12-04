"""Moisture content of the air in a recharge capture: vapour pressure and dew point at both probes, per hour.

RH alone depends on temperature. Vapour pressure (kPa) and dew point say how much water the air actually holds,
so the exhaust (To-Engine probe) can be compared with the incoming air (From-Engine probe).
Usage: python tools/recharge_moisture.py captures/<file>.txt [--from HH:MM] [--pump-only]
"""
import argparse
import math
import re

parser = argparse.ArgumentParser()
parser.add_argument("file")
parser.add_argument("--from", dest="start", default="00:00")
parser.add_argument("--to", dest="end", default="99:99")
parser.add_argument("--pump-only", action="store_true", help="only 30 s LOG lines taken with the pump running")
args = parser.parse_args()

log = re.compile(r"^(\d\d):(\d\d):\S+ LOG \d+s Recharge toRH=([\d.]+) fromRH=([\d.]+) toF=(-?\d+) fromF=(-?\d+) "
                 r"chamberF=(-?\d+) pump=(\d)")


def vapour_kpa(rh, f):
    c = (f - 32) / 1.8
    return rh / 100.0 * 0.61094 * math.exp(17.625 * c / (c + 243.04))


def dew_f(kpa):
    x = math.log(kpa / 0.61094)
    return (243.04 * x / (17.625 - x)) * 1.8 + 32


hours = {}
order = []
with open(args.file, encoding="utf-8", errors="replace") as f:
    for line in f:
        m = log.match(line)
        if not m or line[:5] < args.start or line[:5] > args.end:
            continue
        if args.pump_only and m.group(8) != "1":
            continue
        h = m.group(1)
        if h not in hours:
            hours[h] = []
            order.append(h)
        to_rh, from_rh = float(m.group(3)), float(m.group(4))
        to_f, from_f = float(m.group(5)), float(m.group(6))
        hours[h].append((vapour_kpa(to_rh, to_f), vapour_kpa(from_rh, from_f), to_rh, to_f, from_rh, from_f))

print("hour  n   exhaust RH@F    vap kPa dew F | intake RH@F    vap kPa dew F | exhaust/intake")
for h in order:
    rows = hours[h]
    n = len(rows)
    ev = sum(r[0] for r in rows) / n
    iv = sum(r[1] for r in rows) / n
    print(f"{h}:00 {n:3d}  {sum(r[2] for r in rows)/n:4.1f}% @{sum(r[3] for r in rows)/n:3.0f}F  "
          f"{ev:5.2f}  {dew_f(ev):4.0f}  | {sum(r[4] for r in rows)/n:4.1f}% @{sum(r[5] for r in rows)/n:3.0f}F  "
          f"{iv:5.2f}  {dew_f(iv):4.0f}  | {ev/iv:4.2f}")
