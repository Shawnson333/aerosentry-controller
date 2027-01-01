"""Tests for the pure functions in tools/ (log time windows, spike finder, moisture table, command waits, bridge paths).

Run: python tools/test_tools.py        (uses only the standard library, plus pyserial for the bridge import)
Needs no board and opens no serial port.
"""
import json
import threading
from http.client import HTTPConnection
from unittest.mock import patch
import math
import os
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import bringup_session  # noqa: E402
import find_pressure_spikes  # noqa: E402
import logtime  # noqa: E402
import recharge_moisture  # noqa: E402
import remote_bridge  # noqa: E402


class AmbientBridgeTests(unittest.TestCase):
    legacy = ("STATUS mode=Dryer Manual running=1 relays=1 toValid=1 fromValid=1 chamberValid=1 valve=1 "
              "autoRecharge=0 engineHeat=0 engineHeatOn=0 toRh=10.00 fromRh=22.22 chamberF=72.0 "
              "chipC=37.1 pump=1 heat=0 fan=0")
    valid = legacy + " ambientValid=1 ambientC=21.0 ambientRh=35.00"

    def setUp(self):
        b = remote_bridge
        state = patch.multiple(b, status=dict(b.status), latest={}, sensor_good_at={}, last_status_at=None,
                               last_numbers_at=0.0, version=0, dropped_lines=0, link=None)
        state.start()
        self.addCleanup(state.stop)

    def check_pair(self, data, temp=None, rh=None):
        self.assertIs(data["ambientValid"], temp is not None)
        self.assertEqual((data["ambientC"], data["ambientRh"]), (temp, rh))

    def test_serial_formats(self):
        parse = remote_bridge.parse_status
        self.check_pair(parse(self.valid), 21.0, 35.0)
        self.check_pair(parse(self.legacy))
        self.check_pair(parse(self.legacy + " ambientValid=0 ambientC=- ambientRh=-"))
        for temp, rh in [(-0.1, 0), (-12.5, 100), (0, 50)]:
            self.check_pair(parse(self.legacy + f" ambientValid=1 ambientC={temp} ambientRh={rh}"), temp, rh)
        for temp, rh in [("nan", 50), ("-inf", 40), ("-", 0), (0, 101), (21, -1), (21, "NaN")]:
            self.check_pair(parse(self.legacy + f" ambientValid=1 ambientC={temp} ambientRh={rh}"))
        self.assertIsNone(parse(self.legacy + " ambientValid=1"))
        self.assertIsNone(parse(self.valid + " ambientRh=42"))
        self.assertIsNone(parse(self.valid + " extra=1"))

    def test_corrected_rh_and_rollback(self):
        b = remote_bridge
        line = self.valid + " toAtAmbientCenti=10001 fromAtAmbientCenti=1340"
        b.parse_line(line)
        self.assertEqual((b.status["toAtAmbient"], b.status["fromAtAmbient"]), (100.01, 13.4))
        self.assertEqual(b.status["toRh"], 10.0)
        self.assertIsNone(b.parse_status(line.replace("10001", "10002")))
        self.assertIsNone(b.parse_status(self.valid + " toAtAmbientCenti=42"))
        self.assertIsNone(b.parse_status(line.replace("toValid=1", "toValid=0"))["toAtAmbient"])
        self.assertIsNone(b.parse_status(line.replace("ambientValid=1", "ambientValid=0"))["fromAtAmbient"])
        version = b.version
        b.parse_line(self.valid)
        self.assertGreater(b.version, version)
        self.assertIsNone(b.status["fromAtAmbient"])

    def test_clear_recover_and_disconnect(self):
        b = remote_bridge
        for line in [self.legacy, self.legacy + " ambientValid=0 ambientC=21 ambientRh=35"]:
            b.parse_line(self.valid)
            self.check_pair(b.status, 21.0, 35.0)
            version = b.version
            b.parse_line(line)
            self.check_pair(b.status)
            self.assertGreater(b.version, version)
            self.assertTrue(b.status["connected"])
            self.assertEqual(b.status["chipC"], 37.1)
        b.parse_line(self.valid)
        b.drop_link("offline test")
        self.check_pair(b.status)
        self.assertFalse(b.status["connected"])

    def test_http_and_long_poll(self):
        b = remote_bridge
        b.parse_line(self.valid)
        server = b.ThreadingHTTPServer(("127.0.0.1", 0), b.Handler)
        self.addCleanup(server.server_close)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        self.addCleanup(thread.join, 2)
        self.addCleanup(server.shutdown)
        conn = HTTPConnection(*server.server_address, timeout=3)
        self.addCleanup(conn.close)

        def read():
            res = conn.getresponse()
            self.assertEqual(res.status, 200)
            return json.loads(res.read())

        conn.request("GET", "/api/status")
        snap = read()
        self.check_pair(snap, 21.0, 35.0)
        for line, temp, rh in [(self.valid.replace("21.0", "-0.1"), -0.1, 35.0),
                               (self.legacy, None, None), (self.valid, 21.0, 35.0)]:
            entered = threading.Event()
            original = b.status_lock.wait_for

            def wait(*args, **kwargs):
                entered.set()
                return original(*args, **kwargs)

            with patch.object(b.status_lock, "wait_for", wait):
                conn.request("GET", "/api/status?since=%s" % snap["version"])
                self.assertTrue(entered.wait(2))
                b.parse_line(line)
                updated = read()
            self.assertGreater(updated["version"], snap["version"])
            self.check_pair(updated, temp, rh)
            self.assertEqual(updated["mode"], "Dryer Manual")
            snap = updated
        b.last_status_at -= b.SENSOR_LOSS_S
        conn.request("GET", "/api/status")
        self.check_pair(read())
        self.assertTrue(b.status["connected"])
        b.last_status_at -= b.LINK_LOST_S
        conn.request("GET", "/api/status")
        lost = read()
        self.check_pair(lost)
        self.assertFalse(lost["connected"])


