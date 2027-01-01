"""Local stand-in for the future home computer.

Serves the remote page and talks to the Heltec over USB. The Heltec forwards
commands to the Waveshare on ESP-NOW. Bind is localhost and Tailscale only.

What the page sees (user decision 2026-11-29):
- Only complete, well-formed STATUS lines count. A torn or garbled line is dropped,
  never shown as a sensor going offline.
- Readings are published at most every NUMBERS_EVERY_S. Mode, outputs, valve,
  Auto Recharge, command replies, a confirmed sensor loss and a lost link are
  published at once.
- A sensor shows offline only after SENSOR_LOSS_S with no valid reading. Until
  then the last good value stays on the page. Ambient is a pair and clears
  immediately on invalid/legacy STATUS or disconnect, and on telemetry silence.
- The page waits for the next publish (long poll) instead of asking every second.
"""
import json
import math
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlparse

import serial
from serial.tools import list_ports

ROOT = Path(__file__).resolve().parents[1] / "web"
PORT = 8080
# USB serial number of the radio bridge Heltec = its MAC (REMOTE_BRIDGE_MAC in include/config.h).
# Only this port is ever opened: opening the controller or sensor node port can reset that board.
BRIDGE_SERIAL = "10:BD:A3:5A:7C:94"
RECONNECT_S = 2.0
NUMBERS_EVERY_S = 10.0  # readings published at most this often
SENSOR_LOSS_S = 15.0    # no valid reading this long = the sensor is shown offline
LINK_LOST_S = 25.0      # no clean STATUS this long = link lost (the controller sends every 2-10 s)
LONG_POLL_S = 25.0      # a page request waits this long for news, then gets the current state
ACK_WAIT_S = 3.0        # wait this long for the controller to acknowledge a command
STOP_TRIES = 3          # the Heltec broadcasts commands (no radio retry); STOP is resent, a repeat is harmless

STATUS_FLAGS = ("running", "relays", "toValid", "fromValid", "chamberValid", "valve",
                "autoRecharge", "engineHeat", "engineHeatOn", "pump", "heat", "fan")
STATUS_NUMBERS = ("toRh", "fromRh", "chamberF", "chipC")
EVENT_KEYS = ("mode", "running", "relays", "valve", "autoRecharge", "engineHeat", "engineHeatOn", "pump", "heat", "fan")
SENSORS = (("toValid", "toRh"), ("fromValid", "fromRh"), ("chamberValid", "chamberF"))

AMBIENT_KEYS = {"ambientValid", "ambientC", "ambientRh"}
CORRECTED_KEYS = {"toAtAmbientCenti", "fromAtAmbientCenti"}
NO_AMBIENT = {"ambientValid": False, "ambientC": None, "ambientRh": None,
              "toAtAmbient": None, "fromAtAmbient": None}

# The published state: what the page gets. Guarded by status_lock.
status = {
    **NO_AMBIENT,
    "connected": False,
    "radio": False,
    "mode": "Waiting for radio",
    "running": False,
    "relays": False,
    "valve": False,
    "autoRecharge": False,
    "engineHeat": False,
    "engineHeatOn": False,
    "toValid": False,
    "fromValid": False,
    "chamberValid": False,
    "toRh": None,
    "fromRh": None,
    "chamberF": None,
    "chipC": None,
    "pump": False,
    "heat": False,
    "fan": False,
    "lastReply": "No command has been sent.",
    "accepted": None,
    "linkNote": "Waiting for the radio bridge Heltec.",
}
status_lock = threading.Condition()
port_lock = threading.Lock()
link = None
next_seq = 1
version = 0
last_status_at = None    # time.monotonic() of the last clean STATUS line
last_numbers_at = 0.0    # when readings were last published
dropped_lines = 0
latest = {}              # last clean STATUS, not yet published
sensor_good_at = {}      # valid key -> time of its last valid reading


def publish():
    """Caller holds status_lock."""
    global version
    version += 1
    status_lock.notify_all()


