/* Controller side of the RS485 panel link. See include/panel_server.h and
   docs/RS485_PANEL_LINK.md. Every request is acted on through the panel API
   (src/panel_direct.cpp), so the panel gets exactly what the touch screen got
   when both ran on one chip. */

#include "panel_server.h"
#include "panel_api.h"
#include "humidity.h"
#include "panel_link.h"
#include "config.h"
#include <Arduino.h>
#include <math.h>
#include "panel_network.h"
#include "radio_link.h"
#include "sd_log.h"
#ifdef ARDUINO
#include <Preferences.h>
#endif

static NetworkReport network;
static uint32_t lastWifiMs;
static bool backupDue;
NetworkReport& controllerNetwork() { return network; }

bool panelCellWanted() {
    if (millis() - lastWifiMs >= NETWORK_BACKUP_MS) backupDue = true;
    return network.settings.cell == CellPolicy::Primary ||
           (network.settings.cell == CellPolicy::Backup && backupDue);
}

static const char* applyNetwork(const NetworkSettings& s) {
    if (!s.valid()) return "Invalid network settings.";
    panelUpdate();  // A cycle may have started since the previous STATUS.
    if (panelStatus().running) return "A cycle is running.";
    if (!network.hasModem && s.cell != CellPolicy::Off) return "Modem firmware required.";
    if (memcmp(&s, &network.settings, sizeof(s)) == 0) return nullptr;
#ifdef ARDUINO
    Preferences prefs;
    if (!prefs.begin("links", false) || prefs.putBytes("policy", &s, sizeof(s)) != sizeof(s))
        return "Could not save network settings.";
#endif
    network.settings = s;
    radioLinkEnable(s.radio);
    return nullptr;
}

static PanelWriteFn writeOut = nullptr;
static PanelLinkReader reader;

// The last command: its result is repeated in every STATUS.
static uint16_t lastCmdId = 0;
static uint8_t lastResult = PANEL_RESULT_NONE;
static char lastReason[80] = "";

/* Recently applied command ids with their results. A resent command found here is
   never applied again, only reported again. Remembering only the last id is not
   enough: START (reply lost), then STOP, then the START resent would restart the
   cycle after the stop. */
struct AppliedCommand {
    uint16_t id;
    uint8_t result;
    char reason[80];
};
static AppliedCommand applied[PANEL_CMD_HISTORY] = {};
static uint8_t appliedNext = 0;

static void remember() {
    AppliedCommand& a = applied[appliedNext];
    appliedNext = (uint8_t)((appliedNext + 1) % PANEL_CMD_HISTORY);
    a.id = lastCmdId;
    a.result = lastResult;
    panelLinkCopyText(a.reason, sizeof(a.reason), lastReason);
}

/* True if id was applied already; its old result becomes the reported one. */
static bool alreadyApplied(uint16_t id) {
    for (const AppliedCommand& a : applied) {
        if (a.id == 0 || a.id != id) continue;
        lastCmdId = a.id;
        lastResult = a.result;
        panelLinkCopyText(lastReason, sizeof(lastReason), a.reason);
        return true;
    }
    return false;
}

// Stop messages: kept and resent until the panel reports it has shown them.
static uint16_t eventId = 0;
static char eventText[360] = "";
static uint16_t panelSeenEvent = 0;

static uint32_t lastRequestMs = 0;
static bool linkLost = false;
static uint32_t lastDiagMs = 0;
static uint32_t badPayloads = 0;

static void startResult(bool accepted, const char* reason) {
    lastResult = accepted ? PANEL_RESULT_ACCEPTED : PANEL_RESULT_REFUSED;
    panelLinkCopyText(lastReason, sizeof(lastReason), accepted ? "" : reason);
}

static void setResult(uint16_t cmdId, bool accepted, const char* reason) {
    lastCmdId = cmdId;
    startResult(accepted, reason);
}