class LogTimeTests(unittest.TestCase):
    def test_clock_counts_midnights(self):
        clock = logtime.LogClock()
        self.assertEqual(clock.feed(86390.0), 86390.0)
        self.assertEqual(clock.feed(5.0), 86405.0)
        self.assertEqual(clock.feed(80000.0), 86400.0 + 80000.0)  # still the second day
        self.assertEqual(clock.day, 1)

    def test_small_step_back_is_not_a_new_day(self):
        clock = logtime.LogClock()
        clock.feed(1000.0)
        self.assertEqual(clock.feed(999.0), 999.0)

    def test_parse_clock(self):
        self.assertEqual(logtime.parse_clock("08"), (28800.0, 3600.0))
        self.assertEqual(logtime.parse_clock("08:30"), (30600.0, 60.0))
        self.assertEqual(logtime.parse_clock("23:59:59.5"), (86399.5, 1.0))
        for bad in ("24:00", "08:61", "x", "1:2:3:4", ""):
            with self.assertRaises(ValueError, msg=bad):
                logtime.parse_clock(bad)

    def test_window_across_midnight(self):
        window = logtime.Window("23:30", "00:30")
        day = logtime.DAY
        inside = [84600.0, 86399.0, day + 100.0, day + 1800.0, day + 1859.0]
        outside = [82800.0, day + 1860.0]
        self.assertTrue(window.contains(82800.0) is False)  # first line fixes the window: 23:00 is before 23:30
        for t in inside:
            self.assertTrue(window.contains(t), t)
        for t in outside:
            self.assertFalse(window.contains(t), t)

    def test_window_start_before_the_capture_does_not_cut_it(self):
        window = logtime.Window(start="06:00")                 # the capture starts 08:06
        self.assertTrue(window.contains(29160.0))
        self.assertTrue(window.contains(logtime.DAY + 21000.0))

    def test_window_start_later_cuts_the_beginning(self):
        window = logtime.Window(start="10:00")
        self.assertFalse(window.contains(29160.0))
        self.assertTrue(window.contains(36000.0))

    def test_end_only_stops_at_the_end_of_that_minute(self):
        window = logtime.Window(end="10:00")
        self.assertTrue(window.contains(29160.0))
        self.assertTrue(window.contains(36059.0))
        self.assertFalse(window.contains(36060.0))

    def test_start_inside_the_first_minute_keeps_the_capture(self):
        window = logtime.Window("23:59:00", "00:05")
        self.assertTrue(window.contains(86398.0))
        self.assertTrue(window.contains(logtime.DAY + 200.0))
        self.assertFalse(window.contains(logtime.DAY + 360.0))

    def test_open_window_contains_everything(self):
        window = logtime.Window()
        self.assertTrue(window.contains(0.0) and window.contains(10 * logtime.DAY))