def parse_status(line):
    """Fields of a complete STATUS line, or None if it is torn or garbled."""
    if not line.startswith("STATUS mode="):
        return None
    cut = line.find(" running=")
    if cut < 0:
        return None
    fields = {"mode": line[len("STATUS mode="):cut]}
    for part in line[cut + 1:].split(" "):
        key, sep, value = part.partition("=")
        if not sep or key in fields:
            return None
        fields[key] = value
    base = {"mode", *STATUS_FLAGS, *STATUS_NUMBERS}
    if set(fields) == base:
        fields.update(NO_AMBIENT)  # Legacy Heltec, even immediately after an upgrade/rollback.
    elif set(fields) in (base | AMBIENT_KEYS, base | AMBIENT_KEYS | CORRECTED_KEYS):
        if fields["ambientValid"] not in ("0", "1"):
            return None
        if fields["ambientValid"] == "1":
            try:
                temp, rh = float(fields["ambientC"]), float(fields["ambientRh"])
            except ValueError:
                temp = rh = math.nan
            if math.isfinite(temp) and 0 <= rh <= 100:
                fields.update(ambientValid=True, ambientC=temp, ambientRh=rh)
            else:
                fields.update(NO_AMBIENT)
        else:
            fields.update(NO_AMBIENT)
    else:
        return None
    for key in STATUS_FLAGS:
        if fields[key] not in ("0", "1"):
            return None
        fields[key] = fields[key] == "1"
    for key in STATUS_NUMBERS:
        if fields[key] == "-":
            fields[key] = None
            continue
        try:
            fields[key] = float(fields[key])
        except ValueError:
            return None
    # A sensor flagged valid must carry a value.
    for valid_key, number_key in SENSORS:
        if fields[valid_key] and fields[number_key] is None:
            return None
    for side in ("to", "from"):
        key = side + "AtAmbient"
        try:
            centi = int(fields.pop(key + "Centi", "-1"))
        except ValueError:
            return None
        if not -1 <= centi <= 10001:
            return None
        fields[key] = centi / 100 if centi >= 0 and fields["ambientValid"] and fields[side + "Valid"] else None
    return fields


def apply_status(fields):
    global last_status_at, last_numbers_at
    now = time.monotonic()
    with status_lock:
        last_status_at = now
        latest.update(fields)
        # Ambient-only changes wake long polls even inside the legacy throttle.
        ambient_changed = any(status[key] != fields[key] for key in NO_AMBIENT)
        for key in NO_AMBIENT:
            status[key] = fields[key]
        event = not status["connected"]
        for key in EVENT_KEYS:
            if status[key] != fields[key]:
                event = True
        for valid_key, number_key in SENSORS:
            if fields[valid_key]:
                sensor_good_at[valid_key] = now
                if not status[valid_key]:
                    event = True  # back online
            elif status[valid_key] and now - sensor_good_at.get(valid_key, now) >= SENSOR_LOSS_S:
                event = True      # confirmed loss
        if not event and now - last_numbers_at < NUMBERS_EVERY_S:
            if ambient_changed:
                publish()
            return
        last_numbers_at = now
        status["connected"] = True
        status["radio"] = True
        status["linkNote"] = ""
        for key in EVENT_KEYS:
            status[key] = latest[key]
        status["chipC"] = latest["chipC"]
        for valid_key, number_key in SENSORS:
            good_at = sensor_good_at.get(valid_key)
            online = good_at is not None and now - good_at < SENSOR_LOSS_S
            status[valid_key] = online
            if latest[valid_key]:
                status[number_key] = latest[number_key]
            elif not online:
                status[number_key] = None
            # else: a short gap, keep the last good value
        publish()


def apply_ack(fields):
    with status_lock:
        status["accepted"] = fields.get("accepted") == "1"
        status["ackSeq"] = int(fields.get("seq", "0"))
        status["lastReply"] = fields.get("text", "No reply text.")
        publish()


def parse_line(line):
    global dropped_lines
    if line.startswith("STATUS "):
        fields = parse_status(line)
        if fields is None:
            dropped_lines += 1
            return
        apply_status(fields)
    elif line.startswith("ACK "):
        fields = {}
        text_at = line.find(" text=")
        head = line[4:text_at] if text_at >= 0 else line[4:]
        for part in head.split():
            if "=" in part:
                key, value = part.split("=", 1)
                fields[key] = value
        fields["text"] = line[text_at + 6:] if text_at >= 0 else ""
        apply_ack(fields)


