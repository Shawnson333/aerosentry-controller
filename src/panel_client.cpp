/* Panel side of the RS485 link. See include/panel_client.h. */

#include "panel_client.h"
#include "config.h"
#include <Arduino.h>
#include <math.h>
#include <string.h>
#include <time.h>

static const char* const NO_LINK = "No link to the controller";
static const char* const VERSION_BAD = "Controller firmware does not match the panel";

void PanelClient::begin(PanelWriteFn write, uint16_t firstCmdId) {
    _write = write;
    _reader.reset();
    _nextId = firstCmdId != 0 ? firstCmdId : 1;
    _lastPollMs = millis() - PANEL_POLL_MS;  // first request at the first update()
    _haveNetwork = _wifi = false;
    _requestMs = millis() - NETWORK_REPORT_MS;
    _everHeard = false;
    _status = {};
    _status.chipC = NAN;
    _status.toShownRH = NAN;
    _status.fromShownRH = NAN;
    refreshStatus();
}

uint16_t PanelClient::newId() {
    const uint16_t id = _nextId;
    _nextId = (uint16_t)(_nextId + 1);
    if (_nextId == 0) _nextId = 1;  // 0 means "no command"
    return id;
}

bool PanelClient::networkReport(NetworkReport& out) const {
    if (!_haveNetwork || !linkUp() || _versionBad || millis() - _networkMs >= NETWORK_STALE_MS) return false;
    out = _network;
    return true;
}

void PanelClient::saveNetwork(const NetworkSettings& settings, PanelResultFn result) {
    NetworkReport current;
    if (!settings.valid() || !networkReport(current)) {
        if (result) result(false, "Check settings and controller link.");
        return;
    }
    PanelNetworkSetMsg msg = {newId(), settings};
    enqueue(PANEL_NETWORK_SET, &msg, sizeof(msg), result, false);
}

bool PanelClient::linkUp() const {
    return _everHeard && millis() - _lastStatusMs < PANEL_LINK_LOST_MS;
}

void PanelClient::sendFrame(uint8_t type, const void* payload, uint16_t length) {
    static uint8_t wire[PANEL_LINK_MAX_WIRE];
    _seq = (uint16_t)(_seq + 1);
    const size_t n = panelLinkEncode(PANEL_LINK_VERSION, type, _seq, payload, length, wire, sizeof(wire));
    if (n > 0 && _write != nullptr) _write(wire, n);
}

void PanelClient::enqueue(uint8_t type, const void* payload, uint8_t length, PanelResultFn onResult,
                          bool isStart) {
    if (_queued >= QUEUE || length > sizeof(_queue[0].payload)) {
        if (onResult != nullptr) onResult(false, "Too many requests waiting.");
        return;
    }
    Pending& p = _queue[_queued++];
    p = {};
    p.type = type;
    p.length = length;
    memcpy(p.payload, payload, length);
    memcpy(&p.id, payload, sizeof(p.id));  // every command payload starts with its id
    p.onResult = onResult;
    p.isStart = isStart;
}

void PanelClient::popFront(bool accepted, const char* reason) {
    if (_queued == 0) return;
    const Pending p = _queue[0];
    for (uint8_t i = 1; i < _queued; ++i) _queue[i - 1] = _queue[i];
    _queued--;
    if (p.type == PANEL_NETWORK_SET) {
        // Never edit the old snapshot again while an updated report is in flight.
        _haveNetwork = false;
        _requestMs = millis() - NETWORK_REPORT_MS;
    }
    if (p.type == PANEL_SETTINGS) {
        bool more = false;
        for (uint8_t i = 0; i < _queued; ++i) more = more || _queue[i].type == PANEL_SETTINGS;
        if (!more) _configOverride = false;  // the next STATUS echo is the truth again
    }
    if (p.type == PANEL_ADMIN && p.payload[2] == PANEL_ADMIN_CLOCK_COMMIT) _clockEditing = false;
    if (p.onResult != nullptr) p.onResult(accepted, accepted ? nullptr : reason);
}