static void send(uint8_t type, uint16_t seq, const void* payload, uint16_t length) {
    static uint8_t wire[PANEL_LINK_MAX_WIRE];
    const size_t n = panelLinkEncode(PANEL_LINK_VERSION, type, seq, payload, length, wire, sizeof(wire));
    if (n > 0 && writeOut != nullptr) writeOut(wire, n);
}

static int16_t centi(bool ok, float value) { return ok ? (int16_t)lroundf(value * 100.0f) : (int16_t)-1; }

static void sendStatus(uint16_t seq, bool versionBad) {
    panelUpdate();
    const PanelStatus& st = panelStatus();
    PanelStatusMsg m = {};
    uint16_t f = 0;
    if (st.running) f |= PANEL_ST_RUNNING;
    if (st.pumpOn) f |= PANEL_ST_PUMP;
    if (st.heaterOn) f |= PANEL_ST_HEATER;
    if (st.fanOn) f |= PANEL_ST_FAN;
    if (st.valveOpen) f |= PANEL_ST_VALVE;
    if (st.beadsWet) f |= PANEL_ST_BEADS_WET;
    if (st.purgeRecent) f |= PANEL_ST_PURGE_RECENT;
    if (st.toShownOk) f |= PANEL_ST_TO_OK;
    if (st.fromShownOk) f |= PANEL_ST_FROM_OK;
    if (st.chipC == st.chipC) f |= PANEL_ST_CHIP_OK;
    if (st.config.allowAutoRecharge) f |= PANEL_ST_AUTO_RECHARGE;
    if (versionBad) f |= PANEL_ST_VERSION_BAD;
    if (st.ambientOk) f |= PANEL_ST_AMBIENT_OK;
    if (st.rhAtAmbient) f |= PANEL_ST_RH_AT_AMBIENT;
    if (st.chamberOk) f |= PANEL_ST_CHAMBER_OK;
    if (st.ventOk) f |= PANEL_ST_VENT_OK;
    m.flags = f;
    m.mode = (uint8_t)st.mode;
    m.onMinutes = st.config.dryerOnMinutes;
    m.offHours = (uint8_t)st.config.dryerOffHours;
    m.targetRH = st.config.dryerTargetRH;
    m.toRhCenti = st.toShownOk ? displayRhCenti(st.toShownRH) : -1;
    m.fromRhCenti = st.fromShownOk ? displayRhCenti(st.fromShownRH) : -1;
    m.chipCTimes10 = (st.chipC == st.chipC) ? (int16_t)lroundf(st.chipC * 10.0f) : (int16_t)-1;
    m.epoch = (uint32_t)systemClockEpoch();
    m.lastCmdId = lastCmdId;
    m.lastResult = lastResult;
    m.eventId = eventId;
    m.ambientRhCenti = centi(st.ambientOk, st.ambientRH);
    m.ambientCTimes10 = st.ambientOk ? (int16_t)lroundf(st.ambientC * 10.0f) : (int16_t)0;
    m.chamberFTimes10 = st.chamberOk ? (int16_t)lroundf(st.chamberF * 10.0f) : (int16_t)0;
    m.ventDeciPa = st.ventOk ? (int32_t)lroundf(st.ventPa * 10.0f) : 0;
    panelLinkCopyText(m.clockText, sizeof(m.clockText), st.clockText);
    panelLinkCopyText(m.statusText, sizeof(m.statusText), st.statusText);
    panelLinkCopyText(m.lastReason, sizeof(m.lastReason), lastReason);
    m.ehKind = (uint8_t)st.engineHeat;
    m.ehOutput = st.engineHeatOutput ? 1 : 0;
    m.ehSetKind = st.engineHeatSettings.kind;
    m.ehSetHours = st.engineHeatSettings.holdHours;
    m.ehSetDays = st.engineHeatSettings.days;
    m.ehSetIndefinite = st.engineHeatSettings.indefinite;
    m.ehSetBelowF = st.engineHeatSettings.belowF;
    m.ehRemainingS = st.engineHeatRemainingS;
    m.ehIndefinite = st.engineHeatIndefinite ? 1 : 0;
    panelLinkCopyText(m.ehText, sizeof(m.ehText), st.engineHeatText);
    send(PANEL_STATUS, seq, &m, sizeof(m));
}