def expire_status():
    """Caller holds status_lock. Never let an ACK refresh a sensor reading."""
    if not status["connected"] or last_status_at is None:
        return
    age = time.monotonic() - last_status_at
    if age >= LINK_LOST_S:
        status.update(NO_AMBIENT)
        status["connected"] = False
        status["linkNote"] = "No status from the controller for %d s." % round(age)
        publish()
    elif age >= SENSOR_LOSS_S and status["ambientValid"]:
        status.update(NO_AMBIENT)
        publish()


def watch_link():
    while True:
        time.sleep(1.0)
        with status_lock:
            expire_status()


def drop_link(reason):
    global link
    with port_lock:
        if link is not None:
            try:
                link.close()
            except serial.SerialException:
                pass
            link = None
            print(f"Heltec link lost ({reason}). Waiting for it to come back...")
    with status_lock:
        status.update(NO_AMBIENT)
        status["connected"] = False
        status["linkNote"] = "The radio bridge Heltec is unplugged from the bridge computer."
        publish()


def reader():
    global link
    while True:
        with port_lock:
            current = link
        if current is None:
            found = find_heltec()
            if found is None:
                time.sleep(RECONNECT_S)
                continue
            with port_lock:
                link = found
            current = found
        try:
            raw = current.readline()
        except (serial.SerialException, OSError) as error:
            drop_link(error)
            time.sleep(RECONNECT_S)
            continue
        if not raw:
            continue
        try:
            parse_line(raw.decode("utf-8", errors="replace").strip())
        except (ValueError, KeyError):
            continue


def find_heltec():
    for item in list_ports.comports():
        if (item.serial_number or "").upper() != BRIDGE_SERIAL:
            continue
        try:
            port = serial.Serial(item.device, 115200, timeout=0.3)
        except serial.SerialException as error:
            print(f"Heltec on {item.device} could not be opened: {error}")
            return None
        print(f"Heltec link on {item.device}")
        return port
    return None


def send_command(name, on_min, off_hr, target, auto_recharge):
    tries = STOP_TRIES if name in ("STOP", "HEATOFF") else 1
    for attempt in range(1, tries + 1):
        result = send_once(name, on_min, off_hr, target, auto_recharge)
        if result["ok"] or result.get("final"):
            break
        print(f"No acknowledgement for {name} (try {attempt} of {tries})")
    result.pop("final", None)
    if not result["ok"]:
        # Never leave an older reply on the page as if it answered this command.
        with status_lock:
            status["accepted"] = False
            status["lastReply"] = f"{name}: {result['text']} Check the mode before trying again."
            publish()
    return result


def send_once(name, on_min, off_hr, target, auto_recharge):
    global next_seq
    with port_lock:
        if link is None:
            return {"ok": False, "final": True, "accepted": False, "text": "Heltec serial port is not open."}
        seq = next_seq
        next_seq += 1
        try:
            link.write(f"CMD {seq} {name} {on_min} {off_hr} {target} {auto_recharge}\n".encode("ascii"))
        except (serial.SerialException, OSError):
            return {"ok": False, "final": True, "accepted": False, "text": "Heltec serial port failed. Reconnecting."}
    with status_lock:
        if status_lock.wait_for(lambda: status.get("ackSeq") == seq, timeout=ACK_WAIT_S):
            return {"ok": True, "accepted": status["accepted"], "text": status["lastReply"]}
    return {"ok": False, "accepted": False, "text": "No acknowledgement from the Waveshare."}


def _inside(path, folder):
    try:
        path.relative_to(folder)
        return True
    except ValueError:
        return False


def resolve_request_file(root, url_path):
    """The file to serve for a request path, or None.

    Nothing outside `root` is ever served, except .csv files in root's parent folder (the history page asks for
    /hangar.csv). The check is on the resolved path, so "..", backslashes, absolute paths and a sibling folder
    that merely starts with the same name ("web2") are all refused.
    """
    relative = url_path.lstrip("/")
    try:
        root = root.resolve()
        candidate = (root / relative).resolve()
        if _inside(candidate, root) and candidate.is_file():
            return candidate
        parent = root.parent
        candidate = (parent / relative).resolve()
        if candidate.suffix == ".csv" and _inside(candidate, parent) and candidate.is_file():
            return candidate
    except (ValueError, OSError):  # a NUL byte or an invalid name
        pass
    return None