void PanelClient::update() {
    if (_queued > 0 && _queue[0].sent && millis() - _queue[0].firstSentMs >= PANEL_CMD_TIMEOUT_MS) {
        popFront(false, "No answer from the controller.");
    }
    if (millis() - _lastPollMs >= PANEL_POLL_MS) {
        _lastPollMs = millis();
        if (_stopPending) {
            PanelStopMsg s = {_stopId};
            sendFrame(PANEL_STOP, &s, sizeof(s));
        } else if (_queued > 0) {
            Pending& p = _queue[0];
            if (!p.sent) {
                p.sent = true;
                p.firstSentMs = millis();
            }
            sendFrame(p.type, p.payload, p.length);
        } else {
            PanelPollMsg poll = {};
            poll.flags = (int32_t)(_wantDiagUntilMs - millis()) > 0 ? PANEL_POLL_WANT_DIAG : 0;
            poll.lastEventSeen = _lastEventSeen;
            if (_wifi) poll.flags |= PANEL_POLL_WIFI_CONNECTED;
            if (millis() - _requestMs >= NETWORK_REPORT_MS) {
                poll.flags |= PANEL_POLL_WANT_NETWORK;
                _requestMs = millis();
            }
            sendFrame(PANEL_POLL, &poll, sizeof(poll));
        }
    }
    refreshStatus();
}

void PanelClient::feed(const uint8_t* data, size_t length) {
    for (size_t i = 0; i < length; ++i) {
        if (_reader.feed(data[i])) handleFrame(_reader.frame());
    }
}

void PanelClient::handleFrame(const PanelFrame& f) {
    if (f.type < PANEL_STATUS) return;  // a request: not for the panel
    if (f.version != PANEL_LINK_VERSION) {
        // Alive, but its layouts may differ: show the mismatch, parse nothing. STOP still works.
        _haveNetwork = false;
        _versionBad = true;
        _everHeard = true;
        _lastStatusMs = millis();
        refreshStatus();
        return;
    }
    if (f.type == PANEL_STATUS && f.length == sizeof(PanelStatusMsg)) {
        memcpy(&_last, f.payload, sizeof(_last));
        _everHeard = true;
        _lastStatusMs = millis();
        _versionBad = (_last.flags & PANEL_ST_VERSION_BAD) != 0;
        applyStatus(_last);
        if (_stopPending && _last.lastCmdId == _stopId) _stopPending = false;
        if (_queued > 0 && _queue[0].sent && _last.lastCmdId == _queue[0].id) {
            popFront(_last.lastResult == PANEL_RESULT_ACCEPTED, _last.lastReason);
        }
    } else if (f.type == PANEL_EVENT && f.length == sizeof(PanelEventMsg)) {
        PanelEventMsg e;
        memcpy(&e, f.payload, sizeof(e));
        if (e.eventId != 0 && e.eventId != _lastEventSeen && !(_messageWaiting && e.eventId == _messageId)) {
            _messageId = e.eventId;
            panelLinkCopyText(_message, sizeof(_message), e.text);
            _messageWaiting = true;
        }
    } else if (f.type == PANEL_NETWORK_STATUS && f.length == sizeof(_network)) {
        memcpy(&_network, f.payload, sizeof(_network));
        _network.carrier[sizeof(_network.carrier)-1] = 0;
        _network.modem[sizeof(_network.modem)-1] = 0;
        _network.firmware[sizeof(_network.firmware)-1] = 0;
        _haveNetwork = _network.settings.valid();
        _networkMs = millis();
    } else if (f.type == PANEL_DIAG && f.length == sizeof(PanelDiagMsg)) {
        static PanelDiagMsg m;
        memcpy(&m, f.payload, sizeof(m));
        panelLinkCopyText(_diag.toProbe, sizeof(_diag.toProbe), m.toProbe);
        panelLinkCopyText(_diag.fromProbe, sizeof(_diag.fromProbe), m.fromProbe);
        panelLinkCopyText(_diag.chamber, sizeof(_diag.chamber), m.chamber);
        panelLinkCopyText(_diag.chip, sizeof(_diag.chip), m.chip);
        panelLinkCopyText(_diag.relays, sizeof(_diag.relays), m.relays);
        panelLinkCopyText(_diag.pressure, sizeof(_diag.pressure), m.pressure);
        panelLinkCopyText(_diag.pressureRef, sizeof(_diag.pressureRef), m.pressureRef);
        _diag.goodPulses = m.goodPulses;
        _diag.badPulses = m.badPulses;
        panelLinkCopyText(_diag.purge, sizeof(_diag.purge), m.purge);
        panelLinkCopyText(_diag.stops, sizeof(_diag.stops), m.stops);
        _diag.beadsWet = m.beadsWet != 0;
        panelLinkCopyText(_diag.firmware, sizeof(_diag.firmware), m.firmware);
        _diag.loopMaxMs = m.loopMaxMs;
        _haveDiag = true;
    }
}

