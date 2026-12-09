"""Moisture content of the air in a recharge capture: vapour pressure and dew point at both probes, per hour.

RH alone depends on temperature. Vapour pressure (kPa) and dew point say how much water the air actually holds,
so the exhaust (To-Engine probe) can be compared with the incoming air (From-Engine probe).
Usage: python tools/recharge_moisture.py captures/<file>.txt [--from HH:MM] [--to HH:MM] [--pump-only]
--from/--to are clock times, so a capture that crosses midnight works (see logtime.Window: the first from-to
stretch that has not ended when the capture starts) and each hour is kept apart (a 24 h run is not folded onto
12 hours). LOG lines with an RH of 0 or below (a probe that was not reading) or above 100 are skipped and counted.
"""
import argparse
import math
import re
import sys

from logtime import DAY, LogClock, Window, stamp_seconds

LOG = re.compile(r" LOG \d+s Recharge toRH=([\d.]+) fromRH=([\d.]+) toF=(-?\d+) fromF=(-?\d+) "
                 r"chamberF=(-?\d+) pump=(\d)")


def vapour_kpa(rh, f):
    c = (f - 32) / 1.8
    return rh / 100.0 * 0.61094 * math.exp(17.625 * c / (c + 243.04))


def dew_f(kpa):
    if kpa <= 0:
        return float("nan")
    x = math.log(kpa / 0.61094)
    return (243.04 * x / (17.625 - x)) * 1.8 + 32


def moisture_rows(lines, start=None, end=None, pump_only=False):
    """Returns (hours, skipped): hours maps an absolute hour number to a list of
    (exhaust kPa, intake kPa, toRH, toF, fromRH, fromF)."""
    clock, window = LogClock(), Window(start, end)
    hours = {}
    skipped = 0
    for line in lines:
        seconds = stamp_seconds(line)
        if seconds is None:
            continue
        absolute = clock.feed(seconds)
        if not window.contains(absolute):
            continue
        m = LOG.search(line)
        if not m:
            continue
        if pump_only and m.group(6) != "1":
            continue
        to_rh, from_rh = float(m.group(1)), float(m.group(2))
        to_f, from_f = float(m.group(3)), float(m.group(4))
        if not (0.0 < to_rh <= 100.0 and 0.0 < from_rh <= 100.0):
            skipped += 1
            continue
        hours.setdefault(int(absolute // 3600), []).append(
            (vapour_kpa(to_rh, to_f), vapour_kpa(from_rh, from_f), to_rh, to_f, from_rh, from_f))
    return hours, skipped


def hour_label(hour):
    day, clock_hour = divmod(hour * 3600, int(DAY))
    text = "%02d:00" % (clock_hour // 3600)
    return text if day == 0 else "d%d %s" % (day + 1, text)


def main(argv=None):
    parser = argparse.ArgumentParser()
    parser.add_argument("file")
    parser.add_argument("--from", dest="start", default=None)
    parser.add_argument("--to", dest="end", default=None)
    parser.add_argument("--pump-only", action="store_true", help="only 30 s LOG lines taken with the pump running")
    args = parser.parse_args(argv)
    with open(args.file, encoding="utf-8", errors="replace") as f:
        hours, skipped = moisture_rows(f, args.start, args.end, args.pump_only)
    print("hour      n   exhaust RH@F    vap kPa dew F | intake RH@F    vap kPa dew F | exhaust/intake")
    for hour in sorted(hours):
        rows = hours[hour]
        n = len(rows)
        ev = sum(r[0] for r in rows) / n
        iv = sum(r[1] for r in rows) / n
        ratio = ev / iv if iv > 0 else float("nan")
        print(f"{hour_label(hour):<8} {n:3d}  {sum(r[2] for r in rows)/n:4.1f}% @{sum(r[3] for r in rows)/n:3.0f}F  "
              f"{ev:5.2f}  {dew_f(ev):4.0f}  | {sum(r[4] for r in rows)/n:4.1f}% @{sum(r[5] for r in rows)/n:3.0f}F  "
              f"{iv:5.2f}  {dew_f(iv):4.0f}  | {ratio:4.2f}")
    if skipped:
        print(f"{skipped} LOG lines skipped (RH of 0 or below, or above 100: a probe that was not reading)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
