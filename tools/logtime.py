"""Wall-clock stamps in captured logs: day rollover and --from/--to windows.

Captures are stamped HH:MM:SS or HH:MM:SS.mmm. A 24 h capture crosses midnight, so comparing the stamp text
(or the clock time alone) is wrong after 00:00. LogClock turns each stamp into seconds since the first stamp's
midnight; Window selects the part of the capture between two clock times.
"""
import math
import re

STAMP = re.compile(r"^(\d\d):(\d\d):(\d\d(?:\.\d+)?)(?=\s)")
DAY = 86400.0
ROLLOVER_BACK = 12 * 3600.0  # the clock going back by more than this means a new day


def stamp_seconds(line):
    """Seconds since midnight of the line's leading stamp, or None."""
    m = STAMP.match(line)
    if not m:
        return None
    return int(m.group(1)) * 3600 + int(m.group(2)) * 60 + float(m.group(3))


class LogClock:
    """Seconds since the first stamp's midnight, counting each midnight crossed."""

    def __init__(self):
        self._day = 0
        self._last = None

    def feed(self, seconds_of_day):
        if self._last is not None and seconds_of_day < self._last - ROLLOVER_BACK:
            self._day += 1
        self._last = seconds_of_day
        return self._day * DAY + seconds_of_day

    @property
    def day(self):
        return self._day


def parse_clock(text):
    """'HH', 'HH:MM' or 'HH:MM:SS[.f]' -> (seconds since midnight, span of the given precision in seconds)."""
    parts = text.strip().split(":")
    if not 1 <= len(parts) <= 3:
        raise ValueError("not a clock time: %r" % text)
    try:
        hours = int(parts[0])
        minutes = int(parts[1]) if len(parts) > 1 else 0
        seconds = float(parts[2]) if len(parts) > 2 else 0.0
    except ValueError:
        raise ValueError("not a clock time: %r" % text)
    if not (0 <= hours < 24 and 0 <= minutes < 60 and 0 <= seconds < 60):
        raise ValueError("not a clock time: %r" % text)
    span = {1: 3600.0, 2: 60.0, 3: 1.0}[len(parts)]
    return hours * 3600 + minutes * 60 + seconds, span


class Window:
    """The part of a capture from `start` to the end of the minute (or hour, or second) named by `end`.

    The window is the first stretch from `start` to `end` that has not already ended when the capture begins; it
    may run past midnight (start 23:30, end 00:30), and a stretch that only happens after midnight is found
    (start 00:00, end 01:00 on a capture that began at 23:30). With only `start` the window is open-ended, and a
    capture that began after `start` is not cut. With only `end` it stops at the first time the clock reads
    that. None = open on that side."""

    def __init__(self, start=None, end=None):
        self._start = parse_clock(start)[0] if start else None
        self._end = parse_clock(end) if end else None
        self._lo = None
        self._hi = None

    def _fix(self, first):
        self._lo, self._hi = -math.inf, math.inf
        if self._start is not None:
            self._lo = self._start
        if self._end is None:
            return
        end, span = self._end
        for day in range(400):
            lo = self._start + DAY * day if self._start is not None else -math.inf
            hi = end + span
            while (hi - span < lo) or (self._start is None and hi <= first):
                hi += DAY
            if hi > first:
                self._lo, self._hi = lo, hi
                return

    def contains(self, absolute):
        if self._lo is None:  # the first stamped line fixes the window
            self._fix(absolute)
        return self._lo <= absolute < self._hi