def packet(stamp, seq, pressure, flags="0x0F", valve=250):
    return ("%s 123456 ms ESP-NOW seq %d flags %s chamber 70.0F age 100 ms valve %d mV press %d"
            % (stamp, seq, flags, valve, pressure))


class SpikeTests(unittest.TestCase):
    def test_single_spike_found_with_the_switch_before_it(self):
        lines = [packet("12:00:%02d.100" % i, i, 4700000) for i in range(3)]
        lines.append("12:00:03.000 Pump ON")
        lines.append(packet("12:00:03.064", 3, 6000000))
        lines += [packet("12:00:%02d.100" % (4 + i), 4 + i, 4700000) for i in range(3)]
        spikes, count, invalid = find_pressure_spikes.find_spikes(lines)
        self.assertEqual((len(spikes), count, invalid), (1, 7, 0))
        self.assertEqual(spikes[0]["pressure"], 6000000)
        self.assertTrue(spikes[0]["recent"] and spikes[0]["recent"][0].startswith("Pump ON"))

    def test_invalid_pressure_is_not_a_spike(self):
        # "press 0" with the pressure flag clear is the node's invalid marker. It used to read as a spike.
        lines = [packet("12:00:00", 0, 4700000), packet("12:00:01", 1, 0, flags="0x07"),
                 packet("12:00:02", 2, 4700000)]
        spikes, count, invalid = find_pressure_spikes.find_spikes(lines)
        self.assertEqual((len(spikes), count, invalid), (0, 2, 1))

    def test_press_zero_without_flags_is_invalid(self):
        lines = ["12:00:00 1 ms ESP-NOW seq 0 valve 0 mV press 4700000",
                 "12:00:01 2 ms ESP-NOW seq 1 valve 0 mV press 0",
                 "12:00:02 3 ms ESP-NOW seq 2 valve 0 mV press 4700000"]
        spikes, count, invalid = find_pressure_spikes.find_spikes(lines)
        self.assertEqual((len(spikes), count, invalid), (0, 2, 1))

    def test_whole_second_stamps_are_read(self):  # watch_pressure.py used to write HH:MM:SS only
        lines = [packet("12:00:00", 0, 4700000), packet("12:00:01", 1, 9000000), packet("12:00:02", 2, 4700000)]
        spikes, count, _ = find_pressure_spikes.find_spikes(lines)
        self.assertEqual((len(spikes), count), (1, 3))

    def test_from_filter_keeps_lines_after_midnight(self):
        lines = [packet("23:59:58.0", 0, 4700000), packet("23:59:59.0", 1, 4700000),
                 packet("00:00:00.5", 2, 4700000), packet("00:00:01.5", 3, 9000000),
                 packet("00:00:02.5", 4, 4700000), packet("00:00:03.5", 5, 4700000)]
        spikes, count, _ = find_pressure_spikes.find_spikes(lines, start="23:59:00")
        self.assertEqual((len(spikes), count), (1, 6))
        self.assertEqual(spikes[0]["stamp"], "00:00:01.5")


def log(stamp, to_rh, from_rh, pump=1, to_f=125, from_f=70):
    return ("%s LOG 30s Recharge toRH=%.1f fromRH=%.1f toF=%d fromF=%d chamberF=240 pump=%d heat=1 fan=1 chipC=50"
            % (stamp, to_rh, from_rh, to_f, from_f, pump))