void PanelClient::applyStatus(const PanelStatusMsg& m) {
    _status.mode = (SystemMode)m.mode;
    _status.running = (m.flags & PANEL_ST_RUNNING) != 0;
    _status.pumpOn = (m.flags & PANEL_ST_PUMP) != 0;
    _status.heaterOn = (m.flags & PANEL_ST_HEATER) != 0;
    _status.fanOn = (m.flags & PANEL_ST_FAN) != 0;
    _status.valveOpen = (m.flags & PANEL_ST_VALVE) != 0;
    _status.beadsWet = (m.flags & PANEL_ST_BEADS_WET) != 0;
    _status.purgeRecent = (m.flags & PANEL_ST_PURGE_RECENT) != 0;
    _status.rhAtAmbient = (m.flags & PANEL_ST_RH_AT_AMBIENT) != 0;
    _status.toShownOk = (m.flags & PANEL_ST_TO_OK) != 0;
    _status.fromShownOk = (m.flags & PANEL_ST_FROM_OK) != 0;
    _status.toShownRH = _status.toShownOk ? m.toRhCenti / 100.0f : NAN;
    _status.fromShownRH = _status.fromShownOk ? m.fromRhCenti / 100.0f : NAN;
    _status.chipC = (m.flags & PANEL_ST_CHIP_OK) ? m.chipCTimes10 / 10.0f : NAN;
    _status.ambientOk = (m.flags & PANEL_ST_AMBIENT_OK) != 0;
    _status.ambientRH = _status.ambientOk ? m.ambientRhCenti / 100.0f : NAN;
    _status.ambientC = _status.ambientOk ? m.ambientCTimes10 / 10.0f : NAN;
    _status.chamberOk = (m.flags & PANEL_ST_CHAMBER_OK) != 0;
    _status.chamberF = _status.chamberOk ? m.chamberFTimes10 / 10.0f : NAN;
    _status.ventOk = (m.flags & PANEL_ST_VENT_OK) != 0;
    _status.ventPa = _status.ventOk ? m.ventDeciPa / 10.0f : NAN;
    if (!_configOverride) {
        _status.config.dryerOnMinutes = m.onMinutes;
        _status.config.dryerOffHours = m.offHours;
        _status.config.dryerTargetRH = m.targetRH;
        _status.config.allowAutoRecharge = (m.flags & PANEL_ST_AUTO_RECHARGE) != 0;
    }
    _status.engineHeat = (EngineHeatKind)m.ehKind;
    _status.engineHeatOutput = m.ehOutput != 0;
    _status.engineHeatIndefinite = m.ehIndefinite != 0;
    _status.engineHeatRemainingS = m.ehRemainingS;
    _status.engineHeatSettings = {m.ehSetKind, m.ehSetHours, m.ehSetDays, m.ehSetIndefinite, m.ehSetBelowF};
    panelLinkCopyText(_status.engineHeatText, sizeof(_status.engineHeatText), m.ehText);
    panelLinkCopyText(_status.clockText, sizeof(_status.clockText), m.clockText);
    panelLinkCopyText(_status.statusText, sizeof(_status.statusText), m.statusText);
    refreshStatus();
}

/* Without a link the screen must not show old values as live. The mode and the
   running flag stay as last reported, so the STOP button stays on screen. */
void PanelClient::refreshStatus() {
    if (!linkUp()) {
        panelLinkCopyText(_status.statusText, sizeof(_status.statusText), NO_LINK);
        _status.toShownOk = false;
        _status.fromShownOk = false;
        _status.toShownRH = NAN;
        _status.fromShownRH = NAN;
        _status.chipC = NAN;
        _status.ambientOk = _status.chamberOk = _status.ventOk = false;
        _status.ambientRH = _status.ambientC = _status.chamberF = _status.ventPa = NAN;
    } else if (_versionBad) {
        panelLinkCopyText(_status.statusText, sizeof(_status.statusText), VERSION_BAD);
    }
}

const char* PanelClient::takeStopMessage() {
    if (!_messageWaiting) return nullptr;
    _messageWaiting = false;
    _lastEventSeen = _messageId;  // reported in the next POLL; the controller stops resending it
    return _message;
}