static void sendDiag(uint16_t seq) {
    static PanelDiag d;
    static PanelDiagMsg m;
    panelDiag(d);
    panelLinkCopyText(m.toProbe, sizeof(m.toProbe), d.toProbe);
    panelLinkCopyText(m.fromProbe, sizeof(m.fromProbe), d.fromProbe);
    panelLinkCopyText(m.chamber, sizeof(m.chamber), d.chamber);
    panelLinkCopyText(m.chip, sizeof(m.chip), d.chip);
    panelLinkCopyText(m.relays, sizeof(m.relays), d.relays);
    panelLinkCopyText(m.pressure, sizeof(m.pressure), d.pressure);
    panelLinkCopyText(m.pressureRef, sizeof(m.pressureRef), d.pressureRef);
    m.goodPulses = d.goodPulses;
    m.badPulses = d.badPulses;
    panelLinkCopyText(m.purge, sizeof(m.purge), d.purge);
    panelLinkCopyText(m.stops, sizeof(m.stops), d.stops);
    m.beadsWet = d.beadsWet ? 1 : 0;
    panelLinkCopyText(m.firmware, sizeof(m.firmware), d.firmware);
    m.loopMaxMs = d.loopMaxMs;
    send(PANEL_DIAG, seq, &m, sizeof(m));
}

static void takeStopMessage() {
    const char* m = panelTakeStopMessage();
    if (m == nullptr) return;
    eventId = (uint16_t)(eventId + 1);
    if (eventId == 0) eventId = 1;  // 0 means "none yet"
    panelLinkCopyText(eventText, sizeof(eventText), m);
}

static Command startCommand(uint8_t code) {
    switch (code) {
        case PANEL_START_PURGE: return Command::START_PURGE;
        case PANEL_START_DRYER_MANUAL: return Command::START_DRYER_MANUAL;
        case PANEL_START_DRYER_AUTO: return Command::START_DRYER_AUTO;
        case PANEL_START_RECHARGE: return Command::START_RECHARGE;
        default: return Command::NONE;
    }
}

template <typename T>
static bool payloadAs(const PanelFrame& f, T& out) {
    if (f.length != sizeof(T)) {
        badPayloads++;
        return false;
    }
    memcpy(&out, f.payload, sizeof(T));
    return true;
}

static void handleAdmin(const PanelAdminMsg& a) {
    switch (a.action) {
        case PANEL_ADMIN_BENCH_PURGE:
            if (a.arg < 1 || a.arg > BENCH_PURGE_MAX_HOURS) {
                setResult(a.cmdId, false, "Invalid bench Purge duration.");
                break;
            }
            lastCmdId = a.cmdId;
            panelBenchPurge((uint8_t)a.arg, startResult);
            break;
        case PANEL_ADMIN_END_CYCLE:
            panelEndCycle();
            setResult(a.cmdId, true, nullptr);
            break;
        case PANEL_ADMIN_FORCE_COOLDOWN:
            panelForceCooldown();
            setResult(a.cmdId, true, nullptr);
            break;
        case PANEL_ADMIN_CLEAR_LOCK: {
            const bool ok = panelClearLock();
            setResult(a.cmdId, ok, "A cycle is running.");
            break;
        }
        case PANEL_ADMIN_DRY_PROBE:
            panelDryProbe(a.arg == 1 ? PanelProbe::FROM_ENGINE : PanelProbe::TO_ENGINE);
            setResult(a.cmdId, true, nullptr);
            break;
        case PANEL_ADMIN_CLOCK_ADJUST: {
            const int field = a.arg & 0xFF;
            const int delta = (int8_t)((a.arg >> 8) & 0xFF);
            if (field > (int)ClockField::DAY) {
                setResult(a.cmdId, false, "Unknown clock field.");
                break;
            }
            panelClockAdjust((ClockField)field, delta);
            setResult(a.cmdId, true, nullptr);
            break;
        }
        case PANEL_ADMIN_CLOCK_COMMIT:
            panelClockCommit();
            setResult(a.cmdId, true, nullptr);
            break;
        default:
            setResult(a.cmdId, false, "Unknown admin action.");
            break;
    }
}