class MoistureTests(unittest.TestCase):
    def test_zero_rh_is_skipped_not_a_crash(self):
        lines = [log("10:00:00.0", 50.0, 20.0), log("10:00:30.0", 0.0, 20.0), log("10:01:00.0", 50.0, 0.0)]
        hours, skipped = recharge_moisture.moisture_rows(lines)
        self.assertEqual(skipped, 2)
        self.assertEqual(sum(len(rows) for rows in hours.values()), 1)
        self.assertTrue(math.isnan(recharge_moisture.dew_f(0.0)))

    def test_hours_after_midnight_are_kept_apart(self):
        lines = [log("23:30:00.0", 50.0, 20.0), log("00:30:00.0", 40.0, 20.0), log("00:31:00.0", 41.0, 20.0)]
        hours, skipped = recharge_moisture.moisture_rows(lines)
        self.assertEqual(skipped, 0)
        labels = [recharge_moisture.hour_label(h) for h in sorted(hours)]
        self.assertEqual(labels, ["23:00", "d2 00:00"])

    def test_pump_only(self):
        lines = [log("10:00:00.0", 50.0, 20.0, pump=1), log("10:00:30.0", 50.0, 20.0, pump=0)]
        hours, _ = recharge_moisture.moisture_rows(lines, pump_only=True)
        self.assertEqual(sum(len(rows) for rows in hours.values()), 1)

    def test_window_after_midnight(self):
        lines = [log("23:30:00.0", 50.0, 20.0), log("00:30:00.0", 40.0, 20.0)]
        hours, _ = recharge_moisture.moisture_rows(lines, start="00:00", end="01:00")
        self.assertEqual([recharge_moisture.hour_label(h) for h in hours], ["d2 00:00"])


class CommandWaitTests(unittest.TestCase):
    def check(self, item, expected):
        self.assertEqual(bringup_session.split_command(item), expected, item)

    def test_plain(self):
        self.check("scan", ("scan", 3.0))
        self.check("press 30", ("press 30", 3.0))

    def test_at_suffix_always_works(self):
        self.check("sweep@20", ("sweep", 20.0))
        self.check("press 30@40", ("press 30", 40.0))
        self.check("time 12:30@5", ("time 12:30", 5.0))

    def test_old_colon_suffix_for_single_words(self):
        self.check("sweep:20", ("sweep", 20.0))
        self.check("scan:1.5", ("scan", 1.5))

    def test_colons_in_arguments_belong_to_the_command(self):
        # These used to be sent as "time 12" and "settime 2026-12-04 12:30" and then wait 30 s / 0 s.
        self.check("time 12:30", ("time 12:30", 3.0))
        self.check("settime 2026-12-04 12:30:00", ("settime 2026-12-04 12:30:00", 3.0))

    def test_documented_explicit_wait_after_a_time_argument(self):
        self.check("settime 2026-12-04 12:30:00:3", ("settime 2026-12-04 12:30:00", 3.0))


class BridgePathTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        base = Path(self.tmp.name).resolve()
        self.project = base / "project"
        self.root = self.project / "web"
        (self.root).mkdir(parents=True)
        (self.project / "web2").mkdir()
        (self.root / "index.html").write_text("page")
        (self.project / "hangar.csv").write_text("a,b")
        (self.project / "notes.txt").write_text("not a csv")
        (self.project / "web2" / "secret.html").write_text("secret")
        self.outside = base / "outside.csv"
        self.outside.write_text("secret")

    def tearDown(self):
        self.tmp.cleanup()

    def get(self, path):
        return remote_bridge.resolve_request_file(self.root, path)

    def test_normal_files(self):
        self.assertEqual(self.get("/index.html"), self.root / "index.html")
        self.assertEqual(self.get("/hangar.csv"), self.project / "hangar.csv")

    def test_only_csv_from_the_parent(self):
        self.assertIsNone(self.get("/notes.txt"))

    def test_dot_dot_out_of_the_parent_is_refused(self):
        self.assertIsNone(self.get("/../outside.csv"))
        self.assertIsNone(self.get("/../../outside.csv"))

    def test_sibling_folder_with_the_same_prefix_is_refused(self):
        self.assertIsNone(self.get("/../web2/secret.html"))

    def test_backslash_and_absolute_paths_are_refused(self):
        self.assertIsNone(self.get("/..\\outside.csv"))
        self.assertIsNone(self.get("/" + str(self.outside)))
        self.assertIsNone(self.get(str(self.outside)))

    def test_bad_names_do_not_raise(self):
        self.assertIsNone(self.get("/a\0b"))
        self.assertIsNone(self.get(""))
        self.assertIsNone(self.get("/"))


if __name__ == "__main__":
    unittest.main(verbosity=1)
