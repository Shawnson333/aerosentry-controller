"""List single-reading vent pressure spikes in a controller capture and what switched just before each.

Usage: python tools/find_pressure_spikes.py captures/<file>.txt [--from HH:MM:SS] [--to HH:MM:SS] [--limit 300000]
A spike is one packet that differs from BOTH neighbours by more than the limit, while the neighbours agree.
Stamps may be HH:MM:SS or HH:MM:SS.mmm. --from/--to are clock times, so a
capture that crosses midnight works (see logtime.Window: the first from-to stretch that has not ended when the
capture starts). Packets whose pressure flag is clear (the node printed "press 0") are skipped.
"""
import argparse
import re
import sys

from logtime import LogClock, Window, stamp_seconds

PACKET = re.compile(r"ESP-NOW seq (\d+)(?: flags 0x([0-9A-Fa-f]+))?.*? valve (-?\d+) mV press (-?\d+)")
SWITCH = re.compile(r"^\S+ (Heater ON|Heater OFF|Pump ON|Pump OFF|Case fan ON|Case fan OFF)")
SENSOR_FLAG_PRESSURE_VALID = 0x08  # common/sensor_packet.h
SWITCH_WINDOW_S = 2.5


def find_spikes(lines, start=None, end=None, limit=300000):
    """Returns (spikes, valid packet count, skipped invalid packet count). A spike is a dict."""
    clock, window = LogClock(), Window(start, end)
    packets = []  # (absolute s, stamp text, seq, valve mV, pressure)
    switches = []
    invalid = 0
    for line in lines:
        seconds = stamp_seconds(line)
        if seconds is None:
            continue
        absolute = clock.feed(seconds)
        if not window.contains(absolute):
            continue
        m = PACKET.search(line)
        if m:
            pressure = int(m.group(4))
            valid = bool(int(m.group(2), 16) & SENSOR_FLAG_PRESSURE_VALID) if m.group(2) else pressure != 0
            if not valid:
                invalid += 1  # "press 0" is the node's invalid marker, not a reading
                continue
            packets.append((absolute, line.split(" ", 1)[0], int(m.group(1)), int(m.group(3)), pressure))
            continue
        m = SWITCH.match(line)
        if m:
            switches.append((absolute, m.group(1)))
    spikes = []
    for i in range(1, len(packets) - 1):
        when, stamp, seq, valve, pressure = packets[i]
        before, after = packets[i - 1][4], packets[i + 1][4]
        if abs(pressure - before) > limit and abs(pressure - after) > limit and abs(before - after) < limit:
            recent = ["%s %.2fs" % (name, when - t) for t, name in switches if 0 <= when - t <= SWITCH_WINDOW_S]
            spikes.append({"stamp": stamp, "seq": seq, "pressure": pressure, "before": before, "after": after,
                           "valve": valve, "valve_before": packets[i - 1][3], "valve_after": packets[i + 1][3],
                           "recent": recent})
    return spikes, len(packets), invalid


def main(argv=None):
    parser = argparse.ArgumentParser()
    parser.add_argument("file")
    parser.add_argument("--from", dest="start", default=None)
    parser.add_argument("--to", dest="end", default=None)
    parser.add_argument("--limit", type=int, default=300000)
    args = parser.parse_args(argv)
    with open(args.file, encoding="utf-8", errors="replace") as f:
        spikes, count, invalid = find_spikes(f, args.start, args.end, args.limit)
    for s in spikes:
        print(f"{s['stamp']} seq {s['seq']} press {s['pressure']} (neighbours {s['before']}, {s['after']}) "
              f"valve {s['valve']} mV (neighbours {s['valve_before']}, {s['valve_after']})"
              f" | switched within {SWITCH_WINDOW_S} s: {', '.join(s['recent']) or 'nothing'}")
    print(f"{len(spikes)} single-reading spikes in {count} packets ({invalid} invalid packets skipped)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