void PanelClient::diag(PanelDiag& out) {
    _wantDiagUntilMs = millis() + 2000UL;  // keep asking while the Admin screen reads it
    if (_haveDiag) {
        out = _diag;
        return;
    }
    out = {};
    const char* wait = linkUp() ? "waiting for the controller" : NO_LINK;
    panelLinkCopyText(out.toProbe, sizeof(out.toProbe), wait);
    panelLinkCopyText(out.fromProbe, sizeof(out.fromProbe), "--");
    panelLinkCopyText(out.chamber, sizeof(out.chamber), "--");
    panelLinkCopyText(out.chip, sizeof(out.chip), "--");
    panelLinkCopyText(out.relays, sizeof(out.relays), "--");
    panelLinkCopyText(out.pressure, sizeof(out.pressure), "--");
    panelLinkCopyText(out.pressureRef, sizeof(out.pressureRef), "--");
    panelLinkCopyText(out.purge, sizeof(out.purge), "--");
    panelLinkCopyText(out.stops, sizeof(out.stops), "--");
    panelLinkCopyText(out.firmware, sizeof(out.firmware), "--");
}

void PanelClient::start(Command cmd, PanelResultFn onResult) {
    uint8_t code = 0;
    switch (cmd) {
        case Command::START_PURGE: code = PANEL_START_PURGE; break;
        case Command::START_DRYER_MANUAL: code = PANEL_START_DRYER_MANUAL; break;
        case Command::START_DRYER_AUTO: code = PANEL_START_DRYER_AUTO; break;
        case Command::START_RECHARGE: code = PANEL_START_RECHARGE; break;
        default: break;
    }
    const char* refuse = !linkUp() ? "No link to the controller." : (_versionBad ? VERSION_BAD : nullptr);
    if (refuse == nullptr && code == 0) refuse = "Unable to start cycle.";
    if (refuse != nullptr) {
        if (onResult != nullptr) onResult(false, refuse);
        return;
    }
    PanelStartMsg m = {newId(), code};
    enqueue(PANEL_START, &m, sizeof(m), onResult, true);
}

void PanelClient::engineHeatStart(const EngineHeatSettings& s, PanelResultFn onResult) {
    const char* refuse = !linkUp() ? "No link to the controller." : (_versionBad ? VERSION_BAD : nullptr);
    if (refuse != nullptr) {
        if (onResult != nullptr) onResult(false, refuse);
        return;
    }
    PanelEngineHeatMsg m = {newId(), PANEL_EH_START, s.kind, s.holdHours, s.days, s.indefinite, s.belowF};
    enqueue(PANEL_ENGINE_HEAT, &m, sizeof(m), onResult, false);
}

void PanelClient::engineHeatStop() {
    PanelEngineHeatMsg m = {};
    m.cmdId = newId();
    m.action = PANEL_EH_STOP;
    enqueue(PANEL_ENGINE_HEAT, &m, sizeof(m), nullptr, false);
}

void PanelClient::stop() {
    // A queued start is cancelled: it must never reach the controller after this STOP.
    for (uint8_t i = 0; i < _queued;) {
        if (_queue[i].isStart) {
            const Pending p = _queue[i];
            for (uint8_t k = i + 1; k < _queued; ++k) _queue[k - 1] = _queue[k];
            _queued--;
            if (p.onResult != nullptr) p.onResult(false, "Stopped.");
        } else {
            ++i;
        }
    }
    _stopId = newId();
    _stopPending = true;
    _lastPollMs = millis() - PANEL_POLL_MS;  // send it at the next update()
}

void PanelClient::setConfig(const ModeConfig& config) {
    _config = config;
    _status.config = config;
    _configOverride = true;
    PanelSettingsMsg m = {};
    m.onMinutes = config.dryerOnMinutes;
    m.offHours = (uint8_t)config.dryerOffHours;
    m.targetRH = config.dryerTargetRH;
    m.autoRecharge = config.allowAutoRecharge ? 1 : 0;
    // A change not sent yet is updated in place: only the newest settings matter.
    for (uint8_t i = 0; i < _queued; ++i) {
        if (_queue[i].type == PANEL_SETTINGS && !_queue[i].sent) {
            m.cmdId = _queue[i].id;
            memcpy(_queue[i].payload, &m, sizeof(m));
            return;
        }
    }
    m.cmdId = newId();
    enqueue(PANEL_SETTINGS, &m, sizeof(m), nullptr, false);
}

static PanelAdminMsg adminMsg(uint16_t id, uint8_t action, int32_t arg) {
    PanelAdminMsg m = {};
    m.cmdId = id;
    m.action = action;
    m.arg = arg;
    return m;
}