static void handleRequest(const PanelFrame& f) {
    lastRequestMs = millis();
    if (linkLost) {
        linkLost = false;
        Serial.println(F("Panel link back"));
    }
    const bool versionBad = f.version != PANEL_LINK_VERSION;
    bool wantDiag = false, wantNetwork = false;

    if (f.type == PANEL_STOP) {
        // Acted on whatever the version: STOP must always work.
        PanelStopMsg s;
        if (f.length >= sizeof(s)) {
            memcpy(&s, f.payload, sizeof(s));
            if (s.cmdId != 0 && !alreadyApplied(s.cmdId)) {
                Serial.println(F("Panel: STOP"));
                panelStop();
                setResult(s.cmdId, true, nullptr);
                remember();
            }
        } else {
            badPayloads++;
        }
    } else if (!versionBad) {
        switch (f.type) {
            case PANEL_POLL: {
                PanelPollMsg p;
                if (payloadAs(f, p)) {
                    panelSeenEvent = p.lastEventSeen;
                    wantNetwork = (p.flags & PANEL_POLL_WANT_NETWORK) != 0;
                    if (p.flags & PANEL_POLL_WIFI_CONNECTED) {
                        lastWifiMs = millis();
                        backupDue = false;
                    }
                    wantDiag = (p.flags & PANEL_POLL_WANT_DIAG) != 0;
                }
                break;
            }
            case PANEL_NETWORK_SET: {
                PanelNetworkSetMsg m;
                if (!payloadAs(f, m) || !m.cmdId || alreadyApplied(m.cmdId)) break;
                wantNetwork = true;
                const char* error = applyNetwork(m.settings);
                setResult(m.cmdId, !error, error);
                remember();
                break;
            }
            case PANEL_START: {
                PanelStartMsg s;
                if (!payloadAs(f, s) || s.cmdId == 0 || alreadyApplied(s.cmdId)) break;
                const Command cmd = startCommand(s.start);
                lastCmdId = s.cmdId;
                if (cmd == Command::NONE) {
                    startResult(false, "Unknown command.");
                } else {
                    panelStart(cmd, startResult);
                }
                remember();
                Serial.printf("Panel: start %u %s\n", (unsigned)s.start,
                              lastResult == PANEL_RESULT_ACCEPTED ? "accepted" : "refused");
                break;
            }
            case PANEL_SETTINGS: {
                PanelSettingsMsg s;
                if (!payloadAs(f, s) || s.cmdId == 0 || alreadyApplied(s.cmdId)) break;
                // Same limits as the setup screens.
                ModeConfig c = panelStatus().config;
                c.dryerOnMinutes = s.onMinutes < 1 ? 1 : (s.onMinutes > 5 ? 5 : s.onMinutes);
                c.dryerOffHours = s.offHours < 1 ? 1 : (s.offHours > 3 ? 3 : s.offHours);
                c.dryerTargetRH = s.targetRH < 15 ? 15 : (s.targetRH > 30 ? 30 : s.targetRH);
                c.allowAutoRecharge = s.autoRecharge != 0;
                panelSetConfig(c);
                setResult(s.cmdId, true, nullptr);
                remember();
                break;
            }
            case PANEL_ENGINE_HEAT: {
                PanelEngineHeatMsg e;
                if (!payloadAs(f, e) || e.cmdId == 0 || alreadyApplied(e.cmdId)) break;
                lastCmdId = e.cmdId;
                if (e.action == PANEL_EH_START) {
                    EngineHeatSettings s = {e.kind, e.holdHours, e.days, e.indefinite, e.belowF};
                    panelEngineHeatStart(s, startResult);
                } else if (e.action == PANEL_EH_STOP) {
                    panelEngineHeatStop();
                    startResult(true, nullptr);
                } else {
                    startResult(false, "Unknown Engine Heat action.");
                }
                remember();
                Serial.printf("Panel: Engine Heat %u %s\n", (unsigned)e.action,
                              lastResult == PANEL_RESULT_ACCEPTED ? "accepted" : "refused");
                break;
            }
            case PANEL_ADMIN: {
                PanelAdminMsg a;
                if (!payloadAs(f, a) || a.cmdId == 0 || alreadyApplied(a.cmdId)) break;
                handleAdmin(a);
                remember();
                break;
            }
            default:
                badPayloads++;
                break;
        }
    }

    // One STATUS per request, then at most one more frame.
    takeStopMessage();
    sendStatus(f.seq, versionBad);
    if (versionBad) return;
    if (eventId != 0 && panelSeenEvent != eventId) {
        PanelEventMsg e = {};
        e.eventId = eventId;
        panelLinkCopyText(e.text, sizeof(e.text), eventText);
        send(PANEL_EVENT, f.seq, &e, sizeof(e));
    } else if (wantDiag && millis() - lastDiagMs >= PANEL_DIAG_INTERVAL_MS) {
        lastDiagMs = millis();
        sendDiag(f.seq);
    } else if (wantNetwork) {
        network.radioRecent = radioLinkRecent();
        const SdLogStats sd = sdLogStats();
        network.sdMounted = sd.mounted;
        network.sdBlocked = sd.blocked;
        network.sdWritten = sd.bytesWritten;
        network.sdDropped = sd.droppedLines;
        send(PANEL_NETWORK_STATUS, f.seq, &network, sizeof(network));
    }
}