class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        return

    def send_json(self, payload, code=200):
        body = json.dumps(payload).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        url = urlparse(self.path)
        path = url.path
        if path == "/api/status":
            try:
                since = int(parse_qs(url.query).get("since", ["-1"])[0])
            except ValueError:
                since = -1
            with status_lock:
                expire_status()
                # Wait only while the page is up to date. A page ahead of us (bridge restarted) gets an answer now.
                if since == version:
                    status_lock.wait_for(lambda: version != since, timeout=LONG_POLL_S)
                expire_status()
                snapshot = dict(status)
                snapshot["version"] = version
                snapshot["droppedLines"] = dropped_lines
            self.send_json(snapshot)
            return
        if path == "/":
            path = "/index.html"
        file_path = resolve_request_file(ROOT, path)
        if file_path is None:
            self.send_error(404)
            return
        kind = "text/html" if file_path.suffix == ".html" else "text/csv" if file_path.suffix == ".csv" else "text/plain"
        body = file_path.read_bytes()
        self.send_response(200)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        if urlparse(self.path).path != "/api/command":
            self.send_error(404)
            return
        length = int(self.headers.get("Content-Length", "0"))
        try:
            payload = json.loads(self.rfile.read(length) or b"{}")
        except json.JSONDecodeError:
            self.send_json({"ok": False, "text": "Bad request."}, 400)
            return
        names = {
            "purge": "PURGE",
            "manual": "MANUAL",
            "auto": "AUTO",
            "stop": "STOP",
            "heaton": "HEATON",
            "heatoff": "HEATOFF",
        }
        if payload.get("command") == "recharge":
            self.send_json({"ok": False, "accepted": False,
                            "text": "Recharge must be started at the unit, after its safety check."})
            return
        name = names.get(payload.get("command"))
        if name is None:
            self.send_json({"ok": False, "accepted": False, "text": "Unknown command."}, 400)
            return
        result = send_command(
            name,
            int(payload.get("dryerOnMinutes", 3)),
            int(payload.get("dryerOffHours", 1)),
            int(payload.get("dryerTargetRH", 20)),
            0,  # Auto Recharge is set only at the unit; the controller ignores this field
        )
        self.send_json(result)


def tailscale_ip():
    exe = Path(r"C:\Program Files\Tailscale\tailscale.exe")
    if not exe.is_file():
        return None
    import subprocess
    try:
        result = subprocess.run([str(exe), "ip", "-4"], capture_output=True, text=True, timeout=5)
    except (OSError, subprocess.TimeoutExpired):
        return None
    address = result.stdout.strip().splitlines()
    if result.returncode != 0 or not address or not address[0].startswith("100."):
        return None
    return address[0]


def serve(host):
    try:
        server = ThreadingHTTPServer((host, PORT), Handler)
    except OSError as error:
        print(f"Could not listen on {host}:{PORT}: {error}")
        return
    server.daemon_threads = True
    print(f"Open http://{host}:{PORT}/")
    server.serve_forever()


def main():
    print(f"Looking for the radio bridge Heltec (USB serial {BRIDGE_SERIAL})...")
    if not any((item.serial_number or "").upper() == BRIDGE_SERIAL for item in list_ports.comports()):
        print("Heltec not plugged in. The page opens now and the link connects when it appears.")
    threading.Thread(target=reader, daemon=True).start()
    threading.Thread(target=watch_link, daemon=True).start()
    private = tailscale_ip()
    if private:
        threading.Thread(target=serve, args=("127.0.0.1",), daemon=True).start()
        print("Phone URL uses the Tailscale address only. Do not forward this port on the router.")
        serve(private)
    else:
        print("Tailscale is not logged in. Listening on this computer only.")
        serve("127.0.0.1")


if __name__ == "__main__":
    main()