void PanelClient::benchPurge(uint8_t hours, PanelResultFn onResult) {
    const char* refuse = !linkUp() ? NO_LINK : (_versionBad ? VERSION_BAD : nullptr);
    if (!hours || hours > BENCH_PURGE_MAX_HOURS) refuse = "Invalid bench Purge duration.";
    if (refuse) {
        if (onResult) onResult(false, refuse);
        return;
    }
    const PanelAdminMsg m = adminMsg(newId(), PANEL_ADMIN_BENCH_PURGE, hours);
    enqueue(PANEL_ADMIN, &m, sizeof(m), onResult, true);
}

void PanelClient::endCycle() {
    const PanelAdminMsg m = adminMsg(newId(), PANEL_ADMIN_END_CYCLE, 0);
    enqueue(PANEL_ADMIN, &m, sizeof(m), nullptr, false);
}

void PanelClient::forceCooldown() {
    const PanelAdminMsg m = adminMsg(newId(), PANEL_ADMIN_FORCE_COOLDOWN, 0);
    enqueue(PANEL_ADMIN, &m, sizeof(m), nullptr, false);
}

bool PanelClient::clearLock() {
    if (_status.running) return false;  // the controller refuses it too
    const PanelAdminMsg m = adminMsg(newId(), PANEL_ADMIN_CLEAR_LOCK, 0);
    enqueue(PANEL_ADMIN, &m, sizeof(m), nullptr, false);
    return true;
}

void PanelClient::dryProbe(PanelProbe probe) {
    const PanelAdminMsg m = adminMsg(newId(), PANEL_ADMIN_DRY_PROBE, probe == PanelProbe::FROM_ENGINE ? 1 : 0);
    enqueue(PANEL_ADMIN, &m, sizeof(m), nullptr, false);
}

/* The clock editor shows a local copy while it is open: each +/- changes the copy
   at once and is also sent, so the controller makes the same change. */
int PanelClient::clockGet(ClockField field) {
    const time_t t = _clockEditing ? _clockEdit : (time_t)_last.epoch;
    struct tm v = {};
    localtime_r(&t, &v);
    switch (field) {
        case ClockField::HOUR: return v.tm_hour;
        case ClockField::MINUTE: return v.tm_min;
        case ClockField::YEAR: return v.tm_year + 1900;
        case ClockField::MONTH: return v.tm_mon + 1;
        case ClockField::DAY: return v.tm_mday;
    }
    return 0;
}

void PanelClient::clockAdjust(ClockField field, int delta) {
    if (!_clockEditing) {
        _clockEdit = (time_t)_last.epoch;
        _clockEditing = true;
    }
    struct tm v = {};
    localtime_r(&_clockEdit, &v);
    switch (field) {  // same rules as systemClockAdjust()
        case ClockField::HOUR: v.tm_hour += delta; break;
        case ClockField::MINUTE: v.tm_min += delta; break;
        case ClockField::YEAR: v.tm_year += delta; break;
        case ClockField::MONTH: v.tm_mon += delta; break;
        case ClockField::DAY: v.tm_mday += delta; break;
    }
    v.tm_isdst = -1;
    const time_t t = mktime(&v);
    if (t != (time_t)-1) _clockEdit = t;
    // Fast presses: an unsent adjustment of the same field takes this one too, so
    // the queue never fills and drops a press the local copy already shows.
    for (uint8_t i = 0; i < _queued; ++i) {
        Pending& p = _queue[i];
        if (p.sent || p.type != PANEL_ADMIN || p.payload[2] != PANEL_ADMIN_CLOCK_ADJUST) continue;
        PanelAdminMsg q;
        memcpy(&q, p.payload, sizeof(q));
        const int sum = (int8_t)((q.arg >> 8) & 0xFF) + delta;
        if ((q.arg & 0xFF) != (int32_t)(uint8_t)field || sum < -127 || sum > 127) continue;
        q.arg = (int32_t)((uint8_t)field) | ((int32_t)(uint8_t)(int8_t)sum << 8);
        memcpy(p.payload, &q, sizeof(q));
        return;
    }
    const int32_t arg = (int32_t)((uint8_t)field) | ((int32_t)(uint8_t)(int8_t)delta << 8);
    const PanelAdminMsg m = adminMsg(newId(), PANEL_ADMIN_CLOCK_ADJUST, arg);
    enqueue(PANEL_ADMIN, &m, sizeof(m), nullptr, false);
}

void PanelClient::clockCommit() {
    const PanelAdminMsg m = adminMsg(newId(), PANEL_ADMIN_CLOCK_COMMIT, 0);
    enqueue(PANEL_ADMIN, &m, sizeof(m), nullptr, false);
}