void panelServerBegin(PanelWriteFn write) {
    network = NetworkReport{};
    lastWifiMs = millis();
    backupDue = false;
    const uint8_t mac[] = REMOTE_BRIDGE_MAC;
    memcpy(network.bridge, mac, sizeof(network.bridge));
    panelLinkCopyText(network.firmware, sizeof(network.firmware), FIRMWARE_VERSION);
#ifdef AEROSENTRY_SIM7080
    network.hasModem = true;
#endif
#ifdef ARDUINO
    Preferences prefs;
    NetworkSettings saved;
    if (prefs.begin("links", true) && prefs.getBytes("policy", &saved, sizeof(saved)) == sizeof(saved)
        && saved.valid()) network.settings = saved;
#endif
    if (!network.hasModem) network.settings.cell = CellPolicy::Off;
    radioLinkEnable(network.settings.radio);
    writeOut = write;
    reader.reset();
    lastCmdId = 0;
    lastResult = PANEL_RESULT_NONE;
    lastReason[0] = '\0';
    for (AppliedCommand& a : applied) a.id = 0;
    appliedNext = 0;
    eventId = 0;
    eventText[0] = '\0';
    panelSeenEvent = 0;
    lastDiagMs = 0;
    badPayloads = 0;
    lastRequestMs = millis();  // the panel gets PANEL_LOSS_MS from boot to show up
    linkLost = false;
}

void panelServerFeed(const uint8_t* data, size_t length) {
    for (size_t i = 0; i < length; ++i) {
        if (!reader.feed(data[i])) continue;
        const PanelFrame& f = reader.frame();
        if (f.type < PANEL_STATUS) handleRequest(f);  // ignore anything a controller would send
    }
}

void panelServerUpdate() {
    takeStopMessage();
    if (!linkLost && millis() - lastRequestMs >= PANEL_LOSS_MS) {
        linkLost = true;
        // Not a stop (user, 2026-12-10): the cycle carries on with every safety check.
        Serial.printf("Event: E01 PANEL_LINK_LOST - Panel link lost (no request for %lu s)\n",
                      (unsigned long)(PANEL_LOSS_MS / 1000UL));
    }
}

bool panelServerLinkUp() { return !linkLost; }
uint32_t panelServerGoodFrames() { return reader.goodFrames(); }
uint32_t panelServerBadFrames() { return reader.badFrames() + badPayloads; }
